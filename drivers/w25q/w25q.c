/**
 * @file    w25q.c
 * @brief   W25Q SPI NOR driver implementation.
 *
 * Every transaction has the same shape on the wire:
 *
 *   /CS  ‾‾\______________________________________________/‾‾
 *   DI       [cmd][A23-16][A15-8][A7-0][dummy?][data out...]
 *   DO                                           [data in ...]
 *
 * The chip latches a program/erase command on the RISING edge of /CS,
 * so /CS must go high right after the last byte or the command is ignored.
 */
#include "w25q.h"
#include <string.h>

/* ---- Instruction set (W25Q128JV datasheet, section 8) ------------------- */
#define CMD_WRITE_ENABLE    0x06U
#define CMD_READ_SR1        0x05U
#define CMD_READ_SR2        0x35U
#define CMD_READ_SR3        0x15U
#define CMD_READ_DATA       0x03U   /* up to 50 MHz, no dummy byte */
#define CMD_PAGE_PROGRAM    0x02U
#define CMD_SECTOR_ERASE    0x20U   /* 4 KiB  */
#define CMD_BLOCK32_ERASE   0x52U   /* 32 KiB */
#define CMD_BLOCK64_ERASE   0xD8U   /* 64 KiB */
#define CMD_CHIP_ERASE      0xC7U
#define CMD_POWER_DOWN      0xB9U
#define CMD_RELEASE_PD      0xABU
#define CMD_JEDEC_ID        0x9FU
#define CMD_UNIQUE_ID       0x4BU
#define CMD_READ_SFDP       0x5AU
#define CMD_ENABLE_RESET    0x66U
#define CMD_RESET_DEVICE    0x99U
#define CMD_GLOBAL_UNLOCK   0x98U

/* ---- AC characteristics, MAXIMUM values (datasheet section 9.6) ---------- *
 * Timeouts use the max, never the typical value: typ page program is 0.4 ms,
 * but a worn or hot part may legally take 3 ms.                              */
#define T_PP_MAX_MS         3U        /* page program          */
#define T_SE_MAX_MS         400U      /* 4 KiB sector erase    */
#define T_BE32_MAX_MS       1600U     /* 32 KiB block erase    */
#define T_BE64_MAX_MS       2000U     /* 64 KiB block erase    */
#define T_CE_MAX_MS         200000U   /* chip erase (200 s!)   */
#define T_W_MAX_MS          15U       /* write status register */
#define T_RES1_US           3U        /* release power-down    */
#define T_DP_US             3U        /* enter power-down      */
#define T_RST_US            30U       /* software reset        */
#define TIMEOUT_MARGIN_MS   2U        /* 1 ms tick granularity */

/* ------------------------------------------------------------------------- */
static void sel(const w25q_t *d)   { d->port->cs_select(d->port->ctx); }
static void desel(const w25q_t *d) { d->port->cs_deselect(d->port->ctx); }
static uint32_t now_ms(const w25q_t *d) { return d->port->millis(d->port->ctx); }
static void delay_us(const w25q_t *d, uint32_t us) { d->port->delay_us(d->port->ctx, us); }

/* One complete /CS-framed transaction: header bytes, then an optional data phase. */
static status_t transact(w25q_t *d, const uint8_t *hdr, size_t hdr_len,
                         const uint8_t *tx, uint8_t *rx, size_t data_len)
{
    sel(d);
    status_t st = d->port->transfer(d->port->ctx, hdr, NULL, hdr_len);
    if (st == STATUS_OK && data_len > 0U) {
        st = d->port->transfer(d->port->ctx, tx, rx, data_len);
    }
    desel(d);   /* always release /CS, even on error */
    return st;
}

static status_t simple_cmd(w25q_t *d, uint8_t cmd)
{
    return transact(d, &cmd, 1U, NULL, NULL, 0U);
}

