/**
 * @file    nor_sim.h
 * @brief   RAM-backed NOR flash simulator with power-cut fault injection.
 *
 * Models the physics that matter for storage software:
 *   - erase sets a whole sector to 0xFF;
 *   - program does new = old AND data (bits only go 1 -> 0). Trying to turn
 *     a 0 back into 1 is counted as a "violation" (a storage-layer bug);
 *   - per-sector erase counters (wear);
 *   - POWER CUT: the N-th program/erase is torn part-way, then the device is
 *     "dead" (every call fails) until nor_sim_power_restore().
 *       torn program: bytes [0, k) written, byte k partially programmed
 *                     (random subset of its bits), the rest untouched;
 *       torn erase  : a random subset of bytes reach 0xFF, the rest keep old
 *                     data - or an explicit byte range, for targeted tests.
 */
#ifndef NOR_SIM_H
#define NOR_SIM_H

#include <stdbool.h>
#include <stdint.h>
#include "nor_flash.h"

typedef struct {
    uint8_t  *mem;
    uint32_t *erase_counts;
    uint32_t  size;
    uint32_t  sector_size;

    bool      powered;
    int32_t   ops_until_cut;     /* <= 0: disabled. Counts program+erase calls */
    bool      cut_erase_only;    /* count erase calls only */
    uint32_t  torn_from;         /* if torn_to > torn_from: torn erase sets */
    uint32_t  torn_to;           /*   exactly this sector-relative range to 0xFF */
    uint32_t  rng;

    uint32_t  violations;        /* 0 -> 1 program attempts */
    uint32_t  program_calls;
    uint32_t  erase_calls;
    uint64_t  bytes_programmed;
} nor_sim_t;

bool nor_sim_init(nor_sim_t *sim, uint32_t size, uint32_t sector_size);
void nor_sim_free(nor_sim_t *sim);
void nor_sim_as_flash(nor_sim_t *sim, nor_flash_t *out);   /* whole device, offset 0 */
void nor_sim_arm_cut(nor_sim_t *sim, int32_t nth_op, bool erase_only, uint32_t seed);
void nor_sim_power_restore(nor_sim_t *sim);
uint32_t nor_sim_rand(nor_sim_t *sim);

#endif /* NOR_SIM_H */
