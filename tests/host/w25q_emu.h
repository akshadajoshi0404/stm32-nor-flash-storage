/**
 * @file    w25q_emu.h
 * @brief   Byte-level software model of a W25Q128JV on the SPI bus.
 *
 * The REAL driver (drivers/w25q/w25q.c) talks to this model through a
 * w25q_port_t, exactly as it talks to SPI1 on the board. The model decodes
 * commands like the chip does and also acts as a PROTOCOL CHECKER: it counts
 * every rule the datasheet says a host must follow, so tests can assert that
 * the driver never breaks one:
 *   - command (other than status read) sent while BUSY       -> ignored + counted
 *   - program/erase without a preceding Write Enable          -> ignored + counted
 *   - command while in deep power-down (except ABh)           -> ignored + counted
 *   - bytes clocked without /CS asserted                      -> counted
 * Page program wraps inside the 256-byte page like real silicon, so a driver
 * that forgets to split writes at page boundaries corrupts data here too.
 */
#ifndef W25Q_EMU_H
#define W25Q_EMU_H

#include <stdbool.h>
#include <stdint.h>
#include "w25q.h"

typedef struct {
    uint8_t  *mem;
    uint32_t  size;
    uint8_t   jedec[3];
    uint8_t   uid[8];
    uint8_t   sr[3];

    bool      cs;
    bool      powered_down;
    bool      ignore;          /* current transaction is being ignored */
    uint8_t   cmd;
    uint8_t   last_cmd;
    uint32_t  idx;             /* byte index inside the transaction */
    uint32_t  addr;
    uint8_t   pending_sr;
    uint8_t   page_buf[256];
    bool      page_used[256];
    uint32_t  page_base;

    int       busy_polls;      /* status reads until BUSY clears */
    int       program_polls;   /* config: busy duration of a page program */
    int       erase_polls;     /* config: busy duration of an erase */
    bool      stuck_busy;      /* fault injection: BUSY never clears */
    uint64_t  now_us;          /* simulated time: 1 us per SPI byte + explicit delays */

    /* protocol violations (must stay 0 for a correct driver) */
    uint32_t  v_cmd_while_busy;
    uint32_t  v_no_write_enable;
    uint32_t  v_while_powered_down;
    uint32_t  v_no_cs;

    /* command counters */
    uint32_t  n_page_program, n_sector_erase, n_block_erase, n_chip_erase;
    uint32_t  n_write_enable, n_reset, n_read;
} w25q_emu_t;

bool w25q_emu_init(w25q_emu_t *e, uint32_t size);
void w25q_emu_free(w25q_emu_t *e);
void w25q_emu_port(w25q_emu_t *e, w25q_port_t *port);
uint32_t w25q_emu_violations(const w25q_emu_t *e);

#endif /* W25Q_EMU_H */
