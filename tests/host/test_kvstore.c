/**
 * Key-value store tests on the NOR simulator (functional, GC, wear, corruption).
 */
#include <stdio.h>
#include <string.h>
#include "kvstore.h"
#include "nor_sim.h"
#include "test_framework.h"

#define SECTOR 4096U

static nor_sim_t   s_sim;
static nor_flash_t s_flash;
static kv_t        s_kv;

static int setup(uint32_t sectors)
{
    if (!nor_sim_init(&s_sim, sectors * SECTOR, SECTOR)) {
        return 0;
    }
    nor_sim_as_flash(&s_sim, &s_flash);
    return kv_mount(&s_kv, &s_flash) == STATUS_OK;
}

static void teardown(void)
{
    nor_sim_free(&s_sim);
}

static bool get_str(const char *key, const char *expect)
{
    char buf[KV_MAX_VAL_LEN + 1];
    size_t n = 0;
    if (kv_get(&s_kv, key, buf, sizeof buf - 1U, &n) != STATUS_OK) {
        return false;
    }
    buf[n] = '\0';
    return strcmp(buf, expect) == 0;
}

/* ------------------------------------------------------------------------ */
static void test_kv_blank_flash_mounts_empty(void)
{
    char buf[8];
    TEST_ASSERT(setup(8U));
    TEST_ASSERT_EQ(s_kv.index_count, 0);
    TEST_ASSERT_STATUS(STATUS_ERR_NOT_FOUND, kv_get(&s_kv, "nothing", buf, sizeof buf, NULL));
    TEST_ASSERT_EQ(s_sim.program_calls + s_sim.erase_calls, 0);   /* mount is read-only */
    teardown();
}

static void test_kv_set_get_survives_remount(void)
{
    TEST_ASSERT(setup(8U));
    TEST_ASSERT_OK(kv_set(&s_kv, "wifi_ssid", "HomeNet", 7U));
    TEST_ASSERT_OK(kv_set(&s_kv, "volume", "11", 2U));
    TEST_ASSERT_OK(kv_mount(&s_kv, &s_flash));      /* simulated reboot */
    TEST_ASSERT(get_str("wifi_ssid", "HomeNet"));
    TEST_ASSERT(get_str("volume", "11"));
    TEST_ASSERT_EQ(s_sim.violations, 0);
    teardown();
}

static void test_kv_update_and_delete(void)
{
    char buf[16];
    TEST_ASSERT(setup(8U));
    TEST_ASSERT_OK(kv_set(&s_kv, "mode", "auto", 4U));
    TEST_ASSERT_OK(kv_set(&s_kv, "mode", "manual", 6U));
    TEST_ASSERT(get_str("mode", "manual"));
    TEST_ASSERT_OK(kv_delete(&s_kv, "mode"));
    TEST_ASSERT_STATUS(STATUS_ERR_NOT_FOUND, kv_get(&s_kv, "mode", buf, sizeof buf, NULL));
    TEST_ASSERT_STATUS(STATUS_ERR_NOT_FOUND, kv_delete(&s_kv, "mode"));
    TEST_ASSERT_OK(kv_mount(&s_kv, &s_flash));
    TEST_ASSERT_STATUS(STATUS_ERR_NOT_FOUND, kv_get(&s_kv, "mode", buf, sizeof buf, NULL));
    TEST_ASSERT_OK(kv_set(&s_kv, "mode", "eco", 3U));    /* re-create after delete */
    TEST_ASSERT(get_str("mode", "eco"));
    teardown();
}

static void test_kv_zero_length_value(void)
{
    size_t n = 99U;
    char buf[4];
    TEST_ASSERT(setup(8U));
    TEST_ASSERT_OK(kv_set(&s_kv, "flag", NULL, 0U));
    TEST_ASSERT_OK(kv_get(&s_kv, "flag", buf, sizeof buf, &n));
    TEST_ASSERT_EQ(n, 0);
    teardown();
}

