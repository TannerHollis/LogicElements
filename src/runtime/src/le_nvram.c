/**
 * @file le_nvram.c
 * @brief Values that survive a restart, kept in a log on RAM, byte memory, or flash.
 *
 * The region is cut into sectors. Each sector starts with a header that holds its sequence
 * number, and then holds records, one behind the other:
 *
 *     [record header][payload][tail]
 *
 * The header says what the payload belongs to, and holds its own checksum. The tail holds the
 * checksum of the payload, and is written last: a record without a valid tail is ignored. A
 * value larger than the room in a sector is cut into pieces, one record each, which share the
 * number of the save. A save is complete when its last piece is valid, because the pieces are
 * written in order.
 *
 * New records go behind the newest one. When room runs short, the oldest sector is cleared: the
 * newest save of each value in it is copied to the front, and then the sector is erased. Room
 * for one save of everything is always kept erased, so `le_nvram_power_fail` never waits for an
 * erase it starts itself.
 *
 * A flash that erases in the background (`erase_start`, `erase_busy`) is left alone while it
 * erases: `le_nvram_service` returns at once, and saves wait for the next call after the erase.
 */

#include "le_nvram.h"
#include "le_binary.h"
#include "le_loader.h"
#include "le_vm.h"
#include <string.h>

#define SEC_MAGIC   0x564E454CUL /* 'LENV' */
#define REC_MAGIC   0x564Cu      /* 'LV' */
#define TAIL_MAGIC  0x454E4F44UL /* 'DONE' */
#define MIN_PIECE   64u          /* a smaller room in a sector is left empty */
#define BUF_BYTES   LE_NVRAM_MAX_WRITE_SIZE

enum { K_REGS = 1, K_SER = 2, K_REC = 3 };
enum { S_BAD = 0, S_ERASED = 1, S_USED = 2, S_ERASING = 3 };

#pragma pack(push, 1)
typedef struct { uint32_t magic, seq, erases, hcrc; } sec_hdr_t;
typedef struct {
    uint16_t magic;
    uint8_t  kind, sub;
    uint32_t ident;   /* whose value: the program's number for it */
    uint32_t seq;     /* number of the save; all pieces of one save share it */
    uint32_t offset;  /* of the piece in the value */
    uint32_t len;     /* bytes of the piece */
    uint32_t total;   /* bytes of the value */
    uint32_t hcrc;
} rec_hdr_t;
typedef struct { uint32_t crc, magic; } rec_tail_t;
#pragma pack(pop)

typedef struct { uint32_t seq, erases; uint8_t state; } sector_t;

/** The newest complete save of one value. */
typedef struct { uint8_t used, kind, sub; uint32_t ident, seq, total; } live_t;

/* Retained values of this many programs are kept: one per slot, and the one before an upload. */
#define REGS_KEEP (LE_MAX_CONFIG_SLOTS + 1)
#if LE_ENABLE_EVENT_REC
#define LIVE_MAX (REGS_KEEP + 1 + LE_EVENT_REC_MAX_LEVELS)
#else
#define LIVE_MAX (REGS_KEEP)
#endif

#if LE_ENABLE_EVENT_REC
#define LEVELS LE_EVENT_REC_MAX_LEVELS
#else
#define LEVELS 1
#endif

#pragma pack(push, 1)
typedef struct { uint32_t last_id, cleared_id; uint16_t capacity, channel_count; } ser_meta_t;
#if LE_ENABLE_EVENT_REC
typedef struct { le_event_level_state_t state; uint32_t record_id; uint8_t trigger_seen, pad[3]; } rec_meta_t;
#endif
#pragma pack(pop)

/* ========================================================================== */
/* State                                                                      */
/* ========================================================================== */

static struct {
    uint8_t            kind;
    le_nvram_device_t  dev;
    uint8_t*           ram;
    uint32_t           ss, count, w, rated;   /* sector size, sectors, write size */
    uint32_t           hs, rh, rt;            /* sector header, record header, tail: padded */
    sector_t           sec[LE_NVRAM_MAX_SECTORS];
    int32_t            head;                  /* sector that takes new records, or -1 */
    uint32_t           head_pos;
    uint32_t           sector_seq, save_seq;
    live_t             live[LIVE_MAX];
    uint32_t           saves, failed, erases;
    int32_t            erasing;               /* sector erased in the background, or -1 */
    uint32_t           erase_waits;
    uint32_t           want_room;             /* free bytes a save waits for, in the background */
    uint32_t           want_cleans;           /* sectors cleared for it so far */
    le_nvram_policy_t  pol;
    volatile bool      power_fail;

    /* The program */
    le_vm_t*           vm;
    const uint8_t*     ranges;
    uint16_t           range_count;
    uint32_t           regs_ident, regs_bytes;
    uint32_t           ser_ident, rec_ident;
    bool               keep_regs, keep_ser, keep_rec;
    uint32_t           regs_crc;              /* of the values in the newest save */
    bool               regs_time_set;
    uint32_t           regs_saved_ms;
    uint32_t           ser_last_id, ser_cleared;
    bool               ser_waiting;
    uint32_t           ser_since_ms;
    uint8_t            rec_done[LEVELS];
    uint32_t           rec_id[LEVELS];
} s;

static uint8_t s_buf[BUF_BYTES];   /* the write stream */
static uint8_t s_copy[BUF_BYTES];  /* reads and copies */

/* ========================================================================== */
/* Device                                                                     */
/* ========================================================================== */

static uint32_t ru(uint32_t v, uint32_t a) { return (v + a - 1u) / a * a; }

static bool sector_blank(uint32_t idx);

static bool background(void)
{
    return s.kind == LE_NVRAM_FLASH && s.dev.erase_start && s.dev.erase_busy;
}

/** Ends the erase that runs in the background, waiting for it if @p wait. True if none runs now. */
static bool erase_done(bool wait)
{
    if (s.erasing < 0) return true;
    if (s.dev.erase_busy()) {
        if (!wait) return false;
        s.erase_waits++;
        while (s.dev.erase_busy()) { }
    }
    uint32_t idx = (uint32_t)s.erasing;
    s.erasing = -1;
    s.sec[idx].state = sector_blank(idx) ? S_ERASED : S_BAD;
    return true;
}

static bool dev_read(uint32_t off, void* buf, size_t len)
{
    if (s.ram) { memcpy(buf, s.ram + off, len); return true; }
    erase_done(true);
    return s.dev.read(off, buf, len);
}

