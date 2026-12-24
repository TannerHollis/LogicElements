# Communicate with a board

A board without a screen needs a way to talk. LogicElements offers two over the same serial port: packets for programs, and a text terminal for people. This chapter describes both, and what they don't protect.

> **In this chapter:** You learn the following:
>
> - How a packet is built.
> - How an upload works, and why it fails.
> - How to record signals on the board, and read them.
> - What anyone with access to the port can do.

## Use the command-line tool

For daily work, you don't need to know the packets. The following commands upload a program and start it, show the inputs and outputs as they change, and open the terminal:

```powershell
build/guide/tools/le.exe upload build/pump.lebin -p COM3 -s 1 -r
```

```powershell
build/guide/tools/le.exe monitor -p COM3
```

```powershell
build/guide/tools/le.exe term -p COM3
```

[Commands](B-commands.md) lists all options.

> **Note:** `le monitor` expects a program that was compiled with the profile of the connected board. Without one, a program reserves only the pins that it uses, and the monitor then shows the outputs in the wrong place.

<a id="packet"></a>

## A packet

Both directions use the same form. The following figure shows the shortest packet, a `PING`.

![A packet: start byte AA, command, sequence number, length in two bytes, payload, and CRC-16 in two bytes.](figures/15-frame.svg "A packet, and the bytes of a PING")

The *sequence* is a number that you choose, and that the answer repeats. The CRC covers everything from the command to the end of the payload. It starts with `0xFFFF` and uses the polynomial `0x1021`. All numbers have their low byte first.

The following function builds any packet:

```python
def packet(command: int, payload: bytes = b"", sequence: int = 1) -> bytes:
    body = struct.pack("<BBH", command, sequence, len(payload)) + payload
    return b"\xAA" + body + struct.pack("<H", crc16(body))
```

It comes from `ch15_packets.py`, which talks to a simulated board. The board runs the real C code, and only its serial port is a buffer.

## Commands

The following table lists the commands. The board answers with data, with `ACK` (`0x80`), or with `NACK` (`0x8F`) and an error number.

