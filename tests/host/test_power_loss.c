/**
 * Power-loss tests: the most important tests in the project.
 *
 * EXHAUSTIVE CUT TEST
 *   1. Build a store with history (GC active) and snapshot the flash image.
 *   2. Count every flash operation (program or erase) a workload performs.
 *   3. For EVERY operation index N: restore the snapshot, run the workload
 *      with power cut during operation N (torn at a random byte/bit), "reboot"
 *      (mount on the damaged image) and check the invariants:
 *        - every key not being written holds exactly its last committed value;
 *        - the key being written holds either its old or its new value;
 *        - no key that was deleted comes back, no unknown key appears;
 *        - the store keeps working afterwards;
 *        - no byte was ever programmed 0 -> 1 (NOR rule).
 *
 * TARGETED RESURRECTION TEST
 *   Reproduces the specific scenario that rule R4 (invalidate before erase)
 *   protects against. CTest also builds a "mutant" with R4 removed and
 *   expects this test to FAIL there - proof that the test really guards it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kvstore.h"
#include "nor_sim.h"
#include "test_framework.h"

#define PL_SECTOR     4096U
#define PL_SECTORS    6U
#define PL_KEYS       12
#define PL_VAL_MAX    60U
#define PL_PREFILL    400U
#define PL_WORKLOAD   150U

typedef struct {
    bool    present;
    uint8_t val[PL_VAL_MAX];
    size_t  len;
} entry_t;

typedef struct {
    entry_t e[PL_KEYS];
} model_t;

typedef struct {
    int     key;
    bool    del;
    size_t  len;
    uint8_t val[PL_VAL_MAX];
} op_t;

static void key_name(char *buf, size_t n, int k)
{
    snprintf(buf, n, "k%02d", k);
}

static void make_op(uint32_t seed, uint32_t step, op_t *op)
{
    uint32_t x = seed * 2654435761UL + step * 40503UL + 0x9E3779B9UL;
    for (int i = 0; i < 4; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; }
    op->key = (int)(x % PL_KEYS);
    op->del = ((x >> 8) % 6U) == 0U;
    op->len = 1U + (x >> 12) % (PL_VAL_MAX - 1U);
    for (size_t i = 0; i < op->len; i++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        op->val[i] = (uint8_t)x;
    }
}

static void model_apply(model_t *m, const op_t *op)
{
    entry_t *e = &m->e[op->key];
    if (op->del) {
        e->present = false;
    } else {
        e->present = true;
        e->len = op->len;
        memcpy(e->val, op->val, op->len);
    }
}

/* Apply one op to the store. Returns false if power died during it. */
static bool store_apply(kv_t *kv, const nor_sim_t *sim, const model_t *m, const op_t *op, char *why, size_t why_n)
{
    char key[16];   /* roomy: sanitizer builds lose snprintf range info */
    key_name(key, sizeof key, op->key);
    status_t st;
    if (op->del) {
        st = kv_delete(kv, key);
        if (sim->powered) {
            status_t expect = m->e[op->key].present ? STATUS_OK : STATUS_ERR_NOT_FOUND;
            if (st != expect) {
                snprintf(why, why_n, "delete %s returned %d", key, (int)st);
            }
        }
    } else {
        st = kv_set(kv, key, op->val, op->len);
        if (sim->powered && st != STATUS_OK) {
            snprintf(why, why_n, "set %s returned %d", key, (int)st);
        }
    }
    return sim->powered;
}

static bool entry_equals(const entry_t *e, status_t st, const uint8_t *val, size_t n)
{
    if (!e->present) {
        return st == STATUS_ERR_NOT_FOUND;
    }
    return st == STATUS_OK && n == e->len && memcmp(val, e->val, n) == 0;
}

typedef struct { int count; } count_ctx_t;
static bool count_cb(const char *key, size_t len, void *user)
{
    (void)key; (void)len;
    ((count_ctx_t *)user)->count++;
    return true;
}

/* Verify the store against the model. `pending` (may be NULL) is the op
 * that was interrupted: its key may hold the old OR the new state. */
static bool verify(kv_t *kv, const model_t *m, const op_t *pending, char *why, size_t why_n)
{
    uint8_t buf[KV_MAX_VAL_LEN];
    char key[16];   /* roomy: sanitizer builds lose snprintf range info */
    int expected_min = 0;
    int expected_max = 0;

    for (int k = 0; k < PL_KEYS; k++) {
        size_t n = 0;
        key_name(key, sizeof key, k);
        status_t st = kv_get(kv, key, buf, sizeof buf, &n);
        bool ok = entry_equals(&m->e[k], st, buf, n);
        if (pending != NULL && pending->key == k) {
            model_t after = *m;
            model_apply(&after, pending);
            ok = ok || entry_equals(&after.e[k], st, buf, n);
            expected_min += (m->e[k].present && after.e[k].present) ? 1 : 0;
            expected_max += (m->e[k].present || after.e[k].present) ? 1 : 0;
        } else {
            expected_min += m->e[k].present ? 1 : 0;
            expected_max += m->e[k].present ? 1 : 0;
        }
        if (!ok) {
            snprintf(why, why_n, "key %s: status %d, len %u - neither old nor new value", key, (int)st, (unsigned)n);
            return false;
        }
    }
    count_ctx_t cc = { 0 };
    if (kv_foreach(kv, count_cb, &cc) != STATUS_OK || cc.count < expected_min || cc.count > expected_max) {
        snprintf(why, why_n, "store lists %d keys, expected %d..%d", cc.count, expected_min, expected_max);
        return false;
    }
    return true;
}