static bool dev_write(uint32_t off, const void* buf, size_t len)
{
    if (s.ram) { memcpy(s.ram + off, buf, len); return true; }
    erase_done(true);
    return s.dev.write(off, buf, len);
}

/** Starts the erase of a sector in the background. It counts as erased once erase_done says so. */
static bool dev_erase_start(uint32_t idx)
{
    erase_done(true);
    s.erases++;
    s.sec[idx].erases++;
    s.sec[idx].seq = 0;
    s.sec[idx].state = S_ERASING;
    if (!s.dev.erase_start(idx * s.ss)) { s.sec[idx].state = S_BAD; return false; }
    s.erasing = (int32_t)idx;
    return true;
}

static bool dev_erase(uint32_t idx)
{
    uint32_t off = idx * s.ss;
    if (!s.ram) erase_done(true);
    s.erases++;
    s.sec[idx].erases++;
    s.sec[idx].seq = 0;
    if (s.kind == LE_NVRAM_FLASH) {
        if (!s.dev.erase(off)) { s.sec[idx].state = S_BAD; return false; }
    } else if (s.ram) {
        memset(s.ram + off, 0xFF, s.ss);
    } else {
        memset(s_copy, 0xFF, sizeof(s_copy));
        for (uint32_t done = 0; done < s.ss; done += BUF_BYTES) {
            uint32_t n = s.ss - done < BUF_BYTES ? s.ss - done : BUF_BYTES;
            if (!s.dev.write(off + done, s_copy, n)) { s.sec[idx].state = S_BAD; return false; }
        }
    }
    s.sec[idx].state = S_ERASED;
    return true;
}

static bool is_blank(const void* p, size_t n)
{
    const uint8_t* b = (const uint8_t*)p;
    for (size_t i = 0; i < n; i++) if (b[i] != 0xFF) return false;
    return true;
}

static bool sector_blank(uint32_t idx)
{
    for (uint32_t done = 0; done < s.ss; done += BUF_BYTES) {
        uint32_t n = s.ss - done < BUF_BYTES ? s.ss - done : BUF_BYTES;
        if (!dev_read(idx * s.ss + done, s_copy, n) || !is_blank(s_copy, n)) return false;
    }
    return true;
}

/* ========================================================================== */
/* Write stream: aligned writes of up to BUF_BYTES                            */
/* ========================================================================== */

static uint32_t s_ws_off, s_ws_len;
static bool     s_ws_ok;

static void ws_begin(uint32_t off) { s_ws_off = off; s_ws_len = 0; s_ws_ok = true; }

static void ws_flush(void)
{
    if (s_ws_len == 0) return;
    if (s_ws_ok && !dev_write(s_ws_off, s_buf, s_ws_len)) s_ws_ok = false;
    s_ws_off += s_ws_len;
    s_ws_len = 0;
}

static void ws_put(const void* data, uint32_t n)
{
    const uint8_t* p = (const uint8_t*)data;
    while (n > 0) {
        uint32_t k = BUF_BYTES - s_ws_len;
        if (k > n) k = n;
        memcpy(s_buf + s_ws_len, p, k);
        s_ws_len += k; p += k; n -= k;
        if (s_ws_len == BUF_BYTES) ws_flush();
    }
}

static void ws_pad(void)
{
    while ((s_ws_off + s_ws_len) % s.w != 0) {
        s_buf[s_ws_len++] = 0xFF;
        if (s_ws_len == BUF_BYTES) ws_flush();
    }
}

static bool ws_end(void) { ws_pad(); ws_flush(); return s_ws_ok; }

/* ========================================================================== */
/* Records                                                                    */
/* ========================================================================== */

static uint32_t hdr_crc(const rec_hdr_t* h) { return le_crc32((const uint8_t*)h, offsetof(rec_hdr_t, hcrc)); }
static uint32_t extent(uint32_t len) { return s.rh + ru(len ? len : 1u, s.w) + s.rt; }

/** Reads the record header at @p off. 1 = valid, 0 = erased (the end), -1 = damaged. */
static int read_hdr(uint32_t sector, uint32_t pos, rec_hdr_t* h)
{
    if (pos + s.rh + s.w + s.rt > s.ss) return 0;
    if (!dev_read(sector * s.ss + pos, h, sizeof(*h))) return -1;
    if (is_blank(h, sizeof(*h))) return 0;
    if (h->magic != REC_MAGIC || h->hcrc != hdr_crc(h) || h->len > h->total ||
        h->offset > h->total - h->len || pos + extent(h->len) > s.ss) return -1;
    return 1;
}

/** Reads the payload and the tail: true if the record is complete. */
static bool payload_valid(uint32_t sector, uint32_t pos, const rec_hdr_t* h)
{
    uint32_t base = sector * s.ss + pos + s.rh;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t done = 0; done < h->len;) {
        uint32_t n = h->len - done < BUF_BYTES ? h->len - done : BUF_BYTES;
        if (!dev_read(base + done, s_copy, n)) return false;
        crc = le_crc32_update(crc, s_copy, n);
        done += n;
    }
    rec_tail_t t;
    if (!dev_read(base + ru(h->len ? h->len : 1u, s.w), &t, sizeof(t))) return false;
    return t.magic == TAIL_MAGIC && t.crc == ~crc;
}

typedef void (*rec_fn)(uint32_t sector, uint32_t pos, const rec_hdr_t* h, void* ctx);

/** Calls @p fn for each record with a valid header. Returns where the next record goes. */
static uint32_t scan_sector(uint32_t sector, rec_fn fn, void* ctx)
{
    uint32_t pos = s.hs;
    for (;;) {
        rec_hdr_t h;
        int r = read_hdr(sector, pos, &h);
        if (r == 0) return pos;
        if (r < 0) return s.ss; /* damaged: nothing more goes into this sector */
        if (fn) fn(sector, pos, &h, ctx);
        pos += extent(h.len);
    }
}

/* ========================================================================== */
/* Live saves                                                                 */
/* ========================================================================== */

static live_t* find_live(uint8_t kind, uint8_t sub, uint32_t ident)
{
    for (int i = 0; i < LIVE_MAX; i++) {
        live_t* e = &s.live[i];
        if (e->used && e->kind == kind && e->sub == sub && (kind != K_REGS || e->ident == ident)) return e;
    }
    return NULL;
}

