# Storage and swaps

A board can hold several programs, and change between them while a machine runs. It can also keep values when the power goes off. This chapter shows how both work, and what a swap takes over from the old program.

> **In this chapter:** You learn the following:
>
> - What happens to an upload before it can run.
> - What differs between selecting and swapping a program.
> - How to keep values over a restart.

## Slots

Flash memory is divided into *slots*, three by default. One of them is active. The following figure shows the way of an upload.

![An upload goes to a hidden copy, where it is checked. Only a valid program is copied to a slot. The active slot feeds the virtual machine.](figures/14-slots.svg "From an upload to the virtual machine")

An upload first goes to a hidden slot. When it's complete, the board checks it like any [program file](09-program-file.md#checks), and only then copies it to the slot that you asked for. So a broken connection can't destroy a program that works. The board refuses uploads to the active slot.

Boards with a single buffer in memory, or none, keep the hidden copy in flash. They check it there, a few bytes at a time, before they erase the slot.

A board with RAM to spare can keep the hidden copy in RAM instead, and run its slots straight from flash: set `LE_STORAGE_PARTITION_MODE` to `LE_STORAGE_PARTITION_RAM_UPLOAD`. This takes one slot of RAM and no flash for the hidden copy, and the port needs `storage_get_xip_ptr`. With such a board, one large slot is a good choice, for example 128 KB.

With only one slot, an upload replaces the program that runs. The board checks the whole upload first, and refuses a broken one while the old program keeps running. Only a valid upload stops the old program, and the new one starts as soon as it's in flash.