/* Build a store with plenty of history, so GC runs during the workload. */
static bool build_baseline(nor_sim_t *sim, nor_flash_t *f, kv_t *kv, model_t *m, uint32_t seed)
{
    char why[160] = "";
    if (!nor_sim_init(sim, PL_SECTORS * PL_SECTOR, PL_SECTOR)) return false;
    nor_sim_as_flash(sim, f);
    if (kv_mount(kv, f) != STATUS_OK) return false;
    memset(m, 0, sizeof *m);
    for (uint32_t i = 0; i < PL_PREFILL; i++) {
        op_t op;
        make_op(seed ^ 0xABCDEFU, i, &op);
        if (!store_apply(kv, sim, m, &op, why, sizeof why) || why[0] != '\0') return false;
        model_apply(m, &op);
    }
    return true;
}

/* One complete cut experiment. Returns 1 = cut happened & verified,
 * 0 = workload finished before the cut point (no more cut points), -1 = failure. */
static int run_cut(nor_sim_t *sim, const nor_flash_t *f, kv_t *kv, const uint8_t *snapshot,
                   const model_t *base_model, uint32_t seed, int32_t cut, bool erase_only,
                   char *why, size_t why_n)
{
    model_t m = *base_model;
    op_t op;
    op_t pending;
    bool cut_happened = false;

    memset(&pending, 0, sizeof pending);
    memcpy(sim->mem, snapshot, sim->size);
    nor_sim_power_restore(sim);
    if (kv_mount(kv, f) != STATUS_OK) {
        snprintf(why, why_n, "baseline mount failed");
        return -1;
    }
    nor_sim_arm_cut(sim, cut, erase_only, seed * 7919U + (uint32_t)cut);

    for (uint32_t step = 0; step < PL_WORKLOAD; step++) {
        make_op(seed, step, &op);
        why[0] = '\0';
        if (!store_apply(kv, sim, &m, &op, why, why_n)) {
            pending = op;
            cut_happened = true;
            break;
        }
        if (why[0] != '\0') {
            return -1;
        }
        model_apply(&m, &op);
    }
    if (!cut_happened) {
        return 0;
    }

    /* Reboot on the damaged image. */
    nor_sim_power_restore(sim);
    status_t st = kv_mount(kv, f);
    if (st != STATUS_OK) {
        snprintf(why, why_n, "mount after power cut failed: %d", (int)st);
        return -1;
    }
    if (!verify(kv, &m, &pending, why, why_n)) {
        return -1;
    }

    /* Resolve the pending op the way the application would (retry it), then
     * keep using the store: it must be fully functional after recovery. */
    why[0] = '\0';
    if (!store_apply(kv, sim, &m, &pending, why, why_n)) {
        snprintf(why, why_n, "unexpected power state");
        return -1;
    }
    if (pending.del) {
        why[0] = '\0';   /* the delete may legitimately find nothing (already done) */
    } else if (why[0] != '\0') {
        return -1;
    }
    model_apply(&m, &pending);
    for (uint32_t step = 0; step < 60U; step++) {
        make_op(seed ^ 0x5555U, step, &op);
        why[0] = '\0';
        (void)store_apply(kv, sim, &m, &op, why, why_n);
        if (why[0] != '\0') {
            return -1;
        }
        model_apply(&m, &op);
    }
    if (kv_mount(kv, f) != STATUS_OK || !verify(kv, &m, NULL, why, why_n)) {
        return -1;
    }
    if (sim->violations != 0U) {
        snprintf(why, why_n, "%u NOR violations (0->1 programming)", (unsigned)sim->violations);
        return -1;
    }
    return 1;
}

