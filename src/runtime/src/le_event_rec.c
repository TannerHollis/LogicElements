/**
 * @file le_event_rec.c
 * @brief Implementation of Multi-Level Event Recorder (Oscillography).
 */

#include "le_event_rec.h"
#include <string.h>

static uint16_t le_event_rec_addr_size(uint16_t addr)
{
    uint16_t region = addr & LE_ADDR_REGION_MASK;
    switch (region) {
        case LE_REGION_DIN:
        case LE_REGION_DOUT:
        case LE_REGION_BOOL_REG:
        case LE_REGION_BOOL_REG_EXT:
            return 1;
        case LE_REGION_FLOAT:
        case LE_REGION_FLOAT_EXT:
        case LE_REGION_INT_REG:
        case LE_REGION_INT_REG_EXT:
        case LE_REGION_AIN:
        case LE_REGION_AOUT:
            return 4;
#if LE_ENABLE_COMPLEX
        case LE_REGION_CMPLX:
            return 8;
#endif
        default:
            return 4;
    }
}

uint32_t le_event_rec_calc_level_bytes(const le_event_level_cfg_t* lvl)
{
    if (!lvl || !lvl->enabled || lvl->capacity == 0) return 0;
    uint32_t row_size = 8; /* 8-byte timestamp_us */
    for (uint16_t c = 0; c < lvl->channel_count; c++) {
        row_size += (uint32_t)le_event_rec_addr_size(lvl->channels[c]);
    }
    return (uint32_t)lvl->capacity * row_size;
}

static void le_event_rec_pack_sample(uint8_t* dst, const le_event_level_cfg_t* cfg, const le_process_image_t* img, uint64_t now_us)
{
    memcpy(dst, &now_us, sizeof(now_us));
    uint32_t offset = 8;
    for (uint16_t c = 0; c < cfg->channel_count; c++) {
        uint16_t addr = cfg->channels[c];
        uint16_t region = addr & LE_ADDR_REGION_MASK;
        if (region == LE_REGION_DIN || region == LE_REGION_DOUT ||
            region == LE_REGION_BOOL_REG || region == LE_REGION_BOOL_REG_EXT) {
            uint8_t b = le_process_image_get_bool(img, addr) ? 1 : 0;
            dst[offset] = b;
            offset += 1;
        } else if (region == LE_REGION_INT_REG || region == LE_REGION_INT_REG_EXT) {
            int32_t v = le_process_image_get_int(img, addr);
            memcpy(dst + offset, &v, 4);
            offset += 4;
        }
#if LE_ENABLE_COMPLEX
        else if (region == LE_REGION_CMPLX) {
            le_complex_t cplx = le_process_image_get_complex(img, addr);
            memcpy(dst + offset, &cplx, 8);
            offset += 8;
        }
#endif
        else {
            float f = le_process_image_get_float(img, addr);
            memcpy(dst + offset, &f, 4);
            offset += 4;
        }
    }
}

