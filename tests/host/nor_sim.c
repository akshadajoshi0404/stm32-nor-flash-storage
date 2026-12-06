#include "nor_sim.h"
#include <stdlib.h>
#include <string.h>

uint32_t nor_sim_rand(nor_sim_t *sim)
{
    uint32_t x = sim->rng ? sim->rng : 0x12345678U;   /* xorshift32 */
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    sim->rng = x;
    return x;
}

bool nor_sim_init(nor_sim_t *sim, uint32_t size, uint32_t sector_size)
{
    memset(sim, 0, sizeof *sim);
    sim->mem = (uint8_t *)malloc(size);
    sim->erase_counts = (uint32_t *)calloc(size / sector_size, sizeof(uint32_t));
    if (sim->mem == NULL || sim->erase_counts == NULL) {
        nor_sim_free(sim);
        return false;
    }
    memset(sim->mem, 0xFF, size);   /* factory-fresh flash is erased */
    sim->size = size;
    sim->sector_size = sector_size;
    sim->powered = true;
    sim->rng = 0xC0FFEEU;
    return true;
}

void nor_sim_free(nor_sim_t *sim)
{
    free(sim->mem);
    free(sim->erase_counts);
    sim->mem = NULL;
    sim->erase_counts = NULL;
}

void nor_sim_arm_cut(nor_sim_t *sim, int32_t nth_op, bool erase_only, uint32_t seed)
{
    sim->ops_until_cut = nth_op;
    sim->cut_erase_only = erase_only;
    sim->rng = seed ? seed : 1U;
}

void nor_sim_power_restore(nor_sim_t *sim)
{
    sim->powered = true;
    sim->ops_until_cut = 0;
    sim->torn_from = sim->torn_to = 0U;
}

static bool cut_now(nor_sim_t *sim, bool is_erase)
{
    if (sim->ops_until_cut <= 0 || (sim->cut_erase_only && !is_erase)) {
        return false;
    }
    return --sim->ops_until_cut == 0;
}

static status_t sim_read(void *ctx, uint32_t addr, void *buf, size_t len)
{
    nor_sim_t *sim = (nor_sim_t *)ctx;
    if (!sim->powered) return STATUS_ERR_BUS;
    if (addr > sim->size || len > sim->size - addr) return STATUS_ERR_PARAM;
    memcpy(buf, sim->mem + addr, len);
    return STATUS_OK;
}

static status_t sim_program(void *ctx, uint32_t addr, const void *buf, size_t len)
{
    nor_sim_t *sim = (nor_sim_t *)ctx;
    const uint8_t *d = (const uint8_t *)buf;
    if (!sim->powered) return STATUS_ERR_BUS;
    if (addr > sim->size || len > sim->size - addr) return STATUS_ERR_PARAM;

    bool   tear = cut_now(sim, false);
    size_t stop = tear ? (size_t)(nor_sim_rand(sim) % (uint32_t)(len + 1U)) : len;

    for (size_t i = 0; i < stop; i++) {
        uint8_t old = sim->mem[addr + i];
        if ((uint8_t)(d[i] & ~old) != 0U) {
            sim->violations++;            /* tried to program a 0 back to 1 */
        }
        sim->mem[addr + i] = old & d[i];
    }
    if (tear) {
        if (stop < len) {                 /* half-programmed byte */
            uint8_t to_clear = (uint8_t)(~d[stop] & sim->mem[addr + stop]);
            sim->mem[addr + stop] &= (uint8_t)~(to_clear & (uint8_t)nor_sim_rand(sim));
        }
        sim->powered = false;
        sim->ops_until_cut = 0;
        return STATUS_ERR_BUS;
    }
    sim->program_calls++;
    sim->bytes_programmed += len;
    return STATUS_OK;
}

static status_t sim_erase(void *ctx, uint32_t addr)
{
    nor_sim_t *sim = (nor_sim_t *)ctx;
    if (!sim->powered) return STATUS_ERR_BUS;
    if (addr % sim->sector_size != 0U || addr >= sim->size) return STATUS_ERR_PARAM;

    uint8_t *p = sim->mem + addr;
    if (cut_now(sim, true)) {
        if (sim->torn_to > sim->torn_from) {
            memset(p + sim->torn_from, 0xFF, sim->torn_to - sim->torn_from);
        } else {
            uint32_t prob = nor_sim_rand(sim) & 0xFFU;   /* fraction of bytes erased */
            for (uint32_t i = 0; i < sim->sector_size; i++) {
                if ((nor_sim_rand(sim) & 0xFFU) < prob) {
                    p[i] = 0xFFU;
                }
            }
        }
        sim->powered = false;
        sim->ops_until_cut = 0;
        return STATUS_ERR_BUS;
    }
    memset(p, 0xFF, sim->sector_size);
    sim->erase_counts[addr / sim->sector_size]++;
    sim->erase_calls++;
    return STATUS_OK;
}

static const nor_flash_ops_t s_sim_ops = {
    .read         = sim_read,
    .program      = sim_program,
    .erase_sector = sim_erase,
};

void nor_sim_as_flash(nor_sim_t *sim, nor_flash_t *out)
{
    out->ops         = &s_sim_ops;
    out->ctx         = sim;
    out->offset      = 0U;
    out->size        = sim->size;
    out->sector_size = sim->sector_size;
}