static void power_cut_campaign(uint32_t seed, bool erase_only, uint32_t *cuts_done)
{
    static kv_t kv;
    static model_t base;
    nor_sim_t sim;
    nor_flash_t f;
    char why[200];

    TEST_ASSERT(build_baseline(&sim, &f, &kv, &base, seed));
    uint8_t *snapshot = (uint8_t *)malloc(sim.size);
    TEST_ASSERT(snapshot != NULL);
    memcpy(snapshot, sim.mem, sim.size);

    for (int32_t cut = 1; cut < 100000; cut++) {
        why[0] = '\0';
        int r = run_cut(&sim, &f, &kv, snapshot, &base, seed, cut, erase_only, why, sizeof why);
        if (r < 0) {
            /* file:line prefix so CI turns this into a readable annotation */
            printf("    %s:%d: seed %u, cut at %s op #%d: %s\n", __FILE__, __LINE__, (unsigned)seed,
                   erase_only ? "erase" : "flash", (int)cut, why);
            free(snapshot);
            nor_sim_free(&sim);
            TEST_ASSERT(r >= 0);
        }
        if (r == 0) {
            break;            /* every operation of the workload has been cut once */
        }
        (*cuts_done)++;
    }
    free(snapshot);
    nor_sim_free(&sim);
}

static void test_power_loss_at_every_flash_operation(void)
{
    uint32_t cuts = 0U;
    for (uint32_t seed = 1U; seed <= 4U; seed++) {
        power_cut_campaign(seed, false, &cuts);
        if (test_current_failed()) return;
    }
    printf("    %u power cuts injected and recovered\n", (unsigned)cuts);
    TEST_ASSERT(cuts > 500U);
}

static void test_power_loss_during_erase_random_patterns(void)
{
    /* Erases are rare but the most dangerous (a sector half-erased). Cut each
     * erase of the workload with many different torn patterns. */
    uint32_t cuts = 0U;
    for (uint32_t seed = 10U; seed < 60U; seed++) {
        power_cut_campaign(seed, true, &cuts);
        if (test_current_failed()) return;
    }
    printf("    %u torn erases injected and recovered\n", (unsigned)cuts);
    TEST_ASSERT(cuts > 50U);
}

static void test_power_loss_no_resurrection_after_torn_erase(void)
{
    /* Sector 0 holds:  [hdr 0..19][victim="alive" 20..43][tombstone 44..63][fillers...]
     * Power dies while GC erases sector 0 and only bytes 44.. reached 0xFF:
     * the tombstone is gone but the header and the old value are intact.
     * Without invalidation (R4) mount would see a valid sector and return
     * "alive" for a key the user deleted. */
    static kv_t kv;
    nor_sim_t sim;
    nor_flash_t f;
    uint8_t big[200];
    char key[16];   /* roomy: sanitizer builds lose snprintf range info */
    uint8_t last_ok[4] = { 0, 0, 0, 0 };
    bool have[4] = { false, false, false, false };

    TEST_ASSERT(nor_sim_init(&sim, 4U * PL_SECTOR, PL_SECTOR));
    nor_sim_as_flash(&sim, &f);
    TEST_ASSERT_OK(kv_format(&kv, &f));
    TEST_ASSERT_OK(kv_set(&kv, "victim", "alive", 5U));
    TEST_ASSERT_OK(kv_delete(&kv, "victim"));
    TEST_ASSERT_EQ(kv.head, 0);
    TEST_ASSERT_EQ(kv.head_off, 64);

    sim.torn_from = 44U;
    sim.torn_to = PL_SECTOR;
    nor_sim_arm_cut(&sim, 1, true, 1U);   /* the next erase is torn */

    memset(big, 0x42, sizeof big);
    status_t st = STATUS_OK;
    for (uint32_t i = 0; i < 500U && st == STATUS_OK; i++) {
        snprintf(key, sizeof key, "f%u", (unsigned)(i % 4U));
        big[0] = (uint8_t)i;
        st = kv_set(&kv, key, big, sizeof big);
        if (st == STATUS_OK) {
            last_ok[i % 4U] = (uint8_t)i;
            have[i % 4U] = true;
        }
    }
    TEST_ASSERT(!sim.powered);            /* the cut really happened */

    nor_sim_power_restore(&sim);
    TEST_ASSERT_OK(kv_mount(&kv, &f));
    uint8_t v[8];
    size_t n;
    TEST_ASSERT_STATUS(STATUS_ERR_NOT_FOUND, kv_get(&kv, "victim", v, sizeof v, &n));
    for (unsigned k = 0; k < 4U; k++) {
        snprintf(key, sizeof key, "f%u", k);
        TEST_ASSERT(have[k]);
        TEST_ASSERT_OK(kv_get(&kv, key, big, sizeof big, &n));
        TEST_ASSERT_EQ(n, sizeof big);
        TEST_ASSERT_EQ(big[0], last_ok[k]);
    }
    TEST_ASSERT_EQ(sim.violations, 0);
    nor_sim_free(&sim);
}

void suite_power_loss(void);
void suite_power_loss(void)
{
    RUN_TEST(test_power_loss_no_resurrection_after_torn_erase);
    RUN_TEST(test_power_loss_at_every_flash_operation);
    RUN_TEST(test_power_loss_during_erase_random_patterns);
}
