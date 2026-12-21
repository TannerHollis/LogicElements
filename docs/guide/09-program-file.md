# The program file

A program travels over a serial line, waits in flash memory, and then controls a machine. If a single bit is wrong, nobody should find out from the machine. This chapter shows how a `.lebin` file is built, and how the loader
makes sure that it's whole.

> **In this chapter:** You learn the following:
>
> - Which parts a program file has.
> - What the checksums catch, and what they don't.
> - How to sign a program, and what the board has to do for it.

<a id="layout"></a>

## The layout

A file starts with a header of 20 bytes: the letters `LEB2`, the version of the format, flags, the size, and the number of chunks. Then follow the *chunks*. Each has a header of 16 bytes with its name, its length, and a checksum, and then its content.

The following figure shows the program of the pump.

![The file header, followed by the chunks HEAD, INST, STAT, SIMG, RIMG, and TIME, drawn to scale.](figures/09-container.svg "The 293 bytes of the pump")

The script `ch09_container.py` takes the file apart:

```output
magic LEB2, version 13, flags 1, 293 bytes, 6 chunks
HEAD  at  20   44 bytes  crc 1718397B  ok
INST  at  80   64 bytes  crc 731328BE  ok
STAT  at 160    8 bytes  crc 755B53FA  ok
SIMG  at 184   31 bytes  crc 5035F350  ok
RIMG  at 231   20 bytes  crc BB18E3CA  ok
TIME  at 267   10 bytes  crc 6411068B  ok
```

More than a third of this small file is headers. Larger programs add mostly instructions, at eight bytes each.

<a id="chunks"></a>

## The chunks

A file holds only the chunks that its circuit needs. The following table lists them all.

| Chunk | Holds | When it's there |
| --- | --- | --- |
| `HEAD` | The number of instructions, pins, and registers | Always |
| `INST` | The instructions | Always |
| `BLCK` | Lists of addresses for [block calls](06-compiler.md#instruction) | With multiplexers, relays, or custom nodes |
| `STAT` | How many timers, filters, and so on there are | With elements that have a state |
| `SIMG` | The state image, with their [settings](06-compiler.md#settings) | With elements that have a state |
| `RIMG` | Starting values of registers | With constants or registers that don't start at 0 |
| `ALIS` | [Aliases](04-circuits-and-elements.md#aliases) and their addresses | With aliases |
| `TIME` | The estimated cycles, and the scan rate | Always in the examples of this guide |
| `RATE` | Which instructions run less often | With [multi-rate execution](10-timing.md#multi-rate) |
| `NVMD` | Registers to keep when the power goes off | With [retained values](14-storage-and-swaps.md#retained) |
| `EVRC` | What to record, and when | With an [event recorder](15-communicate.md#records) |
| `SERC` | Which changes to list | With a [list of changes](15-communicate.md#changes) |
| `SAFE` | Safe values of outputs | With a [`safe_state` or `safe_value`](04-circuits-and-elements.md#safe) |
| `BPRP` | Settings for the firmware of the board | With board properties |
| `SIGN` | A signature | After signing |

<a id="checks"></a>

## What the loader checks

Before the loader copies anything, it goes through the whole file. It checks the following:

- The letters at the start, and the version.
- The checksum of the header, and the one of every chunk.
- That all chunks end within the file.
- That the program fits into the workspace, and into the number of pins.
- The signature, if the firmware has a key.

If a check fails, the loader returns a negative status, and the program doesn't run. The following table lists the ones that you're most likely to see.

| Status | Meaning |
| --- | --- |
| -2, -3 | Not a program, or another version of the format |
| -4 | A checksum is wrong |
| -5 | Too large for the board |
| -6 | An address or index is out of range |
| -7 | An unknown instruction |
| -10 | The estimated scan takes longer than the period |
| -15, -16 | The signature is missing, or wrong |

The script changes one bit in the file and tries to load it:

```output
one flipped bit: load returned status -4
```

The checksum is a CRC-32, the same one as in ZIP files. It finds every single wrong bit, and nearly all other damage. It doesn't protect against a person, because anyone who changes the file can also calculate a new checksum.

<a id="sign"></a>

## Sign a program

A signature shows that a program comes from someone who has the secret key. LogicElements uses Ed25519. The secret key stays with you, and the public key goes into the firmware.

To create a pair of keys, and to sign while you compile, use the following commands:

```powershell
build/guide/tools/le.exe compile --keygen build/mykey
build/guide/tools/le.exe compile docs/guide/examples/pump.json -o build/pump.lebin --sign build/mykey.sk
```

Signing adds a chunk with 64 bytes of signature and a header, so the file grows by 80 bytes:

```output
signed: 293 -> 373 bytes, last chunk SIGN
```

The board checks signatures only after your firmware has given the loader a key, as in the following line:

```c
le_loader_set_trusted_key(my_public_key);  /* 32 bytes; call it before you load a program */
```

> **Important:** None of the ports in the repository makes this call. Without it, the board runs unsigned programs and doesn't look at signatures. Even with it, the key protects only the *program*. Anyone who can reach the serial port can still
> [start, stop, and set signals](15-communicate.md#security).

Keep the file with the extension `.sk` out of the repository, and back it up. Whoever has it can sign programs for your boards.

## What to remember

- A program file is a header and a row of chunks, each with a checksum.
- The loader checks everything before it copies anything, and refuses a file with a single wrong bit.
- A checksum protects against accidents, and a signature against people. The board needs your public key to check signatures.

Next, [Timing](10-timing.md) asks whether a program is fast enough.