void le_event_rec_init(le_event_rec_t* rec, const le_event_rec_cfg_t* cfg,
                       uint8_t* ram_pool, size_t pool_size, uint32_t nv_offset)
{
    if (!rec) return;
    memset(rec, 0, sizeof(*rec));

    if (!cfg || cfg->active_levels == 0) return;

    rec->active_levels = (cfg->active_levels < LE_EVENT_REC_MAX_LEVELS) ? cfg->active_levels : LE_EVENT_REC_MAX_LEVELS;
    if (nv_offset != LE_EVENT_REC_NO_NVRAM) {
        rec->nv_offset = nv_offset ? nv_offset : le_nvram_get_event_rec_offset();
    }

    size_t pool_used = 0;
    for (uint8_t i = 0; i < cfg->active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) {
        rec->levels[i].cfg = cfg->levels[i];
        if (rec->levels[i].cfg.rate_div == 0) rec->levels[i].cfg.rate_div = 1;
        if (rec->levels[i].cfg.level_id == 0) rec->levels[i].cfg.level_id = (uint8_t)(i + 1);
        if (rec->levels[i].cfg.trigger_edge == 0) {
            rec->levels[i].cfg.trigger_address = cfg->trigger_address;
            rec->levels[i].cfg.trigger_edge = cfg->trigger_edge ? cfg->trigger_edge : (uint8_t)LE_SER_EDGE_RISING;
        }
        uint32_t row_size = 8;
        for (uint16_t c = 0; c < rec->levels[i].cfg.channel_count; c++) {
            row_size += (uint32_t)le_event_rec_addr_size(rec->levels[i].cfg.channels[c]);
        }
        rec->levels[i].cfg.sample_size = (uint16_t)row_size;

        uint32_t needed = (uint32_t)rec->levels[i].cfg.capacity * row_size;
        rec->levels[i].buffer_bytes = needed;

        if (ram_pool && (pool_used + needed <= pool_size)) {
            rec->levels[i].sample_buffer = ram_pool + pool_used;
            memset(rec->levels[i].sample_buffer, 0, needed);
            pool_used += needed;
        } else {
            rec->levels[i].sample_buffer = NULL;
        }
    }

    if (rec->nv_offset > 0) {
        le_event_rec_restore_nvram(rec);
    }
}

bool le_event_rec_restore_nvram(le_event_rec_t* rec)
{
    if (!rec || rec->nv_offset == 0) return false;

    le_event_rec_nv_header_t hdr;
    if (!le_nvram_read(rec->nv_offset, &hdr, sizeof(hdr))) {
        return false;
    }
    if (hdr.magic != LE_EVENT_REC_MAGIC) {
        return false;
    }

    uint32_t buf_offs = rec->nv_offset + (uint32_t)sizeof(le_event_rec_nv_header_t);
    for (uint8_t i = 0; i < rec->active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) {
        rec->levels[i].state = hdr.levels[i];
        if (rec->levels[i].sample_buffer && rec->levels[i].buffer_bytes > 0) {
            le_nvram_read(buf_offs, rec->levels[i].sample_buffer, rec->levels[i].buffer_bytes);
        }
        buf_offs += rec->levels[i].buffer_bytes;
    }
    rec->is_dirty = false;
    return true;
}

bool le_event_rec_flush_nvram(le_event_rec_t* rec)
{
    if (!rec || rec->nv_offset == 0) return false;

    le_event_rec_nv_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = LE_EVENT_REC_MAGIC;
    hdr.active_levels = rec->active_levels;
    for (uint8_t i = 0; i < rec->active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) {
        hdr.levels[i] = rec->levels[i].state;
    }

    if (!le_nvram_write(rec->nv_offset, &hdr, sizeof(hdr))) {
        return false;
    }

    uint32_t buf_offs = rec->nv_offset + (uint32_t)sizeof(le_event_rec_nv_header_t);
    for (uint8_t i = 0; i < rec->active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) {
        if (rec->levels[i].sample_buffer && rec->levels[i].buffer_bytes > 0) {
            le_nvram_write(buf_offs, rec->levels[i].sample_buffer, rec->levels[i].buffer_bytes);
        }
        buf_offs += rec->levels[i].buffer_bytes;
    }
    rec->is_dirty = false;
    return true;
}

/** Samples taken from the trigger on. */
static uint16_t le_event_rec_post_samples(const le_event_level_cfg_t* cfg)
{
    return (cfg->capacity > cfg->pre_trigger) ? (uint16_t)(cfg->capacity - cfg->pre_trigger) : 1u;
}

/* The scan may run in an interrupt or on another core while the record is read in the main loop.
 * `completed` says which of the two owns the level, so everything else must be written before it
 * changes, and read after it was checked. */
#if defined(__GNUC__) || defined(__clang__)
#define LE_EVENT_REC_BARRIER() __sync_synchronize()
#elif defined(_MSC_VER)
#include <intrin.h>
#define LE_EVENT_REC_BARRIER() _ReadWriteBarrier()
#else
#define LE_EVENT_REC_BARRIER() ((void)0)
#endif

