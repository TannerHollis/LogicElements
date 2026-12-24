# Communications & Board Profiles

Two integration surfaces of LogicElements, moved from the original README:
the framed UART binary protocol (telemetry + program upload), and the board
profile system (`.leconfig`) that enforces hardware bounds.

---

## Framed binary UI packet protocol

For programmatic UI integration (desktop circuit builders, SCADA systems),
LogicElements provides a low-overhead binary framing protocol:

```
[0xAA (SYNC)] [CMD: 1B] [SEQ: 1B] [LEN: 2B] [PAYLOAD: LEN bytes] [CRC16: 2B]
```

| Command | Name | Description |
| :--- | :--- | :--- |
| `0x01` | `LE_CMD_PING` | Ping device alive check |
| `0x02` | `LE_CMD_GET_CAPS` | Query board firmware, memory limits, feature flags |
| `0x82` | `LE_CMD_CAPS_DATA` | Microcontroller capabilities payload response |
| `0x03` | `LE_CMD_GET_CUSTOM_NODES` | Query board custom node JSON definitions |
| `0x83` | `LE_CMD_CUSTOM_NODES_DATA` | Custom node JSON definitions payload response |
| `0x10` | `LE_CMD_PROG_BEGIN` | Announces `.lebin` size + target slot; opens a phantom-staged upload |
| `0x11` | `LE_CMD_PROG_CHUNK` | Streams a chunk into the phantom slot: a 4-byte offset, then up to 120 bytes |
| `0x12` | `LE_CMD_PROG_END` | Full CRC32-validates the phantom, then copies it to the target slot |
| `0x15` | `LE_CMD_SELECT_SLOT` | Activate a stored config slot into the VM — payload `[slot:u8]` |
| `0x20` | `LE_CMD_GET_IMAGE` | Requests snapshot of `%DIN`, `%DOUT`, `%B` for live UI watch window |
| `0x30` | `LE_CMD_CONTROL` | START (1), STOP (2), RESET (3) execution |
| `0x40` | `LE_CMD_FORCE_IO` | Set a signal once. The program can change it in the next scan |
| `0x41` | `LE_CMD_PULSE` | Pulse a register for a duration — payload `[addr:u16][duration_ms:u32]`. Holds a digital output on over the running program; NACK while it is stopped |
| `0x42` | `LE_CMD_GET_TIMING` | Query VM execution timing metrics (measured scan duration, max duration, cycle count) |
| `0x50` | `LE_CMD_GET_EVENT_STATUS` | Query a level of the event recorder — payload `[index:u8]` |
| `0xD0` | `LE_CMD_EVENT_STATUS` | State of the level and layout of its record (`le_event_rec_status_t`, 80 bytes) |
| `0x51` | `LE_CMD_READ_EVENT` | Read part of a completed record — payload `[index:u8][record_id:u32][offset:u32]` |
| `0xD1` | `LE_CMD_EVENT_DATA` | The same 9 bytes, followed by up to 119 bytes of the record |
| `0x52` | `LE_CMD_ARM_EVENT` | Drop a completed record and wait for the next trigger — payload `[index:u8]`, `0xFF` for all levels |
| `0x58` | `LE_CMD_GET_SER_STATUS` | Query the list of changes (SER) |
| `0xD8` | `LE_CMD_SER_STATUS` | State of the list (`le_ser_status_t`, 28 bytes) |
| `0x59` | `LE_CMD_READ_SER` | Read the changes after a number — payload `[after_id:u32]` |
| `0xD9` | `LE_CMD_SER_DATA` | The same 4 bytes, followed by up to 7 changes (`le_ser_event_t`, 16 bytes each) |
| `0x5A` | `LE_CMD_GET_SER_CHANNELS` | Read which signals the list watches — payload `[first:u8]` |
| `0xDA` | `LE_CMD_SER_CHANNELS` | The same byte, followed by up to 31 channels (`le_ser_channel_t`, 4 bytes each) |
| `0x5B` | `LE_CMD_CLEAR_SER` | Drop the changes up to a number — payload `[through_id:u32]` |

### Safe values of outputs

Firmware that gives outputs their safe values when the program stops sets `LE_CAP_SAFE_OUTPUTS` (bit 9) in its feature flags. Other firmware accepts a program with safe values, but ignores them.

### Reading an event record

A board that can record sets `LE_CAP_EVENT_REC` in its feature flags. Other firmware answers these commands with NACK `0xFF`.

1. Send `LE_CMD_GET_EVENT_STATUS` for index 0. `level_count` tells how many levels the program has.
2. When `state` is 3 (complete), read `sample_count` × `row_bytes` bytes with `LE_CMD_READ_EVENT`, starting at offset 0. Use the `record_id` from the status. The board answers with NACK once another record has replaced that one, so a download never mixes two records.
3. Send `LE_CMD_ARM_EVENT`. Until then the board keeps the record and ignores further triggers.

