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
| `0x11` | `LE_CMD_PROG_CHUNK` | Streams a 32–128 byte chunk into the phantom slot |
| `0x12` | `LE_CMD_PROG_END` | Full CRC32-validates the phantom, atomically commits it to the target slot |
| `0x15` | `LE_CMD_SELECT_SLOT` | Activate a stored config slot into the VM — payload `[slot:u8]` |
| `0x20` | `LE_CMD_GET_IMAGE` | Requests snapshot of `%IN`, `%OUT`, `%B` for live UI watch window |
| `0x30` | `LE_CMD_CONTROL` | START (1), STOP (2), RESET (3) execution |
| `0x40` | `LE_CMD_FORCE_IO` | Set a signal once. The program can change it in the next scan |
| `0x41` | `LE_CMD_PULSE` | Pulse a register for a duration — payload `[addr:u16][duration_ms:u32]` |
| `0x42` | `LE_CMD_GET_TIMING` | Query VM execution timing metrics (measured scan duration, max duration, cycle count) |
| `0x50` | `LE_CMD_GET_EVENT_STATUS` | Query a level of the event recorder — payload `[index:u8]` |
| `0xD0` | `LE_CMD_EVENT_STATUS` | State of the level and layout of its record (`le_event_rec_status_t`, 80 bytes) |
| `0x51` | `LE_CMD_READ_EVENT` | Read part of a completed record — payload `[index:u8][record_id:u32][offset:u32]` |
| `0xD1` | `LE_CMD_EVENT_DATA` | The same 9 bytes, followed by up to 119 bytes of the record |
| `0x52` | `LE_CMD_ARM_EVENT` | Drop a completed record and wait for the next trigger — payload `[index:u8]`, `0xFF` for all levels |

### Safe values of outputs

Firmware that gives outputs their safe values when the program stops sets `LE_CAP_SAFE_OUTPUTS` (bit 9) in its feature flags. Other firmware accepts a program with safe values, but ignores them.

### Reading an event record

A board that can record sets `LE_CAP_EVENT_REC` in its feature flags. Other firmware answers these commands with NACK `0xFF`.

1. Send `LE_CMD_GET_EVENT_STATUS` for index 0. `level_count` tells how many levels the program has.
2. When `state` is 3 (complete), read `sample_count` × `row_bytes` bytes with `LE_CMD_READ_EVENT`, starting at offset 0. Use the `record_id` from the status. The board answers with NACK once another record has replaced that one, so a download never mixes two records.
3. Send `LE_CMD_ARM_EVENT`. Until then the board keeps the record and ignores further triggers.

Rows come oldest first. Each one starts with the board time in microseconds (`uint64_t`), followed by the channels without padding: 1 byte for a digital signal, `int32_t` for an integer register, two `float` values for a complex register, and one `float` for anything else. `trigger_row` is the first row at or after the trigger. The host library does all of this in `le_host_event_status`, `le_host_event_read`, `le_host_event_value`, and `le_host_event_arm`.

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
   `%IN0`, `USER_LED` → `%OUT0`) without physical hardware.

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
'Arduino Uno (ATmega328P)' has protection feature disabled.
```

### Pre-configured reference board profiles

| Profile | Platform | Flash Slots | %IN / %OUT | Workspace RAM | Features |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `ports/stm32/stm32f401.leconfig` | STM32F401RE (Nucleo) | 3 × 2048B | 16 / 16 | 2 KB | Protection & Control, I2C, SPI, DSP |
| `ports/rp2040/rp2040_pico.leconfig` | Raspberry Pi Pico | 4 × 4096B | 26 / 26 | 4 KB | Protection & Control, I2C, SPI, DSP |
| `ports/avr/atmega328p.leconfig` | Arduino Uno (ATmega328P) | 1 × 512B | 6 / 6 | 512 B | Standard Logic, DSP |