static void test_kv_rejects_bad_parameters(void)
{
    char longkey[KV_MAX_KEY_LEN + 2];
    static uint8_t big[KV_MAX_VAL_LEN + 1];
    memset(longkey, 'k', sizeof longkey - 1U);
    longkey[sizeof longkey - 1U] = '\0';
    TEST_ASSERT(setup(8U));
    TEST_ASSERT_STATUS(STATUS_ERR_PARAM, kv_set(&s_kv, "", "x", 1U));
    TEST_ASSERT_STATUS(STATUS_ERR_PARAM, kv_set(&s_kv, longkey, "x", 1U));
    TEST_ASSERT_STATUS(STATUS_ERR_PARAM, kv_set(&s_kv, "k", big, sizeof big));
    TEST_ASSERT_STATUS(STATUS_ERR_PARAM, kv_set(&s_kv, "k", NULL, 3U));
    TEST_ASSERT_STATUS(STATUS_ERR_PARAM, kv_set(&s_kv, NULL, "x", 1U));
    longkey[KV_MAX_KEY_LEN] = '\0';                  /* exactly max length: OK */
    TEST_ASSERT_OK(kv_set(&s_kv, longkey, big, KV_MAX_VAL_LEN));
    teardown();
}

static void test_kv_small_buffer_reports_length(void)
{
    char buf[4];
    size_t n = 0U;
    TEST_ASSERT(setup(8U));
    TEST_ASSERT_OK(kv_set(&s_kv, "name", "abcdefgh", 8U));
    TEST_ASSERT_STATUS(STATUS_ERR_BUF_SMALL, kv_get(&s_kv, "name", buf, sizeof buf, &n));
    TEST_ASSERT_EQ(n, 8);                            /* caller learns the needed size */
    TEST_ASSERT_STATUS(STATUS_ERR_BUF_SMALL, kv_get(&s_kv, "name", NULL, 0U, &n));
    teardown();
}

static void test_kv_index_full(void)
{
    char key[16];
    TEST_ASSERT(setup(16U));
    for (unsigned i = 0; i < KV_MAX_KEYS; i++) {
        snprintf(key, sizeof key, "key%u", i);
        TEST_ASSERT_OK(kv_set(&s_kv, key, &i, sizeof i));
    }
    TEST_ASSERT_STATUS(STATUS_ERR_NO_SPACE, kv_set(&s_kv, "one_too_many", "x", 1U));
    TEST_ASSERT_OK(kv_set(&s_kv, "key3", "update ok", 9U));   /* updates still work */
    teardown();
}

static void test_kv_identical_write_is_skipped(void)
{
    TEST_ASSERT(setup(8U));
    TEST_ASSERT_OK(kv_set(&s_kv, "ver", "1.2.3", 5U));
    uint32_t calls = s_sim.program_calls;
    for (int i = 0; i < 100; i++) {
        TEST_ASSERT_OK(kv_set(&s_kv, "ver", "1.2.3", 5U));
    }
    TEST_ASSERT_EQ(s_sim.program_calls, calls);      /* zero flash writes, zero wear */
    TEST_ASSERT_EQ(s_kv.c.writes_skipped, 100);
    teardown();
}

static void test_kv_gc_reclaims_space_and_levels_wear(void)
{
    /* 20k updates of 5 keys into 8 sectors: each sector is erased many times.
     * A circular log must spread those erases evenly. */
    uint8_t val[100];
    char key[16];   /* roomy: sanitizer builds lose snprintf range info */
    TEST_ASSERT(setup(8U));
    for (uint32_t i = 0; i < 20000U; i++) {
        snprintf(key, sizeof key, "k%u", (unsigned)(i % 5U));
        memset(val, (int)(i & 0xFFU), sizeof val);
        TEST_ASSERT_OK(kv_set(&s_kv, key, val, sizeof val));
    }
    TEST_ASSERT_OK(kv_mount(&s_kv, &s_flash));
    for (uint32_t k = 0; k < 5U; k++) {
        size_t n;
        snprintf(key, sizeof key, "k%u", (unsigned)k);
        TEST_ASSERT_OK(kv_get(&s_kv, key, val, sizeof val, &n));
        TEST_ASSERT_EQ(val[0], (19995U + k) & 0xFFU);
    }
    uint32_t mn = 0xFFFFFFFFU, mx = 0U;
    for (uint32_t s = 0; s < 8U; s++) {
        if (s_sim.erase_counts[s] < mn) mn = s_sim.erase_counts[s];
        if (s_sim.erase_counts[s] > mx) mx = s_sim.erase_counts[s];
    }
    printf("    wear: erase count min %u max %u over 8 sectors\n", (unsigned)mn, (unsigned)mx);
    TEST_ASSERT(mn > 50U);                           /* every sector participated */
    TEST_ASSERT(mx - mn <= 2U);                      /* ...almost exactly equally */
    TEST_ASSERT_EQ(s_sim.violations, 0);
    teardown();
}