/* 24-bit addressing is enough up to 16 MiB. 32 MiB+ parts (W25Q256)
 * need 4-byte address mode or 4-byte commands. */
static void put_addr_cmd(uint8_t *h, uint8_t cmd, uint32_t addr)
{
    h[0] = cmd;
    h[1] = (uint8_t)(addr >> 16);
    h[2] = (uint8_t)(addr >> 8);
    h[3] = (uint8_t)addr;
}

static bool range_ok(const w25q_t *d, uint32_t addr, size_t len)
{
    /* Written to avoid overflow: never compute addr + len. */
    return addr <= d->capacity && len <= (size_t)(d->capacity - addr);
}

static status_t check_usable(const w25q_t *d)
{
    if (d == NULL || !d->ready) {
        return STATUS_ERR_STATE;
    }
    return d->powered_down ? STATUS_ERR_STATE : STATUS_OK;
}

static status_t wait_ready_poll(w25q_t *d, uint32_t timeout_ms, uint32_t poll_us, uint32_t *elapsed_ms)
{
    uint32_t start = now_ms(d);
    for (;;) {
        /* Sample the clock BEFORE reading the status. If we were preempted for
         * a long time after the read, a "timed out" verdict would be wrong:
         * the chip may have finished while we were away. */
        uint32_t elapsed = now_ms(d) - start;
        uint8_t sr1;
        status_t st = w25q_read_status(d, 1U, &sr1);
        if (st != STATUS_OK) {
            return st;
        }
        if ((sr1 & W25Q_SR1_BUSY) == 0U) {
            if (elapsed_ms != NULL) {
                *elapsed_ms = elapsed;
            }
            return STATUS_OK;
        }
        if (elapsed > timeout_ms) {
            d->stats.timeouts++;
            return STATUS_ERR_TIMEOUT;
        }
        if (poll_us > 0U) {
            delay_us(d, poll_us);   /* long operations: poll less often */
        }
    }
}

static status_t write_enable(w25q_t *d)
{
    status_t st = simple_cmd(d, CMD_WRITE_ENABLE);
    if (st != STATUS_OK) {
        return st;
    }
    /* Confirm the latch really set. If it did not, MOSI is broken, the chip
     * is busy or powered down - better to fail loudly than to "program"
     * nothing. NOTE: block protection does NOT stop WEL from setting; the
     * chip silently ignores programs to protected areas. Only a read-back
     * verify (done by the storage layer) catches that. */
    uint8_t sr1;
    st = w25q_read_status(d, 1U, &sr1);
    if (st != STATUS_OK) {
        return st;
    }
    return (sr1 & W25Q_SR1_WEL) ? STATUS_OK : STATUS_ERR_WRITE_ENABLE;
}

/* ------------------------------------------------------------------------- */
status_t w25q_read_status(w25q_t *d, uint8_t reg, uint8_t *value)
{
    static const uint8_t cmds[3] = { CMD_READ_SR1, CMD_READ_SR2, CMD_READ_SR3 };
    if (d == NULL || d->port == NULL || value == NULL || reg < 1U || reg > 3U) {
        return STATUS_ERR_PARAM;
    }
    return transact(d, &cmds[reg - 1U], 1U, NULL, value, 1U);
}

status_t w25q_read_jedec_id(w25q_t *d, uint8_t id[3])
{
    uint8_t cmd = CMD_JEDEC_ID;
    if (d == NULL || d->port == NULL || id == NULL) {
        return STATUS_ERR_PARAM;
    }
    return transact(d, &cmd, 1U, NULL, id, 3U);
}

status_t w25q_read_unique_id(w25q_t *d, uint8_t uid[8])
{
    const uint8_t hdr[5] = { CMD_UNIQUE_ID, 0U, 0U, 0U, 0U };   /* 4 dummy bytes */
    if (d == NULL || d->port == NULL || uid == NULL) {
        return STATUS_ERR_PARAM;
    }
    return transact(d, hdr, sizeof hdr, NULL, uid, 8U);
}