static void le_event_rec_set_completed(le_event_rec_level_t* lvl, uint8_t value)
{
    LE_EVENT_REC_BARRIER();
    *(volatile uint8_t*)&lvl->state.completed = value;
    LE_EVENT_REC_BARRIER();
}

static bool le_event_rec_is_complete(const le_event_rec_level_t* lvl)
{
    bool complete = *(const volatile uint8_t*)&lvl->state.completed != 0;
    LE_EVENT_REC_BARRIER();
    return complete;
}

/** Follows the trigger signal. The first scan only notes its state, so a signal that is already on doesn't trigger. */
static bool le_event_rec_trigger_fired(le_event_rec_level_t* lvl, const le_process_image_t* img)
{
    bool now = le_process_image_get_bool(img, lvl->cfg.trigger_address);
    bool before = (lvl->trigger_prev != 0);
    bool seen = (lvl->trigger_seen != 0);
    lvl->trigger_prev = now ? 1 : 0;
    lvl->trigger_seen = 1;
    if (!seen || now == before) return false;
    return (lvl->cfg.trigger_edge & (now ? LE_SER_EDGE_RISING : LE_SER_EDGE_FALLING)) != 0;
}

void le_event_rec_scan(le_event_rec_t* rec, const le_process_image_t* img, uint32_t scan_seq, uint64_t now_us)
{
    if (!rec || !img || rec->active_levels == 0) return;

    for (uint8_t i = 0; i < rec->active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) {
        le_event_rec_level_t* lvl = &rec->levels[i];
        if (!lvl->cfg.enabled || !lvl->sample_buffer || lvl->cfg.capacity == 0) continue;

        bool trig_fired = le_event_rec_trigger_fired(lvl, img);
        if (le_event_rec_is_complete(lvl)) continue;

        if (trig_fired && !lvl->state.triggered) {
            lvl->state.triggered = 1;
            lvl->state.trigger_seq = scan_seq;
            lvl->state.trigger_time_us = now_us;
            lvl->state.post_remaining = le_event_rec_post_samples(&lvl->cfg);
            rec->is_dirty = true;
            rec->last_activity_time_us = now_us;
        }

        if ((scan_seq % lvl->cfg.rate_div) == 0) {
            uint32_t row_bytes = lvl->cfg.sample_size;
            uint32_t row_offset = lvl->state.write_index * row_bytes;
            if (row_offset + row_bytes <= lvl->buffer_bytes) {
                le_event_rec_pack_sample(lvl->sample_buffer + row_offset, &lvl->cfg, img, now_us);
            }

            lvl->state.write_index = (lvl->state.write_index + 1) % lvl->cfg.capacity;
            if (lvl->state.sample_count < lvl->cfg.capacity) {
                lvl->state.sample_count++;
            }

            if (lvl->state.triggered) {
                if (lvl->state.post_remaining > 0) {
                    lvl->state.post_remaining--;
                    if (lvl->state.post_remaining == 0) {
                        lvl->record_id = ++rec->last_record_id;
                        le_event_rec_set_completed(lvl, 1); /* last: the record can be read from here on */
                        rec->is_dirty = true;
                        if (rec->nv_offset > 0) {
                            le_event_rec_flush_nvram(rec);
                        }
                    }
                }
            }
        }
    }
}

bool le_event_rec_is_capturing(const le_event_rec_t* rec)
{
    if (!rec) return false;
    for (uint8_t i = 0; i < rec->active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) {
        if (rec->levels[i].state.triggered && !rec->levels[i].state.completed) {
            return true;
        }
    }
    return false;
}

void le_event_rec_arm(le_event_rec_t* rec)
{
    if (!rec) return;
    for (uint8_t i = 0; i < rec->active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) {
        rec->levels[i].state.triggered = 0;
        rec->levels[i].state.completed = 0;
        rec->levels[i].state.post_remaining = 0;
        rec->levels[i].state.write_index = 0;
        rec->levels[i].state.sample_count = 0;
    }
    rec->is_dirty = true;
    if (rec->nv_offset > 0) {
        le_event_rec_flush_nvram(rec);
    }
}

