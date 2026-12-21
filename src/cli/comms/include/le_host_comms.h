/**
 * @file le_host_comms.h
 * @brief Host-side framed binary packet protocol and MCU communication engine.
 */

#ifndef LE_HOST_COMMS_H
#define LE_HOST_COMMS_H

#include "le_types.h"
#include "le_comms.h"
#include "le_serial.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct le_host_comms le_host_comms_t;

/**
 * @brief Callback for monitoring program upload progress.
 *
 * @param uploaded_bytes Total bytes transferred so far.
 * @param total_bytes Total bytecode program length in bytes.
 * @param user_data Opaque pointer passed to the upload function.
 */
typedef void (*le_upload_progress_cb)(size_t uploaded_bytes, size_t total_bytes, void* user_data);

/**
 * @brief Opens serial communication to a target microcontroller.
 *
 * @param port_name Name of the serial port (e.g. "COM3" or "/dev/ttyUSB0").
 * @param baud_rate Baud rate in symbols/sec (typically 115200).
 * @return Pointer to host comms context on success, NULL on failure.
 */
le_host_comms_t* le_host_open(const char* port_name, uint32_t baud_rate);

/**
 * @brief Closes the host communication session and releases the serial port.
 *
 * @param client Host comms context.
 */
void le_host_close(le_host_comms_t* client);

/**
 * @brief Calculates the standard CCITT CRC-16 checksum for a byte array.
 *
 * @param crc Initial CRC state (typically 0xFFFF).
 * @param data Byte sequence to hash.
 * @param len Length in bytes.
 * @return Computed 16-bit CRC checksum.
 */
uint16_t le_host_crc16(uint16_t crc, const uint8_t* data, size_t len);

/**
 * @brief Formats and sends a framed binary packet over the serial link.
 *
 * @param client Host comms context.
 * @param cmd Protocol command opcode (e.g. LE_CMD_PING).
 * @param payload Pointer to packet payload bytes, or NULL if empty.
 * @param len Payload length in bytes (must be <= LE_COMMS_MAX_PAYLOAD).
 * @return 0 on success, negative value on error.
 */
int le_host_send_packet(le_host_comms_t* client, uint8_t cmd, const uint8_t* payload, uint16_t len);

/**
 * @brief Waits for and receives a complete valid framed binary packet.
 *
 * @param client Host comms context.
 * @param out_cmd Output pointer for the received command opcode.
 * @param out_seq Output pointer for the received packet sequence number.
 * @param out_payload Buffer to receive packet payload bytes.
 * @param max_payload_len Capacity of @p out_payload.
 * @param out_payload_len Output pointer for actual payload length.
 * @param timeout_ms Maximum time to wait in milliseconds.
 * @return 0 on success, negative value on timeout or protocol error.
 */
int le_host_recv_packet(
    le_host_comms_t* client,
    uint8_t* out_cmd,
    uint8_t* out_seq,
    uint8_t* out_payload,
    uint16_t max_payload_len,
    uint16_t* out_payload_len,
    uint32_t timeout_ms
);

/**
 * @brief Sends a ping request and waits for a pong response.
 *
 * @param client Host comms context.
 * @param timeout_ms Timeout in milliseconds.
 * @return 0 on success, negative on error.
 */
int le_host_ping(le_host_comms_t* client, uint32_t timeout_ms);

/**
 * @brief Queries board capabilities and memory limits from connected hardware.
 *
 * @param client Host comms context.
 * @param out_caps Destination structure for unpacked capabilities.
 * @param timeout_ms Timeout in milliseconds.
 * @return 0 on success, negative on error.
 */
int le_host_get_caps(le_host_comms_t* client, le_caps_payload_t* out_caps, uint32_t timeout_ms);

/**
 * @brief Queries custom hardware peripheral blocks JSON definitions from connected hardware.
 *
 * @param client Host comms context.
 * @param out_json Buffer to receive the JSON string.
 * @param max_json_len Maximum size of @p out_json.
 * @param timeout_ms Timeout in milliseconds.
 * @return Length of JSON string received, or negative on error.
 */