/** A slot for a new value. Retained values of old programs give way to newer ones. */
static live_t* new_live(uint8_t kind, uint32_t seq)
{
    int regs = 0, oldest = -1;
    for (int i = 0; i < LIVE_MAX; i++) {
        if (!s.live[i].used || s.live[i].kind != K_REGS) continue;
        regs++;
        if (oldest < 0 || s.live[i].seq < s.live[oldest].seq) oldest = i;
    }
    if (kind == K_REGS && regs >= REGS_KEEP) {
        if (s.live[oldest].seq > seq) return NULL;
        return &s.live[oldest];
    }
    for (int i = 0; i < LIVE_MAX; i++) if (!s.live[i].used) return &s.live[i];
    return NULL;
}

static void set_live(const rec_hdr_t* h)
{
    live_t* e = find_live(h->kind, h->sub, h->ident);
    if (e && e->seq >= h->seq) return;
    if (!e) e = new_live(h->kind, h->seq);
    if (!e) return;
    e->used = 1; e->kind = h->kind; e->sub = h->sub;
    e->ident = h->ident; e->seq = h->seq; e->total = h->total;
}

static bool is_live(const rec_hdr_t* h)
{
    const live_t* e = find_live(h->kind, h->sub, h->ident);
    return e && e->seq == h->seq;
}

static void mount_record(uint32_t sector, uint32_t pos, const rec_hdr_t* h, void* ctx)
{
    (void)ctx;
    if (h->seq > s.save_seq) s.save_seq = h->seq;
    if (h->offset + h->len == h->total && payload_valid(sector, pos, h)) set_live(h);
}

/* ========================================================================== */
/* Room                                                                       */
/* ========================================================================== */

uint32_t le_nvram_save_cost(uint32_t bytes, uint32_t sector_size, uint32_t write_size)
{
    uint32_t w = write_size ? write_size : 1u;
    uint32_t hs = ru(sizeof(sec_hdr_t), w), rh = ru(sizeof(rec_hdr_t), w), rt = ru(sizeof(rec_tail_t), w);
    if (sector_size <= hs + rh + rt + MIN_PIECE) return 0xFFFFFFFFu;
    uint32_t piece = (sector_size - hs - rh - rt) / w * w;
    uint32_t pieces = bytes / piece + 2u; /* a piece more at each sector that it starts in */
    return bytes + pieces * (rh + rt + w + hs + MIN_PIECE);
}

static uint32_t cost(uint32_t bytes) { return le_nvram_save_cost(bytes, s.ss, s.w); }

static uint32_t free_bytes(void)
{
    uint32_t n = (s.head >= 0) ? s.ss - s.head_pos : 0;
    for (uint32_t i = 0; i < s.count; i++) if (s.sec[i].state == S_ERASED) n += s.ss - s.hs;
    return n;
}

static uint32_t ser_bytes(void);
static uint32_t rec_bytes(uint8_t level, bool full);
static bool save_regs(bool may_clean);

/** Room kept erased for a save of everything at a power failure. */
static uint32_t reserve(void)
{
    uint32_t r = 0;
    if (s.keep_regs) r += cost(s.regs_bytes);
    if (s.keep_ser) r += cost(ser_bytes());
    return r;
}

static uint32_t max_erases(void)
{
    uint32_t m = 0;
    for (uint32_t i = 0; i < s.count; i++) if (s.sec[i].erases > m) m = s.sec[i].erases;
    return m;
}

static bool open_sector(void)
{
    for (uint32_t k = 1; k <= s.count; k++) {
        uint32_t i = (uint32_t)((s.head >= 0 ? (uint32_t)s.head : s.count - 1u) + k) % s.count;
        if (s.sec[i].state != S_ERASED) continue;
        sec_hdr_t h = { SEC_MAGIC, ++s.sector_seq, s.sec[i].erases, 0 };
        h.hcrc = le_crc32((const uint8_t*)&h, offsetof(sec_hdr_t, hcrc));
        ws_begin(i * s.ss);
        ws_put(&h, sizeof(h));
        s.sec[i].state = S_USED;
        s.sec[i].seq = h.seq;
        s.head = (int32_t)i;
        s.head_pos = s.hs;
        if (!ws_end()) { s.head_pos = s.ss; continue; }
        return true;
    }
    return false;
}

/** Room in the head for a record of @p want bytes, or as many as fit. Returns the bytes that fit. */
static uint32_t room_for(uint32_t want)
{
    for (int tries = 0; tries < 2; tries++) {
        if (s.head >= 0) {
            uint32_t left = s.ss - s.head_pos;
            if (left >= s.rh + s.rt + s.w) {
                uint32_t fit = (left - s.rh - s.rt) / s.w * s.w;
                if (fit >= want || fit >= MIN_PIECE) return fit < want ? fit : want;
            }
        }
        if (!open_sector()) return 0;
    }
    return 0;
}

static void copy_record(uint32_t sector, uint32_t pos, const rec_hdr_t* h, void* ctx)
{
    bool* ok = (bool*)ctx;
    if (!*ok || !is_live(h) || !payload_valid(sector, pos, h)) return;
    uint32_t ext = extent(h->len);
    if (room_for(h->len) < h->len) { *ok = false; return; }
    uint32_t from = sector * s.ss + pos, to = (uint32_t)s.head * s.ss + s.head_pos;
    for (uint32_t done = 0; done < ext; done += BUF_BYTES) {
        uint32_t n = ext - done < BUF_BYTES ? ext - done : BUF_BYTES;
        if (!dev_read(from + done, s_copy, n) || !dev_write(to + done, s_copy, n)) {
            s.head_pos = s.ss;
            *ok = false;
            return;
        }
    }
    s.head_pos += ext;
}

/** Clears the oldest sector, @p in_background if the flash can. False if there is none, or its newest saves don't fit elsewhere. */
static bool clean_one(bool in_background)
{
    int32_t oldest = -1;
    for (uint32_t i = 0; i < s.count; i++) {
        if (s.sec[i].state != S_USED || (int32_t)i == s.head) continue;
        if (oldest < 0 || s.sec[i].seq < s.sec[oldest].seq) oldest = (int32_t)i;
    }
    if (oldest < 0) return false;
    bool ok = true;
    scan_sector((uint32_t)oldest, copy_record, &ok);
    if (!ok) return false;
    return in_background ? dev_erase_start((uint32_t)oldest) : dev_erase((uint32_t)oldest);
}

