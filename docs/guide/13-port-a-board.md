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

You write or adapt the following files:

| File | What it holds |
| --- | --- |
| `le_port.c`, `le_port.h` | The functions that touch the hardware |
| `le_board_config.h` | Sizes and features of the runtime on this board |
| `le_board_config.c` | Where the program slots are, and your [custom nodes](16-custom-nodes.md) |
| A `.leconfig` file | The same limits, for the compiler |
| `main.c` | Starting things up, and the [main loop](08-scan-cycle.md#loop) |

The folder `ports/template` has all of them except the profile. Everything that depends on your hardware is marked with `TODO`. All settings, with their defaults and a comment, are in `src/runtime/include/le_config.h`.

<a id="build"></a>

## Build the firmware

The template compiles before you change anything. That gives you a build that works, to which you add one thing at a time. You need CMake, Ninja, and the compiler `arm-none-eabi-gcc`. Copy `ports/template`, or try it in place:

```powershell
build/Release/le.exe compile docs/guide/examples/pump.json -c ports/template/program.h
cmake -S ports/template -B build/my_board -G Ninja
cmake --build build/my_board
```

The first command writes the pump as a C array. It is the *built-in program*, which runs until you select a slot with an upload, or put a program in slot 0. The result of the last command links, but doesn't start on a board, because the startup code and the linker script of your chip are missing. `CMakeLists.txt` says where they go.

In a project that uses CMake already, two lines add the runtime:

```cmake
add_subdirectory(LogicElements)
target_link_libraries(my_firmware PRIVATE le_runtime)
```

`le_runtime` has no library of its own. Its files are compiled as a part of your firmware, with your processor options, and with your `le_board_config.h` if its folder is one of the include folders of your target. In a build for another processor, the compiler `le`, the simulator, and the tests are left out.

> **Tip:** `main.c` keeps the virtual machine, the storage, and the terminal in static variables. Together they take several kilobytes, which is more than the whole stack of many boards. A stack of 4 KB is enough for everything else, also for a [swap](14-storage-and-swaps.md). If your firmware sets a key for [signatures](09-program-file.md#sign), give it 8 KB.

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
2. **The built-in program.** Compile the pump with `le compile -c program.h`, and run the main loop of the template.
3. **Digital pins.** Press START, and watch the output.
4. **The serial port.** Receive in an interrupt, and store the bytes in a ring buffer. Open a terminal with `le term -p COM3`, and type `info`.
5. **Storage in memory.** Keep the program slots in an array first. Uploads then work until you turn the power off.
6. **Storage in flash.** Replace the array.
7. **Retained values.** Give the runtime a region: an array with `le_nvram_init_ram` first, then FRAM with `le_nvram_init_bytes`, or sectors of flash with `le_nvram_init_flash`. Each needs only a read, a write, and for flash an erase. A flash that can start an erase and report when it is done (`erase_start`, `erase_busy`) erases while the scan goes on. Call `le_nvram_service` in the main loop, as the template does. See [Keep values when the power goes off](14-storage-and-swaps.md#retained).
8. **Analog pins,** and whatever else you need.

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
| [Records](15-communicate.md#records) and [changes](15-communicate.md#changes) of signals | `LE_ENABLE_EVENT_REC` | `features.event_recorder` | On |

To avoid writing the profile by hand, read it from the running board:

```powershell
build/guide/tools/le.exe board -p COM3 -o my_board.leconfig
```

The profile also lists your [custom nodes](16-custom-nodes.md), and names for pins.

### Worked example: does the feeder fit on a small board?

The profile `docs/guide/examples/small_board.leconfig` describes a made-up board with slots of 512 bytes, and no protection elements. The feeder relay has a program of 610 bytes and uses a relay. It fails both conditions, and the compiler says so:

```output
Board Validation Error: Compiled binary size (610 bytes) exceeds slot storage capacity (512 bytes)
of target board 'Small board'.
Board Validation Error: Circuit uses Protection & Control features, but target board 'Small board'
has protection disabled.
```

The pump does fit. At 2000 ns per cycle, its scan is estimated at $1.5 \cdot 11 \cdot 2 = 33\ \mu\text{s}$.

<a id="ports"></a>

## The ports in the repository

There are ports for two families of microcontrollers. Treat them as a starting point.

| Folder | Board | What you get |
| --- | --- | --- |
| `ports/rp2040` | Raspberry Pi Pico | Firmware that you can copy to the board, with uploads over USB. It needs the Pico SDK. |
| `ports/stm32` | STM32F401RE (Nucleo) | The files for a project from STM32CubeMX, which makes the startup code |

To build the firmware for the Pico, set `PICO_SDK_PATH` to the folder of the SDK, and run the following commands. If you cloned the SDK with Git, run `git submodule update --init lib/tinyusb` in its folder first, which gets the USB driver.

```powershell
build/Release/le.exe compile docs/guide/examples/pump.json `
    -b ports/rp2040/rp2040_pico.leconfig -c ports/rp2040/program.h
cmake -S ports/rp2040 -B build/pico -G Ninja
cmake --build build/pico
```

The result is `build/pico/logic_elements.uf2`. The Pico uses the `main.c` of the template. Hold the button BOOTSEL while you plug the board in, and copy the file to the drive that appears.

The same USB cable is then the serial port. Your computer shows it as a new port, such as COM5, and the baud rate doesn't matter. Upload a program, and look at the board with the terminal:

```powershell
build/Release/le.exe compile docs/guide/examples/pump.json `
    -b ports/rp2040/rp2040_pico.leconfig -o pump.lebin
build/Release/le.exe upload pump.lebin -p COM5 -r
build/Release/le.exe term -p COM5
```

Programs are in the last 28 KB of the flash, and run from there. They survive a restart, and also new firmware, which goes to the start of the flash. While the board writes to the flash, the scan waits, for about 50 ms at a time. So don't upload while the machine needs its outputs on time.

> **Limitation:** Neither port is complete. The port for the Pico doesn't read its ADC, and keeps no [retained values](14-storage-and-swaps.md#retained), so they are gone after a restart. The STM32 port keeps programs in memory, too, receives nothing from the serial port yet, and doesn't read its ADC. Every change to the repository is checked by [compiling both](17-build-test-extend.md#automatic), but no part of this guide was tested on a board.

The [platform guide](../PLATFORM_GUIDE.md) and the [guide to ports](../PORTS.md) have recipes for flash memory, interrupts, and two cores.

## What to remember

- A port is one table of functions and three helpers for the main loop.
- The template builds as it is. Start with time and a built-in program, and add one thing at a time.
- The limits are in two files. Keep them equal, or read the profile from the board.

Next, [Storage and swaps](14-storage-and-swaps.md) explains where programs live on the board.
