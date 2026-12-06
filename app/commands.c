/**
 * @file    commands.c
 * @brief   CLI commands: inspect the flash, benchmark it, self-test it, and
 *          drive the key-value store (including a power-cut torture test).
 */
#include <string.h>
#include "app.h"
#include "cli.h"
#include "console.h"
#include "dwt.h"
#include "platform.h"
#include "spi.h"
#include "stm32f103.h"
#include "systick.h"
#include "uart.h"

static uint8_t s_buf[4096];   /* one sector; shared by read/bench/selftest */

/* ------------------------------------------------------------------------ */
static bool report(const char *what, status_t st)
{
    if (st != STATUS_OK) {
        con_printf("%s: %s (%d)\n", what, status_str(st), (int)st);
        return false;
    }
    return true;
}

static bool need_flash(void)
{
    if (!g_flash_ok) {
        con_printf("Flash not initialised (check wiring, then 'reset').\n");
    }
    return g_flash_ok;
}

static bool need_kv(void)
{
    if (!g_kv_ok) {
        con_printf("KV store not mounted. Try 'kv format'.\n");
    }
    return g_kv_ok;
}

static bool in_scratch(uint32_t addr, uint32_t len)
{
    if (addr < LAYOUT_SCRATCH_OFFSET || len > LAYOUT_SCRATCH_SIZE ||
        addr - LAYOUT_SCRATCH_OFFSET > LAYOUT_SCRATCH_SIZE - len) {
        con_printf("Refused: raw writes/erases are limited to the scratch area 0x%06lX-0x%06lX\n",
                   (unsigned long)LAYOUT_SCRATCH_OFFSET,
                   (unsigned long)(LAYOUT_SCRATCH_OFFSET + LAYOUT_SCRATCH_SIZE - 1U));
        return false;
    }
    return true;
}

static uint32_t kib_per_s(uint32_t bytes, uint32_t us)
{
    if (us == 0U) {
        return 0U;
    }
    return (uint32_t)(((uint64_t)bytes * 1000000ULL) / ((uint64_t)us * 1024ULL));
}

/* ------------------------------------------------------------------------ */
static int cmd_info(int argc, char **argv)
{
    (void)argc; (void)argv;
    const spi_stats_t *ss = spi_stats();
    con_printf("Board     : %s\n", "STM32F103C8 Blue Pill");
    con_printf("SYSCLK    : %lu MHz (%s), APB2 %lu MHz\n",
               (unsigned long)(SystemCoreClock / 1000000UL),
               clock_hse_ok() ? "HSE crystal + PLL" : "HSI fallback",
               (unsigned long)(clock_pclk2_hz() / 1000000UL));
    con_printf("Reset     : %s\n", g_reset_cause);
    con_printf("Uptime    : %lu ms\n", (unsigned long)systick_ms());
    con_printf("Stack     : %lu of %lu bytes never touched (high-water mark)\n",
               (unsigned long)stack_unused_bytes(), (unsigned long)stack_total_bytes());
    con_printf("SPI1      : %lu Hz, DMA %s (>= %u bytes), polled %lu, dma %lu, err %lu, timeouts %lu\n",
               (unsigned long)spi_get_speed(), spi_dma_enabled() ? "on" : "off", SPI_DMA_THRESHOLD,
               (unsigned long)ss->polled_transfers, (unsigned long)ss->dma_transfers,
               (unsigned long)ss->dma_errors, (unsigned long)ss->timeouts);
    con_printf("UART RX   : %lu bytes dropped\n", (unsigned long)uart_rx_dropped());
    if (!need_flash()) {
        return 1;
    }

    uint8_t sr[3] = { 0, 0, 0 };
    (void)w25q_read_status(&g_flash, 1U, &sr[0]);
    (void)w25q_read_status(&g_flash, 2U, &sr[1]);
    (void)w25q_read_status(&g_flash, 3U, &sr[2]);
    const w25q_stats_t *fs = &g_flash.stats;

    con_printf("Flash     : JEDEC %02X %04X (%s), %lu KiB%s\n",
               g_flash.mfr_id, g_flash.dev_id,
               (g_flash.mfr_id == W25Q_MFR_WINBOND) ? "Winbond" : "other vendor",
               (unsigned long)(g_flash.capacity / 1024UL),
               g_flash.powered_down ? " [POWERED DOWN]" : "");
    con_printf("Unique ID : %02X%02X%02X%02X%02X%02X%02X%02X\n",
               g_flash.unique_id[0], g_flash.unique_id[1], g_flash.unique_id[2], g_flash.unique_id[3],
               g_flash.unique_id[4], g_flash.unique_id[5], g_flash.unique_id[6], g_flash.unique_id[7]);
    con_printf("SR1=%02X    : BUSY=%u WEL=%u BP=%u TB=%u SEC=%u SRP=%u\n", sr[0],
               sr[0] & 1U, (sr[0] >> 1) & 1U, (sr[0] >> 2) & 7U, (sr[0] >> 5) & 1U,
               (sr[0] >> 6) & 1U, (sr[0] >> 7) & 1U);
    con_printf("SR2=%02X    : SRL=%u QE=%u LB=%u CMP=%u SUS=%u\n", sr[1],
               sr[1] & 1U, (sr[1] >> 1) & 1U, (sr[1] >> 3) & 7U, (sr[1] >> 6) & 1U, (sr[1] >> 7) & 1U);
    con_printf("SR3=%02X    : WPS=%u DRV=%u\n", sr[2], (sr[2] >> 2) & 1U, (sr[2] >> 5) & 3U);
    con_printf("Driver    : %lu page programs, %lu sector + %lu block erases, %lu KiB read\n",
               (unsigned long)fs->page_programs, (unsigned long)fs->sector_erases,
               (unsigned long)fs->block_erases, (unsigned long)(fs->bytes_read / 1024UL));
    con_printf("Worst case: program %lu ms, erase %lu ms, %lu timeouts\n",
               (unsigned long)fs->max_program_ms, (unsigned long)fs->max_erase_ms,
               (unsigned long)fs->timeouts);
    return 0;
}

