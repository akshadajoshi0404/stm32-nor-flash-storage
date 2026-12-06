#include "w25q_emu.h"
#include <stdlib.h>
#include <string.h>

#define SR1_BUSY 0x01U
#define SR1_WEL  0x02U

/* Minimal JESD216 SFDP image: header + one parameter header + BFPT DWORD1-2 */
static uint8_t sfdp_byte(uint32_t a)
{
    static const uint8_t img[16] = {
        'S', 'F', 'D', 'P', 0x06, 0x01, 0x00, 0xFF,   /* rev 1.6, 1 param header */
        0x00, 0x06, 0x01, 0x10, 0x80, 0x00, 0x00, 0xFF /* BFPT id FF00, 16 DW @0x80 */
    };
    static const uint8_t bfpt[8] = {
        0xE5, 0x20, 0xF9, 0xFF,                        /* DWORD1 */
        0xFF, 0xFF, 0xFF, 0x07                         /* DWORD2: 128 Mbit - 1 */
    };
    if (a < sizeof img) return img[a];
    if (a >= 0x80U && a < 0x80U + sizeof bfpt) return bfpt[a - 0x80U];
    return 0xFFU;
}

bool w25q_emu_init(w25q_emu_t *e, uint32_t size)
{
    memset(e, 0, sizeof *e);
    e->mem = (uint8_t *)malloc(size);
    if (e->mem == NULL) {
        return false;
    }
    memset(e->mem, 0xFF, size);
    e->size = size;
    e->jedec[0] = 0xEFU;   /* Winbond */
    e->jedec[1] = 0x40U;   /* W25Q..JV-IQ */
    e->jedec[2] = 0x18U;   /* 2^24 = 16 MiB */
    for (int i = 0; i < 8; i++) {
        e->uid[i] = (uint8_t)(0xD0 + i);
    }
    e->program_polls = 3;
    e->erase_polls = 20;
    return true;
}

void w25q_emu_free(w25q_emu_t *e)
{
    free(e->mem);
    e->mem = NULL;
}

uint32_t w25q_emu_violations(const w25q_emu_t *e)
{
    return e->v_cmd_while_busy + e->v_no_write_enable + e->v_while_powered_down + e->v_no_cs;
}

static void set_busy(w25q_emu_t *e, int polls)
{
    e->sr[0] |= SR1_BUSY;
    e->busy_polls = polls;
}

static uint8_t read_sr1(w25q_emu_t *e)
{
    uint8_t v = e->sr[0];
    if ((v & SR1_BUSY) && !e->stuck_busy && --e->busy_polls <= 0) {
        e->sr[0] &= (uint8_t)~(SR1_BUSY | SR1_WEL);   /* WEL auto-clears on completion */
    }
    return v;
}

static uint8_t emu_byte(w25q_emu_t *e, uint8_t in)
{
    if (!e->cs) {
        e->v_no_cs++;
        return 0xFFU;
    }
    uint32_t i = e->idx++;
    if (i == 0U) {
        bool is_status = (in == 0x05U || in == 0x35U || in == 0x15U);
        e->cmd = in;
        e->addr = 0U;
        e->ignore = false;
        if (e->powered_down && in != 0xABU) {
            e->v_while_powered_down++;
            e->ignore = true;
        } else if ((e->sr[0] & SR1_BUSY) && !is_status) {
            /* Datasheet: ABh while BUSY is ignored without side effects, and a
             * driver cannot know the state after an MCU reset, so it may send
             * it blindly. Anything else while BUSY is a driver bug. */
            if (in != 0xABU) {
                e->v_cmd_while_busy++;
            }
            e->ignore = true;
        }
        if (in == 0x02U) {
            memset(e->page_used, 0, sizeof e->page_used);
        }
        return 0xFFU;
    }
    if (e->ignore) {
        return 0xFFU;   /* chip not driving DO: pull-up reads 1s */
    }

    switch (e->cmd) {
    case 0x9FU:
        return (i <= 3U) ? e->jedec[i - 1U] : 0xFFU;
    case 0x05U:
        return read_sr1(e);
    case 0x35U:
        return e->sr[1];
    case 0x15U:
        return e->sr[2];
    case 0x03U:   /* read data */
    case 0x0BU:   /* fast read (one dummy byte) */
        if (i <= 3U) {
            e->addr = (e->addr << 8) | in;
            return 0xFFU;
        }
        if (e->cmd == 0x0BU && i == 4U) {
            return 0xFFU;
        }
        e->n_read += (i == 4U || (e->cmd == 0x0BU && i == 5U)) ? 1U : 0U;
        return e->mem[(e->addr++) % e->size];        /* wraps at end of array */
    case 0x02U:   /* page program: data latched, written at /CS high */
        if (i <= 3U) {
            e->addr = (e->addr << 8) | in;
            if (i == 3U) {
                e->page_base = e->addr & ~0xFFU;
            }
            return 0xFFU;
        } else {
            uint32_t off = (e->addr + (i - 4U)) & 0xFFU;   /* wraps inside the page */
            e->page_buf[off] = in;
            e->page_used[off] = true;
        }
        return 0xFFU;
    case 0x20U:
    case 0x52U:
    case 0xD8U:
        if (i <= 3U) {
            e->addr = (e->addr << 8) | in;
        }
        return 0xFFU;
    case 0x4BU:   /* unique id: 4 dummy bytes then 8 id bytes */
        return (i >= 5U && i < 13U) ? e->uid[i - 5U] : 0xFFU;
    case 0xABU:   /* release power-down / device id after 3 dummies */
        return (i >= 4U) ? 0x17U : 0xFFU;
    case 0x5AU:   /* SFDP: 3 address bytes + 1 dummy */
        if (i <= 3U) {
            e->addr = (e->addr << 8) | in;
            return 0xFFU;
        }
        if (i == 4U) {
            return 0xFFU;
        }
        return sfdp_byte(e->addr++);
    case 0x01U:
        if (i == 1U) {
            e->pending_sr = in;
        }
        return 0xFFU;
    default:
        return 0xFFU;
    }
}