static bool make_room(uint32_t need)
{
    for (uint32_t i = 0; i < 2u * s.count && free_bytes() < need; i++) {
        if (!clean_one(false)) break;
    }
    return free_bytes() >= need;
}

/* ========================================================================== */
/* Saves                                                                      */
/* ========================================================================== */

/** Gives the bytes of a value in order. */
typedef struct {
    const uint8_t* span[2];
    uint32_t       span_len[2];
    bool           regs;
    /* Retained values: the range, the value in it, and the bytes of that value left over */
    uint16_t       r, i;
    uint8_t        val[8];
    uint8_t        val_len, val_pos;
} source_t;

static uint8_t value_size(uint16_t addr)
{
    switch (addr & LE_ADDR_REGION_MASK) {
        case LE_REGION_DIN: case LE_REGION_DOUT: case LE_REGION_BOOL_REG: case LE_REGION_BOOL_REG_EXT:
            return 1;
#if LE_ENABLE_COMPLEX
        case LE_REGION_CMPLX:
            return 8;
#endif
        default:
            return 4;
    }
}

static le_nvram_range_t range_at(uint16_t r)
{
    le_nvram_range_t rng;
    memcpy(&rng, s.ranges + r * sizeof(rng), sizeof(rng));
    return rng;
}

static void get_value(uint16_t addr, uint8_t* out)
{
    const le_process_image_t* img = &s.vm->image;
    switch (addr & LE_ADDR_REGION_MASK) {
        case LE_REGION_DIN: case LE_REGION_DOUT: case LE_REGION_BOOL_REG: case LE_REGION_BOOL_REG_EXT:
            out[0] = le_process_image_get_bool(img, addr) ? 1 : 0;
            return;
        case LE_REGION_INT_REG: case LE_REGION_INT_REG_EXT: {
            int32_t v = le_process_image_get_int(img, addr);
            memcpy(out, &v, 4);
            return;
        }
#if LE_ENABLE_COMPLEX
        case LE_REGION_CMPLX: {
            le_complex_t c = le_process_image_get_complex(img, addr);
            memcpy(out, &c, 8);
            return;
        }
#endif
        default: {
            float f = le_process_image_get_float(img, addr);
            memcpy(out, &f, 4);
            return;
        }
    }
}

static void set_value(uint16_t addr, const uint8_t* in)
{
    le_process_image_t* img = &s.vm->image;
    switch (addr & LE_ADDR_REGION_MASK) {
        case LE_REGION_DIN: case LE_REGION_DOUT: case LE_REGION_BOOL_REG: case LE_REGION_BOOL_REG_EXT:
            le_process_image_set_bool(img, addr, in[0] != 0);
            return;
        case LE_REGION_INT_REG: case LE_REGION_INT_REG_EXT: {
            int32_t v;
            memcpy(&v, in, 4);
            le_process_image_set_int(img, addr, v);
            return;
        }
#if LE_ENABLE_COMPLEX
        case LE_REGION_CMPLX: {
            le_complex_t c;
            memcpy(&c, in, 8);
            le_process_image_set_complex(img, addr, c);
            return;
        }
#endif
        default: {
            float f;
            memcpy(&f, in, 4);
            le_process_image_set_float(img, addr, f);
            return;
        }
    }
}

static void source_read(source_t* src, uint8_t* dst, uint32_t n)
{
    while (n > 0) {
        if (src->regs) {
            if (src->val_pos == src->val_len) {
                while (src->r < s.range_count && src->i >= range_at(src->r).count) { src->r++; src->i = 0; }
                if (src->r >= s.range_count) { memset(dst, 0, n); return; }
                uint16_t addr = (uint16_t)(range_at(src->r).start_addr + src->i++);
                src->val_len = value_size(addr);
                src->val_pos = 0;
                get_value(addr, src->val);
            }
            *dst++ = src->val[src->val_pos++];
            n--;
            continue;
        }
        int k = src->span_len[0] ? 0 : 1;
        uint32_t m = src->span_len[k] < n ? src->span_len[k] : n;
        if (m == 0) { memset(dst, 0, n); return; }
        memcpy(dst, src->span[k], m);
        src->span[k] += m; src->span_len[k] -= m;
        dst += m; n -= m;
    }
}

static bool save_value(uint8_t kind, uint8_t sub, uint32_t ident, uint32_t total, source_t* src, bool may_clean, bool may_use_reserve)
{
    uint32_t need = cost(total) + (may_use_reserve ? 0u : reserve());
    if (free_bytes() < need && !(may_clean && make_room(need))) {
        if (!may_use_reserve || free_bytes() < cost(total)) {
            /* With erases in the background, the save waits for the room that le_nvram_service makes */
            if (!may_clean && background() && !s.power_fail && s.want_cleans <= s.count) {
                if (need > s.want_room) s.want_room = need;
                return false;
            }
            s.failed++;
            return false;
        }
    }
    rec_hdr_t h = { REC_MAGIC, kind, sub, ident, ++s.save_seq, 0, 0, total, 0 };
    uint32_t offset = 0;
    do {
        uint32_t want = total - offset;
        uint32_t n = room_for(want);
        if (n == 0 && want > 0) { s.failed++; return false; }
        if (n == 0 && room_for(1) == 0) { s.failed++; return false; }
        h.offset = offset;
        h.len = n;
        h.hcrc = hdr_crc(&h);
        ws_begin((uint32_t)s.head * s.ss + s.head_pos);
        ws_put(&h, sizeof(h));
        ws_pad();
        uint32_t crc = 0xFFFFFFFFu;
        for (uint32_t done = 0; done < n;) {
            uint8_t piece[64];
            uint32_t k = n - done < sizeof(piece) ? n - done : (uint32_t)sizeof(piece);
            source_read(src, piece, k);
            crc = le_crc32_update(crc, piece, k);
            ws_put(piece, k);
            done += k;
        }
        if (n == 0) { uint8_t ff = 0xFF; ws_put(&ff, 1); }
        ws_pad();
        rec_tail_t t = { ~crc, TAIL_MAGIC };
        ws_put(&t, sizeof(t));
        bool ok = ws_end();
        s.head_pos += extent(n);
        if (!ok) { s.head_pos = s.ss; s.failed++; return false; }
        offset += n;
    } while (offset < total);
    set_live(&h);
    s.saves++;
    return true;
}

/* ========================================================================== */
/* Restores                                                                   */
/* ========================================================================== */

