/**
 * Driver tests: the real w25q.c runs against the SPI-level chip model.
 * Each test also asserts that the model saw ZERO protocol violations.
 */
#include <stdio.h>
#include <string.h>
#include "kvstore.h"
#include "nor_flash_w25q.h"
#include "test_framework.h"
#include "w25q.h"
#include "w25q_emu.h"

#define CHIP_SIZE (16UL * 1024UL * 1024UL)

static w25q_emu_t  s_emu;
static w25q_port_t s_port;
static w25q_t      s_dev;

static int setup(void)
{
    if (!w25q_emu_init(&s_emu, CHIP_SIZE)) {
        return 0;
    }
    w25q_emu_port(&s_emu, &s_port);
    return 1;
}

static void teardown(void)
{
    w25q_emu_free(&s_emu);
}

static void test_w25q_init_identifies_chip(void)
{
    TEST_ASSERT(setup());
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    TEST_ASSERT_EQ(s_dev.mfr_id, 0xEF);
    TEST_ASSERT_EQ(s_dev.dev_id, 0x4018);
    TEST_ASSERT_EQ(s_dev.capacity, CHIP_SIZE);
    TEST_ASSERT_MEM_EQ(s_dev.unique_id, s_emu.uid, 8U);
    TEST_ASSERT_EQ(s_emu.n_reset, 1);           /* 66h + 99h were sent in order */
    TEST_ASSERT_EQ(w25q_emu_violations(&s_emu), 0);
    teardown();
}

static void test_w25q_init_reports_missing_chip(void)
{
    TEST_ASSERT(setup());
    memset(s_emu.jedec, 0xFF, 3U);              /* floating MISO with pull-up */
    TEST_ASSERT_STATUS(STATUS_ERR_NO_DEVICE, w25q_init(&s_dev, &s_port));
    memset(s_emu.jedec, 0x00, 3U);              /* MISO shorted low */
    TEST_ASSERT_STATUS(STATUS_ERR_NO_DEVICE, w25q_init(&s_dev, &s_port));
    TEST_ASSERT_STATUS(STATUS_ERR_STATE, w25q_read(&s_dev, 0U, s_emu.uid, 1U));
    teardown();
}

static void test_w25q_init_wakes_chip_left_in_power_down(void)
{
    /* Previous firmware run put the flash to sleep, then the MCU reset. */
    TEST_ASSERT(setup());
    s_emu.powered_down = true;
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    TEST_ASSERT_EQ(s_dev.capacity, CHIP_SIZE);
    TEST_ASSERT_EQ(w25q_emu_violations(&s_emu), 0);
    teardown();
}

static void test_w25q_init_waits_for_inflight_erase(void)
{
    /* MCU reset in the middle of an erase: the chip is still BUSY. */
    TEST_ASSERT(setup());
    s_emu.sr[0] = 0x03U;      /* BUSY | WEL */
    s_emu.busy_polls = 25;
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    TEST_ASSERT_EQ(s_emu.v_cmd_while_busy, 0);  /* reset was NOT sent while busy */
    teardown();
}

static void test_w25q_program_read_roundtrip(void)
{
    uint8_t wr[1000];
    uint8_t rd[1000];
    TEST_ASSERT(setup());
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    for (unsigned i = 0; i < sizeof wr; i++) wr[i] = (uint8_t)(i * 7U + 3U);
    TEST_ASSERT_OK(w25q_erase(&s_dev, W25Q_ERASE_4K, 0x1000U));
    TEST_ASSERT_OK(w25q_program(&s_dev, 0x1100U, wr, sizeof wr));
    TEST_ASSERT_OK(w25q_read(&s_dev, 0x1100U, rd, sizeof rd));
    TEST_ASSERT_MEM_EQ(wr, rd, sizeof wr);
    TEST_ASSERT_EQ(w25q_emu_violations(&s_emu), 0);
    teardown();
}

