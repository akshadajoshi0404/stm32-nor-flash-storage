/**
 * @file    w25q.h
 * @brief   Portable driver for Winbond W25Q-series SPI NOR flash (W25Q128JV).
 *
 * PORTABILITY: the driver never touches registers. Everything hardware-specific
 * arrives through w25q_port_t (dependency inversion), so the same file runs:
 *   - on the STM32 (bsp/w25q_port.c -> SPI1 + DMA),
 *   - on a PC against an SPI-level software model (tests/host/w25q_emu.c).
 *
 * GEOMETRY (W25Q128JV, 128 Mbit = 16 MiB):
 *   page   = 256 B    -> unit of PROGRAM (65,536 pages)
 *   sector = 4 KiB    -> smallest unit of ERASE (4,096 sectors)
 *   block  = 32/64 KiB-> faster erase of big areas (256 x 64 KiB blocks)
 *
 * NOR RULES the driver enforces / documents:
 *   1. Erase sets every bit of a sector to 1 (bytes read 0xFF).
 *   2. Program can only change 1 -> 0. Writing 0xF0 over 0x0F gives 0x00.
 *   3. A page program never crosses a 256-byte page boundary: excess bytes
 *      WRAP to the start of the same page. w25q_program() splits writes so
 *      callers can program any address/length safely.
 *   4. Every program/erase needs Write Enable (06h) first; WEL auto-clears.
 *   5. While BUSY=1 the chip ignores everything except status reads.
 */
#ifndef W25Q_H
#define W25Q_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "status.h"

#define W25Q_PAGE_SIZE          256U
#define W25Q_SECTOR_SIZE        4096U
#define W25Q_BLOCK32_SIZE       (32U * 1024U)
#define W25Q_BLOCK64_SIZE       (64U * 1024U)
#define W25Q_MFR_WINBOND        0xEFU

/* Status register 1 */
#define W25Q_SR1_BUSY           (1U << 0)   /* program/erase/write-SR in progress */
#define W25Q_SR1_WEL            (1U << 1)   /* write enable latch                 */
#define W25Q_SR1_BP_MASK        (7U << 2)   /* block protect BP2..BP0             */
#define W25Q_SR1_TB             (1U << 5)   /* protect from Top or Bottom         */
#define W25Q_SR1_SEC            (1U << 6)   /* 4 KiB sector vs 64 KiB block protect */
#define W25Q_SR1_SRP            (1U << 7)   /* status register protect            */
/* Status register 2 */
#define W25Q_SR2_SRL            (1U << 0)
#define W25Q_SR2_QE             (1U << 1)   /* quad enable: /WP,/HOLD become IO2,IO3 */
#define W25Q_SR2_LB_MASK        (7U << 3)   /* security register OTP locks */
#define W25Q_SR2_CMP            (1U << 6)   /* complement protection */
#define W25Q_SR2_SUS            (1U << 7)   /* erase/program suspended */
/* Status register 3 */
#define W25Q_SR3_WPS            (1U << 2)   /* individual block lock mode */

/** Hardware abstraction supplied by the platform. */
typedef struct {
    void     *ctx;
    void     (*cs_select)(void *ctx);
    void     (*cs_deselect)(void *ctx);
    /* Full duplex; tx == NULL -> send 0xFF, rx == NULL -> discard. */
    status_t (*transfer)(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len);
    uint32_t (*millis)(void *ctx);
    void     (*delay_us)(void *ctx, uint32_t us);
} w25q_port_t;

typedef struct {
    uint32_t page_programs;
    uint32_t sector_erases;
    uint32_t block_erases;
    uint32_t chip_erases;
    uint32_t bytes_read;
    uint32_t bytes_programmed;
    uint32_t max_program_ms;    /* worst busy time observed */
    uint32_t max_erase_ms;
    uint32_t timeouts;
} w25q_stats_t;

typedef struct {
    const w25q_port_t *port;
    uint8_t      mfr_id;
    uint16_t     dev_id;        /* memory type << 8 | capacity code, e.g. 0x4018 */
    uint32_t     capacity;      /* bytes */
    uint8_t      unique_id[8];
    bool         ready;
    bool         powered_down;
    w25q_stats_t stats;
} w25q_t;

typedef enum {
    W25Q_ERASE_4K,
    W25Q_ERASE_32K,
    W25Q_ERASE_64K
} w25q_erase_t;

/* Wake, reset, identify. Safe to call after an MCU reset at any moment,
 * including in the middle of an erase started by the previous firmware run. */
status_t w25q_init(w25q_t *dev, const w25q_port_t *port);

status_t w25q_read_jedec_id(w25q_t *dev, uint8_t id[3]);
status_t w25q_read_unique_id(w25q_t *dev, uint8_t uid[8]);
status_t w25q_read_sfdp(w25q_t *dev, uint32_t addr, uint8_t *buf, size_t len);
status_t w25q_sfdp_capacity(w25q_t *dev, uint32_t *bytes);   /* JESD216 density */
status_t w25q_read_status(w25q_t *dev, uint8_t reg, uint8_t *value);   /* reg 1..3 */
status_t w25q_wait_ready(w25q_t *dev, uint32_t timeout_ms);

status_t w25q_read(w25q_t *dev, uint32_t addr, void *buf, size_t len);
status_t w25q_program(w25q_t *dev, uint32_t addr, const void *buf, size_t len);
status_t w25q_erase(w25q_t *dev, w25q_erase_t type, uint32_t addr);
status_t w25q_erase_chip(w25q_t *dev);   /* up to 200 s! */

status_t w25q_global_unlock(w25q_t *dev);
status_t w25q_power_down(w25q_t *dev);   /* ~1 uA; ignores all commands but wake */
status_t w25q_wake(w25q_t *dev);

#endif /* W25Q_H */