static void erase_range(w25q_emu_t *e, uint32_t size)
{
    uint32_t base = e->addr & ~(size - 1U);   /* chip ignores low address bits */
    if (base < e->size) {
        memset(e->mem + base, 0xFF, size);
    }
}

/* Called on the rising edge of /CS: this is when the chip executes writes. */
static void emu_finish(w25q_emu_t *e)
{
    uint32_t n = e->idx;
    uint8_t  c = e->cmd;
    bool     wel = (e->sr[0] & SR1_WEL) != 0U;
    e->idx = 0U;
    if (n == 0U || e->ignore) {
        return;
    }
    switch (c) {
    case 0x06U:
        if (n == 1U) { e->sr[0] |= SR1_WEL; e->n_write_enable++; }
        break;
    case 0x04U:
        e->sr[0] &= (uint8_t)~SR1_WEL;
        break;
    case 0x02U:
        if (n < 5U) break;
        if (!wel) { e->v_no_write_enable++; break; }
        for (uint32_t k = 0; k < 256U; k++) {
            if (e->page_used[k] && e->page_base + k < e->size) {
                e->mem[e->page_base + k] &= e->page_buf[k];   /* NOR: AND */
            }
        }
        e->n_page_program++;
        set_busy(e, e->program_polls);
        break;
    case 0x20U:
    case 0x52U:
    case 0xD8U:
        if (n != 4U) break;
        if (!wel) { e->v_no_write_enable++; break; }
        erase_range(e, (c == 0x20U) ? 4096U : (c == 0x52U) ? 32768U : 65536U);
        if (c == 0x20U) e->n_sector_erase++; else e->n_block_erase++;
        set_busy(e, e->erase_polls);
        break;
    case 0xC7U:
    case 0x60U:
        if (n != 1U) break;
        if (!wel) { e->v_no_write_enable++; break; }
        memset(e->mem, 0xFF, e->size);
        e->n_chip_erase++;
        set_busy(e, e->erase_polls * 10);
        break;
    case 0x98U:
        if (!wel) { e->v_no_write_enable++; break; }
        e->sr[0] &= (uint8_t)~0x1CU;     /* clear BP bits */
        set_busy(e, 1);
        break;
    case 0x01U:
        if (!wel) { e->v_no_write_enable++; break; }
        e->sr[0] = (uint8_t)((e->sr[0] & 0x03U) | (e->pending_sr & 0xFCU));
        set_busy(e, 2);
        break;
    case 0xB9U:
        if (n == 1U) e->powered_down = true;
        break;
    case 0xABU:
        e->powered_down = false;
        break;
    case 0x99U:
        if (n == 1U && e->last_cmd == 0x66U) {   /* 66h must immediately precede 99h */
            e->sr[0] = 0U;
            e->busy_polls = 0;
            e->powered_down = false;
            e->n_reset++;
        }
        break;
    default:
        break;
    }
    e->last_cmd = c;
}

static void port_select(void *ctx)
{
    w25q_emu_t *e = (w25q_emu_t *)ctx;
    e->cs = true;
    e->idx = 0U;
}

static void port_deselect(void *ctx)
{
    w25q_emu_t *e = (w25q_emu_t *)ctx;
    if (e->cs) {
        emu_finish(e);
    }
    e->cs = false;
}

static status_t port_transfer(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len)
{
    w25q_emu_t *e = (w25q_emu_t *)ctx;
    for (size_t k = 0; k < len; k++) {
        uint8_t r = emu_byte(e, (tx != NULL) ? tx[k] : 0xFFU);
        if (rx != NULL) {
            rx[k] = r;
        }
    }
    e->now_us += len;   /* ~1 us per byte, like an 8 MHz bus */
    return STATUS_OK;
}

static uint32_t port_millis(void *ctx)
{
    const w25q_emu_t *e = (const w25q_emu_t *)ctx;
    return (uint32_t)(e->now_us / 1000U);
}

static void port_delay_us(void *ctx, uint32_t us)
{
    w25q_emu_t *e = (w25q_emu_t *)ctx;
    e->now_us += us;
}

void w25q_emu_port(w25q_emu_t *e, w25q_port_t *port)
{
    port->ctx         = e;
    port->cs_select   = port_select;
    port->cs_deselect = port_deselect;
    port->transfer    = port_transfer;
    port->millis      = port_millis;
    port->delay_us    = port_delay_us;
}
