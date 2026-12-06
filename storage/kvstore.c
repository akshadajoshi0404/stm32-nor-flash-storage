/**
 * @file    kvstore.c
 * @brief   Log-structured key-value store. Read kvstore.h first for the format.
 *
 * SECTOR LIFE CYCLE
 *
 *     UNKNOWN --(blank-check / erase, write magic+erase count)--> PREPARED
 *     PREPARED --(write seq)--> ACTIVE (log head, records appended)
 *     ACTIVE (oldest) --GC: move live records, zero magic, erase--> PREPARED
 *
 * POWER-LOSS RULES (each one is exercised by tests/host/test_power_loss.c)
 *   R1  A record is valid only if its commit byte reads exactly 0x00. The
 *       commit byte is programmed after the body has been written AND verified.
 *   R2  Nothing is ever programmed on top of half-programmed cells. A torn or
 *       damaged record whose header is intact (header check matches) is
 *       skipped by its length; if the header itself is damaged the length is
 *       unknown, so the rest of that sector is closed.
 *   R3  GC copies live data to the head BEFORE the old sector is touched, so
 *       at every instant at least one complete copy of each record exists.
 *   R4  Before erasing, GC zeroes the sector's magic. An erase interrupted by a
 *       power cut can leave old records readable; without R4 an old value whose
 *       tombstone was already erased could come back from the dead.
 *   R5  GC starts only while KV_RESERVE_SECTORS (2) sectors are free and uses at
 *       most one, so a power cut in the middle of GC always leaves a free sector
 *       to finish it with. Mount finishes an interrupted GC before any new write
 *       can consume that space.
 */
#include "kvstore.h"
#include <string.h>
#include "crc32.h"

#define KV_MAGIC         0x3130564BUL   /* bytes 'K' 'V' '0' '1' */
#define ERASED32         0xFFFFFFFFUL
#define KV_NONE          0xFFFFFFFFUL
#define REC_COMMITTED    0x00U
#define REC_TYPE_VALUE   0x56U          /* 'V' */
#define REC_TYPE_DELETE  0x44U          /* 'D' */

enum { SECT_UNKNOWN = 0, SECT_PREPARED = 1, SECT_ACTIVE = 2 };

typedef enum {
    REC_OK,             /* valid, committed, CRC good                        */
    REC_END,            /* erased space (or no room for a header): log ends  */
    REC_TORN_SKIP,      /* not committed, header intact: skip by length      */
    REC_CORRUPT_SKIP,   /* committed but CRC bad, header intact: skip        */
    REC_TORN,           /* not committed, header damaged: close the sector   */
    REC_CORRUPT,        /* committed, header damaged: close the sector       */
    REC_IOERR           /* flash read failed                                 */
} rec_res_t;

typedef struct {
    uint32_t addr;      /* partition offset of the record */
    uint32_t len;       /* header + key + value, unpadded */
    uint32_t size;      /* padded to 4 bytes */
    uint32_t hash;
    uint16_t val_len;
    uint8_t  key_len;
    uint8_t  type;
} rec_info_t;

/* ======================================================================== */
/*  Small helpers                                                           */
/* ======================================================================== */

/* Explicit little-endian (de)serialisation instead of casting buffers to
 * packed structs: no alignment traps, no compiler padding surprises, and the
 * on-flash format is identical on the MCU and on a big-endian host. */
static uint16_t get_le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t fnv1a(const uint8_t *s, uint32_t n)
{
    uint32_t h = 2166136261UL;
    while (n--) {
        h ^= *s++;
        h *= 16777619UL;
    }
    return h;
}

static uint32_t sect_base(const kv_t *kv, uint32_t s) { return s * kv->sector_size; }

static uint32_t rec_size(uint32_t key_len, uint32_t val_len)
{
    return KV_ALIGN4(KV_REC_HDR_SIZE + key_len + val_len);
}

static status_t fl_read(kv_t *kv, uint32_t addr, void *buf, size_t len)
{
    return nor_read(kv->flash, addr, buf, len);
}

static status_t fl_prog(kv_t *kv, uint32_t addr, const void *buf, size_t len)
{
    kv->c.flash_bytes += (uint32_t)len;
    return nor_program(kv->flash, addr, buf, len);
}

static uint32_t count_state(const kv_t *kv, uint8_t state)
{
    uint32_t n = 0U;
    for (uint32_t s = 0U; s < kv->num_sectors; s++) {
        if (kv->state[s] == state) {
            n++;
        }
    }
    return n;
}

