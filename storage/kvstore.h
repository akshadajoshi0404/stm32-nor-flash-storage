/**
 * @file    kvstore.h
 * @brief   Power-fail-safe, wear-levelled key-value store for NOR flash.
 *
 * DESIGN IN ONE PARAGRAPH
 *   The partition is a circular LOG of 4 KiB sectors. kv_set() never
 *   overwrites anything: it appends a new record at the log head, and the
 *   newest record of a key wins. kv_delete() appends a "tombstone". When the
 *   log runs out of free sectors, garbage collection (GC) copies the still-live
 *   records out of the OLDEST sector and erases it. Because every sector is
 *   reused in turn, erases spread evenly over the partition (wear levelling).
 *   A record only becomes valid when its 1-byte commit marker is programmed,
 *   which is the very last write; so a power cut at any instant leaves either
 *   the old value or the new value, never a mix.
 *
 * ON-FLASH FORMAT (all integers little-endian)
 *
 *   Sector header (20 bytes)
 *     +0  magic            "KV01"      \  written right after erase
 *     +4  erase_count                    > ("PREPARED" state)
 *     +8  ~erase_count                  /
 *     +12 seq              log order   \  written when the sector becomes
 *     +16 ~seq                          /  the log head ("ACTIVE" state)
 *
 *   Record (12-byte header + key + value, padded to 4 bytes)
 *     +0  commit   0xFF = not committed, 0x00 = committed (programmed LAST)
 *     +1  type     'V' value / 'D' delete (tombstone)
 *     +2  key_len  1..KV_MAX_KEY_LEN
 *     +3  0xFF     reserved
 *     +4  val_len  0..KV_MAX_VAL_LEN (uint16)
 *     +6  hdr_chk  16-bit check of bytes 1..5: the length can be trusted
 *                  (and a torn record skipped) even if the payload is bad
 *     +8  crc32    over bytes 1..7 + key + value
 *     +12 key bytes, then value bytes, then 0xFF padding
 *
 * LIMITS: single-threaded (wrap calls in a mutex under an RTOS); values up
 * to 256 bytes; keys up to 31 chars; up to 64 keys (RAM index).
 */
#ifndef KVSTORE_H
#define KVSTORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nor_flash.h"
#include "status.h"

#ifndef KV_MAX_KEY_LEN
#define KV_MAX_KEY_LEN      31U
#endif
#ifndef KV_MAX_VAL_LEN
#define KV_MAX_VAL_LEN      256U
#endif
#ifndef KV_MAX_KEYS
#define KV_MAX_KEYS         64U     /* RAM index entries */
#endif
#ifndef KV_MAX_SECTORS
#define KV_MAX_SECTORS      64U     /* partition size limit (64 x 4 KiB = 256 KiB) */
#endif
#ifndef KV_VERIFY_WRITES
#define KV_VERIFY_WRITES    1       /* read back every record before committing */
#endif

/* GC starts while this many sectors are still free and consumes at most one,
 * so even a power cut in the middle of GC leaves a free sector to finish it.
 * With only 1, a cut while GC writes into the last free sector can leave the
 * store with no free sector and a closed head: GC can never finish again. */
#ifndef KV_RESERVE_SECTORS
#define KV_RESERVE_SECTORS  2U
#endif
#define KV_SECTOR_HDR_SIZE  20U
#define KV_REC_HDR_SIZE     12U
#define KV_ALIGN4(x)        (((x) + 3U) & ~3U)
#define KV_REC_MAX_SIZE     KV_ALIGN4(KV_REC_HDR_SIZE + KV_MAX_KEY_LEN + KV_MAX_VAL_LEN)

typedef struct {
    uint32_t hash;      /* FNV-1a of the key: fast filter before comparing keys */
    uint32_t addr;      /* partition offset of the newest record for this key */
    uint16_t size;      /* padded record size, for live-byte accounting */
    uint8_t  key_len;
} kv_entry_t;

typedef struct {
    uint32_t gc_runs;
    uint32_t records_moved;       /* live records copied by GC */
    uint32_t sector_erases;
    uint32_t user_bytes;          /* record bytes caused directly by set/delete */
    uint32_t flash_bytes;         /* every byte programmed (records, GC copies, headers) */
    uint32_t writes_skipped;      /* kv_set with an identical value: no flash write */
    uint32_t torn_records;        /* uncommitted records found at mount (power loss) */
    uint32_t corrupt_records;     /* CRC / format errors found */
    uint32_t verify_failures;
} kv_counters_t;

typedef struct {
    uint32_t num_sectors, active_sectors, free_sectors;
    uint32_t live_keys, live_bytes, capacity_bytes;
    uint32_t head_sector, head_offset;
    uint32_t erase_min, erase_max, erase_avg;
    kv_counters_t c;
} kv_stats_t;

typedef struct {
    const nor_flash_t *flash;
    uint32_t   num_sectors;
    uint32_t   sector_size;
    uint32_t   capacity;                      /* guaranteed usable live bytes */
    uint8_t    state[KV_MAX_SECTORS];
    uint32_t   seq[KV_MAX_SECTORS];
    uint32_t   erase_count[KV_MAX_SECTORS];
    uint32_t   next_seq;
    uint32_t   head;                          /* sector being appended to */
    uint32_t   head_off;                      /* next free byte in head */
    bool       head_valid;
    bool       head_closed;                   /* no more appends allowed in head */
    bool       mounted;
    kv_entry_t index[KV_MAX_KEYS];
    uint32_t   index_count;
    uint32_t   live_bytes;
    kv_counters_t c;
    uint8_t    buf[KV_REC_MAX_SIZE];          /* work buffer for one record */
} kv_t;

/* Return false to stop iterating. Do not modify the store inside the callback. */
typedef bool (*kv_iter_fn)(const char *key, size_t val_len, void *user);

status_t kv_mount(kv_t *kv, const nor_flash_t *flash);     /* never erases data */
status_t kv_format(kv_t *kv, const nor_flash_t *flash);    /* erase everything (keeps wear counts) */
status_t kv_set(kv_t *kv, const char *key, const void *val, size_t len);
status_t kv_get(kv_t *kv, const char *key, void *buf, size_t buf_size, size_t *out_len);
status_t kv_delete(kv_t *kv, const char *key);
status_t kv_foreach(kv_t *kv, kv_iter_fn fn, void *user);
status_t kv_gc(kv_t *kv);                                  /* force one GC step */
void     kv_stats(const kv_t *kv, kv_stats_t *out);

#endif /* KVSTORE_H */
