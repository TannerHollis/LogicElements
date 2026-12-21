/**
 * @file le_ser.h
 * @brief Sequence of Events Recorder (SER): a list of the changes of digital signals.
 *
 * Every change gets a number that only goes up and the time of its scan. The newest changes stay in
 * a ring in RAM. A host reads them with le_ser_read, which asks for the changes after a number, so
 * several readers can follow the same list without taking changes away from each other.
 */

#ifndef LE_SER_H
#define LE_SER_H

#include "le_types.h"
#include "le_process_image.h"
#include "le_nvram.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LE_SER_MAX_CHANNELS     64
#define LE_SER_STATE_WORDS      ((LE_SER_MAX_CHANNELS + 31) / 32)
#define LE_SER_MAGIC            0x53455232UL /* ASCII 'SER2' */

#define LE_SER_EDGE_RISING      1
#define LE_SER_EDGE_FALLING     2
#define LE_SER_EDGE_BOTH        3

/* Packed, because the program file holds the channels at any address */
#pragma pack(push, 1)
typedef struct {
    uint16_t address;       /**< Process-image virtual address (%DIN, %DOUT, %B) */
    uint8_t  trigger_mode;  /**< LE_SER_EDGE_RISING, LE_SER_EDGE_FALLING, or LE_SER_EDGE_BOTH */
    uint8_t  reserved;
} le_ser_channel_t;
#pragma pack(pop)

/** @brief One change. Sent as is over the serial protocol. All values are little-endian. */
typedef struct {
    uint64_t timestamp_us;  /**< Board time of the scan with the new value */
    uint32_t sequence_id;   /**< Number of the change, from 1 */
    uint16_t address;       /**< Process-image address of the signal */
    uint8_t  channel;       /**< Index of the signal in the channel list */
    uint8_t  value;         /**< New value: 1 (rising) or 0 (falling) */
} le_ser_event_t;

typedef struct {
    uint32_t magic;
    uint32_t sequence_counter;
    uint32_t cleared_id;
    uint16_t capacity;
    uint16_t reserved;
} le_ser_nv_header_t;

/**
 * @brief Sequence of Events Recorder (SER) runtime state.
 *
 * Change number n is in events[(n - 1) % capacity]. The scan alone writes next_id and last_id, and
 * the reader alone writes cleared_id, so the scan may run in an interrupt or on another core.
 */
typedef struct {
    const le_ser_channel_t* channels;          /**< Monitored channel list (must stay in memory) */
    le_ser_event_t*         events;            /**< Ring of the newest changes */
    uint16_t                channel_count;
    uint16_t                capacity;          /**< Changes that fit into the ring */
    uint32_t                prev_state_words[LE_SER_STATE_WORDS]; /**< Channel states on the previous scan */
    bool                    baseline;          /**< The previous states are known */

    volatile uint32_t       next_id;           /**< Change being written, or last_id */
    volatile uint32_t       last_id;           /**< Newest complete change (0 = none yet) */
    volatile uint32_t       cleared_id;        /**< Changes up to this one were cleared */
    uint16_t                program_id;        /**< Goes up with each program that is loaded */

    uint32_t                nv_offset;         /**< Logical NVRAM offset, or 0 to stay in RAM */
    bool                    is_dirty;
} le_ser_t;

#define LE_SER_STATUS_VERSION 1

#pragma pack(push, 1)
/** @brief State of the list. Sent as is over the serial protocol. All values are little-endian. */
typedef struct {
    uint8_t  version;           /**< LE_SER_STATUS_VERSION */
    uint8_t  channel_count;     /**< Signals the running program watches (0 = none) */
    uint16_t capacity;          /**< Changes the board keeps */
    uint16_t program_id;        /**< Another value means another program, so read the channels again */
    uint16_t count;             /**< Changes that can be read */
    uint32_t last_id;           /**< Number of the newest change (0 = none yet) */
    uint32_t lost;              /**< Changes that newer ones replaced since the list was cleared */
    uint32_t scan_period_us;    /**< Fixed scan period (0 = paced by the board) */
    uint64_t board_time_us;     /**< Board time now, to work out how long ago a change was */
} le_ser_status_t;
#pragma pack(pop)