static int cmd_sfdp(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (!need_flash()) {
        return 1;
    }
    uint8_t hdr[16];
    if (!report("sfdp read", w25q_read_sfdp(&g_flash, 0U, hdr, sizeof hdr))) {
        return 1;
    }
    con_hexdump(0U, hdr, sizeof hdr);
    uint32_t bytes = 0U;
    if (report("sfdp parse", w25q_sfdp_capacity(&g_flash, &bytes))) {
        con_printf("SFDP rev %u.%u: density %lu KiB (JEDEC ID says %lu KiB)\n",
                   hdr[5], hdr[4], (unsigned long)(bytes / 1024UL),
                   (unsigned long)(g_flash.capacity / 1024UL));
    }
    return 0;
}

static int cmd_read(int argc, char **argv)
{
    uint32_t addr;
    uint32_t len = 64U;
    if (argc < 2 || !cli_parse_u32(argv[1], &addr) || (argc > 2 && !cli_parse_u32(argv[2], &len))) {
        con_printf("usage: read <addr> [len<=256]\n");
        return 1;
    }
    if (!need_flash()) {
        return 1;
    }
    if (len > 256U) {
        len = 256U;
    }
    if (!report("read", w25q_read(&g_flash, addr, s_buf, len))) {
        return 1;
    }
    con_hexdump(addr, s_buf, len);
    return 0;
}

static int cmd_write(int argc, char **argv)
{
    uint32_t addr;
    if (argc < 3 || !cli_parse_u32(argv[1], &addr)) {
        con_printf("usage: write <addr> <text>   (scratch area only; erase first)\n");
        return 1;
    }
    uint32_t len = (uint32_t)strlen(argv[2]);
    if (!need_flash() || !in_scratch(addr, len)) {
        return 1;
    }
    if (!report("program", w25q_program(&g_flash, addr, argv[2], len))) {
        return 1;
    }
    con_printf("Programmed %lu bytes. NOTE: NOR can only clear bits (1->0);\n"
               "writing over non-erased data ANDs old and new bytes.\n", (unsigned long)len);
    return 0;
}

