/**
 * @file    app.h
 * @brief   Application-wide objects and the external-flash partition map.
 *
 *  W25Q128JV (16 MiB) partition map
 *  0x000000 +--------------------------+
 *           | KV store (256 KiB)       |  64 sectors, wear-levelled log
 *  0x040000 +--------------------------+
 *           | free for your own use    |
 *  0xF00000 +--------------------------+
 *           | SCRATCH (1 MiB)          |  raw read/write/erase, bench, selftest
 *  0xFFFFFF +--------------------------+
 *
 * Raw CLI writes/erases are only allowed inside SCRATCH so that playing with
 * the CLI can never corrupt the key-value store.
 */
#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include "kvstore.h"
#include "nor_flash.h"
#include "w25q.h"

#define LAYOUT_KV_OFFSET       0x000000UL
#define LAYOUT_KV_SIZE         (64UL * 4096UL)
#define LAYOUT_SCRATCH_OFFSET  0xF00000UL
#define LAYOUT_SCRATCH_SIZE    0x100000UL

extern w25q_t      g_flash;
extern nor_flash_t g_kv_part;
extern kv_t        g_kv;
extern bool        g_flash_ok;
extern bool        g_kv_ok;
extern const char *g_reset_cause;

void app_register_commands(void);

#endif /* APP_H */