int le_host_get_custom_nodes(le_host_comms_t* client, char* out_json, size_t max_json_len, uint32_t timeout_ms);

/**
 * @brief Queries live deterministic timing and achievability model from hardware.
 *
 * @param client Host comms context.
 * @param out_timing Destination timing report structure.
 * @param timeout_ms Timeout in milliseconds.
 * @return 0 on success, negative on error.
 */
int le_host_get_timing(le_host_comms_t* client, le_timing_t* out_timing, uint32_t timeout_ms);

/**
 * @brief Sends runtime control commands (start, stop, reset).
 *
 * @param client Host comms context.
 * @param action 1=START, 2=STOP, 3=RESET.
 * @param timeout_ms Timeout in milliseconds.
 * @return 0 on success, negative on error.
 */
int le_host_control(le_host_comms_t* client, uint8_t action, uint32_t timeout_ms);

/**
 * @brief Activate a stored configuration slot on the device (load into the VM).
 *
 * @param client Host comms context.
 * @param slot Zero-based slot index to activate.
 * @param timeout_ms Timeout in milliseconds.
 * @return 0 on success, negative on error.
 */
int le_host_activate_slot(le_host_comms_t* client, uint8_t slot, uint32_t timeout_ms);

/**
 * @brief Sets a signal once. The program can change it in the next scan.
 *
 * @param client Host comms context.
 * @param addr Process-image bit address.
 * @param value 1 for high / true, 0 for low / false.
 * @param timeout_ms Timeout in milliseconds.
 * @return 0 on success, negative on error.
 */
int le_host_force_io(le_host_comms_t* client, uint16_t addr, uint8_t value, uint32_t timeout_ms);

/**
 * @brief Pulses a register high for a specified duration in milliseconds.
 *
 * @param client Host comms context.
 * @param addr Process-image register address.
 * @param duration_ms Pulse duration in milliseconds.
 * @param timeout_ms Timeout in milliseconds.
 * @return 0 on success, negative on error.
 */
int le_host_pulse(le_host_comms_t* client, uint16_t addr, uint32_t duration_ms, uint32_t timeout_ms);

/**
 * @brief Requests a live snapshot of the MCU process image (%DIN, %DOUT, %B).
 *
 * @param client Host comms context.
 * @param out_buf Buffer to receive raw bitfield payload.
 * @param max_len Capacity of @p out_buf.
 * @param out_len Number of bytes populated.
 * @param timeout_ms Timeout in milliseconds.
 * @return 0 on success, negative on error.
 */
int le_host_get_image(
    le_host_comms_t* client,
    uint8_t* out_buf,
    size_t max_len,
    size_t* out_len,
    uint32_t timeout_ms
);

/**
 * @brief Reads the state of one level of the board's event recorder.
 *
 * Start with index 0: level_count tells how many levels there are, or 0 if the program doesn't record.
 *
 * @param client Pointer to an active client context.
 * @param index Level index, from 0.
 * @param out_status Receives the status.
 * @param timeout_ms Response timeout in milliseconds.
 * @return 0 on success, -3 if the board doesn't support recording, or another negative error code.
 */
int le_host_event_status(le_host_comms_t* client, uint8_t index, le_event_rec_status_t* out_status, uint32_t timeout_ms);

/** @brief Bytes in the record that @p status describes. */
uint32_t le_host_event_record_bytes(const le_event_rec_status_t* status);

/**
 * @brief Downloads a completed record.
 *
 * @param client Pointer to an active client context.
 * @param status Status of the level, with state LE_EVENT_REC_COMPLETE.
 * @param out_buf Receives the rows, oldest first.
 * @param max_len Size of @p out_buf. Must be at least @ref le_host_event_record_bytes.
 * @param timeout_ms Response timeout in milliseconds, for each packet.
 * @return 0 on success, -4 if the record was replaced in the meantime, or another negative error code.
 */
int le_host_event_read(le_host_comms_t* client, const le_event_rec_status_t* status,
                       uint8_t* out_buf, size_t max_len, uint32_t timeout_ms);