status_t w25q_read_sfdp(w25q_t *d, uint32_t addr, uint8_t *buf, size_t len)
{
    uint8_t hdr[5];
    if (d == NULL || d->port == NULL || buf == NULL) {
        return STATUS_ERR_PARAM;
    }
    put_addr_cmd(hdr, CMD_READ_SFDP, addr);
    hdr[4] = 0U;   /* one dummy byte (8 clocks) */
    return transact(d, hdr, sizeof hdr, NULL, buf, len);
}

status_t w25q_sfdp_capacity(w25q_t *d, uint32_t *bytes)
{
    /* JESD216 Serial Flash Discoverable Parameters:
     *   0x00 "SFDP" signature, rev, number of parameter headers
     *   0x08 parameter header 0 = Basic Flash Parameter Table (ID 0xFF00)
     *        byte 3 = length in DWORDs, bytes 4..6 = table pointer
     *   BFPT DWORD 2 = flash density in bits (bit31=0: N-1, bit31=1: 2^N) */
    uint8_t h[16];
    uint8_t t[8];
    if (bytes == NULL) {
        return STATUS_ERR_PARAM;
    }
    status_t st = w25q_read_sfdp(d, 0U, h, sizeof h);
    if (st != STATUS_OK) {
        return st;
    }
    if (h[0] != 'S' || h[1] != 'F' || h[2] != 'D' || h[3] != 'P' || h[8] != 0x00U || h[15] != 0xFFU) {
        return STATUS_ERR_UNSUPPORTED;
    }
    uint32_t ptp = (uint32_t)h[12] | ((uint32_t)h[13] << 8) | ((uint32_t)h[14] << 16);
    st = w25q_read_sfdp(d, ptp, t, sizeof t);
    if (st != STATUS_OK) {
        return st;
    }
    uint32_t dw2 = (uint32_t)t[4] | ((uint32_t)t[5] << 8) | ((uint32_t)t[6] << 16) | ((uint32_t)t[7] << 24);
    if (dw2 & 0x80000000UL) {
        uint32_t n = dw2 & 0x7FFFFFFFUL;          /* density = 2^n bits */
        if (n < 3U || n > 34U) {
            return STATUS_ERR_UNSUPPORTED;
        }
        *bytes = 1UL << (n - 3U);
    } else {
        *bytes = (dw2 + 1U) / 8U;   /* bit31 clear, so dw2 + 1 cannot overflow */
    }
    return STATUS_OK;
}

status_t w25q_wait_ready(w25q_t *d, uint32_t timeout_ms)
{
    if (d == NULL || d->port == NULL) {
        return STATUS_ERR_PARAM;
    }
    return wait_ready_poll(d, timeout_ms, 0U, NULL);
}