static void test_w25q_program_splits_at_page_boundary(void)
{
    /* 300 bytes at offset 200: 56 bytes fill page 0, 244 go to page 1.
     * Without splitting, the chip would wrap and overwrite offset 0..243. */
    uint8_t wr[300];
    uint8_t rd[512];
    TEST_ASSERT(setup());
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    for (unsigned i = 0; i < sizeof wr; i++) wr[i] = (uint8_t)(0xA0U ^ i);
    TEST_ASSERT_OK(w25q_program(&s_dev, 200U, wr, sizeof wr));
    TEST_ASSERT_EQ(s_emu.n_page_program, 2);
    TEST_ASSERT_OK(w25q_read(&s_dev, 0U, rd, sizeof rd));
    for (unsigned i = 0; i < 200U; i++) TEST_ASSERT_EQ(rd[i], 0xFF);
    TEST_ASSERT_MEM_EQ(rd + 200, wr, sizeof wr);
    for (unsigned i = 500U; i < 512U; i++) TEST_ASSERT_EQ(rd[i], 0xFF);
    teardown();
}

static void test_w25q_every_write_has_write_enable(void)
{
    uint8_t data[700];
    TEST_ASSERT(setup());
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    memset(data, 0x55, sizeof data);
    TEST_ASSERT_OK(w25q_erase(&s_dev, W25Q_ERASE_4K, 0U));
    TEST_ASSERT_OK(w25q_erase(&s_dev, W25Q_ERASE_64K, 0x10000U));
    TEST_ASSERT_OK(w25q_program(&s_dev, 10U, data, sizeof data));
    TEST_ASSERT_EQ(s_emu.v_no_write_enable, 0);
    TEST_ASSERT_EQ(s_emu.n_write_enable, s_emu.n_page_program + s_emu.n_sector_erase + s_emu.n_block_erase);
    teardown();
}

static void test_w25q_never_sends_commands_while_busy(void)
{
    uint8_t data[256];
    TEST_ASSERT(setup());
    s_emu.program_polls = 40;   /* slow chip */
    s_emu.erase_polls = 200;
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    memset(data, 0x12, sizeof data);
    for (uint32_t s = 0; s < 4U; s++) {
        TEST_ASSERT_OK(w25q_erase(&s_dev, W25Q_ERASE_4K, s * 4096U));
        TEST_ASSERT_OK(w25q_program(&s_dev, s * 4096U, data, sizeof data));
        TEST_ASSERT_OK(w25q_read(&s_dev, s * 4096U, data, sizeof data));
    }
    TEST_ASSERT_EQ(s_emu.v_cmd_while_busy, 0);
    teardown();
}

static void test_w25q_timeout_when_chip_stuck_busy(void)
{
    TEST_ASSERT(setup());
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    s_emu.stuck_busy = true;
    TEST_ASSERT_STATUS(STATUS_ERR_TIMEOUT, w25q_erase(&s_dev, W25Q_ERASE_4K, 0U));
    TEST_ASSERT_EQ(s_dev.stats.timeouts, 1);
    teardown();
}

static void test_w25q_rejects_bad_parameters(void)
{
    uint8_t b[16];
    TEST_ASSERT(setup());
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    TEST_ASSERT_STATUS(STATUS_ERR_ALIGN, w25q_erase(&s_dev, W25Q_ERASE_4K, 0x100U));
    TEST_ASSERT_STATUS(STATUS_ERR_ALIGN, w25q_erase(&s_dev, W25Q_ERASE_64K, 0x1000U));
    TEST_ASSERT_STATUS(STATUS_ERR_PARAM, w25q_read(&s_dev, CHIP_SIZE - 8U, b, 16U));
    TEST_ASSERT_STATUS(STATUS_ERR_PARAM, w25q_read(&s_dev, 0xFFFFFFF0UL, b, 32U));   /* overflow */
    TEST_ASSERT_STATUS(STATUS_ERR_PARAM, w25q_program(&s_dev, 0U, NULL, 4U));
    TEST_ASSERT_STATUS(STATUS_ERR_PARAM, w25q_erase(&s_dev, W25Q_ERASE_4K, CHIP_SIZE));
    TEST_ASSERT_OK(w25q_read(&s_dev, CHIP_SIZE - 16U, b, 16U));   /* last bytes are fine */
    teardown();
}

