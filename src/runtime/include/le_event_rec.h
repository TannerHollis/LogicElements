/**
 * @file le_event_rec.h
 * @brief Multi-level Event Recorder (Oscillography / Waveform Capture) engine.
 */

#ifndef LE_EVENT_REC_H
#define LE_EVENT_REC_H

#include "le_types.h"
#include "le_process_image.h"
#include "le_nvram.h"
#include "le_ser.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LE_EVENT_REC_MAX_LEVELS     4
#define LE_EVENT_REC_MAX_CHANNELS   16
#define LE_EVENT_REC_MAGIC          0x45565231UL /* ASCII 'EVR1' */

typedef struct {
    bool     enabled;                                 /**< Whether level is active */
    uint16_t rate_div;                                /**< Scan rate decimation factor (1 = every scan) */
    uint16_t pre_trigger;                             /**< Pre-trigger sample depth */
    uint16_t capacity;                                /**< Total sample rows in ring */
    uint16_t sample_size;                             /**< Byte width of one sample row */
    uint16_t channel_count;                           /**< Number of channels recorded in this level */
    uint16_t channels[LE_EVENT_REC_MAX_CHANNELS];     /**< Process image virtual addresses */
    uint16_t trigger_address;                         /**< Trigger of this level (only if trigger_edge is set) */
    uint8_t  trigger_edge;                            /**< 0 = use the trigger in le_event_rec_cfg_t */
    uint8_t  level_id;                                /**< Number of the level in the circuit, from 1 */
} le_event_level_cfg_t;

typedef struct {
    uint8_t  triggered;        /**< 1 if triggered, 0 if armed/idle */
    uint8_t  completed;        /**< 1 if post-trigger capture filled */
    uint16_t post_remaining;   /**< Samples remaining until capture freeze */
    uint32_t trigger_seq;      /**< Scan sequence when trigger fired */
    uint64_t trigger_time_us;  /**< Microsecond timestamp of trigger */
    uint32_t sample_count;     /**< Total samples collected */
    uint32_t write_index;      /**< Circular sample buffer write index */
} le_event_level_state_t;

typedef struct {
    uint16_t             trigger_address;             /**< Digital signal address causing trigger */
    uint8_t              trigger_edge;                /**< LE_SER_EDGE_RISING, FALLING, BOTH */
    uint8_t              active_levels;               /**< Number of levels configured */
    le_event_level_cfg_t levels[LE_EVENT_REC_MAX_LEVELS];
} le_event_rec_cfg_t;

typedef struct {
    uint32_t               magic;                     /**< LE_EVENT_REC_MAGIC */
    uint8_t                active_levels;             /**< Number of valid level states */
    uint8_t                reserved[3];
    le_event_level_state_t levels[LE_EVENT_REC_MAX_LEVELS];
} le_event_rec_nv_header_t;

/**
 * @brief Runtime level tracking for Event Recorder.
 */
typedef struct {
    le_event_level_cfg_t   cfg;
    le_event_level_state_t state;
    uint8_t*               sample_buffer; /**< Pointer to allocated sample RAM */
    uint32_t               buffer_bytes;  /**< cfg.capacity * row_size */
    uint32_t               record_id;     /**< Number of the completed record, or 0 */
    uint8_t                trigger_seen;  /**< 1 once the trigger has been read */
    uint8_t                trigger_prev;  /**< Trigger state on the previous scan */
} le_event_rec_level_t;

/**
 * @brief Multi-Level Event Recorder instance.
 */
typedef struct {
    uint8_t              active_levels;
    le_event_rec_level_t levels[LE_EVENT_REC_MAX_LEVELS];

    /* Non-volatile backing & timing */
    uint32_t             nv_offset; /**< Logical NVRAM offset (e.g. LE_NVRAM_OFFSET_EVENT_REC) */
    bool                 is_dirty;
    uint64_t             last_activity_time_us; /**< Timestamp of last trigger or sample capture */
    uint32_t             last_record_id;        /**< Number given to the most recent completed record */

    /* 64-bit clock, extended from the 32-bit scan time that wraps after 71 minutes */
    uint64_t             clock_us;
    uint32_t             clock_low;
    bool                 clock_started;
} le_event_rec_t;

/** @brief Value of nv_offset that keeps records in RAM and never touches NVRAM. */
#define LE_EVENT_REC_NO_NVRAM       0xFFFFFFFFUL