status_t w25q_init(w25q_t *d, const w25q_port_t *port)
{
    if (d == NULL || port == NULL || port->cs_select == NULL || port->cs_deselect == NULL ||
        port->transfer == NULL || port->millis == NULL || port->delay_us == NULL) {
        return STATUS_ERR_PARAM;
    }
    memset(d, 0, sizeof *d);
    d->port = port;

    /* 1. Leave deep power-down. The flash keeps its own state across an MCU
     *    reset: if the previous firmware put it to sleep, it ignores every
     *    command (including JEDEC ID) until it receives ABh. */
    status_t st = simple_cmd(d, CMD_RELEASE_PD);
    if (st != STATUS_OK) {
        return st;
    }
    delay_us(d, T_RES1_US + 2U);

    /* 2. The MCU may have been reset in the middle of an erase. The datasheet
     *    warns that a software reset during program/erase can corrupt data,
     *    so give a running operation time to finish (one 64 KiB block erase).
     *    0xFF means no chip / MISO floating high: skip the wait. */
    uint8_t sr1 = 0U;
    st = w25q_read_status(d, 1U, &sr1);
    if (st != STATUS_OK) {
        return st;
    }
    if (sr1 != 0xFFU && (sr1 & W25Q_SR1_BUSY)) {
        (void)wait_ready_poll(d, T_BE64_MAX_MS + TIMEOUT_MARGIN_MS, 100U, NULL);
    }

    /* 3. Software reset (66h then 99h): back to power-on defaults, clears
     *    any suspended operation and volatile status bits. */
    st = simple_cmd(d, CMD_ENABLE_RESET);
    if (st == STATUS_OK) {
        st = simple_cmd(d, CMD_RESET_DEVICE);
    }
    if (st != STATUS_OK) {
        return st;
    }
    delay_us(d, T_RST_US + 10U);

    /* 4. Identify. JEDEC ID = manufacturer, memory type, capacity (2^N bytes). */
    uint8_t id[3];
    st = w25q_read_jedec_id(d, id);
    if (st != STATUS_OK) {
        return st;
    }
    if ((id[0] == 0x00U && id[1] == 0x00U && id[2] == 0x00U) ||
        (id[0] == 0xFFU && id[1] == 0xFFU && id[2] == 0xFFU)) {
        return STATUS_ERR_NO_DEVICE;   /* 00: MISO stuck low; FF: no chip / no power / CS */
    }
    if (id[2] < 0x10U || id[2] > 0x18U) {
        return STATUS_ERR_UNSUPPORTED; /* > 16 MiB would need 4-byte addressing */
    }
    d->mfr_id   = id[0];
    d->dev_id   = (uint16_t)(((uint16_t)id[1] << 8) | id[2]);
    d->capacity = 1UL << id[2];

    st = w25q_read_unique_id(d, d->unique_id);
    if (st != STATUS_OK) {
        return st;
    }
    d->ready = true;
    return STATUS_OK;
}

status_t w25q_read(w25q_t *d, uint32_t addr, void *buf, size_t len)
{
    status_t st = check_usable(d);
    if (st != STATUS_OK) {
        return st;
    }
    if (buf == NULL || !range_ok(d, addr, len)) {
        return STATUS_ERR_PARAM;
    }
    if (len == 0U) {
        return STATUS_OK;
    }
    /* A single read command can stream the WHOLE array: the internal address
     * counter auto-increments across page, sector and block boundaries. */
    uint8_t hdr[4];
    put_addr_cmd(hdr, CMD_READ_DATA, addr);
    st = transact(d, hdr, sizeof hdr, NULL, (uint8_t *)buf, len);
    if (st == STATUS_OK) {
        d->stats.bytes_read += (uint32_t)len;
    }
    return st;
}

status_t w25q_program(w25q_t *d, uint32_t addr, const void *buf, size_t len)
{
    status_t st = check_usable(d);
    if (st != STATUS_OK) {
        return st;
    }
    if (buf == NULL || !range_ok(d, addr, len)) {
        return STATUS_ERR_PARAM;
    }

    const uint8_t *p = (const uint8_t *)buf;
    while (len > 0U) {
        /* Never cross a page boundary: bytes beyond the page end would wrap
         * around and overwrite the beginning of the SAME page. */
        size_t room = W25Q_PAGE_SIZE - (addr & (W25Q_PAGE_SIZE - 1U));
        size_t n = (len < room) ? len : room;

        st = write_enable(d);
        if (st != STATUS_OK) {
            return st;
        }
        uint8_t hdr[4];
        put_addr_cmd(hdr, CMD_PAGE_PROGRAM, addr);
        st = transact(d, hdr, sizeof hdr, p, NULL, n);
        if (st != STATUS_OK) {
            return st;
        }
        uint32_t t = 0U;
        st = wait_ready_poll(d, T_PP_MAX_MS + TIMEOUT_MARGIN_MS, 0U, &t);
        if (st != STATUS_OK) {
            return st;
        }
        if (t > d->stats.max_program_ms) {
            d->stats.max_program_ms = t;
        }
        d->stats.page_programs++;
        d->stats.bytes_programmed += (uint32_t)n;
        addr += (uint32_t)n;
        p    += n;
        len  -= n;
    }
    return STATUS_OK;
}