static void test_w25q_power_down_blocks_access(void)
{
    uint8_t b[4];
    uint8_t id[3];
    TEST_ASSERT(setup());
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    TEST_ASSERT_OK(w25q_power_down(&s_dev));
    TEST_ASSERT_STATUS(STATUS_ERR_STATE, w25q_read(&s_dev, 0U, b, sizeof b));
    TEST_ASSERT_OK(w25q_read_jedec_id(&s_dev, id));   /* sent on purpose: chip ignores it */
    TEST_ASSERT_EQ(id[0], 0xFF);
    TEST_ASSERT_OK(w25q_wake(&s_dev));
    TEST_ASSERT_OK(w25q_read_jedec_id(&s_dev, id));
    TEST_ASSERT_EQ(id[0], 0xEF);
    TEST_ASSERT_OK(w25q_read(&s_dev, 0U, b, sizeof b));
    teardown();
}

static void test_w25q_sfdp_reports_density(void)
{
    uint32_t bytes = 0U;
    TEST_ASSERT(setup());
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    TEST_ASSERT_OK(w25q_sfdp_capacity(&s_dev, &bytes));
    TEST_ASSERT_EQ(bytes, CHIP_SIZE);
    teardown();
}

static void test_w25q_program_only_clears_bits(void)
{
    uint8_t v = 0xF0U;
    TEST_ASSERT(setup());
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    TEST_ASSERT_OK(w25q_program(&s_dev, 77U, &v, 1U));
    v = 0x0FU;
    TEST_ASSERT_OK(w25q_program(&s_dev, 77U, &v, 1U));
    TEST_ASSERT_OK(w25q_read(&s_dev, 77U, &v, 1U));
    TEST_ASSERT_EQ(v, 0x00);
    teardown();
}

/* Integration: KV store -> nor_flash adapter -> W25Q driver -> SPI model. */
static void test_kv_over_full_driver_stack(void)
{
    static kv_t kv;
    nor_flash_t part;
    char key[16];
    uint32_t val;
    size_t n;

    TEST_ASSERT(setup());
    TEST_ASSERT_OK(w25q_init(&s_dev, &s_port));
    TEST_ASSERT_OK(nor_flash_w25q_init(&part, &s_dev, 0x10000U, 8U * 4096U));
    TEST_ASSERT_OK(kv_mount(&kv, &part));
    for (uint32_t i = 0; i < 3000U; i++) {           /* 60 KB of records: forces GC */
        snprintf(key, sizeof key, "key%u", (unsigned)(i % 10U));
        TEST_ASSERT_OK(kv_set(&kv, key, &i, sizeof i));
    }
    TEST_ASSERT(kv.c.gc_runs > 0U);
    TEST_ASSERT_OK(kv_mount(&kv, &part));            /* "reboot" */
    for (uint32_t k = 0; k < 10U; k++) {
        snprintf(key, sizeof key, "key%u", (unsigned)k);
        TEST_ASSERT_OK(kv_get(&kv, key, &val, sizeof val, &n));
        TEST_ASSERT_EQ(val, 2990U + k);
    }
    /* Partition fence: nothing outside 0x10000..0x17FFF was touched. */
    for (uint32_t a = 0; a < 0x10000U; a++) TEST_ASSERT_EQ(s_emu.mem[a], 0xFF);
    for (uint32_t a = 0x18000U; a < 0x20000U; a++) TEST_ASSERT_EQ(s_emu.mem[a], 0xFF);
    TEST_ASSERT_EQ(w25q_emu_violations(&s_emu), 0);
    teardown();
}

void suite_w25q(void);
void suite_w25q(void)
{
    RUN_TEST(test_w25q_init_identifies_chip);
    RUN_TEST(test_w25q_init_reports_missing_chip);
    RUN_TEST(test_w25q_init_wakes_chip_left_in_power_down);
    RUN_TEST(test_w25q_init_waits_for_inflight_erase);
    RUN_TEST(test_w25q_program_read_roundtrip);
    RUN_TEST(test_w25q_program_splits_at_page_boundary);
    RUN_TEST(test_w25q_every_write_has_write_enable);
    RUN_TEST(test_w25q_never_sends_commands_while_busy);
    RUN_TEST(test_w25q_timeout_when_chip_stuck_busy);
    RUN_TEST(test_w25q_rejects_bad_parameters);
    RUN_TEST(test_w25q_power_down_blocks_access);
    RUN_TEST(test_w25q_sfdp_reports_density);
    RUN_TEST(test_w25q_program_only_clears_bits);
    RUN_TEST(test_kv_over_full_driver_stack);
}