/**
 * @brief Drops a completed record and waits for the next trigger.
 *
 * @param client Pointer to an active client context.
 * @param index Level index, or LE_EVENT_ALL_LEVELS.
 * @param timeout_ms Response timeout in milliseconds.
 * @return 0 on success, or a negative error code.
 */
int le_host_event_arm(le_host_comms_t* client, uint8_t index, uint32_t timeout_ms);

/**
 * @brief Takes one value out of a downloaded record.
 *
 * @param status Status the record was downloaded with.
 * @param record Rows from @ref le_host_event_read.
 * @param row Row, from 0 (oldest).
 * @param channel Channel, from 0, in the order of status->channels.
 * @param out_time_us Receives the board time of the row (may be NULL).
 * @param out_value Receives the value, or the real part of a complex register.
 * @param out_imag Receives the imaginary part, or 0 (may be NULL).
 * @return True, or false if @p row or @p channel is out of range.
 */
bool le_host_event_value(const le_event_rec_status_t* status, const uint8_t* record, uint16_t row, uint16_t channel,
                         uint64_t* out_time_us, double* out_value, double* out_imag);

/**
 * @brief Reads the state of the board's list of changes (SER).
 *
 * @param client Pointer to an active client context.
 * @param out_status Receives the status. channel_count is 0 if the program watches nothing.
 * @param timeout_ms Response timeout in milliseconds.
 * @return 0 on success, -3 if the board has no such list, or another negative error code.
 */
int le_host_ser_status(le_host_comms_t* client, le_ser_status_t* out_status, uint32_t timeout_ms);

/**
 * @brief Reads which signals the list watches, in the order of the circuit file.
 *
 * @param client Pointer to an active client context.
 * @param out_channels Receives the channels.
 * @param count Channels to read: channel_count of the status.
 * @param timeout_ms Response timeout in milliseconds, for each packet.
 * @return 0 on success, or a negative error code.
 */
int le_host_ser_channels(le_host_comms_t* client, le_ser_channel_t* out_channels, uint8_t count, uint32_t timeout_ms);

/**
 * @brief Reads the changes after a number, oldest first.
 *
 * @param client Pointer to an active client context.
 * @param after_id Last change that the host already has (0 = none).
 * @param out_events Receives the changes. If the first sequence_id isn't after_id + 1, the
 *                   changes in between were lost or cleared.
 * @param max_count Size of @p out_events.
 * @param timeout_ms Response timeout in milliseconds, for each packet.
 * @return Number of changes, or a negative error code (-3 if the board has no such list).
 */
int le_host_ser_read(le_host_comms_t* client, uint32_t after_id, le_ser_event_t* out_events, size_t max_count,
                     uint32_t timeout_ms);

/**
 * @brief Drops the changes up to a number, usually the last one that was read.
 * @return 0 on success, or a negative error code.
 */
int le_host_ser_clear(le_host_comms_t* client, uint32_t through_id, uint32_t timeout_ms);

/**
 * @brief Streams and uploads a compiled .lebin program to the target microcontroller.
 *
 * @param client Host comms context.
 * @param target_slot User slot to program (must not be the currently active slot).
 * @param lebin_data Raw binary bytecode payload.
 * @param lebin_size Length in bytes.
 * @param chunk_size Chunk size to transfer (recommended 64 bytes).
 * @param progress_cb Optional callback receiving progress updates.
 * @param user_data Opaque pointer passed to callback.
 * @param error_buf Optional buffer to receive human-readable error description on failure.
 * @param error_buf_size Size of @p error_buf.
 * @return 0 on success, negative error code on failure.
 */
int le_host_upload_program(
    le_host_comms_t* client,
    uint8_t target_slot,
    const uint8_t* lebin_data,
    size_t lebin_size,
    uint16_t chunk_size,
    le_upload_progress_cb progress_cb,
    void* user_data,
    char* error_buf,
    size_t error_buf_size
);

/**
 * @brief Runs an interactive text terminal session connected to MCU's embedded le_cli.
 *
 * @param client Host comms context.
 */
void le_host_run_terminal(le_host_comms_t* client);

#ifdef __cplusplus
}
#endif

#endif /* LE_HOST_COMMS_H */