typedef struct {
    const live_t* e;
    uint32_t      want;   /* offset of the piece wanted */
    bool          found;
    uint32_t      sector, pos, len;
} find_t;

static void find_piece(uint32_t sector, uint32_t pos, const rec_hdr_t* h, void* ctx)
{
    find_t* f = (find_t*)ctx;
    if (f->found || h->kind != f->e->kind || h->sub != f->e->sub || h->ident != f->e->ident ||
        h->seq != f->e->seq || h->offset != f->want || !payload_valid(sector, pos, h)) return;
    f->found = true; f->sector = sector; f->pos = pos; f->len = h->len;
}

typedef void (*sink_fn)(void* ctx, const uint8_t* data, uint32_t n);

/** Reads a whole value into @p sink, in order. With no sink, only checks that all pieces are there. */
static bool read_value(const live_t* e, sink_fn sink, void* ctx)
{
    for (uint32_t off = 0; off < e->total || (off == 0 && e->total == 0);) {
        find_t f = { e, off, false, 0, 0, 0 };
        for (uint32_t i = 0; i < s.count && !f.found; i++) {
            if (s.sec[i].state == S_USED) scan_sector(i, find_piece, &f);
        }
        if (!f.found) return false;
        if (sink) {
            uint32_t base = f.sector * s.ss + f.pos + s.rh;
            for (uint32_t done = 0; done < f.len;) {
                uint32_t n = f.len - done < BUF_BYTES ? f.len - done : BUF_BYTES;
                if (!dev_read(base + done, s_copy, n)) return false;
                sink(ctx, s_copy, n);
                done += n;
            }
        }
        if (e->total == 0) break;
        off += f.len;
    }
    return true;
}

typedef struct { uint8_t* dst; uint32_t left; } mem_sink_t;

typedef struct { uint16_t r, i; uint8_t val[8], len, pos; } regs_sink_t;

static void to_registers(void* ctx, const uint8_t* data, uint32_t n)
{
    regs_sink_t* rs = (regs_sink_t*)ctx;
    for (uint32_t b = 0; b < n; b++) {
        while (rs->r < s.range_count && rs->i >= range_at(rs->r).count) { rs->r++; rs->i = 0; }
        if (rs->r >= s.range_count) return;
        uint16_t addr = (uint16_t)(range_at(rs->r).start_addr + rs->i);
        rs->val[rs->pos++] = data[b];
        if (rs->pos == value_size(addr)) { set_value(addr, rs->val); rs->pos = 0; rs->i++; }
    }
}

/* ========================================================================== */
/* The program                                                                */
/* ========================================================================== */

static uint32_t regs_crc_now(void)
{
    source_t src;
    memset(&src, 0, sizeof(src));
    src.regs = true;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t done = 0; done < s.regs_bytes;) {
        uint8_t piece[64];
        uint32_t k = s.regs_bytes - done < sizeof(piece) ? s.regs_bytes - done : (uint32_t)sizeof(piece);
        source_read(&src, piece, k);
        crc = le_crc32_update(crc, piece, k);
        done += k;
    }
    return ~crc;
}

static bool restore_regs(void)
{
    if (!s.vm || s.regs_bytes == 0) return false;
    const live_t* e = find_live(K_REGS, 0, s.regs_ident);
    if (!e || e->total != s.regs_bytes || !read_value(e, NULL, NULL)) return false;
    regs_sink_t rs;
    memset(&rs, 0, sizeof(rs));
    return read_value(e, to_registers, &rs);
}



/** Fills two buffers, one after the other, from one value. */
static void to_two(void* ctx, const uint8_t* data, uint32_t n)
{
    mem_sink_t* parts = (mem_sink_t*)ctx;
    for (int i = 0; i < 2 && n > 0; i++) {
        uint32_t k = n < parts[i].left ? n : parts[i].left;
        memcpy(parts[i].dst, data, k);
        parts[i].dst += k; parts[i].left -= k;
        data += k; n -= k;
    }
}

#if LE_ENABLE_EVENT_REC
static uint32_t ser_bytes(void)
{
    if (!s.vm || s.vm->ser.capacity == 0 || !s.vm->ser.events) return 0;
    return (uint32_t)sizeof(ser_meta_t) + (uint32_t)s.vm->ser.capacity * (uint32_t)sizeof(le_ser_event_t);
}

static uint32_t rec_bytes(uint8_t level, bool full)
{
    if (!s.vm || level >= s.vm->event_rec.active_levels) return 0;
    return (uint32_t)sizeof(rec_meta_t) + (full ? s.vm->event_rec.levels[level].buffer_bytes : 0u);
}

static bool save_ser(bool may_clean)
{
    le_ser_t* ser = &s.vm->ser;
    ser_meta_t m = { ser->last_id, ser->cleared_id, ser->capacity, ser->channel_count };
    source_t src;
    memset(&src, 0, sizeof(src));
    src.span[0] = (const uint8_t*)&m; src.span_len[0] = sizeof(m);
    src.span[1] = (const uint8_t*)ser->events;
    src.span_len[1] = (uint32_t)ser->capacity * (uint32_t)sizeof(le_ser_event_t);
    if (!save_value(K_SER, 0, s.ser_ident, ser_bytes(), &src, may_clean, false)) return false;
    s.ser_last_id = m.last_id;
    s.ser_cleared = m.cleared_id;
    s.ser_waiting = false;
    return true;
}

static void restore_ser(void)
{
    le_ser_t* ser = &s.vm->ser;
    uint32_t ring = (uint32_t)ser->capacity * (uint32_t)sizeof(le_ser_event_t);
    const live_t* e = find_live(K_SER, 0, 0);
    if (!e || ser_bytes() == 0 || e->ident != s.ser_ident || e->total != ser_bytes() || !read_value(e, NULL, NULL)) return;
    ser_meta_t m;
    mem_sink_t parts[2] = { { (uint8_t*)&m, sizeof(m) }, { (uint8_t*)ser->events, ring } };
    if (!read_value(e, to_two, parts) || m.capacity != ser->capacity || m.cleared_id > m.last_id) {
        memset(ser->events, 0, ring);
        return;
    }
    /* Only changes in their own place can be read: the list starts after the newest one that isn't */
    uint32_t first_ok = m.last_id + 1u;
    uint32_t oldest = (m.last_id - m.cleared_id < ser->capacity) ? m.cleared_id + 1u : m.last_id - ser->capacity + 1u;
    for (uint32_t id = m.last_id; id >= oldest && id > 0; id--) {
        if (ser->events[(id - 1u) % ser->capacity].sequence_id != id) break;
        first_ok = id;
    }
    ser->last_id = m.last_id;
    ser->next_id = m.last_id;
    ser->cleared_id = first_ok - 1u;
}