static int cmd_erase(int argc, char **argv)
{
    uint32_t addr;
    w25q_erase_t type = W25Q_ERASE_4K;
    uint32_t size = W25Q_SECTOR_SIZE;
    if (argc < 2 || !cli_parse_u32(argv[1], &addr)) {
        con_printf("usage: erase <addr> [4k|32k|64k]   (scratch area only)\n");
        return 1;
    }
    if (argc > 2 && strcmp(argv[2], "32k") == 0) { type = W25Q_ERASE_32K; size = W25Q_BLOCK32_SIZE; }
    if (argc > 2 && strcmp(argv[2], "64k") == 0) { type = W25Q_ERASE_64K; size = W25Q_BLOCK64_SIZE; }
    if (!need_flash() || !in_scratch(addr, size)) {
        return 1;
    }
    uint32_t t0 = systick_ms();
    if (!report("erase", w25q_erase(&g_flash, type, addr))) {
        return 1;
    }
    con_printf("Erased %lu KiB at 0x%06lX in %lu ms\n", (unsigned long)(size / 1024U),
               (unsigned long)addr, (unsigned long)(systick_ms() - t0));
    return 0;
}

static int cmd_spi(int argc, char **argv)
{
    uint32_t hz;
    if (argc == 3 && strcmp(argv[1], "dma") == 0) {
        spi_set_dma_enabled(strcmp(argv[2], "on") == 0);
    } else if (argc == 2 && cli_parse_u32(argv[1], &hz)) {
        (void)spi_set_speed(hz);
    } else if (argc != 1) {
        con_printf("usage: spi [<max_hz>] | spi dma on|off\n");
        return 1;
    }
    con_printf("SPI1 SCK = %lu Hz, DMA %s\n", (unsigned long)spi_get_speed(), spi_dma_enabled() ? "on" : "off");
    return 0;
}

/* ------------------------------------------------------------------------ */
static void fill_pattern(uint8_t *p, uint32_t len, uint32_t seed)
{
    for (uint32_t i = 0; i < len; i++) {
        p[i] = (uint8_t)((i * 31U) ^ (i >> 8) ^ seed);
    }
}

static bool check_pattern(const uint8_t *p, uint32_t len, uint32_t seed)
{
    for (uint32_t i = 0; i < len; i++) {
        if (p[i] != (uint8_t)((i * 31U) ^ (i >> 8) ^ seed)) {
            con_printf("  mismatch at +%lu: got %02X\n", (unsigned long)i, p[i]);
            return false;
        }
    }
    return true;
}

static bool all_ff(const uint8_t *p, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++) {
        if (p[i] != 0xFFU) {
            return false;
        }
    }
    return true;
}

static int cmd_bench(int argc, char **argv)
{
    (void)argc; (void)argv;
    const uint32_t addr = LAYOUT_SCRATCH_OFFSET;
    bool dma_was = spi_dma_enabled();
    if (!need_flash()) {
        return 1;
    }
    con_printf("Benchmark on scratch sector 0x%06lX, SCK %lu Hz\n",
               (unsigned long)addr, (unsigned long)spi_get_speed());

    uint32_t c0 = dwt_cycles();
    if (!report("erase", w25q_erase(&g_flash, W25Q_ERASE_4K, addr))) return 1;
    uint32_t us = dwt_cycles_to_us(dwt_cycles() - c0);
    con_printf("  4 KiB sector erase : %lu us   (datasheet typ 45 ms, max 400 ms)\n", (unsigned long)us);

    fill_pattern(s_buf, sizeof s_buf, 0x5AU);
    uint32_t total = 0U;
    for (uint32_t pg = 0; pg < 16U; pg++) {
        c0 = dwt_cycles();
        if (!report("program", w25q_program(&g_flash, addr + pg * 256U, s_buf + pg * 256U, 256U))) return 1;
        total += dwt_cycles_to_us(dwt_cycles() - c0);
    }
    con_printf("  256 B page program : %lu us avg (typ 400 us, max 3 ms) -> %lu KiB/s\n",
               (unsigned long)(total / 16U), (unsigned long)kib_per_s(4096U, total));

    for (int pass = 0; pass < 2; pass++) {
        spi_set_dma_enabled(pass == 1);
        memset(s_buf, 0, sizeof s_buf);
        c0 = dwt_cycles();
        if (!report("read", w25q_read(&g_flash, addr, s_buf, sizeof s_buf))) break;
        us = dwt_cycles_to_us(dwt_cycles() - c0);
        con_printf("  4 KiB read (%s) : %lu us -> %lu KiB/s %s\n", pass ? "DMA   " : "polled",
                   (unsigned long)us, (unsigned long)kib_per_s(sizeof s_buf, us),
                   check_pattern(s_buf, sizeof s_buf, 0x5AU) ? "[data OK]" : "[DATA MISMATCH]");
    }
    spi_set_dma_enabled(dma_was);
    con_printf("  Theoretical SPI limit at %lu Hz: %lu KiB/s\n", (unsigned long)spi_get_speed(),
               (unsigned long)(spi_get_speed() / 8U / 1024U));
    return 0;
}