void le_event_rec_clear(le_event_rec_t* rec)
{
    if (!rec) return;
    uint32_t last_record_id = rec->last_record_id;
    memset(rec, 0, sizeof(*rec));
    rec->last_record_id = last_record_id;
}

void le_event_rec_restart(le_event_rec_t* rec)
{
    if (!rec) return;
    for (uint8_t i = 0; i < rec->active_levels; i++) {
        le_event_rec_level_t* lvl = &rec->levels[i];
        memset(&lvl->state, 0, sizeof(lvl->state));
        lvl->record_id = 0;
        lvl->trigger_seen = 0; /* a trigger that is on after the reset is no edge */
    }
    rec->is_dirty = false;
}

uint32_t le_event_rec_pool_bytes(const le_event_rec_cfg_t* cfg)
{
    uint32_t total = 0;
    if (!cfg) return 0;
    for (uint8_t i = 0; i < cfg->active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) {
        total += le_event_rec_calc_level_bytes(&cfg->levels[i]);
    }
    return total;
}

le_status_t le_event_rec_parse_chunk(const uint8_t* data, size_t len, le_event_rec_cfg_t* out_cfg)
{
    if (!data || !out_cfg) return LE_ERR_NULL_PTR;
    memset(out_cfg, 0, sizeof(*out_cfg));

    le_evrc_header_t hdr;
    if (len < sizeof(hdr)) return LE_ERR_INVALID_HEADER;
    memcpy(&hdr, data, sizeof(hdr));
    if (hdr.version != LE_EVRC_VERSION) return LE_ERR_INVALID_VERSION;
    if (hdr.level_count > LE_EVENT_REC_MAX_LEVELS) return LE_ERR_CAPACITY;

    size_t off = sizeof(hdr);
    for (uint8_t i = 0; i < hdr.level_count; i++) {
        le_evrc_level_t rec;
        if (len - off < sizeof(rec)) return LE_ERR_INVALID_HEADER;
        memcpy(&rec, data + off, sizeof(rec));
        off += sizeof(rec);

        if (rec.channel_count > LE_EVENT_REC_MAX_CHANNELS) return LE_ERR_CAPACITY;
        size_t channel_bytes = (size_t)rec.channel_count * sizeof(uint16_t);
        if (len - off < channel_bytes) return LE_ERR_INVALID_HEADER;
        if (rec.capacity == 0 || rec.channel_count == 0 || rec.rate_div == 0 ||
            rec.pre_trigger >= rec.capacity ||
            rec.trigger_edge < LE_SER_EDGE_RISING || rec.trigger_edge > LE_SER_EDGE_BOTH) {
            return LE_ERR_INVALID_HEADER;
        }

        le_event_level_cfg_t* lvl = &out_cfg->levels[i];
        lvl->enabled = true;
        lvl->level_id = rec.level_id;
        lvl->trigger_edge = rec.trigger_edge;
        lvl->trigger_address = rec.trigger_address;
        lvl->rate_div = rec.rate_div;
        lvl->capacity = rec.capacity;
        lvl->pre_trigger = rec.pre_trigger;
        lvl->channel_count = rec.channel_count;
        memcpy(lvl->channels, data + off, channel_bytes);
        off += channel_bytes;
    }
    out_cfg->active_levels = hdr.level_count;
    return LE_OK;
}

uint64_t le_event_rec_tick(le_event_rec_t* rec, uint32_t now_us)
{
    if (!rec) return 0;
    if (!rec->clock_started) {
        rec->clock_started = true;
        rec->clock_us = now_us;
    } else {
        uint32_t elapsed = now_us - rec->clock_low;
        if (elapsed < 0x80000000UL) rec->clock_us += elapsed; /* otherwise the host's clock went back */
    }
    rec->clock_low = now_us;
    return rec->clock_us;
}