static void test_kv_erase_counts_persist_across_mount_and_format(void)
{
    kv_stats_t st;
    char val[200];
    memset(val, 'v', sizeof val);
    TEST_ASSERT(setup(4U));
    for (int i = 0; i < 400; i++) {
        val[0] = (char)i;
        TEST_ASSERT_OK(kv_set(&s_kv, "x", val, sizeof val));
    }
    kv_stats(&s_kv, &st);
    uint32_t before = st.erase_max;
    TEST_ASSERT(before > 0U);
    TEST_ASSERT_OK(kv_mount(&s_kv, &s_flash));
    kv_stats(&s_kv, &st);
    TEST_ASSERT_EQ(st.erase_max, before);            /* read back from sector headers */
    TEST_ASSERT_OK(kv_format(&s_kv, &s_flash));
    kv_stats(&s_kv, &st);
    TEST_ASSERT(st.erase_min >= before - 1U);         /* format keeps wear history (+1) */
    TEST_ASSERT_EQ(s_kv.index_count, 0);
    teardown();
}

static void test_kv_full_store_fails_gracefully(void)
{
    uint8_t val[KV_MAX_VAL_LEN];
    char key[16];
    unsigned stored = 0U;
    status_t st = STATUS_OK;
    memset(val, 0x33, sizeof val);
    TEST_ASSERT(setup(5U));                          /* capacity (5-3) x 3776 = 7.5 KB */
    for (unsigned i = 0; i < KV_MAX_KEYS && st == STATUS_OK; i++) {
        snprintf(key, sizeof key, "big%u", i);
        st = kv_set(&s_kv, key, val, sizeof val);
        if (st == STATUS_OK) stored++;
    }
    TEST_ASSERT_STATUS(STATUS_ERR_NO_SPACE, st);
    TEST_ASSERT(stored >= 20U);
    TEST_ASSERT(s_kv.live_bytes <= s_kv.capacity);
    /* Still fully usable: updates in place of existing keys and deletes work. */
    for (int round = 0; round < 50; round++) {
        val[0] = (uint8_t)round;
        TEST_ASSERT_OK(kv_set(&s_kv, "big0", val, sizeof val));
    }
    TEST_ASSERT_OK(kv_delete(&s_kv, "big1"));
    TEST_ASSERT_OK(kv_set(&s_kv, "newkey", val, sizeof val));
    TEST_ASSERT_OK(kv_mount(&s_kv, &s_flash));
    TEST_ASSERT_EQ(s_kv.index_count, stored);        /* -1 deleted +1 new */
    TEST_ASSERT_EQ(s_sim.violations, 0);
    teardown();
}

static void test_kv_detects_bit_flip(void)
{
    char buf[16];
    TEST_ASSERT(setup(8U));
    TEST_ASSERT_OK(kv_set(&s_kv, "cal", "v1-good", 7U));
    TEST_ASSERT_OK(kv_set(&s_kv, "cal", "v2-good", 7U));
    uint32_t addr = s_kv.index[0].addr;
    s_sim.mem[addr + KV_REC_HDR_SIZE + 3U + 2U] ^= 0x04U;   /* flip one bit in the value */
    TEST_ASSERT_STATUS(STATUS_ERR_CORRUPT, kv_get(&s_kv, "cal", buf, sizeof buf, NULL));
    TEST_ASSERT_OK(kv_mount(&s_kv, &s_flash));
    TEST_ASSERT_EQ(s_kv.c.corrupt_records, 1);
    /* The damaged newest copy is ignored; the previous version is returned
     * instead of garbage. */
    TEST_ASSERT(get_str("cal", "v1-good"));
    teardown();
}