static int cmd_selftest(int argc, char **argv)
{
    (void)argc; (void)argv;
    const uint32_t addr = LAYOUT_SCRATCH_OFFSET + W25Q_SECTOR_SIZE;
    int fails = 0;
    bool dma_was = spi_dma_enabled();
    if (!need_flash()) {
        return 1;
    }
#define STEP(name, cond) do { bool ok_ = (cond); con_printf("  [%s] %s\n", ok_ ? "PASS" : "FAIL", name); if (!ok_) fails++; } while (0)

    STEP("erase 4 KiB sector",  w25q_erase(&g_flash, W25Q_ERASE_4K, addr) == STATUS_OK);
    STEP("sector reads blank (all 0xFF)",
         w25q_read(&g_flash, addr, s_buf, sizeof s_buf) == STATUS_OK && all_ff(s_buf, sizeof s_buf));

    fill_pattern(s_buf, sizeof s_buf, 0xA5U);
    STEP("program 4 KiB pattern (16 pages)", w25q_program(&g_flash, addr, s_buf, sizeof s_buf) == STATUS_OK);
    spi_set_dma_enabled(true);
    memset(s_buf, 0, sizeof s_buf);
    STEP("read back via DMA matches",
         w25q_read(&g_flash, addr, s_buf, sizeof s_buf) == STATUS_OK && check_pattern(s_buf, sizeof s_buf, 0xA5U));
    spi_set_dma_enabled(false);
    memset(s_buf, 0, sizeof s_buf);
    STEP("read back polled matches",
         w25q_read(&g_flash, addr, s_buf, sizeof s_buf) == STATUS_OK && check_pattern(s_buf, sizeof s_buf, 0xA5U));
    spi_set_dma_enabled(dma_was);

    /* Page-boundary split: 300 bytes starting 56 bytes before a page end. */
    STEP("erase again", w25q_erase(&g_flash, W25Q_ERASE_4K, addr) == STATUS_OK);
    fill_pattern(s_buf, 300U, 0x3CU);
    STEP("program 300 B across a page boundary", w25q_program(&g_flash, addr + 200U, s_buf, 300U) == STATUS_OK);
    memset(s_buf, 0, 600U);
    bool ok = w25q_read(&g_flash, addr, s_buf, 600U) == STATUS_OK;
    STEP("bytes before/after untouched, data intact (no page wrap)",
         ok && all_ff(s_buf, 200U) && check_pattern(s_buf + 200U, 300U, 0x3CU) && all_ff(s_buf + 500U, 100U));

    /* NOR semantics: programming only clears bits. 0xF0 then 0x0F -> 0x00. */
    uint8_t v = 0xF0U;
    ok = w25q_program(&g_flash, addr + 1024U, &v, 1U) == STATUS_OK;
    v = 0x0FU;
    ok = ok && w25q_program(&g_flash, addr + 1024U, &v, 1U) == STATUS_OK;
    ok = ok && w25q_read(&g_flash, addr + 1024U, &v, 1U) == STATUS_OK;
    STEP("program 0xF0 then 0x0F reads 0x00 (bits only go 1->0)", ok && v == 0x00U);

    STEP("final erase leaves sector blank",
         w25q_erase(&g_flash, W25Q_ERASE_4K, addr) == STATUS_OK &&
         w25q_read(&g_flash, addr, s_buf, sizeof s_buf) == STATUS_OK && all_ff(s_buf, sizeof s_buf));
#undef STEP
    con_printf("Self-test %s (%d failure%s)\n", fails ? "FAILED" : "PASSED", fails, fails == 1 ? "" : "s");
    return fails;
}

