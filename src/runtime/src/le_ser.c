/**
 * @file le_ser.c
 * @brief Implementation of Sequence of Events Recorder (SER).
 */

#include "le_ser.h"
#include "le_binary.h"
#include <string.h>

/* The scan may run in an interrupt or on another core while the main loop reads the list */
#if defined(__GNUC__) || defined(__clang__)
#define LE_SER_BARRIER() __sync_synchronize()
#elif defined(_MSC_VER)
#include <intrin.h>
#define LE_SER_BARRIER() _ReadWriteBarrier()
#else
#define LE_SER_BARRIER() ((void)0)
#endif

le_status_t le_ser_parse_chunk(const uint8_t* data, size_t len, const le_ser_channel_t** out_channels,
                               uint16_t* out_count, uint16_t* out_capacity)
{
    if (!data || !out_channels || !out_count || !out_capacity) return LE_ERR_NULL_PTR;

    le_serc_header_t hdr;
    if (len < sizeof(hdr)) return LE_ERR_INVALID_HEADER;
    memcpy(&hdr, data, sizeof(hdr));
    if (hdr.version != LE_SERC_VERSION) return LE_ERR_INVALID_VERSION;
    if (hdr.channel_count > LE_SER_MAX_CHANNELS) return LE_ERR_CAPACITY;
    if (hdr.channel_count == 0 || hdr.capacity == 0 ||
        len - sizeof(hdr) < (size_t)hdr.channel_count * sizeof(le_ser_channel_t)) {
        return LE_ERR_INVALID_HEADER;
    }

    const le_ser_channel_t* channels = (const le_ser_channel_t*)(data + sizeof(hdr));
    for (uint8_t i = 0; i < hdr.channel_count; i++) {
        if (channels[i].trigger_mode < LE_SER_EDGE_RISING || channels[i].trigger_mode > LE_SER_EDGE_BOTH) {
            return LE_ERR_INVALID_HEADER;
        }
    }
    *out_channels = channels;
    *out_count = hdr.channel_count;
    *out_capacity = hdr.capacity;
    return LE_OK;
}

uint32_t le_ser_pool_bytes(uint16_t capacity)
{
    return (uint32_t)capacity * (uint32_t)sizeof(le_ser_event_t) + 8u;
}

void le_ser_setup(le_ser_t* ser, const le_ser_channel_t* channels, uint16_t channel_count,
                  le_ser_event_t* event_buffer, uint16_t capacity)
{
    if (!ser || !channels || !event_buffer || capacity == 0) return;
    ser->channels = channels;
    ser->channel_count = (channel_count < LE_SER_MAX_CHANNELS) ? channel_count : LE_SER_MAX_CHANNELS;
    ser->events = event_buffer;
    ser->capacity = capacity;
}

void le_ser_init(le_ser_t* ser, const le_ser_channel_t* channels, uint16_t channel_count,
                 le_ser_event_t* event_buffer, uint16_t capacity, uint32_t nv_offset)
{
    if (!ser) return;
    memset(ser, 0, sizeof(*ser));
    le_ser_setup(ser, channels, channel_count, event_buffer, capacity);
    ser->nv_offset = nv_offset ? nv_offset : le_nvram_get_ser_offset();
    le_ser_restore_nvram(ser);
}

void le_ser_stop(le_ser_t* ser)
{
    if (!ser) return;
    uint32_t last_id = ser->last_id;
    uint16_t program_id = ser->program_id;
    memset(ser, 0, sizeof(*ser));
    ser->next_id = last_id;
    ser->last_id = last_id;
    ser->cleared_id = last_id;
    ser->program_id = (uint16_t)(program_id + 1u);
}

void le_ser_restart(le_ser_t* ser)
{
    if (!ser) return;
    ser->cleared_id = ser->last_id;
    ser->baseline = false; /* a signal that is on after the reset hasn't changed */
}

bool le_ser_restore_nvram(le_ser_t* ser)
{
    if (!ser || ser->nv_offset == 0 || !ser->events) return false;

    le_ser_nv_header_t hdr;
    if (!le_nvram_read(ser->nv_offset, &hdr, sizeof(hdr))) return false;
    if (hdr.magic != LE_SER_MAGIC || hdr.capacity != ser->capacity || hdr.cleared_id > hdr.sequence_counter) {
        return false;
    }
    if (!le_nvram_read(ser->nv_offset + (uint32_t)sizeof(hdr), ser->events,
                       (size_t)ser->capacity * sizeof(le_ser_event_t))) {
        return false;
    }
    ser->next_id = hdr.sequence_counter;
    ser->last_id = hdr.sequence_counter;
    ser->cleared_id = hdr.cleared_id;
    ser->is_dirty = false;
    return true;
}