status_t w25q_erase(w25q_t *d, w25q_erase_t type, uint32_t addr)
{
    uint32_t size;
    uint32_t timeout;
    uint8_t  cmd;

    status_t st = check_usable(d);
    if (st != STATUS_OK) {
        return st;
    }
    switch (type) {
    case W25Q_ERASE_4K:  size = W25Q_SECTOR_SIZE;  cmd = CMD_SECTOR_ERASE;  timeout = T_SE_MAX_MS;   break;
    case W25Q_ERASE_32K: size = W25Q_BLOCK32_SIZE; cmd = CMD_BLOCK32_ERASE; timeout = T_BE32_MAX_MS; break;
    case W25Q_ERASE_64K: size = W25Q_BLOCK64_SIZE; cmd = CMD_BLOCK64_ERASE; timeout = T_BE64_MAX_MS; break;
    default:             return STATUS_ERR_PARAM;
    }
    /* The chip would silently ignore the low address bits and erase the
     * containing sector. Rejecting misaligned addresses catches caller bugs. */
    if ((addr & (size - 1U)) != 0U) {
        return STATUS_ERR_ALIGN;
    }
    if (!range_ok(d, addr, size)) {
        return STATUS_ERR_PARAM;
    }

    st = write_enable(d);
    if (st != STATUS_OK) {
        return st;
    }
    uint8_t hdr[4];
    put_addr_cmd(hdr, cmd, addr);
    st = transact(d, hdr, sizeof hdr, NULL, NULL, 0U);
    if (st != STATUS_OK) {
        return st;
    }
    uint32_t t = 0U;
    st = wait_ready_poll(d, timeout + TIMEOUT_MARGIN_MS, 500U, &t);
    if (st != STATUS_OK) {
        return st;
    }
    if (t > d->stats.max_erase_ms) {
        d->stats.max_erase_ms = t;
    }
    if (type == W25Q_ERASE_4K) {
        d->stats.sector_erases++;
    } else {
        d->stats.block_erases++;
    }
    return STATUS_OK;
}

status_t w25q_erase_chip(w25q_t *d)
{
    status_t st = check_usable(d);
    if (st == STATUS_OK) st = write_enable(d);
    if (st == STATUS_OK) st = simple_cmd(d, CMD_CHIP_ERASE);
    if (st == STATUS_OK) st = wait_ready_poll(d, T_CE_MAX_MS, 10000U, NULL);
    if (st == STATUS_OK) d->stats.chip_erases++;
    return st;
}

status_t w25q_global_unlock(w25q_t *d)
{
    status_t st = check_usable(d);
    if (st == STATUS_OK) st = write_enable(d);
    if (st == STATUS_OK) st = simple_cmd(d, CMD_GLOBAL_UNLOCK);
    if (st == STATUS_OK) st = wait_ready_poll(d, T_W_MAX_MS + TIMEOUT_MARGIN_MS, 0U, NULL);
    return st;
}

status_t w25q_power_down(w25q_t *d)
{
    status_t st = check_usable(d);
    if (st != STATUS_OK) {
        return st;
    }
    st = simple_cmd(d, CMD_POWER_DOWN);
    if (st == STATUS_OK) {
        delay_us(d, T_DP_US + 1U);
        d->powered_down = true;
    }
    return st;
}

status_t w25q_wake(w25q_t *d)
{
    if (d == NULL || !d->ready) {
        return STATUS_ERR_STATE;
    }
    status_t st = simple_cmd(d, CMD_RELEASE_PD);
    if (st == STATUS_OK) {
        delay_us(d, T_RES1_US + 2U);
        d->powered_down = false;
    }
    return st;
}