static int cmd_power(int argc, char **argv)
{
    if (argc != 2 || (strcmp(argv[1], "down") != 0 && strcmp(argv[1], "up") != 0)) {
        con_printf("usage: power down|up\n");
        return 1;
    }
    if (!need_flash()) {
        return 1;
    }
    if (strcmp(argv[1], "down") == 0) {
        if (report("power down", w25q_power_down(&g_flash))) {
            uint8_t id[3];
            (void)w25q_read_jedec_id(&g_flash, id);
            con_printf("Flash in deep power-down (~1 uA). JEDEC ID now reads %02X %02X %02X:\n"
                       "the chip ignores everything except 'release' (ABh).\n", id[0], id[1], id[2]);
        }
    } else if (report("wake", w25q_wake(&g_flash))) {
        con_printf("Flash awake.\n");
    }
    return 0;
}

static int cmd_reset(int argc, char **argv)
{
    (void)argc; (void)argv;
    con_printf("Resetting...\n");
    systick_delay_ms(20U);
    NVIC_SystemReset();
    return 0;
}

static void fault_target(void) { }

static int cmd_fault(int argc, char **argv)
{
    if (argc != 2) {
        con_printf("usage: fault div0|undef|invstate   (demonstrates the crash report)\n");
        return 1;
    }
    systick_delay_ms(10U);
    if (strcmp(argv[1], "div0") == 0) {
        volatile int a = 1;
        volatile int b = 0;
        con_printf("%d\n", a / b);              /* UsageFault: DIVBYZERO */
    } else if (strcmp(argv[1], "undef") == 0) {
        __asm volatile (".short 0xDE00");       /* UDF #0: UsageFault UNDEFINSTR */
    } else if (strcmp(argv[1], "invstate") == 0) {
        /* Thumb-only core: branching to an even address means "ARM state",
         * which Cortex-M does not have -> UsageFault INVSTATE. */
        void (*fp)(void) = (void (*)(void))((uintptr_t)fault_target & ~(uintptr_t)1U);
        fp();
    }
    con_printf("No fault?\n");
    return 1;
}

/* ------------------------------------------------------------------------ */
/*  Key-value commands                                                      */
/* ------------------------------------------------------------------------ */
static bool list_cb(const char *key, size_t val_len, void *user)
{
    (void)user;
    char val[48];
    size_t n = 0U;
    if (kv_get(&g_kv, key, s_buf, sizeof s_buf, &n) == STATUS_OK) {
        size_t show = (n < sizeof val - 1U) ? n : sizeof val - 1U;
        for (size_t i = 0; i < show; i++) {
            val[i] = (s_buf[i] >= 0x20U && s_buf[i] < 0x7FU) ? (char)s_buf[i] : '.';
        }
        val[show] = '\0';
    } else {
        val[0] = '\0';
    }
    con_printf("  %-20s %3u B  \"%s\"%s\n", key, (unsigned)val_len, val, (val_len >= sizeof val) ? "..." : "");
    return true;
}

/* ---- Torture test: proves atomicity across real power cuts --------------
 * Round r writes keys t0..t7 with values derived from (r, i), then writes
 * t_round = r. Pull the power at ANY moment, power up, run 'kv check':
 * every t<i> must equal its round-r value or its round-(r+1) value, and the
 * keys already at r+1 must be a prefix t0..tj (writes are ordered). */
#define TORTURE_KEYS 8U

static uint32_t torture_value(uint32_t round, uint32_t i, uint8_t *out)
{
    uint32_t len = 8U + ((round * 7U + i * 13U) % 64U);
    uint32_t x = round * 2654435761UL + i * 40503UL + 1U;
    for (uint32_t k = 0; k < len; k++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;   /* xorshift32 */
        out[k] = (uint8_t)x;
    }
    return len;
}

static bool torture_matches(uint32_t round, uint32_t i, const uint8_t *val, size_t len)
{
    uint8_t exp[80];
    uint32_t n = torture_value(round, i, exp);
    return n == len && memcmp(exp, val, n) == 0;
}

static void torture_key(char *key, uint32_t i)
{
    key[0] = 't';
    key[1] = (char)('0' + i);
    key[2] = '\0';
}