Rows come oldest first. Each one starts with the board time in microseconds (`uint64_t`), followed by the channels without padding: 1 byte for a digital signal, `int32_t` for an integer register, two `float` values for a complex register, and one `float` for anything else. `trigger_row` is the first row at or after the trigger. The host library does all of this in `le_host_event_status`, `le_host_event_read`, `le_host_event_value`, and `le_host_event_arm`.

### Reading the sequence of events

A board that can list changes sets `LE_CAP_SER` (bit 10) in its feature flags. Other firmware answers these commands with NACK `0xFF`.

1. Send `LE_CMD_GET_SER_STATUS`. `channel_count` is 0 if the program watches nothing. Read the channels once, and again when `program_id` changes. They have the order of the circuit file.
2. Send `LE_CMD_READ_SER` with the number of the last change you have, or 0. Repeat it with the newest number you got until no more changes come back.
3. If the first number isn't the next one after yours, the changes in between were replaced or cleared. `lost` counts the ones that were replaced since the list was cleared.

Each change is `timestamp_us` (`uint64_t`, the board time), `sequence_id` (`uint32_t`), `address` (`uint16_t`), `channel` (`uint8_t`, the index in the channel list), and `value` (`uint8_t`, 1 or 0). To turn the board time into a time of day, compare it with `board_time_us` of the status. The event recorder uses the same clock. Reading doesn't remove anything, so several programs can follow the list, and the numbers never start over while the board has power. The host library does all of this in `le_host_ser_status`, `le_host_ser_channels`, `le_host_ser_read`, and `le_host_ser_clear`.

During runtime slack time, calling `le_comms_cli_pump(&comms, &cli, hal)` automatically extracts packets with `0xAA` sync headers and routes them through the binary packet parser while forwarding human keystrokes to the interactive CLI.

Program upload (`LE_CMD_PROG_*`) streams `.lebin` chunks directly into the
storage layer's hidden **phantom** slot. `LE_CMD_PROG_END` runs the full IEEE
802.3 CRC32 + header validation on the phantom and only then commits it to the
requested target slot — so a bad, truncated, or interrupted transmission can
never overwrite a live config. `LE_CMD_PROG_BEGIN` carries
`[size : u32][target_slot : u8]`; the target must be a valid user slot that is
**not** the currently active slot. Activation is a separate, explicit step —
switch the running config with `LE_CMD_SELECT_SLOT` (or the on-device CLI
`select` command). Every upload channel (framed packet, CLI XMODEM-CRC, CLI hex
paste) stages into the phantom and only commits after full CRC-32 validation.

---

## Board discovery & offline profiles

There are two ways to target a board:

1. **Live discovery** — connect over UART/serial to probe the board for its
   firmware version, platform name, memory limits, and enabled feature flags.
2. **Offline `.leconfig` profiles** — import a board profile to enforce
   hardware bounds and resolve symbolic pin aliases (e.g. `USER_BUTTON` →
   `%DIN0`, `USER_LED` → `%DOUT0`) without physical hardware.

### Inspecting and generating board profiles (`le board` or `le_board.py`)

```bash
# Using the unified C++ host CLI:
le board --info ports/stm32/stm32f401.leconfig
le board --port COM3 --output my_board.leconfig
le board --template --output custom_board.leconfig

# Using the Python SDK tools:
py tools/compiler/le_board.py --info ports/stm32/stm32f401.leconfig
py tools/compiler/le_board.py --port COM3 --baud 115200 --output my_board.leconfig
py tools/compiler/le_board.py --template --output custom_board.leconfig
```

### Compiling with board validation and pin aliases

Pass `-b` / `--board` to validate the circuit against the board's physical
limits and resolve symbolic pin names:

```bash
le compile my_circuit.json -b ports/stm32/stm32f401.leconfig -o program.lebin
py tools/compiler/le_compiler.py my_circuit.json -b ports/stm32/stm32f401.leconfig -o program.lebin
```

If the circuit exceeds physical constraints or uses disabled features, the
compiler rejects it with a descriptive error:

```
Board Validation Error: Circuit uses Protection & Control opcode 0x77, but target board
'Small board' has protection feature disabled.
```

### Pre-configured reference board profiles

| Profile | Platform | Flash Slots | %DIN / %DOUT | Workspace RAM | Features |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `ports/stm32/stm32f401.leconfig` | STM32F401RE (Nucleo) | 3 × 2048B | 16 / 16 | 2 KB | Protection & Control, I2C, SPI, DSP |
| `ports/rp2040/rp2040_pico.leconfig` | Raspberry Pi Pico | 4 × 4096B | 16 / 16 | 4 KB | Protection & Control, I2C, SPI, DSP |