static bool save_rec(uint8_t level, bool may_clean)
{
    le_event_rec_level_t* lvl = &s.vm->event_rec.levels[level];
    bool full = lvl->state.completed != 0;
    rec_meta_t m;
    memset(&m, 0, sizeof(m));
    m.state = lvl->state;
    m.record_id = lvl->record_id;
    m.trigger_seen = lvl->trigger_seen;
    source_t src;
    memset(&src, 0, sizeof(src));
    src.span[0] = (const uint8_t*)&m; src.span_len[0] = sizeof(m);
    src.span[1] = lvl->sample_buffer; src.span_len[1] = full ? lvl->buffer_bytes : 0u;
    if (!save_value(K_REC, level, s.rec_ident, rec_bytes(level, full), &src, may_clean, false)) return false;
    s.rec_done[level] = full ? 1 : 0;
    s.rec_id[level] = lvl->record_id;
    return true;
}

static void restore_rec(void)
{
    le_event_rec_t* rec = &s.vm->event_rec;
    for (uint8_t i = 0; i < rec->active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) {
        le_event_rec_level_t* lvl = &rec->levels[i];
        const live_t* e = find_live(K_REC, i, 0);
        if (!e || e->ident != s.rec_ident || e->total != rec_bytes(i, true) || !read_value(e, NULL, NULL)) continue;
        rec_meta_t m;
        mem_sink_t parts[2] = { { (uint8_t*)&m, sizeof(m) }, { lvl->sample_buffer, lvl->buffer_bytes } };
        if (!read_value(e, to_two, parts) || !m.state.completed) continue;
        lvl->state = m.state;
        lvl->record_id = m.record_id;
        lvl->trigger_seen = m.trigger_seen;
        if (m.record_id > rec->last_record_id) rec->last_record_id = m.record_id;
    }
}
#else
static uint32_t ser_bytes(void) { return 0; }
static uint32_t rec_bytes(uint8_t level, bool full) { (void)level; (void)full; return 0; }
#endif

/** What fits: retained values first, then the list of changes, then the event records. */
/** The one rule for what is kept: le_nvram_plan and the board both use it. @p used is room that
 *  other programs' retained values already take. */
static void plan_with(uint32_t room, uint32_t used, uint32_t ss, uint32_t w, uint32_t values,
                      uint32_t changes_bytes, const uint32_t* recs, uint8_t levels, le_nvram_plan_t* out)
{
    memset(out, 0, sizeof(*out));
    out->room = room;
    out->values_need = values ? 2u * le_nvram_save_cost(values, ss, w) : 0u;
    out->changes_need = changes_bytes ? 2u * le_nvram_save_cost(changes_bytes, ss, w) : 0u;
    for (uint8_t i = 0; i < levels; i++) out->records_need += le_nvram_save_cost(recs[i], ss, w);
    if (out->values_need && used + out->values_need <= room) { out->keeps_values = true; used += out->values_need; }
    if (out->changes_need && used + out->changes_need <= room) { out->keeps_changes = true; used += out->changes_need; }
    if (out->records_need && used + out->records_need <= room) out->keeps_records = true;
}

static void choose_kept(void)
{
    s.keep_regs = s.keep_ser = s.keep_rec = false;
    if (s.kind == LE_NVRAM_NONE || !s.vm) return;
    uint32_t used = 0;
    for (int i = 0; i < LIVE_MAX; i++) {
        const live_t* e = &s.live[i];
        if (e->used && e->kind == K_REGS && e->ident != s.regs_ident) used += cost(e->total);
    }
    uint32_t recs[LEVELS];
    uint8_t levels = 0;
#if LE_ENABLE_EVENT_REC
    for (uint8_t i = 0; i < s.vm->event_rec.active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) recs[levels++] = rec_bytes(i, true);
#endif
    le_nvram_plan_t p;
    plan_with((s.count - 2u) * (s.ss - s.hs), used, s.ss, s.w, s.regs_bytes, ser_bytes(), recs, levels, &p);
    s.keep_regs = p.keeps_values;
    s.keep_ser = p.keeps_changes;
    s.keep_rec = p.keeps_records;
}

bool le_nvram_plan(uint32_t region_bytes, uint32_t sector_size, uint32_t write_size,
                   uint32_t values_bytes, uint32_t changes, const uint32_t* record_bytes, uint8_t levels,
                   le_nvram_plan_t* out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    uint32_t w = write_size ? write_size : 1u;
    uint32_t ss = sector_size;
    if (ss == 0) { /* as start() picks it for RAM and bytes */
        ss = 256u;
        while (region_bytes / ss > 16u && ss < 4096u) ss *= 2u;
    }
    uint32_t count = region_bytes / ss;
    if (count < 3u || count > LE_NVRAM_MAX_SECTORS || le_nvram_save_cost(0, ss, w) == 0xFFFFFFFFu) return false;
    uint32_t recs[LEVELS];
    uint8_t n = 0;
#if LE_ENABLE_EVENT_REC
    for (uint8_t i = 0; i < levels && i < LEVELS && record_bytes; i++) recs[n++] = (uint32_t)sizeof(rec_meta_t) + record_bytes[i];
    uint32_t ser = changes ? (uint32_t)sizeof(ser_meta_t) + changes * (uint32_t)sizeof(le_ser_event_t) : 0u;
#else
    uint32_t ser = 0;
    (void)changes; (void)record_bytes; (void)levels;
#endif
    plan_with((count - 2u) * (ss - ru(sizeof(sec_hdr_t), w)), 0, ss, w, values_bytes, ser, recs, n, out);
    return true;
}

/** Takes the values as they are now as the saved ones, so that only later changes are saved. */
static void take_baseline(void)
{
    if (s.regs_bytes > 0) s.regs_crc = regs_crc_now();
#if LE_ENABLE_EVENT_REC
    s.ser_last_id = s.vm->ser.last_id;
    s.ser_cleared = s.vm->ser.cleared_id;
    s.ser_waiting = false;
    for (uint8_t i = 0; i < LE_EVENT_REC_MAX_LEVELS; i++) {
        s.rec_done[i] = (i < s.vm->event_rec.active_levels) ? s.vm->event_rec.levels[i].state.completed : 0;
        s.rec_id[i] = (i < s.vm->event_rec.active_levels) ? s.vm->event_rec.levels[i].record_id : 0;
    }
#endif
}