bool le_ser_flush_nvram(le_ser_t* ser)
{
    if (!ser || ser->nv_offset == 0 || !ser->events) return false;

    le_ser_nv_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = LE_SER_MAGIC;
    hdr.capacity = ser->capacity;
    hdr.sequence_counter = ser->last_id;
    hdr.cleared_id = ser->cleared_id;
    if (!le_nvram_write(ser->nv_offset, &hdr, sizeof(hdr))) return false;
    if (le_ser_count(ser) > 0 &&
        !le_nvram_write(ser->nv_offset + (uint32_t)sizeof(hdr), ser->events,
                        (size_t)ser->capacity * sizeof(le_ser_event_t))) {
        return false;
    }
    ser->is_dirty = false;
    return true;
}

static void le_ser_push(le_ser_t* ser, uint8_t channel, bool value, uint64_t now_us)
{
    uint32_t id = ser->last_id + 1u;
    ser->next_id = id; /* first: from here on, a reader doesn't trust the change that this one replaces */
    LE_SER_BARRIER();

    le_ser_event_t* ev = &ser->events[(id - 1u) % ser->capacity];
    ev->timestamp_us = now_us;
    ev->sequence_id = id;
    ev->address = ser->channels[channel].address;
    ev->channel = channel;
    ev->value = value ? 1 : 0;

    LE_SER_BARRIER();
    ser->last_id = id; /* last: the change can be read from here on */
    ser->is_dirty = true;
}

void le_ser_scan(le_ser_t* ser, const le_process_image_t* img, uint64_t now_us)
{
    if (!ser || !img || ser->channel_count == 0) return;

    for (uint16_t first = 0; first < ser->channel_count; first = (uint16_t)(first + 32u)) {
        uint16_t count = (uint16_t)(ser->channel_count - first);
        if (count > 32) count = 32;

        uint32_t now = 0;
        for (uint16_t i = 0; i < count; i++) {
            if (le_process_image_get_bool(img, ser->channels[first + i].address)) now |= (uint32_t)1 << i;
        }
        uint32_t changed = ser->baseline ? (now ^ ser->prev_state_words[first / 32]) : 0;
        ser->prev_state_words[first / 32] = now;

        for (uint16_t i = 0; changed != 0; i++, changed >>= 1) {
            if (!(changed & 1u)) continue;
            bool value = ((now >> i) & 1u) != 0;
            if (ser->channels[first + i].trigger_mode & (value ? LE_SER_EDGE_RISING : LE_SER_EDGE_FALLING)) {
                le_ser_push(ser, (uint8_t)(first + i), value, now_us);
            }
        }
    }
    ser->baseline = true;
}

void le_ser_clear(le_ser_t* ser, uint32_t through_id)
{
    if (!ser) return;
    uint32_t last_id = ser->last_id;
    if (through_id > last_id) through_id = last_id;
    if (through_id > ser->cleared_id) ser->cleared_id = through_id;
    if (ser->nv_offset > 0) le_ser_flush_nvram(ser);
}

/** Changes that can be read, when @p last_id is the newest. */
static uint32_t le_ser_available(const le_ser_t* ser, uint32_t last_id)
{
    uint32_t count = last_id - ser->cleared_id;
    return (count < ser->capacity) ? count : ser->capacity;
}

uint16_t le_ser_count(const le_ser_t* ser)
{
    return ser ? (uint16_t)le_ser_available(ser, ser->last_id) : 0;
}

uint16_t le_ser_read(const le_ser_t* ser, uint32_t after_id, le_ser_event_t* out_events, uint16_t max_count)
{
    if (!ser || !out_events || !ser->events) return 0;

    uint32_t last_id = ser->last_id;
    LE_SER_BARRIER();
    uint32_t id = last_id - le_ser_available(ser, last_id) + 1u;
    if (after_id > last_id) return 0;
    if (after_id >= id) id = after_id + 1u;

    uint16_t copied = 0;
    while (copied < max_count && id <= last_id) {
        out_events[copied] = ser->events[(id - 1u) % ser->capacity];
        LE_SER_BARRIER();
        uint32_t next_id = ser->next_id;
        if (next_id - id >= ser->capacity) {
            /* The scan replaced it during the copy. Go on with the oldest one that is left. */
            id = next_id - ser->capacity + 1u;
            copied = 0;
            continue;
        }
        copied++;
        id++;
    }
    return copied;
}

void le_ser_get_status(const le_ser_t* ser, le_ser_status_t* out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->version = LE_SER_STATUS_VERSION;
    if (!ser) return;
    uint32_t last_id = ser->last_id;
    uint32_t available = le_ser_available(ser, last_id);
    out->channel_count = (uint8_t)ser->channel_count;
    out->capacity = ser->capacity;
    out->program_id = ser->program_id;
    out->count = (uint16_t)available;
    out->last_id = last_id;
    out->lost = (ser->capacity > 0) ? last_id - ser->cleared_id - available : 0;
}