/** @brief State of a level, as reported in @ref le_event_rec_status_t. */
typedef enum {
    LE_EVENT_REC_OFF       = 0,  /**< Level isn't configured */
    LE_EVENT_REC_ARMED     = 1,  /**< Waiting for the trigger */
    LE_EVENT_REC_CAPTURING = 2,  /**< Triggered, taking the samples after the trigger */
    LE_EVENT_REC_COMPLETE  = 3   /**< Record is ready to read */
} le_event_rec_state_t;

#define LE_EVENT_REC_STATUS_VERSION 1

#pragma pack(push, 1)
/**
 * @brief Status of one level and the layout of its record. Sent as is over the serial protocol.
 *
 * A record is sample_count rows of row_bytes each, oldest first. Every row starts with the
 * board time in microseconds (uint64_t). The channels follow in order, without padding:
 * 1 byte for a digital signal, int32_t for an integer register, two floats for a complex
 * register, and one float for anything else. All values are little-endian.
 */
typedef struct {
    uint8_t  version;           /**< LE_EVENT_REC_STATUS_VERSION */
    uint8_t  level_count;       /**< Levels in the running program (0 = it doesn't record) */
    uint8_t  index;             /**< Index this status is about, from 0 */
    uint8_t  level_id;          /**< Number of the level in the circuit, from 1 */
    uint8_t  state;             /**< le_event_rec_state_t */
    uint8_t  trigger_edge;      /**< LE_SER_EDGE_RISING, FALLING, or BOTH */
    uint16_t trigger_address;   /**< Digital signal that triggers the level */
    uint16_t rate_div;          /**< Scans per sample */
    uint16_t capacity;          /**< Rows in a full record */
    uint16_t pre_trigger;       /**< Rows to keep from before the trigger */
    uint16_t sample_count;      /**< Rows recorded so far */
    uint16_t trigger_row;       /**< First row at or after the trigger (complete records only) */
    uint16_t row_bytes;         /**< Bytes in a row */
    uint16_t channel_count;     /**< Valid entries in channels */
    uint16_t reserved;          /**< Reserved (0) */
    uint32_t record_id;         /**< Number of the completed record, or 0 */
    uint32_t scan_period_us;    /**< Fixed scan period (0 = paced by the board) */
    uint64_t trigger_time_us;   /**< Board time of the trigger */
    uint64_t board_time_us;     /**< Board time now, to work out how long ago the trigger was */
    uint16_t channels[LE_EVENT_REC_MAX_CHANNELS]; /**< Recorded process image addresses */
} le_event_rec_status_t;
#pragma pack(pop)

/**
 * @brief Reads the settings of the recorder from an EVRC chunk.
 *
 * @param data Chunk payload (no alignment needed).
 * @param len Payload length in bytes.
 * @param out_cfg Receives the settings.
 * @return LE_OK, LE_ERR_INVALID_HEADER for a malformed chunk, LE_ERR_INVALID_VERSION for an
 *         unknown layout, or LE_ERR_CAPACITY for more levels or channels than supported.
 */
le_status_t le_event_rec_parse_chunk(const uint8_t* data, size_t len, le_event_rec_cfg_t* out_cfg);

/** @brief Bytes of sample memory that the settings need, over all levels. */
uint32_t le_event_rec_pool_bytes(const le_event_rec_cfg_t* cfg);

/** @brief Removes every level but keeps counting records, so a new record never reuses a number. */
void le_event_rec_clear(le_event_rec_t* rec);

/** @brief Drops every record and waits for the next trigger, with the same settings. Not safe while scans run. */
void le_event_rec_restart(le_event_rec_t* rec);

/**
 * @brief Advances the recorder's clock. Call it on every step, also while the program is stopped.
 * @return Board time in microseconds.
 */
uint64_t le_event_rec_tick(le_event_rec_t* rec, uint32_t now_us);

/** @brief Board time of the last step. Safe while scans run. */
uint64_t le_event_rec_now(const le_event_rec_t* rec);

/**
 * @brief Reports the state of a level and the layout of its record.
 * @return True, or false if @p index is past the last level (level_count is still filled in).
 */
bool le_event_rec_get_status(const le_event_rec_t* rec, uint8_t index, le_event_rec_status_t* out);

/**
 * @brief Copies part of a completed record, oldest row first.
 *
 * @param record_id Number of the record to read. Reading fails once another record replaced it.
 * @param offset Bytes to skip from the start of the record.
 * @param dst Destination buffer.
 * @param max_len Size of @p dst.
 * @return Bytes copied (0 at the end of the record), or -1 if that record isn't available.
 */