le_status_t le_nvram_check_desc(const uint8_t* nvmd, uint32_t len)
{
    if (!nvmd || len < sizeof(le_nvram_desc_t)) return LE_ERR_INVALID_HEADER;
    le_nvram_desc_t d;
    memcpy(&d, nvmd, sizeof(d));
    if ((uint32_t)d.range_count * sizeof(le_nvram_range_t) > len - sizeof(d)) return LE_ERR_INVALID_HEADER;
    uint32_t bytes = 0;
    for (uint16_t r = 0; r < d.range_count; r++) {
        le_nvram_range_t rng;
        memcpy(&rng, nvmd + sizeof(d) + r * sizeof(rng), sizeof(rng));
        if ((uint32_t)rng.start_addr + rng.count > 0x10000u ||
            ((rng.start_addr + rng.count - (rng.count ? 1u : 0u)) & LE_ADDR_REGION_MASK) != (rng.start_addr & LE_ADDR_REGION_MASK)) {
            return LE_ERR_INVALID_HEADER;
        }
        bytes += (uint32_t)rng.count * value_size(rng.start_addr);
    }
    return bytes == d.payload_bytes ? LE_OK : LE_ERR_INVALID_HEADER;
}

void le_nvram_program_loaded(struct le_vm_s* vm, const uint8_t* nvmd, uint32_t nvmd_len,
                             uint32_t ser_ident, uint32_t rec_ident)
{
    s.vm = vm;
    s.ranges = NULL;
    s.range_count = 0;
    s.regs_ident = 0;
    s.regs_bytes = 0;
    s.ser_ident = ser_ident;
    s.rec_ident = rec_ident;
    s.regs_time_set = false;
    if (!vm) { s.keep_regs = s.keep_ser = s.keep_rec = false; return; }
    if (nvmd && le_nvram_check_desc(nvmd, nvmd_len) == LE_OK) {
        le_nvram_desc_t d;
        memcpy(&d, nvmd, sizeof(d));
        s.ranges = nvmd + sizeof(d);
        s.range_count = d.range_count;
        s.regs_ident = d.ident;
        s.regs_bytes = d.payload_bytes;
    }
    if (s.kind != LE_NVRAM_NONE) {
        choose_kept();
        restore_regs();
#if LE_ENABLE_EVENT_REC
        restore_ser();
        restore_rec();
#endif
    }
    take_baseline();
}

void le_nvram_restore_values(struct le_vm_s* vm)
{
    if (!vm || vm != s.vm || s.kind == LE_NVRAM_NONE) return;
    restore_regs();
    take_baseline();
}

/** Saves what changed. @p all ignores the policy, @p may_clean allows erases. */
static bool save_changes(uint32_t now_ms, bool all, bool may_clean)
{
    bool ok = true;
    if (s.kind == LE_NVRAM_NONE || !s.vm) return true;

    /* Retained values: not while stopped, when the program may be in the middle of a new upload */
    if (s.keep_regs && s.vm->running) {
        if (!s.regs_time_set) { s.regs_time_set = true; s.regs_saved_ms = now_ms - s.pol.regs_min_ms; }
        if ((all || now_ms - s.regs_saved_ms >= s.pol.regs_min_ms) && regs_crc_now() != s.regs_crc) {
            if (save_regs(may_clean)) s.regs_saved_ms = now_ms; else ok = false;
        }
    }
#if LE_ENABLE_EVENT_REC
    if (s.keep_ser) {
        const le_ser_t* ser = &s.vm->ser;
        if (ser->last_id != s.ser_last_id || ser->cleared_id != s.ser_cleared) {
            if (!s.ser_waiting) { s.ser_waiting = true; s.ser_since_ms = now_ms; }
            bool half_full = ser->last_id - s.ser_last_id >= (uint32_t)(ser->capacity / 2u + 1u);
            if (all || half_full || now_ms - s.ser_since_ms >= s.pol.ser_max_ms) {
                if (!save_ser(may_clean)) ok = false;
            }
        }
    }
    if (s.keep_rec) {
        const le_event_rec_t* rec = &s.vm->event_rec;
        for (uint8_t i = 0; i < rec->active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) {
            const le_event_rec_level_t* lvl = &rec->levels[i];
            bool done = lvl->state.completed != 0;
            if (done ? (!s.rec_done[i] || lvl->record_id != s.rec_id[i]) : s.rec_done[i]) {
                if (!save_rec(i, may_clean)) ok = false;
            }
        }
    }
#endif
    return ok;
}

static bool save_regs(bool may_clean)
{
    source_t src;
    memset(&src, 0, sizeof(src));
    src.regs = true;
    uint32_t crc = regs_crc_now();
    if (!save_value(K_REGS, 0, s.regs_ident, s.regs_bytes, &src, may_clean, true)) return false;
    s.regs_crc = crc;
    return true;
}

static uint32_t s_now_ms;

void le_nvram_service(uint32_t now_ms)
{
    s_now_ms = now_ms;
    if (s.kind == LE_NVRAM_NONE) return;
    /* An erase in the background: leave the flash alone, unless everything must be saved now */
    if (!erase_done(s.power_fail)) return;
    if (s.power_fail) {
        save_changes(now_ms, true, false);
        return;
    }
    bool bg = background();
    s.want_room = 0;
    save_changes(now_ms, false, !bg);
    /* Keep room for a power failure, erased already, with one erase at most per call. In the
     * background, also make the room that a save waits for, but give up after clearing every
     * sector once: then it can't fit, and counts as failed. */
    uint32_t target = reserve() + (s.ss - s.hs);
    if (s.want_room > target) target = s.want_room;
    if (free_bytes() < target) {
        if (s.want_room) s.want_cleans++;
        clean_one(bg);
    }
    if (!s.want_room) s.want_cleans = 0;
}

void le_nvram_power_fail(void)
{
    s.power_fail = true;
}

bool le_nvram_save_now(void)
{
    if (s.kind == LE_NVRAM_NONE) return false;
    return save_changes(s_now_ms, true, !s.power_fail);
}