static int kv_torture(uint32_t rounds)
{
    uint8_t val[80];
    char key[4];
    uint32_t r = 0U;
    size_t n;
    if (kv_get(&g_kv, "t_round", &r, sizeof r, &n) != STATUS_OK || n != sizeof r) {
        r = 0U;
    }
    con_printf("Torture: starting after round %lu. Pull the power any time, then run 'kv check'.\n"
               "Press any key to stop.\n", (unsigned long)r);
    for (uint32_t done = 0; rounds == 0U || done < rounds; done++) {
        r++;
        for (uint32_t i = 0; i < TORTURE_KEYS; i++) {
            torture_key(key, i);
            uint32_t len = torture_value(r, i, val);
            if (!report("kv set", kv_set(&g_kv, key, val, len))) return 1;
        }
        if (!report("kv set", kv_set(&g_kv, "t_round", &r, sizeof r))) return 1;
        if ((r % 50U) == 0U) {
            kv_stats_t st;
            kv_stats(&g_kv, &st);
            con_printf("  round %lu  gc=%lu  erases min/max %lu/%lu\n", (unsigned long)r,
                       (unsigned long)st.c.gc_runs, (unsigned long)st.erase_min, (unsigned long)st.erase_max);
        }
        if (uart_getc() >= 0) {
            break;
        }
    }
    con_printf("Torture stopped after round %lu.\n", (unsigned long)r);
    return 0;
}

static int kv_check(void)
{
    uint8_t val[KV_MAX_VAL_LEN];
    char key[4];
    uint32_t r = 0U;
    size_t n;
    int errors = 0;
    bool newer_seen = true;   /* keys at r+1 must form a prefix */

    if (kv_get(&g_kv, "t_round", &r, sizeof r, &n) != STATUS_OK || n != sizeof r) {
        con_printf("No torture data (run 'kv torture' first).\n");
        return 1;
    }
    for (uint32_t i = 0; i < TORTURE_KEYS; i++) {
        torture_key(key, i);
        status_t st = kv_get(&g_kv, key, val, sizeof val, &n);
        bool is_new = (st == STATUS_OK) && torture_matches(r + 1U, i, val, n);
        bool is_cur = (st == STATUS_OK) && torture_matches(r, i, val, n);
        if (!is_new && !is_cur) {
            con_printf("  %s: CORRUPT or missing (%s)\n", key, status_str(st));
            errors++;
        } else if (is_new && !newer_seen) {
            con_printf("  %s: newer than an earlier key: ordering violated\n", key);
            errors++;
        }
        if (!is_new) {
            newer_seen = false;
        }
    }
    /* Every stored record must also pass its CRC. */
    kv_stats_t s;
    kv_stats(&g_kv, &s);
    con_printf("Round %lu: %s. Torn records found at mount: %lu, corrupt: %lu\n", (unsigned long)r,
               errors ? "INCONSISTENT" : "consistent", (unsigned long)s.c.torn_records,
               (unsigned long)s.c.corrupt_records);
    return errors;
}

