# Port a board

The runtime doesn't know what a pin is. It asks for one through a table of functions, and your *port* fills in that table for one board. This chapter shows what a port consists of, in which order to write it, and what the ports in the repository can do today.

> **In this chapter:** You learn the following:
>
> - Which files a port needs.
> - Which functions to write first.
> - How to keep the compiler and the firmware in agreement.

<a id="pieces"></a>

## The pieces

The following figure shows the files around the runtime.

![The main loop calls the runtime, which calls the port through le_hal_t. Board settings configure the runtime and have to agree with the board profile.](figures/13-port.svg "The runtime and its port")

You write or adapt four things:

| File | What it holds |
| --- | --- |
| `le_port.c`, `le_port.h` | The functions that touch the hardware |
| `le_board_config.h` | Sizes and features of the runtime on this board |
| A `.leconfig` file | The same limits, for the compiler |
| Your `main.c` | Starting things up, and the [main loop](08-scan-cycle.md#loop) |

The folder `ports/template` has a version of the first two to start from.

> **Note:** The settings in the template don't build as they are. `ports/template/le_board_config.h` uses a few names that the runtime doesn't define. Compare each name with `src/runtime/include/le_config.h`, which holds all settings with their defaults and a comment.

<a id="hal"></a>

## The table of functions

The table is the structure `le_hal_t` in `le_hal.h`. The following table groups its members by when you need them.

| Group | Members | Needed for |
| --- | --- | --- |
| Time | `get_time_ms`, `get_time_us` | Everything |
| Digital pins | `gpio_read`, `gpio_write` | Digital inputs and outputs |
| Serial port | `uart_available`, `uart_read`, `uart_write` | Uploads, packets, and the terminal |
| Analog pins | `adc_read`, `adc_read_raw`, `dac_write` | Analog inputs and outputs |
| Program storage | `storage_read`, `storage_erase_sector`, `storage_write_page`, `storage_get_xip_ptr` | Programs that survive a restart |
| Retained values | `nvram_read`, `nvram_write`, and two more | [Retained registers](14-storage-and-swaps.md#retained) |
| Buses | `i2c_write`, `i2c_read`, `i2c_write_read`, `spi_transfer` | The elements `I2C` and `SPI` |
| Extensions | `ext_call`, `get_custom_nodes_json` | [Custom nodes](16-custom-nodes.md) |

A digital input can be this short:

```c
static bool port_gpio_read(uint8_t pin)
{
    return (MY_GPIO->IDR >> pin) & 1u;
}

static const le_hal_t s_hal = {
    .gpio_read   = port_gpio_read,
    .get_time_us = port_get_time_us,
    /* ... */
};
```

Besides the table, the main loop needs `le_port_read_inputs` and `le_port_write_outputs`, which copy all pins at once. `le_port_deenergize_outputs` turns everything off, for use after a fault. Keep writing the outputs while the program is stopped, so that the [safe values](04-circuits-and-elements.md#safe) reach the pins.

<a id="order"></a>

## An order that works

To find problems one at a time, go through the following steps, and test each one before the next:

1. **Time.** Let an LED blink with `get_time_us`.
2. **A program in the firmware.** Compile the pump with `le compile -c program.h`, which writes it as a C array. Load the array with `le_loader_load`, and run the main loop.
3. **Digital pins.** Press START, and watch the output.
4. **The serial port.** Receive in an interrupt, and store the bytes in a ring buffer. Open a terminal with `le term -p COM3`, and type `info`.
5. **Storage in memory.** Keep the program slots in an array first. Uploads then work until you turn the power off.
6. **Storage in flash.** Replace the array.
7. **Analog pins,** and whatever else you need.

> **Tip:** Set outputs to a safe state before anything else in `main`, and not after the runtime has started. A board that restarts in the middle of something has outputs in an unknown state until then.

<a id="agree"></a>

## Keep both sides in agreement

The firmware has its limits from `le_board_config.h`, and the compiler from the `.leconfig` file. If they differ, the compiler accepts programs that the board refuses, or the other way around. The following table shows the pairs that matter most.

| Meaning | In the firmware | In the profile | Default |
| --- | --- | --- | ---: |
| Memory for signals and states | `LE_RAM_WORKSPACE_BYTES` | `workspace_bytes` | 2048 |
| Number of slots | `LE_MAX_CONFIG_SLOTS` | `config_slots` | 3 |
| Size of a slot | `LE_SLOT_SIZE_BYTES` | `slot_size_bytes` | 2048 |
| Speed | `LE_NS_PER_ABSTRACT_CYCLE` | `ns_per_abstract_cycle` | 600 |
| Protection elements | `LE_ENABLE_PROTECTION` | `features.protection` | On |
| [Records of signals](15-communicate.md#records) | `LE_ENABLE_EVENT_REC` | `features.event_recorder` | On, except on AVR |

To avoid writing the profile by hand, read it from the running board:

```powershell
build/guide/tools/le.exe board -p COM3 -o my_board.leconfig
```

The profile also lists your [custom nodes](16-custom-nodes.md), and names for pins.

### Worked example: does the feeder fit on an ATmega328P?

The profile in `ports/avr/atmega328p.leconfig` has slots of 512 bytes, and no protection elements. The feeder relay has a program of 610 bytes and uses a relay. It fails both conditions, and the compiler says so:

```output
Board Validation Error: Compiled binary size (610 bytes) exceeds slot storage capacity (512 bytes)
of target board 'Arduino Uno (ATmega328P)'.
```

The pump does fit. At 3000 ns per cycle, its scan is estimated at $1.5 \cdot 11 \cdot 3 = 49.5\ \mu\text{s}$.

<a id="ports"></a>

## The ports in the repository

There are ports for three families of microcontrollers: `ports/stm32`, `ports/avr`, and `ports/rp2040`. Treat them as a starting point.

> **Limitation:** The STM32 port isn't complete. Its storage is an array in memory, so programs are gone after a restart. Reading the ADC and the serial port returns nothing yet. No part of this guide was tested on a board.

The [platform guide](../PLATFORM_GUIDE.md) and the [guide to ports](../PORTS.md) have recipes for flash memory, interrupts, and two cores.

## What to remember

- A port is one table of functions and three helpers for the main loop.
- Start with time and a built-in program, and add one thing at a time.
- The limits are in two files. Keep them equal, or read the profile from the board.

Next, [Storage and swaps](14-storage-and-swaps.md) explains where programs live on the board.