void le_nvram_save_values(struct le_vm_s* vm)
{
    if (!vm || vm != s.vm || !s.keep_regs || !vm->running || regs_crc_now() == s.regs_crc) return;
    if (save_regs(!s.power_fail)) s.regs_saved_ms = s_now_ms;
}

void le_nvram_set_policy(const le_nvram_policy_t* policy)
{
    bool flash = (s.kind == LE_NVRAM_FLASH);
    s.pol.regs_min_ms = (policy && policy->regs_min_ms) ? policy->regs_min_ms : (flash ? 1000u : 0u);
    s.pol.ser_max_ms = (policy && policy->ser_max_ms) ? policy->ser_max_ms : (flash ? 10000u : 0u);
}

/* ========================================================================== */
/* Start                                                                      */
/* ========================================================================== */

static void mount(void)
{
    uint32_t known_max = 0;
    s.head = -1;
    s.head_pos = 0;
    s.sector_seq = 0;
    s.save_seq = 0;
    memset(s.live, 0, sizeof(s.live));
    for (uint32_t i = 0; i < s.count; i++) {
        sec_hdr_t h;
        s.sec[i].seq = 0;
        s.sec[i].erases = 0;
        if (dev_read(i * s.ss, &h, sizeof(h)) && h.magic == SEC_MAGIC &&
            h.hcrc == le_crc32((const uint8_t*)&h, offsetof(sec_hdr_t, hcrc)) && h.seq != 0) {
            s.sec[i].state = S_USED;
            s.sec[i].seq = h.seq;
            s.sec[i].erases = h.erases;
            if (h.erases > known_max) known_max = h.erases;
            if (h.seq > s.sector_seq) s.sector_seq = h.seq;
            if (s.head < 0 || h.seq > s.sec[s.head].seq) s.head = (int32_t)i;
        } else {
            s.sec[i].state = sector_blank(i) ? S_ERASED : S_BAD;
        }
    }
    /* A sector without a header, that isn't erased either, lost its erase to a power cut */
    for (uint32_t i = 0; i < s.count; i++) {
        if (s.sec[i].state != S_USED) s.sec[i].erases = known_max;
        if (s.sec[i].state == S_BAD) {
            s.sec[i].erases = known_max;
            dev_erase(i);
            s.erases--; /* not counted: it was due before the start */
        }
    }
    for (uint32_t i = 0; i < s.count; i++) {
        if (s.sec[i].state != S_USED) continue;
        uint32_t end = scan_sector(i, mount_record, NULL);
        if ((int32_t)i == s.head) s.head_pos = end;
    }
}

static bool start(uint8_t kind, const le_nvram_device_t* dev, uint8_t* ram, uint32_t size)
{
    memset(&s, 0, sizeof(s));
    s.kind = LE_NVRAM_NONE;
    s.head = -1;
    s.erasing = -1;
    uint32_t ss, w = 1;
    if (kind == LE_NVRAM_FLASH) {
        if (!dev || !dev->read || !dev->write || !dev->erase) return false;
        ss = dev->sector_size;
        w = dev->write_size ? dev->write_size : 1u;
        if (w > LE_NVRAM_MAX_WRITE_SIZE || (w & (w - 1u)) != 0 || ss == 0 || ss % w != 0 || dev->size % ss != 0) return false;
    } else {
        ss = (dev && dev->sector_size) ? dev->sector_size : 256u;
        if (!(dev && dev->sector_size)) {
            while (size / ss > 16u && ss < 4096u) ss *= 2u;
        }
    }
    uint32_t count = size / ss;
    if (count < 3u || count > LE_NVRAM_MAX_SECTORS) return false;
    if (le_nvram_save_cost(0, ss, w) == 0xFFFFFFFFu) return false;
    if (dev) s.dev = *dev;
    s.ram = ram;
    s.kind = kind;
    s.ss = ss;
    s.count = count;
    s.w = w;
    s.rated = (dev && dev->rated_erases) ? dev->rated_erases : LE_NVRAM_MAX_ERASE_CYCLES;
    s.hs = ru(sizeof(sec_hdr_t), w);
    s.rh = ru(sizeof(rec_hdr_t), w);
    s.rt = ru(sizeof(rec_tail_t), w);
    le_nvram_set_policy(NULL);
    mount();
    return true;
}

bool le_nvram_init_ram(void* buf, uint32_t size)
{
    if (!buf || size < 1024u) return false;
    return start(LE_NVRAM_RAM, NULL, (uint8_t*)buf, size);
}

bool le_nvram_init_bytes(const le_nvram_device_t* dev)
{
    if (!dev || !dev->read || !dev->write) return false;
    return start(LE_NVRAM_BYTES, dev, NULL, dev->size);
}

bool le_nvram_init_flash(const le_nvram_device_t* dev)
{
    if (!dev) return false;
    return start(LE_NVRAM_FLASH, dev, NULL, dev->size);
}

void le_nvram_deinit(void)
{
    memset(&s, 0, sizeof(s));
    s.head = -1;
    s.erasing = -1;
}

bool le_nvram_format(void)
{
    if (s.kind == LE_NVRAM_NONE) return false;
    bool ok = true;
    for (uint32_t i = 0; i < s.count; i++) {
        if (!sector_blank(i) && !dev_erase(i)) ok = false;
    }
    mount();
    if (s.vm) { choose_kept(); take_baseline(); }
    return ok;
}

bool le_nvram_get_stats(le_nvram_stats_t* out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    out->kind = s.kind;
    if (s.kind == LE_NVRAM_NONE) return false;
    out->keeps_regs = s.keep_regs;
    out->keeps_ser = s.keep_ser;
    out->keeps_records = s.keep_rec;
    out->size = s.ss * s.count;
    out->sector_size = s.ss;
    out->sector_count = s.count;
    for (int i = 0; i < LIVE_MAX; i++) if (s.live[i].used) out->live_bytes += s.live[i].total;
    out->free_bytes = free_bytes();
    out->saves = s.saves;
    out->failed_saves = s.failed;
    out->erases = s.erases;
    out->erasing = s.erasing >= 0;
    out->erase_waits = s.erase_waits;
    out->min_erase_count = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < s.count; i++) {
        if (s.sec[i].erases < out->min_erase_count) out->min_erase_count = s.sec[i].erases;
    }
    out->max_erase_count = max_erases();
    out->rated_erases = s.rated;
    out->wear_pct = s.rated ? 100.0f * (float)out->max_erase_count / (float)s.rated : 0.0f;
    return true;
}