static uint32_t count_free(const kv_t *kv)
{
    return kv->num_sectors - count_state(kv, SECT_ACTIVE);
}

/* ======================================================================== */
/*  Sector management                                                       */
/* ======================================================================== */

static status_t blank_check(kv_t *kv, uint32_t s, bool *blank)
{
    uint8_t tmp[64];
    uint32_t base = sect_base(kv, s);
    *blank = false;
    for (uint32_t off = 0U; off < kv->sector_size; off += (uint32_t)sizeof tmp) {
        status_t st = fl_read(kv, base + off, tmp, sizeof tmp);
        if (st != STATUS_OK) {
            return st;
        }
        for (uint32_t i = 0U; i < sizeof tmp; i++) {
            if (tmp[i] != 0xFFU) {
                return STATUS_OK;
            }
        }
    }
    *blank = true;
    return STATUS_OK;
}

/* Erase + verify. SPI NOR chips like the W25Q have no "erase failed" status
 * bit, so the only way to know an erase worked is to read the sector back. */
static status_t erase_sector_verified(kv_t *kv, uint32_t s)
{
    bool blank;
    kv->state[s] = SECT_UNKNOWN;
    kv->c.sector_erases++;
    status_t st = nor_erase_sector(kv->flash, sect_base(kv, s));
    if (st != STATUS_OK) {
        return st;
    }
    kv->erase_count[s]++;
    st = blank_check(kv, s, &blank);
    if (st != STATUS_OK) {
        return st;
    }
    return blank ? STATUS_OK : STATUS_ERR_VERIFY;
}

/* Write magic + erase count into a blank sector -> PREPARED. Storing the
 * erase count right after the erase means wear history survives power loss. */
static status_t stamp_prepared(kv_t *kv, uint32_t s)
{
    uint8_t raw[12];
    put_le32(raw, KV_MAGIC);
    put_le32(raw + 4, kv->erase_count[s]);
    put_le32(raw + 8, ~kv->erase_count[s]);
    status_t st = fl_prog(kv, sect_base(kv, s), raw, sizeof raw);
    kv->state[s] = (st == STATUS_OK) ? (uint8_t)SECT_PREPARED : (uint8_t)SECT_UNKNOWN;
    return st;
}

static status_t prepare_sector(kv_t *kv, uint32_t s)
{
    bool blank;
    if (kv->state[s] == SECT_PREPARED) {
        return STATUS_OK;
    }
    status_t st = blank_check(kv, s, &blank);   /* never-used sector: skip the erase */
    if (st == STATUS_OK && !blank) {
        st = erase_sector_verified(kv, s);
    }
    if (st == STATUS_OK) {
        st = stamp_prepared(kv, s);
    }
    return st;
}

/* PREPARED -> ACTIVE: program the sequence number (bytes 12..19 are still 0xFF,
 * so this is a legal second program of the same page: only 1->0 changes). */
static status_t open_sector(kv_t *kv, uint32_t s)
{
    uint8_t raw[8];
    status_t st = prepare_sector(kv, s);
    if (st != STATUS_OK) {
        return st;
    }
    put_le32(raw, kv->next_seq);
    put_le32(raw + 4, ~kv->next_seq);
    st = fl_prog(kv, sect_base(kv, s) + 12U, raw, sizeof raw);
    if (st != STATUS_OK) {
        kv->state[s] = SECT_UNKNOWN;
        return st;
    }
    kv->state[s]    = SECT_ACTIVE;
    kv->seq[s]      = kv->next_seq++;
    kv->head        = s;
    kv->head_off    = KV_SECTOR_HDR_SIZE;
    kv->head_closed = false;
    kv->head_valid  = true;
    return STATUS_OK;
}

/* Walk forward from the head in physical order: a circular log naturally
 * hands out every sector in turn -> even wear without extra bookkeeping. */
static status_t open_next_sector(kv_t *kv)
{
    uint32_t start = kv->head_valid ? (kv->head + 1U) % kv->num_sectors : 0U;
    for (uint32_t i = 0U; i < kv->num_sectors; i++) {
        uint32_t s = (start + i) % kv->num_sectors;
        if (kv->state[s] != SECT_ACTIVE) {
            return open_sector(kv, s);
        }
    }
    return STATUS_ERR_NO_SPACE;
}

/* Read every sector header and decide its state. Unknown erase counts (header
 * destroyed by an interrupted erase) are estimated as the maximum seen. */