static int cmd_kv(int argc, char **argv)
{
    if (argc < 2) {
        con_printf("usage: kv set|get|del|list|stats|gc|format|torture|check ...\n");
        return 1;
    }
    const char *op = argv[1];

    if (strcmp(op, "format") == 0) {
        if (!need_flash()) return 1;
        con_printf("Erasing KV partition (%lu sectors)...\n", (unsigned long)(LAYOUT_KV_SIZE / W25Q_SECTOR_SIZE));
        g_kv_ok = report("kv format", kv_format(&g_kv, &g_kv_part));
        return g_kv_ok ? 0 : 1;
    }
    if (!need_kv()) {
        return 1;
    }

    if (strcmp(op, "set") == 0 && argc >= 4) {
        /* join argv[3..] with spaces so values may contain spaces */
        char val[KV_MAX_VAL_LEN];
        size_t len = 0U;
        for (int i = 3; i < argc; i++) {
            size_t n = strlen(argv[i]);
            if (len + n + 1U > sizeof val) {
                con_printf("value too long\n");
                return 1;
            }
            if (i > 3) val[len++] = ' ';
            memcpy(val + len, argv[i], n);
            len += n;
        }
        return report("kv set", kv_set(&g_kv, argv[2], val, len)) ? 0 : 1;
    }
    if (strcmp(op, "get") == 0 && argc == 3) {
        size_t n = 0U;
        if (!report("kv get", kv_get(&g_kv, argv[2], s_buf, sizeof s_buf, &n))) return 1;
        con_printf("%s = (%u bytes)\n", argv[2], (unsigned)n);
        con_hexdump(0U, s_buf, n);
        return 0;
    }
    if (strcmp(op, "del") == 0 && argc == 3) {
        return report("kv del", kv_delete(&g_kv, argv[2])) ? 0 : 1;
    }
    if (strcmp(op, "list") == 0) {
        return report("kv list", kv_foreach(&g_kv, list_cb, NULL)) ? 0 : 1;
    }
    if (strcmp(op, "gc") == 0) {
        return report("kv gc", kv_gc(&g_kv)) ? 0 : 1;
    }
    if (strcmp(op, "stats") == 0) {
        kv_stats_t s;
        kv_stats(&g_kv, &s);
        uint32_t waf100 = s.c.user_bytes ? (uint32_t)(((uint64_t)s.c.flash_bytes * 100U) / s.c.user_bytes) : 0U;
        con_printf("Sectors   : %lu total, %lu active, %lu free (head %lu @ +%lu)\n",
                   (unsigned long)s.num_sectors, (unsigned long)s.active_sectors, (unsigned long)s.free_sectors,
                   (unsigned long)s.head_sector, (unsigned long)s.head_offset);
        con_printf("Live data : %lu keys, %lu / %lu bytes\n", (unsigned long)s.live_keys,
                   (unsigned long)s.live_bytes, (unsigned long)s.capacity_bytes);
        con_printf("Wear      : erase count min %lu / avg %lu / max %lu (W25Q rated 100k cycles)\n",
                   (unsigned long)s.erase_min, (unsigned long)s.erase_avg, (unsigned long)s.erase_max);
        con_printf("GC        : %lu runs, %lu records moved, %lu sector erases\n",
                   (unsigned long)s.c.gc_runs, (unsigned long)s.c.records_moved, (unsigned long)s.c.sector_erases);
        con_printf("Writes    : user %lu B, flash %lu B, write amplification %lu.%02lu, %lu skipped (same value)\n",
                   (unsigned long)s.c.user_bytes, (unsigned long)s.c.flash_bytes,
                   (unsigned long)(waf100 / 100U), (unsigned long)(waf100 % 100U), (unsigned long)s.c.writes_skipped);
        con_printf("Integrity : %lu torn, %lu corrupt records seen at mount, %lu verify failures\n",
                   (unsigned long)s.c.torn_records, (unsigned long)s.c.corrupt_records,
                   (unsigned long)s.c.verify_failures);
        return 0;
    }
    if (strcmp(op, "torture") == 0) {
        uint32_t rounds = 0U;
        if (argc > 2 && !cli_parse_u32(argv[2], &rounds)) {
            con_printf("usage: kv torture [rounds]   (0/omitted = until a key is pressed)\n");
            return 1;
        }
        return kv_torture(rounds);
    }
    if (strcmp(op, "check") == 0) {
        return kv_check();
    }
    con_printf("usage: kv set <key> <value> | get <key> | del <key> | list | stats | gc | format |\n"
               "          torture [rounds] | check\n");
    return 1;
}

/* ------------------------------------------------------------------------ */
static const cli_cmd_t s_commands[] = {
    { "info",     "info",                         "clock, reset cause, stack, SPI, flash IDs + status regs", cmd_info },
    { "sfdp",     "sfdp",                         "read JEDEC SFDP table, decode density",        cmd_sfdp },
    { "read",     "read <addr> [len]",            "hex dump flash (any address)",                 cmd_read },
    { "write",    "write <addr> <text>",          "program text (scratch area only)",             cmd_write },
    { "erase",    "erase <addr> [4k|32k|64k]",    "erase sector/block (scratch area only)",       cmd_erase },
    { "spi",      "spi [hz] | spi dma on|off",    "show/set SPI clock and DMA",                   cmd_spi },
    { "bench",    "bench",                        "erase/program/read timing, polled vs DMA",     cmd_bench },
    { "selftest", "selftest",                     "hardware self-test on scratch sector",         cmd_selftest },
    { "kv",       "kv <set|get|del|list|stats|...>", "key-value store (see 'kv')",                cmd_kv },
    { "power",    "power down|up",                "flash deep power-down / wake",                 cmd_power },
    { "fault",    "fault div0|undef|invstate",    "trigger a fault to see the crash report",      cmd_fault },
    { "reset",    "reset",                        "software reset (SYSRESETREQ)",                 cmd_reset },
};

void app_register_commands(void)
{
    cli_init(s_commands, sizeof s_commands / sizeof s_commands[0]);
}