/**
 * @brief Finds the settings of the list in a SERC chunk.
 *
 * @param data Chunk payload (no alignment needed).
 * @param len Payload length in bytes.
 * @param out_channels Receives the channels, inside @p data.
 * @param out_count Receives the number of channels.
 * @param out_capacity Receives the number of changes to keep.
 * @return LE_OK, LE_ERR_INVALID_HEADER for a malformed chunk, LE_ERR_INVALID_VERSION for an
 *         unknown layout, or LE_ERR_CAPACITY for more channels than supported.
 */
le_status_t le_ser_parse_chunk(const uint8_t* data, size_t len, const le_ser_channel_t** out_channels,
                               uint16_t* out_count, uint16_t* out_capacity);

/** @brief Bytes of RAM for @p capacity changes, with room to align them. */
uint32_t le_ser_pool_bytes(uint16_t capacity);

/**
 * @brief Starts an empty list, or the one in NVRAM. For firmware that sets the list up itself.
 *
 * @param ser Pointer to the SER structure to initialize.
 * @param channels Signals to watch. They must stay in memory while the list is in use.
 * @param channel_count Number of channels in @p channels (clamped to `LE_SER_MAX_CHANNELS`).
 * @param event_buffer Room for @p capacity changes.
 * @param capacity Number of changes to keep.
 * @param nv_offset Logical NVRAM offset to restore from and flush to (`LE_NVRAM_OFFSET_SER` if 0).
 */
void le_ser_init(le_ser_t* ser, const le_ser_channel_t* channels, uint16_t channel_count,
                 le_ser_event_t* event_buffer, uint16_t capacity, uint32_t nv_offset);

/**
 * @brief Watches the signals of a new program, after le_ser_stop. The numbers go on.
 *
 * Unlike le_ser_init, this never touches NVRAM.
 */
void le_ser_setup(le_ser_t* ser, const le_ser_channel_t* channels, uint16_t channel_count,
                  le_ser_event_t* event_buffer, uint16_t capacity);

/** @brief Removes the signals but keeps counting, so that a number never comes back. */
void le_ser_stop(le_ser_t* ser);

/** @brief Drops every change and learns the signals' states again. Not safe while scans run. */
void le_ser_restart(le_ser_t* ser);

/**
 * @brief Restores the changes from non-volatile RAM.
 * @return True if a list of the same capacity was there.
 */
bool le_ser_restore_nvram(le_ser_t* ser);

/**
 * @brief Writes the changes to non-volatile RAM, and clears is_dirty.
 * @return True on success.
 */
bool le_ser_flush_nvram(le_ser_t* ser);

/**
 * @brief Notes the signals that changed since the previous scan.
 *
 * The first scan only learns the states, so a signal that is already on isn't a change.
 *
 * @param ser Pointer to the SER instance.
 * @param img Process image after the scan.
 * @param now_us Board time of the scan.
 */
void le_ser_scan(le_ser_t* ser, const le_process_image_t* img, uint64_t now_us);

/**
 * @brief Drops the changes up to a number. Safe while scans run.
 * @param ser Pointer to the SER instance.
 * @param through_id Last change to drop. Newer ones stay. The numbers go on.
 */
void le_ser_clear(le_ser_t* ser, uint32_t through_id);

/** @brief Changes that can be read. */
uint16_t le_ser_count(const le_ser_t* ser);

/**
 * @brief Copies the changes after a number, oldest first. Safe while scans run.
 *
 * If the ring has already lost some of them, it starts with the oldest one that is left. The
 * sequence_id of the first change shows how many are missing.
 *
 * @param ser Pointer to the SER instance.
 * @param after_id Last change that the reader already has (0 = none).
 * @param out_events Receives the changes.
 * @param max_count Size of @p out_events.
 * @return Changes copied. Fewer than @p max_count means that there are no more for now.
 */
uint16_t le_ser_read(const le_ser_t* ser, uint32_t after_id, le_ser_event_t* out_events, uint16_t max_count);

/** @brief Reports the state of the list. The caller fills in scan_period_us and board_time_us. */
void le_ser_get_status(const le_ser_t* ser, le_ser_status_t* out);

#ifdef __cplusplus
}
#endif

#endif /* LE_SER_H */