| Code | Name | Payload | Answer |
| --- | --- | --- | --- |
| `0x01` | `PING` | | `0x81`, a short status |
| `0x02` | `GET_CAPS` | | `0x82`, limits and name of the board |
| `0x03` | `GET_CUSTOM_NODES` | | `0x83`, JSON |
| `0x10` | `PROG_BEGIN` | Size (4 bytes), slot (1) | `ACK` |
| `0x11` | `PROG_CHUNK` | Offset (4), data | `ACK` |
| `0x12` | `PROG_END` | | `ACK` with the slot |
| `0x15` | `SELECT_SLOT` | Slot (1) | `ACK` with the slot |
| `0x20` | `GET_IMAGE` | | `0xA0`, the process image |
| `0x30` | `CONTROL` | 1 to start, 2 to stop, 3 to reset | `ACK` |
| `0x40` | `FORCE_IO`, which [sets a signal once](08-scan-cycle.md#set) | Address (2), value (1) | `ACK` |
| `0x41` | `PULSE` | Address (2), milliseconds (4) | `ACK`, or `NACK` for an output of a stopped program |
| `0x42` | `GET_TIMING` | | `0xA0`, the period and the estimated time of a scan |
| `0x50` | `GET_EVENT_STATUS` | Level (1), from 0 | `0xD0`, the state of a [record](#records) |
| `0x51` | `READ_EVENT` | Level (1), record (4), offset (4) | `0xD1`, the same 9 bytes, and data |
| `0x52` | `ARM_EVENT` | Level (1), or `0xFF` for all | `ACK` |
| `0x58` | `GET_SER_STATUS` | | `0xD8`, the state of the [list of changes](#changes) |
| `0x59` | `READ_SER` | Number of the last change you have (4) | `0xD9`, the same 4 bytes, and up to 7 newer changes |
| `0x5A` | `GET_SER_CHANNELS` | First signal (1), from 0 | `0xDA`, the same byte, and up to 31 signals of the list |
| `0x5B` | `CLEAR_SER` | Number of the last change to drop (4) | `ACK` |

<a id="upload"></a>

## An upload

The following figure shows the packets of an upload.

![The computer sends begin, chunks, end, and select, and the board acknowledges each one.](figures/15-upload.svg "The packets of an upload")

The script first tries two uploads that have to fail, and then one that works. It prints the name and the payload of each answer:

```output
PING                               PONG  00 0d 40 40 00 00 00 00
CAPS: Simulator / Desktop, 2048 bytes of workspace, 3 slots of 2048 bytes, active slot 0
Upload to the active slot 0        NACK  06
Upload a damaged file to slot 1    NACK  05 04
Upload the pump to slot 1          ACK   01
Select slot 1                      ACK   01
Start                              ACK   00
Set START to on                    ACK   00
Read the image                     IMAGE 15
inputs [1, 0], outputs [1, 0]
```

The first byte after `NACK` is the reason. The following table lists them.

| Code | Reason |
| --- | --- |
| 1 | Too large, or the packet is malformed |
| 2 | The chunk is outside the program |
| 3 | No upload has begun |
| 4 | Data is missing |
| 5 | The [loader](09-program-file.md#checks) refused the program. The next byte is its status without the sign, here 4 for a wrong checksum. |
| 6 | The slot is active |
| 7 | There is no such slot |
| `0xFF` | Unknown command |

### Worked example: read the process image

The answer to `GET_IMAGE` starts with one bit per input, followed by one bit per output. The pump has two of each, so one byte holds them all. The byte is `0x15`, or `00010101` in binary. Read from the right:

- Bits 0 and 1 are the inputs: START is 1, and STOP is 0.
- Bits 2 and 3 are the outputs: PUMP is 1, and LAMP is 0.
- Bit 4 is `%B0`, the latch `RUN`, which is 1.

The script prints the same: `inputs [1, 0], outputs [1, 0]`.

<a id="records"></a>

## Records of signals

A serial line is too slow to show every scan. Instead, the board can record signals itself, and send them afterward. The circuit says what to record:

```json
"event_recorder": {
  "trigger": "START",
  "levels": [
    { "length": 8, "pre_trigger": 3, "registers": ["START", "STOP", "RUN"] }
  ]
}
```

Signals go by the names of their elements. The recorder always keeps the last samples. When `START` turns on, it adds the samples from that scan on until it has `length` of them, and then stops. To cover a longer time, let `rate_div` take a sample only every so many scans. Up to four entries in `levels` record at the same time, each with a trigger of its own if you like.

> **Key idea:** A row holds the values at the end of one scan. It shows the inputs together with what the program made of them.

### Worked example: record the start of the pump

The script adds the lines above to the pump, and turns START on for two scans. The program grows from 293 to 331 bytes:

```output
after scan  4: state 1
after scan  5: state 2
after scan 11: state 3
   ms  START STOP RUN
  130    0    0    0
  140    0    0    0
  150    0    0    0
  160    1    0    1   <- trigger
  170    1    0    1
  180    0    0    1
  190    0    0    1
  200    0    0    1
```

`RUN` turns on in the same scan as `START`, and stays on after it. To get such a record, a program on the computer does the following:

1. It asks for the state with `GET_EVENT_STATUS`: off (0), waiting (1), recording (2), or complete (3).
2. It reads a complete record with `READ_EVENT`, piece by piece. Each row starts with the time in microseconds, and the oldest row comes first.
3. It sends `ARM_EVENT`. Until then, the board keeps the record, and ignores further triggers.

> **Important:** Records are only in RAM. They are gone after a power failure, and after you load, swap, or reset a program. They also share the [workspace](08-scan-cycle.md#image) with the program. Each sample takes 8 bytes for the time, and 1 byte for a Boolean signal, 4 for a number, or 8 for a complex number. The example needs 8 × 11 = 88 bytes.

The [compiler guide](../COMPILER_GUIDE.md#event-recorder) lists all settings.

<a id="changes"></a>

## A list of changes

A record shows a short time in detail. To see what a machine did over an hour, let the board list the *changes* of its Boolean signals instead. Protection relays call such a list a *sequence of events recorder*, or SER, and that is the name of its section in the circuit:

```json
"ser": {
  "capacity": 20,
  "channels": ["START", "STOP", { "address": "RUN", "trigger": "both" }]
}
```

After every scan, the board compares up to 64 signals with the scan before. Each one that changed gets an entry with the time of the scan, the signal, and its new value. With `"trigger": "rising"`, only turning on counts, and with `"falling"`, only turning off.

### Worked example: a run of the pump

The script presses START for 0.18 seconds, and STOP 2.5 seconds after it. Then it reads the list:

```output
number  time (ms)  signal
     1       1230  START on
     2       1230  RUN   on
     3       1410  START off
     4       3730  STOP  on
     5       3730  RUN   off
     6       3850  STOP  off
newest change: 6
```

`RUN` follows `START` and `STOP` in the same scan, so the times are equal. Within one scan, the entries have the order of `channels`.

Every change has a number that only goes up. The computer sends the last number it has, and gets the changes after it. When the list is full, the newest change replaces the oldest one. The computer notices, because numbers are missing.

> **Important:** This list is only in RAM too, and is gone after the same events as a record. It takes 16 bytes of the workspace for each change, and 8 more. The example needs 328 bytes.

The [compiler guide](../COMPILER_GUIDE.md#sequence-of-events) lists all settings.

## Reset

*Reset* starts the loaded program over. Outputs go off, timers and counters begin again, and registers get their starting values, also the [retained](14-storage-and-swaps.md#retained) ones. Presets, constants, and the scan rate stay. This applies to the packet, to `le control reset`, and to `reset` in the terminal.

The script shows it:

```output
Reset                              ACK   00
Start                              ACK   00
status of the next scan: 0
```

> **Caution:** Reset doesn't stop the program. If it was running, the next scan works with the inputs again, and may turn outputs on. To keep the outputs off, stop the program first.

After a stop, outputs with a [safe value](04-circuits-and-elements.md#safe) take it, and all others keep the last value that the program gave them. Boards that can do this set bit 9 of the feature flags in the answer to `GET_CAPS`. Older firmware ignores safe values.

<a id="terminal"></a>

## The terminal

The terminal understands words instead of packets. Type `help` for a list. The most useful commands are `info`, `slots`, `select 1`, `run`, `stop`, `io`, and `pulse START 0.5`. To try it without a board, use the simulator:

```powershell
build/guide/tools/le.exe sim -i
```

Packets and the terminal can share one port. `le_comms_cli_pump` recognizes a packet by its first byte, `0xAA`, which isn't a letter.

## Security

> **Important:** The serial port has no password, no encryption, and no user names. Anyone who can send bytes to it can start, stop, and set signals. A [signature](09-program-file.md#sign) protects only against foreign *programs*, and only if your firmware sets a key.

Treat the port like the inside of the cabinet. Don't connect it to a network or a radio module without something in front that checks who is talking.

## What to remember

- A packet has a start byte, a command, a sequence number, a length, a payload, and a CRC-16.
- An upload goes to a slot that isn't active, and runs after you select the slot.
- Reset starts the loaded program over, with its own settings.
- To see single scans, record them on the board, and read the record afterward.
- To see what happened over a longer time, let the board list the changes of its signals.
- Whoever reaches the serial port controls the machine.

Next, [Custom nodes](16-custom-nodes.md) adds your own C code to the elements.