static status_t classify_sectors(kv_t *kv)
{
    bool     ec_known[KV_MAX_SECTORS];
    uint32_t max_ec = 0U;

    for (uint32_t s = 0U; s < kv->num_sectors; s++) {
        uint8_t raw[KV_SECTOR_HDR_SIZE];
        status_t st = fl_read(kv, sect_base(kv, s), raw, sizeof raw);
        if (st != STATUS_OK) {
            return st;
        }
        uint32_t magic   = get_le32(raw);
        uint32_t ec      = get_le32(raw + 4);
        uint32_t ec_inv  = get_le32(raw + 8);
        uint32_t seq     = get_le32(raw + 12);
        uint32_t seq_inv = get_le32(raw + 16);

        kv->state[s] = SECT_UNKNOWN;
        kv->seq[s]   = 0U;
        ec_known[s]  = false;
        if (magic == KV_MAGIC && ec == (uint32_t)~ec_inv) {
            ec_known[s] = true;
            kv->erase_count[s] = ec;
            if (ec > max_ec) {
                max_ec = ec;
            }
            if (seq == ERASED32 && seq_inv == ERASED32) {
                kv->state[s] = SECT_PREPARED;
            } else if (seq != ERASED32 && seq == (uint32_t)~seq_inv) {
                kv->state[s] = SECT_ACTIVE;
                kv->seq[s]   = seq;
            }
            /* else: activation was torn -> UNKNOWN, erased before reuse */
        }
    }
    for (uint32_t s = 0U; s < kv->num_sectors; s++) {
        if (!ec_known[s]) {
            kv->erase_count[s] = max_ec;
        }
    }
    return STATUS_OK;
}

/* ======================================================================== */
/*  Records                                                                 */
/* ======================================================================== */

/* 16-bit check over the length fields (bytes 1..5). It lets mount trust a
 * record's LENGTH even when the record itself is torn or its payload rotted,
 * so damaged records can be skipped instead of abandoning the whole sector.
 * Never 0xFFFF, so a header whose check bytes are still erased never passes. */
static uint16_t header_check(const uint8_t *b)
{
    uint16_t c = (uint16_t)crc32_update(0U, b + 1, 5U);
    return (c == 0xFFFFU) ? 0xFFFEU : c;
}

/* Read and fully validate the record at `addr` into kv->buf. For the *_SKIP
 * results ri->size is valid so the caller can step over the record. */
static rec_res_t read_record(kv_t *kv, uint32_t addr, uint32_t end, rec_info_t *ri, status_t *io)
{
    uint8_t *b = kv->buf;
    *io = STATUS_OK;

    if (addr + KV_REC_HDR_SIZE > end) {
        return REC_END;                         /* no room for another record */
    }
    status_t st = fl_read(kv, addr, b, KV_REC_HDR_SIZE);
    if (st != STATUS_OK) {
        *io = st;
        return REC_IOERR;
    }
    bool blank = true;
    for (uint32_t i = 0U; i < KV_REC_HDR_SIZE; i++) {
        if (b[i] != 0xFFU) {
            blank = false;
            break;
        }
    }
    if (blank) {
        return REC_END;                         /* end of the written log */
    }

    uint8_t  type    = b[1];
    uint8_t  key_len = b[2];
    uint16_t val_len = get_le16(b + 4);
    uint32_t len     = KV_REC_HDR_SIZE + key_len + val_len;
    bool hdr_ok = (type == REC_TYPE_VALUE || type == REC_TYPE_DELETE) &&
                  key_len != 0U && key_len <= KV_MAX_KEY_LEN && val_len <= KV_MAX_VAL_LEN &&
                  (type == REC_TYPE_VALUE || val_len == 0U) &&
                  addr + KV_ALIGN4(len) <= end && get_le16(b + 6) == header_check(b);

    ri->addr    = addr;
    ri->len     = len;
    ri->size    = KV_ALIGN4(len);
    ri->type    = type;
    ri->key_len = key_len;
    ri->val_len = val_len;
    ri->hash    = 0U;

    if (b[0] != REC_COMMITTED) {
        return hdr_ok ? REC_TORN_SKIP : REC_TORN;   /* power was lost mid-write */
    }
    if (!hdr_ok) {
        return REC_CORRUPT;
    }
    st = fl_read(kv, addr + KV_REC_HDR_SIZE, b + KV_REC_HDR_SIZE, (size_t)key_len + val_len);
    if (st != STATUS_OK) {
        *io = st;
        return REC_IOERR;
    }
    uint32_t crc = crc32_update(0U, b + 1, 7U);
    crc = crc32_update(crc, b + KV_REC_HDR_SIZE, (size_t)key_len + val_len);
    if (crc != get_le32(b + 8)) {
        return REC_CORRUPT_SKIP;                    /* payload damaged (bit rot) */
    }
    ri->hash = fnv1a(b + KV_REC_HDR_SIZE, key_len);
    return REC_OK;
}