int32_t le_event_rec_read(const le_event_rec_t* rec, uint8_t index, uint32_t record_id,
                          uint32_t offset, uint8_t* dst, uint32_t max_len);

/**
 * @brief Drops the completed record of a level and waits for the next trigger.
 *
 * Safe while scans run in an interrupt. A level that is already waiting or capturing is left alone.
 * @return False if @p index is past the last level.
 */
bool le_event_rec_arm_level(le_event_rec_t* rec, uint8_t index);

/**
 * @brief Initializes the Multi-Level Event Recorder (Oscillography) instance.
 *
 * Partitions the provided RAM pool among active recording levels according to their
 * configured capacities and sample row widths. Configures the trigger source address
 * and edge mode, sets up the NVRAM persistence offset, and restores existing captures
 * if persistent data is present in NVRAM.
 *
 * @param rec Pointer to the Event Recorder instance to initialize.
 * @param cfg Configuration structure specifying trigger criteria and per-level settings.
 * @param ram_pool Pointer to caller-allocated contiguous RAM storage for sample circular buffers.
 * @param pool_size Total byte capacity of @p ram_pool.
 * @param nv_offset Logical NVRAM byte offset for persistence (defaults to `LE_NVRAM_OFFSET_EVENT_REC` if 0).
 *                  Pass @ref LE_EVENT_REC_NO_NVRAM to keep records in RAM only.
 */
void le_event_rec_init(le_event_rec_t* rec, const le_event_rec_cfg_t* cfg,
                       uint8_t* ram_pool, size_t pool_size, uint32_t nv_offset);

/**
 * @brief Restores Event Recorder state and recorded samples from non-volatile RAM.
 *
 * Reads the persistent header at `rec->nv_offset`, verifies `LE_EVENT_REC_MAGIC`
 * and active level definitions, and restores sample circular buffer contents from NVRAM.
 *
 * @param rec Pointer to the initialized Event Recorder instance.
 * @return Returns `true` if valid capture records were restored; otherwise, `false`.
 */
bool le_event_rec_restore_nvram(le_event_rec_t* rec);

/**
 * @brief Flushes a completed Event Recorder capture to non-volatile RAM.
 *
 * Serializes the header metadata and all recorded sample circular buffers across
 * active levels into persistent NVRAM storage, clearing the dirty flag on success.
 *
 * @param rec Pointer to the Event Recorder instance to flush.
 * @return Returns `true` if NVRAM write succeeded; otherwise, `false`.
 */
bool le_event_rec_flush_nvram(le_event_rec_t* rec);

/**
 * @brief Executes one periodic scan step of the Event Recorder.
 *
 * Evaluates trigger conditions against the process image @p img. If triggered,
 * transitions levels into post-trigger countdown; otherwise, buffers pre-trigger
 * historical samples at each level's configured decimation rate (`rate_div`).
 *
 * @param rec Pointer to the Event Recorder instance.
 * @param img Pointer to the active process image containing live channel values.
 * @param scan_seq Monotonic execution scan counter.
 * @param now_us Monotonic microsecond timestamp of the current scan.
 */
void le_event_rec_scan(le_event_rec_t* rec, const le_process_image_t* img, uint32_t scan_seq, uint64_t now_us);

/**
 * @brief Checks if any level is currently actively capturing post-trigger samples.
 *
 * @param rec Pointer to the Event Recorder instance.
 * @return Returns `true` if at least one level is capturing post-trigger samples; otherwise, `false`.
 */
bool le_event_rec_is_capturing(const le_event_rec_t* rec);

/**
 * @brief Re-arms the Event Recorder for another fault capture.
 *
 * Resets trigger flags and sample counters on all configured levels, preparing
 * the engine for subsequent pre-trigger buffering and edge detection.
 *
 * @param rec Pointer to the Event Recorder instance to re-arm.
 */
void le_event_rec_arm(le_event_rec_t* rec);

/**
 * @brief Calculates the total byte size required to buffer a given recording level.
 *
 * Computes `capacity * (8 + sum(channel_sizes))` based on each channel's process-image region width.
 *
 * @param lvl Pointer to the level configuration structure.
 * @return Total required buffer size in bytes, or 0 if disabled or invalid.
 */
uint32_t le_event_rec_calc_level_bytes(const le_event_level_cfg_t* lvl);

#ifdef __cplusplus
}
#endif

#endif /* LE_EVENT_REC_H */
