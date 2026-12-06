/**
 * @file    nor_flash.h
 * @brief   Abstract NOR flash partition: the interface the storage layer uses.
 *
 * The key-value store only needs three operations (read, program, erase a
 * sector) plus the geometry. Hiding the concrete chip behind this small
 * interface lets the SAME storage code run on:
 *   - the real W25Q128JV        (storage/nor_flash_w25q.c)
 *   - a RAM NOR simulator       (tests/host/nor_sim.c) with power-cut injection
 *   - any other NOR chip or the MCU's internal flash, by writing one adapter.
 *
 * A nor_flash_t is a PARTITION: addresses passed to nor_read() etc. are
 * relative to `offset`, and accesses outside [0, size) are rejected. This is
 * how the key-value store is fenced off from the raw test area on the chip.
 */
#ifndef NOR_FLASH_H
#define NOR_FLASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "status.h"

typedef struct {
    status_t (*read)(void *ctx, uint32_t addr, void *buf, size_t len);
    status_t (*program)(void *ctx, uint32_t addr, const void *buf, size_t len);
    status_t (*erase_sector)(void *ctx, uint32_t addr);
} nor_flash_ops_t;

typedef struct {
    const nor_flash_ops_t *ops;
    void     *ctx;
    uint32_t  offset;        /* partition start on the device (bytes) */
    uint32_t  size;          /* partition size (bytes) */
    uint32_t  sector_size;   /* erase unit (bytes) */
} nor_flash_t;

static inline bool nor_range_ok(const nor_flash_t *f, uint32_t off, size_t len)
{
    return off <= f->size && len <= (size_t)(f->size - off);
}

static inline status_t nor_read(const nor_flash_t *f, uint32_t off, void *buf, size_t len)
{
    if (!nor_range_ok(f, off, len)) {
        return STATUS_ERR_PARAM;
    }
    return f->ops->read(f->ctx, f->offset + off, buf, len);
}

static inline status_t nor_program(const nor_flash_t *f, uint32_t off, const void *buf, size_t len)
{
    if (!nor_range_ok(f, off, len)) {
        return STATUS_ERR_PARAM;
    }
    return f->ops->program(f->ctx, f->offset + off, buf, len);
}

static inline status_t nor_erase_sector(const nor_flash_t *f, uint32_t off)
{
    if ((off % f->sector_size) != 0U) {
        return STATUS_ERR_ALIGN;
    }
    if (!nor_range_ok(f, off, f->sector_size)) {
        return STATUS_ERR_PARAM;
    }
    return f->ops->erase_sector(f->ctx, f->offset + off);
}

#endif /* NOR_FLASH_H */