static void build_record(uint8_t *b, uint8_t type, const uint8_t *key, uint32_t key_len,
                         const uint8_t *val, uint32_t val_len)
{
    b[0] = 0xFFU;   /* commit byte stays erased until the very end */
    b[1] = type;
    b[2] = (uint8_t)key_len;
    b[3] = 0xFFU;
    put_le16(b + 4, (uint16_t)val_len);
    put_le16(b + 6, header_check(b));
    memcpy(b + KV_REC_HDR_SIZE, key, key_len);
    if (val_len > 0U) {
        memcpy(b + KV_REC_HDR_SIZE + key_len, val, val_len);
    }
    uint32_t crc = crc32_update(0U, b + 1, 7U);
    crc = crc32_update(crc, b + KV_REC_HDR_SIZE, (size_t)key_len + val_len);
    put_le32(b + 8, crc);
}

#if KV_VERIFY_WRITES
static status_t verify_flash(kv_t *kv, uint32_t addr, const uint8_t *expect, uint32_t len)
{
    uint8_t tmp[32];
    while (len > 0U) {
        uint32_t n = (len < (uint32_t)sizeof tmp) ? len : (uint32_t)sizeof tmp;
        status_t st = fl_read(kv, addr, tmp, n);
        if (st != STATUS_OK) {
            return st;
        }
        if (memcmp(tmp, expect, n) != 0) {
            return STATUS_ERR_VERIFY;
        }
        addr += n;
        expect += n;
        len -= n;
    }
    return STATUS_OK;
}
#endif

/* Program the record in kv->buf at the head. Caller guarantees space.
 * Order: body -> verify -> commit byte -> verify. (Rule R1) */
static status_t program_record(kv_t *kv, uint32_t len, uint32_t *out_addr)
{
    static const uint8_t commit = REC_COMMITTED;
    uint32_t addr = sect_base(kv, kv->head) + kv->head_off;
    uint8_t *b = kv->buf;

    b[0] = 0xFFU;
    status_t st = fl_prog(kv, addr + 1U, b + 1, len - 1U);
#if KV_VERIFY_WRITES
    if (st == STATUS_OK) {
        st = verify_flash(kv, addr + 1U, b + 1, len - 1U);
    }
#endif
    if (st == STATUS_OK) {
        st = fl_prog(kv, addr, &commit, 1U);
    }
#if KV_VERIFY_WRITES
    if (st == STATUS_OK) {
        st = verify_flash(kv, addr, &commit, 1U);
    }
#endif
    if (st != STATUS_OK) {
        kv->head_closed = true;                 /* Rule R2 */
        if (st == STATUS_ERR_VERIFY) {
            kv->c.verify_failures++;
        }
        return st;
    }
    kv->head_off += KV_ALIGN4(len);
    *out_addr = addr;
    return STATUS_OK;
}

/* ======================================================================== */
/*  RAM index                                                               */
/* ======================================================================== */