> **Caution:** If the power goes off while the board writes the program to the slot, the slot is left empty or damaged. The board then refuses to start it, and a restart [picks another program](#start-slot). Upload again to repair the slot.

<a id="start-slot"></a>

### After a restart

A board can remember which slot was selected last. After a restart, `le_storage_autostart_or_demo` tries these in order, and takes the first one that isn't empty or damaged:

1. The slot that was selected or swapped to last
2. Slot 0
3. The built-in program of the firmware

An upload alone changes nothing. The new program starts after a restart only if you have selected it, as `le upload -r` does.

For this, the board needs a place in flash, which is one more entry in the table of its slots, with the number `LE_SLOT_START_RECORD`. Give it at least two blocks that can be erased separately. The runtime writes a new record behind the last one, and erases a block only when the last record is in another one. So the power can fail at any moment, and a valid record is left. Without the entry, the board starts with slot 0.

<a id="swap"></a>

## Select or swap

There are two ways to change to another slot:

- **Select** loads the program from the start. All outputs, registers, and timers begin at their starting values. Use it when the machine is stopped.
- **Swap** replaces the program between two scans, and carries on where the old one was. Outputs stay as they are, and timers go on.

The packet protocol and the `upload` command use *select*. *Swap* is available as a command in the terminal, and as the function `le_storage_swap_slot_online`.

<a id="takes-over"></a>

### What a swap takes over

A swap keeps what the program has worked out, and takes the settings from the new program:

| Keeps from the old program | Takes from the new program |
| --- | --- |
| Outputs and latches | Constants |
| The time that has passed in a timer, and the count of a counter | Presets |
| The integral of a `PID`, and the history of a filter | Gains and coefficients |
| How far a relay has come on its way to a trip | Pickups, curves, and limits |

The script `ch14_swap.py` shows it. It overloads the pump for one second, and then swaps in three different programs:

```output
Swap in the same program, one second into an overload
  right after the swap: pump=1
  the pump stops 1.00 s after the swap
Swap in a delay of 5 s
  right after the swap: pump=1
  the pump stops 4.00 s after the swap
  after a normal load it waits 5.00 s
Swap in a limit of 180 A
  right after the swap: pump=1
  at 150 A the pump keeps running
  after a normal load it keeps running
```

In the first case, the pump doesn't stop, and the timer remembers that a second has passed. In the second case, the new delay of 5 s counts, and one second of it is already over. In the third case, 150 A is no longer an overload.

The following rules cover the special cases:

- A register that nothing in the new program writes, such as a setpoint, keeps a value that someone has set from outside. If the new program starts it with another value than the old one did, the new value wins.
- A moving average, `RMS`, or `MEDIAN` starts empty if its window has another size.
- A bus device starts again if its address or its startup data has changed.

> **Caution:** The swap finds states by their type and number, registers by their number, and aliases by their name. It doesn't know the names of your elements. If you add a timer in front of an existing one in the file, the new timer gets the elapsed time of the old one, and the old one gets none.

So use a swap when the timers, filters, and relays stay in the same order. For a larger change, stop the machine, and select the new program. A swap copies at most 256 Boolean, 128 floating-point, 128 integer, and 64 complex registers, and 1024 bytes of state. What is beyond that starts from the new program.

<a id="retained"></a>

## Keep values when the power goes off

Some values have to survive, such as a total or a setpoint. Mark a register for this with `retentive`:

```json
{ "name": "TOTAL_L", "type": "FLOATREGISTER", "retentive": true }
```

Besides registers, latches can be retentive. Other elements can't, and the compiler tells you so. To keep their value, connect them to a register. In an [HDL block](05-hdl-blocks.md#registers), write `retain reg`.

The board saves them by itself, whenever they change, and restores them when it loads the program, after a reset, and after a power cycle. It keeps two more things there when it has room: the [list of changes](15-communicate.md#changes), and finished [records of signals](15-communicate.md#records).

A program gets back only the values that it saved itself. The compiler marks them with a number made from the names and types of the retained elements. Upload the same program again, or one with more logic but the same retained elements, and the values come back. Rename a retained element, or change its type, and the program starts from its own values. A board keeps the values of a few programs at once: one for each slot, and one more.

### Where the values go

The board has one region for this, of one of three kinds:

| Kind | Examples | Survives |
| --- | --- | --- |
| RAM | An array, while you bring the board up, and the simulators | A reset and a new upload, not a power cycle |
| Bytes | FRAM, MRAM, EEPROM, RAM with a battery | Everything |
| Flash | Sectors of the chip's own flash, or a flash chip | Everything |

The runtime lays the region out by itself, and uses it the same way for all three kinds: each save goes behind the last one, and counts only once its last byte is written. If the power fails in the middle of a save, the board comes back with the save before it. When the region fills, the board clears the oldest sector, so the wear is spread over all of them.

### When the board saves

On flash, the board saves a retained value at most once a second, and a new entry in the list of changes within 10 seconds. On FRAM and RAM it saves at once. A finished event record is saved at once on every kind. A port can change the times with `le_nvram_set_policy`.

So on flash, a change in the last second before the power goes off can be lost. A board with a power-fail warning, such as a comparator on the supply, avoids that: it calls `le_nvram_power_fail`, and the board saves everything at once. The room for that save is erased ahead of time, so it needs no erase, which would take too long.

If the region is too small for everything, the board keeps the retained values first, then the list of changes, then the records. The terminal command `status` shows what it keeps. The compiler works this out ahead with the same rule, `le_nvram_plan`, from the board profile's `nvram_total_bytes` and `nvram_block_size`: retained values that don't fit are an error, and a list of changes or records that don't fit are a warning.

### Worked example: how long does flash last?

Suppose that a program keeps 64 bytes of values, on a board with 16 sectors of 4096 bytes. Each save takes about 100 bytes with its checksums, so about 40 saves fill a sector, and the board erases each sector once per $16 \cdot 40 = 640$ saves. With 100,000 erases per sector:

```math
640 \cdot 100\,000 = 64\ \text{million saves}
```

If a value changes all the time, the board saves once a second, and that's about two years. A lockout that trips a few times a year never comes close. The terminal command `status` shows the wear.

## What to remember

- Select starts a program fresh. Swap keeps times, counts, and outputs, and takes the settings from the new program.
- Retained values, the list of changes, and records survive a restart. The board saves them by itself, into a region of RAM, FRAM, or flash.

Next, [Communicate with a board](15-communicate.md) shows how programs and values travel over the serial port.