uint64_t le_event_rec_now(const le_event_rec_t* rec)
{
    if (!rec) return 0;
    /* The scan interrupt may advance the clock between the two halves of the read */
    const volatile uint64_t* clock = &rec->clock_us;
    uint64_t now;
    do { now = *clock; } while (now != *clock);
    return now;
}

bool le_event_rec_get_status(const le_event_rec_t* rec, uint8_t index, le_event_rec_status_t* out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    out->version = LE_EVENT_REC_STATUS_VERSION;
    out->index = index;
    if (!rec) return false;
    out->level_count = rec->active_levels;
    out->board_time_us = le_event_rec_now(rec);

    if (index >= rec->active_levels) return false;
    const le_event_rec_level_t* lvl = &rec->levels[index];
    bool complete = le_event_rec_is_complete(lvl);

    out->level_id = lvl->cfg.level_id;
    if (!lvl->cfg.enabled || !lvl->sample_buffer) out->state = LE_EVENT_REC_OFF;
    else if (complete) out->state = LE_EVENT_REC_COMPLETE;
    else out->state = lvl->state.triggered ? LE_EVENT_REC_CAPTURING : LE_EVENT_REC_ARMED;

    out->trigger_edge = lvl->cfg.trigger_edge;
    out->trigger_address = lvl->cfg.trigger_address;
    out->rate_div = lvl->cfg.rate_div;
    out->capacity = lvl->cfg.capacity;
    out->pre_trigger = lvl->cfg.pre_trigger;
    out->sample_count = (uint16_t)lvl->state.sample_count;
    out->row_bytes = lvl->cfg.sample_size;
    out->channel_count = lvl->cfg.channel_count;
    memcpy(out->channels, lvl->cfg.channels, (size_t)lvl->cfg.channel_count * sizeof(uint16_t));
    if (complete) {
        uint32_t post = le_event_rec_post_samples(&lvl->cfg);
        out->trigger_row = (uint16_t)((lvl->state.sample_count > post) ? lvl->state.sample_count - post : 0);
        out->record_id = lvl->record_id;
        out->trigger_time_us = lvl->state.trigger_time_us;
    }
    return true;
}

int32_t le_event_rec_read(const le_event_rec_t* rec, uint8_t index, uint32_t record_id,
                          uint32_t offset, uint8_t* dst, uint32_t max_len)
{
    if (!rec || !dst || index >= rec->active_levels) return -1;
    const le_event_rec_level_t* lvl = &rec->levels[index];
    if (!lvl->sample_buffer || !le_event_rec_is_complete(lvl) || lvl->record_id != record_id) return -1;

    uint32_t total = lvl->state.sample_count * lvl->cfg.sample_size;
    if (offset >= total) return 0;
    uint32_t len = total - offset;
    if (len > max_len) len = max_len;

    /* Once the ring is full, the oldest row is the one that would be overwritten next */
    uint32_t oldest = (lvl->state.sample_count < lvl->cfg.capacity) ? 0 : lvl->state.write_index * lvl->cfg.sample_size;
    uint32_t start = oldest + offset;
    if (start >= lvl->buffer_bytes) start -= lvl->buffer_bytes;
    uint32_t first = lvl->buffer_bytes - start;
    if (first > len) first = len;
    memcpy(dst, lvl->sample_buffer + start, first);
    memcpy(dst + first, lvl->sample_buffer, len - first);
    return (int32_t)len;
}

bool le_event_rec_arm_level(le_event_rec_t* rec, uint8_t index)
{
    if (!rec || index >= rec->active_levels) return false;
    le_event_rec_level_t* lvl = &rec->levels[index];
    if (!le_event_rec_is_complete(lvl)) return true;

    lvl->record_id = 0;
    lvl->state.post_remaining = 0;
    lvl->state.write_index = 0;
    lvl->state.sample_count = 0;
    lvl->state.triggered = 0;
    le_event_rec_set_completed(lvl, 0); /* last: the scan owns the level from here on */
    return true;
}