static void test_kv_rejects_bad_geometry(void)
{
    nor_sim_t sim;
    nor_flash_t f;
    TEST_ASSERT(nor_sim_init(&sim, 3U * SECTOR, SECTOR));
    nor_sim_as_flash(&sim, &f);
    TEST_ASSERT_STATUS(STATUS_ERR_PARAM, kv_mount(&s_kv, &f));   /* need reserve + 2 = 4 sectors */
    nor_sim_free(&sim);
}

/* Randomised differential test: thousands of random operations are applied
 * to both the store and a trivial in-RAM model; any difference is a bug. */
#define MODEL_KEYS 24
typedef struct { bool present; uint8_t val[80]; size_t len; } model_t;

static void test_kv_random_ops_match_reference_model(void)
{
    static model_t model[MODEL_KEYS];
    uint32_t rng = 0xBADC0DEU;
    char key[16];   /* roomy: sanitizer builds lose snprintf range info */
    uint8_t buf[KV_MAX_VAL_LEN];
    memset(model, 0, sizeof model);
    TEST_ASSERT(setup(6U));

    for (uint32_t step = 0; step < 30000U; step++) {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        int k = (int)(rng % MODEL_KEYS);
        snprintf(key, sizeof key, "m%02d", k);
        uint32_t op = (rng >> 8) % 10U;
        if (op < 7U) {                               /* 70 % set */
            size_t len = (rng >> 12) % 80U;
            for (size_t i = 0; i < len; i++) buf[i] = (uint8_t)(rng >> (i % 24U)) ^ (uint8_t)step;
            TEST_ASSERT_OK(kv_set(&s_kv, key, buf, len));
            model[k].present = true;
            model[k].len = len;
            memcpy(model[k].val, buf, len);
        } else if (op < 9U) {                        /* 20 % delete */
            status_t st = kv_delete(&s_kv, key);
            TEST_ASSERT_EQ(st, model[k].present ? STATUS_OK : STATUS_ERR_NOT_FOUND);
            model[k].present = false;
        } else {                                     /* 10 % reboot */
            TEST_ASSERT_OK(kv_mount(&s_kv, &s_flash));
        }
        if ((step % 997U) == 0U || step == 29999U) { /* full comparison now and then */
            for (int j = 0; j < MODEL_KEYS; j++) {
                size_t n = 0;
                snprintf(key, sizeof key, "m%02d", j);
                status_t st = kv_get(&s_kv, key, buf, sizeof buf, &n);
                if (model[j].present) {
                    TEST_ASSERT_OK(st);
                    TEST_ASSERT_EQ(n, model[j].len);
                    TEST_ASSERT_MEM_EQ(buf, model[j].val, n);
                } else {
                    TEST_ASSERT_STATUS(STATUS_ERR_NOT_FOUND, st);
                }
            }
        }
    }
    /* kv->c counters restart at every mount (10 % of steps reboot), so count
     * GC work with the simulator's erase counter, which survives "reboots". */
    printf("    random ops: %u sector erases by GC across all reboots\n", (unsigned)s_sim.erase_calls);
    TEST_ASSERT(s_sim.erase_calls > 100U);
    TEST_ASSERT_EQ(s_sim.violations, 0);
    teardown();
}

void suite_kvstore(void);
void suite_kvstore(void)
{
    RUN_TEST(test_kv_blank_flash_mounts_empty);
    RUN_TEST(test_kv_set_get_survives_remount);
    RUN_TEST(test_kv_update_and_delete);
    RUN_TEST(test_kv_zero_length_value);
    RUN_TEST(test_kv_rejects_bad_parameters);
    RUN_TEST(test_kv_small_buffer_reports_length);
    RUN_TEST(test_kv_index_full);
    RUN_TEST(test_kv_identical_write_is_skipped);
    RUN_TEST(test_kv_gc_reclaims_space_and_levels_wear);
    RUN_TEST(test_kv_erase_counts_persist_across_mount_and_format);
    RUN_TEST(test_kv_full_store_fails_gracefully);
    RUN_TEST(test_kv_detects_bit_flip);
    RUN_TEST(test_kv_rejects_bad_geometry);
    RUN_TEST(test_kv_random_ops_match_reference_model);
}