static int index_find(kv_t *kv, const uint8_t *key, uint32_t key_len, uint32_t hash, status_t *io)
{
    uint8_t tmp[KV_MAX_KEY_LEN];
    *io = STATUS_OK;
    for (uint32_t i = 0U; i < kv->index_count; i++) {
        const kv_entry_t *e = &kv->index[i];
        if (e->hash != hash || e->key_len != key_len) {
            continue;
        }
        /* Hashes can collide: confirm with the real key stored in flash. */
        status_t st = fl_read(kv, e->addr + KV_REC_HDR_SIZE, tmp, key_len);
        if (st != STATUS_OK) {
            *io = st;
            return -1;
        }
        if (memcmp(tmp, key, key_len) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static void index_remove(kv_t *kv, uint32_t i)
{
    kv->live_bytes -= kv->index[i].size;
    kv->index[i] = kv->index[--kv->index_count];   /* order does not matter */
}

static status_t index_upsert(kv_t *kv, int i, uint32_t hash, uint32_t addr, uint32_t size, uint32_t key_len)
{
    if (i >= 0) {
        kv->live_bytes = kv->live_bytes - kv->index[i].size + size;
        kv->index[i].addr = addr;
        kv->index[i].size = (uint16_t)size;
        return STATUS_OK;
    }
    if (kv->index_count >= KV_MAX_KEYS) {
        return STATUS_ERR_NO_SPACE;
    }
    kv_entry_t *e = &kv->index[kv->index_count++];
    e->hash    = hash;
    e->addr    = addr;
    e->size    = (uint16_t)size;
    e->key_len = (uint8_t)key_len;
    kv->live_bytes += size;
    return STATUS_OK;
}

/* Apply one valid record found during mount (records arrive oldest first). */
static status_t apply_record(kv_t *kv, const rec_info_t *ri)
{
    status_t io;
    int i = index_find(kv, kv->buf + KV_REC_HDR_SIZE, ri->key_len, ri->hash, &io);
    if (io != STATUS_OK) {
        return io;
    }
    if (ri->type == REC_TYPE_DELETE) {
        if (i >= 0) {
            index_remove(kv, (uint32_t)i);
        }
        return STATUS_OK;
    }
    return index_upsert(kv, i, ri->hash, ri->addr, ri->size, ri->key_len);
}

static status_t read_entry(kv_t *kv, const kv_entry_t *e, rec_info_t *ri)
{
    status_t io;
    uint32_t end = sect_base(kv, e->addr / kv->sector_size) + kv->sector_size;
    rec_res_t r = read_record(kv, e->addr, end, ri, &io);
    if (r == REC_IOERR) {
        return io;
    }
    return (r == REC_OK) ? STATUS_OK : STATUS_ERR_CORRUPT;
}

/* ======================================================================== */
/*  Space management and garbage collection                                 */
/* ======================================================================== */

static status_t gc_tail(kv_t *kv);

/* Make room for `size` bytes in the head. With allow_gc == false (used while
 * GC itself is copying) only free sectors - including the reserve - are used. */
static status_t ensure_space(kv_t *kv, uint32_t size, bool allow_gc)
{
    uint32_t limit = 2U * kv->num_sectors + 2U;   /* bounded: never loop forever */
    for (uint32_t iter = 0U; iter < limit; iter++) {
        if (kv->head_valid && !kv->head_closed && kv->head_off + size <= kv->sector_size) {
            return STATUS_OK;
        }
        status_t st;
        if (!allow_gc || count_free(kv) > KV_RESERVE_SECTORS) {
            st = open_next_sector(kv);
        } else {
            st = gc_tail(kv);
        }
        if (st != STATUS_OK) {
            return st;
        }
    }
    return STATUS_ERR_NO_SPACE;
}

static status_t move_record(kv_t *kv, const rec_info_t *ri, uint32_t idx)
{
    status_t st = STATUS_ERR_VERIFY;
    for (int attempt = 0; attempt < 2 && st == STATUS_ERR_VERIFY; attempt++) {
        uint32_t new_addr = 0U;
        st = ensure_space(kv, ri->size, false);
        if (st != STATUS_OK) {
            return st;
        }
        st = program_record(kv, ri->len, &new_addr);   /* record is still in kv->buf */
        if (st == STATUS_OK) {
            kv->index[idx].addr = new_addr;
            kv->c.records_moved++;
        }
    }
    return st;
}

/* Reclaim the OLDEST sector. Oldest-first (FIFO) is required for correctness:
 * a tombstone may only be dropped once every older copy of its key is gone,
 * and older copies can only live in sectors older than the tombstone's. */
static status_t gc_tail(kv_t *kv)
{
    uint32_t tail = KV_NONE;
    for (uint32_t s = 0U; s < kv->num_sectors; s++) {
        if (kv->state[s] != SECT_ACTIVE || (kv->head_valid && s == kv->head)) {
            continue;
        }
        if (tail == KV_NONE || kv->seq[s] < kv->seq[tail]) {
            tail = s;
        }
    }
    if (tail == KV_NONE) {
        return STATUS_ERR_NO_SPACE;
    }

    /* 1. Copy records that are still the newest version of their key (R3). */
    uint32_t base = sect_base(kv, tail);
    uint32_t end  = base + kv->sector_size;
    uint32_t addr = base + KV_SECTOR_HDR_SIZE;
    for (;;) {
        rec_info_t ri;
        status_t io;
        rec_res_t r = read_record(kv, addr, end, &ri, &io);
        if (r == REC_IOERR) {
            return io;
        }
        if (r == REC_TORN_SKIP || r == REC_CORRUPT_SKIP) {
            addr += ri.size;   /* damaged record: never copied, just left behind */
            continue;
        }
        if (r != REC_OK) {
            break;
        }
        if (ri.type == REC_TYPE_VALUE) {
            int i = index_find(kv, kv->buf + KV_REC_HDR_SIZE, ri.key_len, ri.hash, &io);
            if (io != STATUS_OK) {
                return io;
            }
            if (i >= 0 && kv->index[i].addr == ri.addr) {
                status_t st = move_record(kv, &ri, (uint32_t)i);
                if (st != STATUS_OK) {
                    return st;
                }
            }
        }
        /* superseded values and tombstones are simply left behind */
        addr += ri.size;
    }

    /* 2. Invalidate, then erase (R4). */
#ifndef KV_UNSAFE_NO_INVALIDATE
    static const uint8_t zero_magic[4] = { 0U, 0U, 0U, 0U };
    status_t st = fl_prog(kv, base, zero_magic, sizeof zero_magic);
    if (st != STATUS_OK) {
        return st;
    }
#else
    status_t st;   /* mutation-test build: deliberately skips rule R4 */
#endif
    kv->state[tail] = SECT_UNKNOWN;
    st = erase_sector_verified(kv, tail);
    if (st == STATUS_OK) {
        st = stamp_prepared(kv, tail);
    }
    if (st == STATUS_OK) {
        kv->c.gc_runs++;
    }
    return st;
}

static status_t write_record(kv_t *kv, uint8_t type, const uint8_t *key, uint32_t key_len,
                             uint32_t hash, const uint8_t *val, uint32_t val_len)
{
    uint32_t len  = KV_REC_HDR_SIZE + key_len + val_len;
    uint32_t size = KV_ALIGN4(len);
    uint32_t addr = 0U;
    status_t st   = STATUS_ERR_VERIFY;

    /* A verify failure closes the head; retry once in a fresh sector. */
    for (int attempt = 0; attempt < 2 && st == STATUS_ERR_VERIFY; attempt++) {
        st = ensure_space(kv, size, true);
        if (st != STATUS_OK) {
            return st;
        }
        /* Build AFTER ensure_space: GC uses kv->buf as its copy buffer. */
        build_record(kv->buf, type, key, key_len, val, val_len);
        st = program_record(kv, len, &addr);
    }
    if (st != STATUS_OK) {
        return st;
    }
    kv->c.user_bytes += len;

    /* GC may have moved/reordered index entries: look the key up again. */
    status_t io;
    int i = index_find(kv, key, key_len, hash, &io);
    if (io != STATUS_OK) {
        return io;
    }
    if (type == REC_TYPE_DELETE) {
        if (i >= 0) {
            index_remove(kv, (uint32_t)i);
        }
        return STATUS_OK;
    }
    return index_upsert(kv, i, hash, addr, size, key_len);
}

/* ======================================================================== */
/*  Public API                                                              */
/* ======================================================================== */

static status_t init_geometry(kv_t *kv, const nor_flash_t *flash)
{
    if (kv == NULL || flash == NULL || flash->ops == NULL || flash->sector_size == 0U) {
        return STATUS_ERR_PARAM;
    }
    memset(kv, 0, sizeof *kv);
    kv->flash       = flash;
    kv->sector_size = flash->sector_size;
    kv->num_sectors = flash->size / flash->sector_size;
    if (kv->sector_size < KV_SECTOR_HDR_SIZE + KV_REC_MAX_SIZE ||
        kv->num_sectors < KV_RESERVE_SECTORS + 2U || kv->num_sectors > KV_MAX_SECTORS) {
        return STATUS_ERR_PARAM;
    }
    /* Guaranteed capacity: keep the reserve sectors + one sector of slack, and
     * assume every sector may waste up to one max-size record at its end. */
    kv->capacity = (kv->num_sectors - KV_RESERVE_SECTORS - 1U) *
                   (kv->sector_size - KV_SECTOR_HDR_SIZE - KV_REC_MAX_SIZE);
    kv->next_seq = 1U;
    return STATUS_OK;
}

status_t kv_mount(kv_t *kv, const nor_flash_t *flash)
{
    status_t st = init_geometry(kv, flash);
    if (st != STATUS_OK) {
        return st;
    }
    st = classify_sectors(kv);
    if (st != STATUS_OK) {
        return st;
    }

    /* Sort ACTIVE sectors by sequence number (insertion sort, n <= 64). */
    uint8_t  order[KV_MAX_SECTORS];
    uint32_t n = 0U;
    for (uint32_t s = 0U; s < kv->num_sectors; s++) {
        if (kv->state[s] != SECT_ACTIVE) {
            continue;
        }
        uint32_t j = n++;
        while (j > 0U && kv->seq[order[j - 1U]] > kv->seq[s]) {
            order[j] = order[j - 1U];
            j--;
        }
        order[j] = (uint8_t)s;
    }

    /* Replay the log oldest -> newest; later records override earlier ones. */
    for (uint32_t k = 0U; k < n; k++) {
        uint32_t s      = order[k];
        uint32_t base   = sect_base(kv, s);
        uint32_t end    = base + kv->sector_size;
        uint32_t addr   = base + KV_SECTOR_HDR_SIZE;
        bool     closed = false;
        for (;;) {
            rec_info_t ri;
            status_t io;
            rec_res_t r = read_record(kv, addr, end, &ri, &io);
            if (r == REC_IOERR) {
                return io;
            }
            if (r == REC_END) {
                break;
            }
            if (r == REC_TORN || r == REC_TORN_SKIP) {
                kv->c.torn_records++;
            } else if (r == REC_CORRUPT || r == REC_CORRUPT_SKIP) {
                kv->c.corrupt_records++;
            }
            if (r == REC_TORN_SKIP || r == REC_CORRUPT_SKIP) {
                addr += ri.size;      /* length is trustworthy: step over it (R2) */
                continue;
            }
            if (r != REC_OK) {
                closed = true;        /* length unknown: never append here (R2) */
                break;
            }
            st = apply_record(kv, &ri);
            if (st != STATUS_OK) {
                return st;
            }
            addr += ri.size;
        }
        kv->next_seq = kv->seq[s] + 1U;
        if (k == n - 1U) {
            kv->head        = s;
            kv->head_off    = addr - base;
            kv->head_closed = closed;
            kv->head_valid  = true;
        }
    }
    kv->mounted = true;

    /* R5: a power cut during GC can leave the reserve short. Finish that GC
     * now, before any new write can consume the space it needs. A failure
     * here is not fatal: data stays readable and kv_set reports NO_SPACE. */
    if (count_free(kv) < KV_RESERVE_SECTORS && n >= 2U) {
        (void)gc_tail(kv);
    }
    return STATUS_OK;
}

status_t kv_format(kv_t *kv, const nor_flash_t *flash)
{
    status_t st = init_geometry(kv, flash);
    if (st == STATUS_OK) {
        st = classify_sectors(kv);   /* learn erase counts so wear history is kept */
    }
    for (uint32_t s = 0U; st == STATUS_OK && s < kv->num_sectors; s++) {
        st = erase_sector_verified(kv, s);
        if (st == STATUS_OK) {
            st = stamp_prepared(kv, s);
        }
    }
    return (st == STATUS_OK) ? kv_mount(kv, flash) : st;
}

static status_t check_key(const kv_t *kv, const char *key, uint32_t *key_len)
{
    if (kv == NULL || key == NULL) {
        return STATUS_ERR_PARAM;
    }
    if (!kv->mounted) {
        return STATUS_ERR_STATE;
    }
    uint32_t n = 0U;
    while (n <= KV_MAX_KEY_LEN && key[n] != '\0') {
        n++;
    }
    if (n == 0U || n > KV_MAX_KEY_LEN) {
        return STATUS_ERR_PARAM;
    }
    *key_len = n;
    return STATUS_OK;
}

status_t kv_set(kv_t *kv, const char *key, const void *val, size_t len)
{
    uint32_t key_len;
    status_t st = check_key(kv, key, &key_len);
    if (st != STATUS_OK) {
        return st;
    }
    if ((val == NULL && len > 0U) || len > KV_MAX_VAL_LEN) {
        return STATUS_ERR_PARAM;
    }
    const uint8_t *k = (const uint8_t *)key;
    uint32_t hash = fnv1a(k, key_len);
    status_t io;
    int i = index_find(kv, k, key_len, hash, &io);
    if (io != STATUS_OK) {
        return io;
    }

    uint32_t old_size = 0U;
    if (i >= 0) {
        /* Same value already stored? Skip the write entirely: every avoided
         * write is wear and GC work that never happens. A corrupt old record
         * compares unequal, so this path also "heals" damaged entries. */
        rec_info_t ri;
        if (read_entry(kv, &kv->index[i], &ri) == STATUS_OK && ri.val_len == len &&
            (len == 0U || memcmp(kv->buf + KV_REC_HDR_SIZE + key_len, val, len) == 0)) {
            kv->c.writes_skipped++;
            return STATUS_OK;
        }
        old_size = kv->index[i].size;
    } else if (kv->index_count >= KV_MAX_KEYS) {
        return STATUS_ERR_NO_SPACE;
    }
    if (kv->live_bytes - old_size + rec_size(key_len, (uint32_t)len) > kv->capacity) {
        return STATUS_ERR_NO_SPACE;
    }
    return write_record(kv, REC_TYPE_VALUE, k, key_len, hash, (const uint8_t *)val, (uint32_t)len);
}

status_t kv_get(kv_t *kv, const char *key, void *buf, size_t buf_size, size_t *out_len)
{
    uint32_t key_len;
    status_t st = check_key(kv, key, &key_len);
    if (st != STATUS_OK) {
        return st;
    }
    if (buf == NULL && buf_size > 0U) {
        return STATUS_ERR_PARAM;
    }
    status_t io;
    int i = index_find(kv, (const uint8_t *)key, key_len, fnv1a((const uint8_t *)key, key_len), &io);
    if (io != STATUS_OK) {
        return io;
    }
    if (i < 0) {
        return STATUS_ERR_NOT_FOUND;
    }
    rec_info_t ri;
    st = read_entry(kv, &kv->index[i], &ri);   /* re-checks CRC on every read */
    if (st != STATUS_OK) {
        return st;
    }
    if (out_len != NULL) {
        *out_len = ri.val_len;
    }
    if (ri.val_len > buf_size) {
        return STATUS_ERR_BUF_SMALL;
    }
    if (ri.val_len > 0U) {
        memcpy(buf, kv->buf + KV_REC_HDR_SIZE + ri.key_len, ri.val_len);
    }
    return STATUS_OK;
}

status_t kv_delete(kv_t *kv, const char *key)
{
    uint32_t key_len;
    status_t st = check_key(kv, key, &key_len);
    if (st != STATUS_OK) {
        return st;
    }
    const uint8_t *k = (const uint8_t *)key;
    uint32_t hash = fnv1a(k, key_len);
    status_t io;
    int i = index_find(kv, k, key_len, hash, &io);
    if (io != STATUS_OK) {
        return io;
    }
    if (i < 0) {
        return STATUS_ERR_NOT_FOUND;
    }
    return write_record(kv, REC_TYPE_DELETE, k, key_len, hash, NULL, 0U);
}

status_t kv_foreach(kv_t *kv, kv_iter_fn fn, void *user)
{
    char key[KV_MAX_KEY_LEN + 1U];
    if (kv == NULL || fn == NULL) {
        return STATUS_ERR_PARAM;
    }
    if (!kv->mounted) {
        return STATUS_ERR_STATE;
    }
    for (uint32_t i = 0U; i < kv->index_count; i++) {
        rec_info_t ri;
        status_t st = read_entry(kv, &kv->index[i], &ri);
        if (st != STATUS_OK) {
            return st;
        }
        memcpy(key, kv->buf + KV_REC_HDR_SIZE, ri.key_len);
        key[ri.key_len] = '\0';
        if (!fn(key, ri.val_len, user)) {
            break;
        }
    }
    return STATUS_OK;
}

status_t kv_gc(kv_t *kv)
{
    if (kv == NULL) {
        return STATUS_ERR_PARAM;
    }
    if (!kv->mounted) {
        return STATUS_ERR_STATE;
    }
    if (count_state(kv, SECT_ACTIVE) < 2U) {
        return STATUS_OK;   /* only the head is in use: nothing to collect */
    }
    return gc_tail(kv);
}

void kv_stats(const kv_t *kv, kv_stats_t *out)
{
    memset(out, 0, sizeof *out);
    if (kv == NULL || kv->num_sectors == 0U) {
        return;
    }
    uint32_t sum = 0U;
    out->erase_min = 0xFFFFFFFFUL;
    for (uint32_t s = 0U; s < kv->num_sectors; s++) {
        uint32_t ec = kv->erase_count[s];
        sum += ec;
        if (ec < out->erase_min) out->erase_min = ec;
        if (ec > out->erase_max) out->erase_max = ec;
    }
    out->erase_avg      = sum / kv->num_sectors;
    out->num_sectors    = kv->num_sectors;
    out->active_sectors = count_state(kv, SECT_ACTIVE);
    out->free_sectors   = count_free(kv);
    out->live_keys      = kv->index_count;
    out->live_bytes     = kv->live_bytes;
    out->capacity_bytes = kv->capacity;
    out->head_sector    = kv->head_valid ? kv->head : 0U;
    out->head_offset    = kv->head_valid ? kv->head_off : 0U;
    out->c              = kv->c;
}
