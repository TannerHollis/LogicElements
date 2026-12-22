# Custom Board Implementer's Guide

LogicElements is designed to run on **any bare-metal microcontroller or microprocessor** with zero external dependencies, no dynamic heap allocation (`malloc`), and complete architectural portability.

This document is the **single authoritative reference** for hardware engineers, firmware developers, and board adopters bringing up LogicElements on custom hardware.

---

## Table of contents
1. [Architecture & Directory Layout](#1-architecture--directory-layout)
   - [Files to Add to Your Microcontroller Project](#files-to-add-to-your-microcontroller-project)
   - [Understanding `le_port.h` vs. `le_port.c` (Public Scan Loop vs. Private HAL Callbacks)](#understanding-le_porth-vs-le_portc-public-scan-loop-vs-private-hal-callbacks)
2. [5-Minute Fast-Track Bring-Up](#2-5-minute-fast-track-bring-up)
   - [Minimal `main.c`](#minimal-mainc)
3. [Centralized Configuration (`le_board_config.h` & `le_config.h`)](#3-centralized-configuration-le_board_configh--le_configh)
   - [Master Configuration Domains](#master-configuration-domains)
4. [Target Board Profile Specification (`.leconfig` JSON)](#4-target-board-profile-specification-leconfig-json)
5. [Physical Hardware I/O Integration](#5-physical-hardware-io-integration)
   - [Implementing Scan Helpers](#implementing-scan-helpers)
6. [Program Slot Storage (`le_board_config.c` & Flash HAL)](#6-program-slot-storage-le_board_configc--flash-hal)
   - [The Phantom Staging Slot Rule](#the-phantom-staging-slot-rule)
   - [Declarative Sector Descriptors (`le_board_config.c`)](#declarative-sector-descriptors-le_board_configc)
   - [Implementing Storage HAL Callbacks](#implementing-storage-hal-callbacks)
7. [Values Kept Through a Restart](#7-values-kept-through-a-restart)
8. [Timing Model & Scan Rate Verification](#8-timing-model--scan-rate-verification)
   - [The Circuit-Owned Scan Rate Rule](#the-circuit-owned-scan-rate-rule)
   - [Three Execution Timing Paradigms for Board Implementers](#three-execution-timing-paradigms-for-board-implementers)
9. [Live Interactive CLI & Program Uploads over UART](#9-live-interactive-cli--program-uploads-over-uart)
   - [Unified Ingestion via `le_comms_cli_pump`](#unified-ingestion-via-le_comms_cli_pump)
   - [Buffered UART Drivers with `le_ringbuf_t`](#buffered-uart-drivers-with-le_ringbuf_t)
   - [CLI Commands Available to Field Engineers](#cli-commands-available-to-field-engineers)
10. [Exposing Board Peripherals via Declarative Custom Nodes](#10-exposing-board-peripherals-via-declarative-custom-nodes)
    - [1. Declare the Node in `src/le_board_config.c`](#1-declare-the-node-in-srcle_board_configc)
    - [2. Automatic HAL Delegation](#2-automatic-hal-delegation)
    - [3. Automatic Target Profile Export (`caps` / `.leconfig`)](#3-automatic-target-profile-export-caps--leconfig)
    - [4. Configurable Board Properties (`g_board_properties[]`)](#4-configurable-board-properties-g_board_properties)
11. [Board Bring-Up Verification Checklist](#11-board-bring-up-verification-checklist)

---

## 1. Architecture & Directory Layout

LogicElements strictly separates platform-independent virtual machine logic from microcontroller hardware peripherals.

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                           APPLICATION / USER CODE                           │
│     Compiled Circuit Bytecode (.lebin) uploaded dynamically or embedded      │
└──────────────────────────────────────┬──────────────────────────────────────┘
                                       │
┌──────────────────────────────────────▼──────────────────────────────────────┐
│                    PLATFORM-INDEPENDENT RUNTIME ENGINE                      │
│                                                                             │
│   src/runtime/include/                      src/runtime/src/                │
│     ├── le_types.h (Core types & regions)     ├── le_vm.c (Instruction VM) │
│     ├── le_config.h (Engine defaults)         ├── le_process_image.c        │
│     ├── le_vm.h (Virtual machine)             ├── le_loader.c (Verifier)    │
│     ├── le_process_image.h (Registers %B,%N)  ├── le_storage.c (Multi-slot) │
│     ├── le_storage.h (Slot management)        ├── le_nvram.c (Kept values)  │
│     ├── le_nvram.h (Kept values)              ├── le_ser.c (Event logging)  │
│     ├── le_hal.h (Hardware table interface)   ├── le_cli.c (Terminal CLI)   │
│     ├── le_ringbuf.h (FIFO buffers)           ├── le_comms.c (UART packets) │
│     └── le_comms.h (Binary protocol & pump)   └── le_ringbuf.c              │
└──────────────────────────────────────┬──────────────────────────────────────┘
                                       │ via le_hal_t function table
┌──────────────────────────────────────▼──────────────────────────────────────┐
│                       BOARD-SPECIFIC PORT IMPLEMENTATION                    │
│                                                                             │
│   include/                                  src/                            │
│     ├── le_board_config.h (Hardware limits)   ├── le_board_config.c (Flash) │
│     └── le_port.h (5-function scan contract)  └── le_port.c (HAL drivers)   │
│   profiles/                                 demos/                          │
│     └── <board>.leconfig (Profile JSON)       └── test_circuit.h (ROM demo) │
└─────────────────────────────────────────────────────────────────────────────┘
```

### Files to Add to Your Microcontroller Project
1. Add the runtime to your build system:
   - With CMake, add `add_subdirectory(LogicElements)` and `target_link_libraries(my_firmware PRIVATE le_runtime)`. The files are compiled with the options of your target, and find its `le_board_config.h`. In a cross build, the compiler `le`, the simulator, and the tests are left out.
   - Without CMake (Make, Keil, IAR, STM32CubeIDE, MCUXpresso, etc.), add all files in `src/runtime/src/` and the include folder `src/runtime/include/`.
2. Copy the reference files from `ports/template/` into your project:
   - `include/le_board_config.h` & `src/le_board_config.c`: Board hardware geometry, flash sectors, and capacity limits.
   - `include/le_port.h` & `src/le_port.c`: HAL callback drivers and scan lifecycle synchronization.
   - `src/main.c`: The main loop.

### Understanding `le_port.h` vs. `le_port.c` (Public Scan Loop vs. Private HAL Callbacks)
A common question when porting LogicElements is:
*Why does `le_port.c` define dozens of functions (`port_gpio_read`, `port_adc_read`, `port_storage_read`, `port_uart_write`), but `le_port.h` only declares `get_my_mcu_hal()`, `le_port_init()`, `le_port_read_inputs()`, `le_port_write_outputs()`, and `le_port_deenergize_outputs()`?*

- **`le_port.h` is the Public Board Interface for `main.c`:**
  It exposes only the high-level scan-loop lifecycle functions needed by your microcontroller's `main()` loop to initialize hardware and synchronize physical I/O at the start and end of each PLC scan cycle.
- **`le_port.c` contains Private Driver Callbacks for `le_hal_t`:**
  All peripheral callbacks (`port_gpio_*`, `port_storage_*`, `port_uart_*`, `port_i2c_*`, `port_spi_*`) are declared `static`. They are **never called directly by application code or `main.c`**. Instead, they are packed into the `s_my_mcu_hal` struct and invoked polymorphically by the runtime VM, storage manager, comms, and CLI via the global `g_le_hal` pointer. Keeping them `static` guarantees process image consistency, avoids namespace pollution, and keeps the port interface clean.

---

## 2. 5-Minute Fast-Track Bring-Up

The folder [`ports/template`](../ports/template) compiles as it is, with programs in RAM and no pins connected. Copy it, and put your hardware in where it says `TODO`. The following commands build it with the `arm-none-eabi-gcc` compiler:

```bash
le compile my_circuit.json -c ports/template/program.h
cmake -S ports/template -B build/my_board -G Ninja
cmake --build build/my_board
```

For a Raspberry Pi Pico, use `ports/rp2040` instead of `ports/template`, and set `PICO_SDK_PATH`. The result is `build/pico/logic_elements.uf2` if you build in `build/pico`.

### Minimal `main.c`

This is the main loop of [`ports/template/main.c`](../ports/template/main.c). The Pico uses the same file. The first command writes `program.h`, which holds the array `le_default_program`.

```c
#include "le_cli.h"
#include "le_comms.h"
#include "le_hal.h"
#include "le_port.h"
#include "le_storage.h"
#include "le_vm.h"
#include "program.h"

/* These take several kilobytes, which is more than the stack of many boards */
static le_vm_t s_vm;
static le_storage_t s_storage;
static le_comms_t s_comms;
static le_cli_t s_cli;

int main(void)
{
    /* TODO: start the clocks here, if the startup code of your board doesn't */

    const le_hal_t* hal = get_my_mcu_hal();
    le_hal_set(hal); /* first, because the port may use the runtime when it starts */
    if (hal->init) hal->init();
    le_port_deenergize_outputs();

    le_vm_init(&s_vm);
    le_storage_init(&s_storage, hal);
    le_comms_init(&s_comms, &s_vm, &s_storage);
    le_cli_init(&s_cli, &s_vm, &s_storage);

    /* Runs the slot that was selected last, or slot 0, or the built-in program */
    le_storage_autostart_or_demo(&s_vm, &s_storage, 0, le_default_program, sizeof(le_default_program), NULL);

    while (1) {
        uint32_t now_us = (uint32_t)hal->get_time_us();

        if (le_vm_scan_due(&s_vm, now_us)) {
            if (s_vm.image.regs) le_port_read_inputs(&s_vm.image);
            le_vm_step_us(&s_vm, now_us); /* does nothing while the program is stopped */

            /* After a stop or a failed scan, the outputs have their safe values, so write them then, too */
            if (s_vm.image.regs) le_port_write_outputs(&s_vm.image);
            else le_port_deenergize_outputs(); /* no program */
        }

        le_comms_cli_pump(&s_comms, &s_cli, hal);
    }
}
```

---

## 3. Centralized Configuration (`le_board_config.h` & `le_config.h`)

All default compile-time limits, memory pools, core topologies, and feature flags are centralized in [`src/runtime/include/le_config.h`](../src/runtime/include/le_config.h).

Each target board overrides these defaults by providing its own `include/le_board_config.h`:
1. Passing compiler `-D` flags in CMake / Makefile.
2. Defining `-DLE_CONFIG_FILE="le_board_config.h"`.
3. Customizing the reference template from `ports/template/le_board_config.h`.

### Master Configuration Domains

The master configuration is organized into 8 distinct architectural domains:

#### 1. Processor Core & Execution Topology
- **`LE_CORE_MODE`**: `LE_CORE_SINGLE` (0, default), `LE_CORE_AMP` (1, asymmetric multiprocessing e.g. RP2040/RP2350 dual-core), `LE_CORE_SMP` (2, RTOS multithreading).
- **`LE_AMP_WATCHDOG_TIMEOUT_US`**: Inter-core scan completion watchdog timeout in microseconds (default `50000`).
- **`LE_EXEC_MODE`**: `LE_EXEC_IN_PLACE` (0, execute directly from flash ROM), `LE_EXEC_IN_RAM` (1, shadow program into SRAM).
- **`LE_DISPATCH_MODE`**: `LE_DISPATCH_AUTO` (0), `LE_DISPATCH_SWITCH` (1), `LE_DISPATCH_DIRECT` (2, computed gotos).

#### 2. Memory Hierarchy & RAM Partitioning
- **`LE_RAM_WORKSPACE_BYTES`**: Unified dynamic RAM workspace (default `2048` bytes). The loader dynamically packs all internal registers (%B, %N, %F, %C) and element state blocks (timers, relays, filters) within this pool. No static per-type register limits!
- **`LE_STORAGE_PARTITION_MODE`**: Slot RAM buffer strategy:
  - `LE_STORAGE_PARTITION_ZERO_RAM` (0): 0 bytes RAM. Slots read directly from Flash XIP.
  - `LE_STORAGE_PARTITION_SINGLE_CACHE` (1): 1 slot buffer in RAM (phantom upload buffer).
  - `LE_STORAGE_PARTITION_FULL_RAM` (2): All slots mirrored in RAM (simulation / desktop).
  - `LE_STORAGE_PARTITION_RAM_UPLOAD` (3): 1 slot buffer in RAM for the phantom upload slot only. The slots stay in flash and run from there, so the port needs `storage_get_xip_ptr`. The phantom needs no entry in `g_board_storage_sectors`. Suits boards with RAM to spare and one large slot.
- **`LE_STORAGE_BACKEND`**: `LE_STORAGE_BACKEND_FLASH` (0, on-chip/SPI flash), `LE_STORAGE_BACKEND_RAM` (1, RAM mirror).

#### 3. Program Storage & Slots
- **`LE_MAX_CONFIG_SLOTS`**: Number of user-visible program bytecode slots (default `3`).
- **`LE_SLOT_SIZE_BYTES`**: Maximum compiled `.lebin` binary program size per slot (default `2048`).

#### 4. Values Kept Through a Restart
- **`LE_NVRAM_TOTAL_BYTES`**: Bytes of the region that the port gives to `le_nvram_init_*` (default `16384`). Also goes into the board profile.
- **`LE_NVRAM_BLOCK_SIZE`**: Erase sector of that region, for flash (default `4096` bytes).
- **`LE_NVRAM_MAX_SECTORS`**: Most sectors one region may have (default `64`).

The port chooses the kind of region in code, not here: see [section 7](#7-values-kept-through-a-restart).

#### 5. Physical Hardware I/O Capacity
- **`LE_MAX_DIGITAL_IN`**: Maximum physical digital input pins (`%DIN`, default `64`).
- **`LE_MAX_DIGITAL_OUT`**: Maximum physical digital output pins (`%DOUT`, default `64`).
- **`LE_MAX_ANALOG_IN`**: Maximum physical ADC channels (`%AIN`, default `16`).
- **`LE_MAX_ANALOG_OUT`**: Maximum physical DAC/PWM channels (`%AOUT`, default `16`).

#### 6. Subsystem Feature Switches & Automatic Cascades
Disable subsystems not needed on constrained MCUs to strip unused opcodes and save Flash/RAM (see the **[Runtime VM Size and Feature Breakdown](ARCHITECTURE.md#runtime-vm-size-and-feature-breakdown)** for exact Flash and static RAM costs per feature):
```c
#define LE_ENABLE_PROTECTION    1  // P&C relays (OVERCURRENT, DIST_21, DIFF_87)
#define LE_ENABLE_COMPLEX       1  // Complex arithmetic, phasors & %C registers
#define LE_ENABLE_ANALOG        1  // Analog channels (%AIN, %AOUT)
#define LE_ENABLE_DSP           1  // DSP filters (DFT, BIQUAD, RMS, MEDIAN)
#define LE_ENABLE_SERIAL_BUS    1  // Hardware I2C / SPI opcodes
#define LE_ENABLE_CRYPTO        0  // Ed25519 / HMAC program verification
#define LE_ENABLE_FPU           1  // Hardware floating-point unit
```
*Dependency cascades are automatic*: If `LE_ENABLE_PROTECTION` is `1`, `LE_ENABLE_COMPLEX` and `LE_ENABLE_ANALOG` are automatically enabled.

#### 7. Math & Numerical Stability
- **`LE_DIV_BY_ZERO_POLICY`**: `LE_DIV_BY_ZERO_ZERO` (0, default), `LE_DIV_BY_ZERO_INFINITY` (1), `LE_DIV_BY_ZERO_SATURATE` (2).
- **`LE_FLUSH_NAN_TO_ZERO`**: Sanitize NaN/Inf inputs to 0.0 (default `1`).
- **`LE_MAX_RAW_SAMPLES`**: Raw sample buffer for high-rate acquisition / DFT (default `64`).
- **`LE_MOVING_AVG_MAX_WINDOW`**, **`LE_RMS_MAX_WINDOW`**, **`LE_MAX_MEDIAN_WINDOW`**, **`LE_MAX_LUT_POINTS`**: leave these as they are. The compiler `le` writes states of exactly these sizes into the programs.

#### 8. Timing Model & Communications
- **`LE_NS_PER_ABSTRACT_CYCLE`**: Port-calibrated worst-case execution time (nanoseconds) per abstract cycle (default `600`).
- **`LE_DEFAULT_SCAN_DT_SEC`**: Fallback scan delta-time in seconds (default `0.001f` = 1 kHz).
- **`LE_COMMS_MAX_PAYLOAD`**: Maximum packet payload size (default `128` bytes).
- **`LE_COMMS_SYNC_BYTE`**: Framing synchronization byte (default `0xAA`).
- **`LE_COMMS_CLI_RX_CHUNK_SIZE`**: Batch reception chunk size for `le_comms_cli_pump` (default `32` bytes).
- **`LE_RINGBUF_DEFAULT_SIZE`**: Default capacity for `le_ringbuf_t` FIFO buffers (default `256` bytes).

---

## 4. Target Board Profile Specification (`.leconfig` JSON)

The `.leconfig` file tells the compiler and desktop design tools the exact limits, pin aliases, and capabilities of your board so designers can never generate invalid logic.

Place `<your_board>.leconfig` in `profiles/<your_board>.leconfig` (or `ports/<your_board>/`):

```json
{
  "device": {
    "name": "My Custom Industrial Controller",
    "firmware_version": "1.0",
    "protocol_version": 4
  },
  "limits": {
    "digital_inputs": 16,
    "digital_outputs": 16,
    "analog_inputs": 4,
    "analog_outputs": 2,
    "workspace_bytes": 16384,
    "config_slots": 3,
    "slot_size_bytes": 4096,
    "ns_per_abstract_cycle": 350,
    "nvram_total_bytes": 16384,
    "nvram_block_size": 4096
  },
  "features": {
    "protection": true,
    "complex": true,
    "analog": true,
    "dsp": true,
    "serial_bus": true
  },
  "properties": [
    {
      "key": "nominal_freq",
      "display_name": "Nominal Frequency",
      "category": "Power System",
      "description": "AC system base frequency (Hz)",
      "type": "float",
      "default": 60.0,
      "min": 45.0,
      "max": 70.0
    }
  ],
  "pin_map": {
    "inputs": {
      "%DIN0": {"alias": "ESTOP", "pin": "PA0", "desc": "Emergency Stop (NC)"},
      "%DIN1": {"alias": "START_PB", "pin": "PA1", "desc": "Start Pushbutton (NO)"}
    },
    "outputs": {
      "%DOUT0": {"alias": "MOTOR_CONTACTOR", "pin": "PB0", "desc": "Main Motor Contactor"},
      "%DOUT1": {"alias": "RUN_LAMP", "pin": "PB1", "desc": "Running Pilot Lamp"}
    },
    "analog": {
      "%AIN0": {"alias": "LINE_CURRENT", "pin": "PC0", "desc": "CT Analog Input (0-3.3V)"}
    }
  },
  "custom_nodes": []
}
```

> **Tip:** You can dump this JSON directly from your board at runtime by connecting over UART and running the CLI command:
> ```bash
> caps
> ```

---

## 5. Physical Hardware I/O Integration

In `le_port.c`, create pin tables mapping process-image indices to microcontroller pins:

```c
typedef struct {
    GPIO_TypeDef* port;
    uint16_t      pin;
} bsp_gpio_pin_t;

static const bsp_gpio_pin_t INPUT_MAP[] = {
    { GPIOA, GPIO_PIN_0 }, // %DIN 0
    { GPIOA, GPIO_PIN_1 }, // %DIN 1
};
#define NUM_INPUTS (sizeof(INPUT_MAP) / sizeof(INPUT_MAP[0]))

static const bsp_gpio_pin_t OUTPUT_MAP[] = {
    { GPIOB, GPIO_PIN_0 }, // %DOUT 0
    { GPIOB, GPIO_PIN_1 }, // %DOUT 1
};
#define NUM_OUTPUTS (sizeof(OUTPUT_MAP) / sizeof(OUTPUT_MAP[0]))
```

### Implementing Scan Helpers
```c
void le_port_read_inputs(le_process_image_t* img)
{
    if (!img) return;

    /* 1. Sample Digital Inputs (%DIN) */
    for (uint8_t i = 0; i < NUM_INPUTS; i++) {
        bool state = (HAL_GPIO_ReadPin(INPUT_MAP[i].port, INPUT_MAP[i].pin) == GPIO_PIN_SET);
        le_process_image_set_bool(img, LE_ADDR_MAKE_DIN(i), state);
    }

    /* 2. Sample Analog Inputs (%AIN) */
    #if LE_ENABLE_ANALOG
    for (uint16_t ch = 0; ch < img->ain_count; ch++) {
        float volts = bsp_adc_read_voltage(ch); // e.g. 0.0 to 3.3V
        le_pi_set_ain(img, ch, volts);
    }
    #endif
}

void le_port_write_outputs(const le_process_image_t* img)
{
    if (!img) return;

    /* 1. Flush Digital Outputs (%DOUT) */
    for (uint8_t i = 0; i < NUM_OUTPUTS; i++) {
        bool state = le_process_image_get_bool(img, LE_ADDR_MAKE_DOUT(i));
        HAL_GPIO_WritePin(OUTPUT_MAP[i].port, OUTPUT_MAP[i].pin, state ? GPIO_PIN_SET : GPIO_PIN_RESET);
    }

    /* 2. Flush Analog Outputs (%AOUT) to DAC / PWM channels */
    #if LE_ENABLE_ANALOG
    for (uint16_t ch = 0; ch < img->aout_count; ch++) {
        float val = le_pi_get_aout(img, ch);
        bsp_dac_write_voltage(ch, val);
    }
    #endif
}

void le_port_deenergize_outputs(void)
{
    /* Safety Interlock: de-energize all physical outputs, for example when no program is loaded */
    for (uint8_t i = 0; i < NUM_OUTPUTS; i++) {
        HAL_GPIO_WritePin(OUTPUT_MAP[i].port, OUTPUT_MAP[i].pin, GPIO_PIN_RESET);
    }
    #if LE_ENABLE_ANALOG
    bsp_dac_deenergize_all();
    #endif
}
```

---

## 6. Program Slot Storage (`le_board_config.c` & Flash HAL)

LogicElements stores compiled `.lebin` programs in non-volatile flash partitions called **Configuration Slots**.

### The Phantom Staging Slot Rule
To prevent network drops or bad serial transmissions from bricking a live controller, the storage manager requires:
$$\text{Physical Flash Slots Reserved} = \text{LE\_MAX\_CONFIG\_SLOTS} + 1$$
The extra partition at index `LE_SLOT_PHANTOM` (`0xFF` / `LE_MAX_CONFIG_SLOTS`) is the **phantom scratch slot**. Incoming programs stream into the phantom slot first. Only when the full program is received and passes full IEEE 802.3 CRC32 verification is it copied to the target user slot. In the `ZERO_RAM` and `SINGLE_CACHE` modes, the check reads the phantom from flash in small pieces, before the target sector is erased. The copy itself isn't atomic: a power loss between the erase and the end of the write leaves the target slot empty or damaged, and the loader then refuses it.

### The Start Record (optional)
Add one more entry with `.slot_id = LE_SLOT_START_RECORD` (`0xFE`), and the board starts with the slot that was selected or swapped to last. Without it, the board starts with the default slot, usually 0. The entry needs at least two erase blocks (`.size_bytes` is two or more times `.erase_size`), so that a power failure can't destroy the last record. If you set `.hw_sector_id`, the blocks need consecutive numbers. `ports/rp2040/le_board_config.c` has an example.

### Declarative Sector Descriptors (`le_board_config.c`)
Rather than forcing board implementers to write manual slot offset math and sector erase boundary detection inside their HAL drivers, the layout is defined declaratively in `src/le_board_config.c`:

```c
#include "le_board_config.h"
#include "le_storage.h"

const le_storage_sector_t g_board_storage_sectors[] = {
    {
        .slot_id      = 0,
        .medium       = LE_MEDIUM_INTERNAL_FLASH,
        .phys_addr    = 0x08060000UL,
        .size_bytes   = LE_SLOT_SIZE_BYTES,
        .erase_size   = 4096,
        .page_size    = 256,
        .hw_sector_id = 5,
    },
    {
        .slot_id      = 1,
        .medium       = LE_MEDIUM_INTERNAL_FLASH,
        .phys_addr    = 0x08064000UL,
        .size_bytes   = LE_SLOT_SIZE_BYTES,
        .erase_size   = 4096,
        .page_size    = 256,
        .hw_sector_id = 6,
    },
    {
        .slot_id      = 2,
        .medium       = LE_MEDIUM_INTERNAL_FLASH,
        .phys_addr    = 0x08068000UL,
        .size_bytes   = LE_SLOT_SIZE_BYTES,
        .erase_size   = 4096,
        .page_size    = 256,
        .hw_sector_id = 7,
    },
    {
        .slot_id      = LE_SLOT_PHANTOM,
        .medium       = LE_MEDIUM_INTERNAL_FLASH,
        .phys_addr    = 0x0806C000UL,
        .size_bytes   = LE_SLOT_SIZE_BYTES,
        .erase_size   = 4096,
        .page_size    = 256,
        .hw_sector_id = 8,
    }
};

const size_t g_board_storage_sector_count = sizeof(g_board_storage_sectors) / sizeof(g_board_storage_sectors[0]);
```

### Implementing Storage HAL Callbacks
With sector descriptors defined in `src/le_board_config.c`, the runtime engine handles sector lookup, automatic pre-erase before flashing, page chunking, and `0xFF` trailing padding.

The board implementer only provides clean, low-level flash hardware primitives in `le_port.c`:

```c
static bool port_storage_read(const le_storage_sector_t* sector, uint32_t offset_in_sector, uint8_t* buf, size_t len)
{
    uint32_t addr = (sector ? sector->phys_addr : 0) + offset_in_sector;
    return bsp_flash_read(addr, buf, len);
}

static bool port_storage_erase_sector(const le_storage_sector_t* sector)
{
    uint32_t addr = sector ? sector->phys_addr : 0;
    return bsp_flash_erase_sector(addr);
}

static bool port_storage_write_page(const le_storage_sector_t* sector, uint32_t offset_in_sector, const uint8_t* buf, size_t len)
{
    uint32_t addr = (sector ? sector->phys_addr : 0) + offset_in_sector;
    return bsp_flash_page_program(addr, buf, len);
}

static const uint8_t* port_storage_get_xip_ptr(const le_storage_sector_t* sector, uint32_t offset_in_sector)
{
    if (!sector || sector->medium != LE_MEDIUM_INTERNAL_FLASH) return NULL;
    return (const uint8_t*)(sector->phys_addr + offset_in_sector);
}
```

Registered in `le_hal_t`:
```c
const le_hal_t s_my_mcu_hal = {
    // ...
    .storage_read         = port_storage_read,
    .storage_erase_sector = port_storage_erase_sector,
    .storage_write_page   = port_storage_write_page,
    .storage_get_xip_ptr  = port_storage_get_xip_ptr,
    // ...
};
```

---

## 7. Values Kept Through a Restart

The runtime keeps three things through a restart, when the program asks for them and the board has room:

1. **Retained registers** (`%B`, `%N`, `%F`, `%C`) and latches marked `retentive`: setpoints, totals, lockouts.
2. **The list of changes (SER)**, with its numbers.
3. **Finished event records**, until they are armed again.

The port gives the runtime one region, of one of three kinds, before the program is loaded:

| Call | Region | Survives |
| --- | --- | --- |
| `le_nvram_init_ram(buf, size)` | An array in RAM | A reset and a new upload |
| `le_nvram_init_bytes(&dev)` | FRAM, MRAM, EEPROM, RAM with a battery | A power cycle |
| `le_nvram_init_flash(&dev)` | 3 to 64 sectors of flash | A power cycle |

`le_nvram_device_t` holds the size, the sector size and the smallest write (flash), and three functions: `read`, `write`, and for flash `erase`. A flash that can erase in the background adds `erase_start` and `erase_busy`, and then the runtime never waits for an erase between scans. Offsets count from the start of the region. The runtime lays the region out, decides what fits (retained values first, then the list of changes, then records), and spreads the wear over all sectors.

In the main loop, between scans:

```c
le_nvram_service(now_ms);
```

It saves what changed: on flash, retained values at most once a second and new changes within 10 seconds; on bytes and RAM, at once; finished records at once everywhere. `le_nvram_set_policy` changes the times. A call can take one sector erase plus a save, or only a save with `erase_start` and `erase_busy`.

With a power-fail comparator, call `le_nvram_power_fail()` from its interrupt. The next `le_nvram_service` saves everything at once, into room that is kept erased for it.

Each save goes behind the last one with checksums and counts only once its last byte is written, so a power cut leaves the save before it. A program gets back only values that it saved itself: the compiler marks them with a number made from the names and types of the retained elements.

### Telemetry

- **Terminal**: `info` shows the kind and size of the region; `status` shows what is kept, the saves, and on flash the wear.
- **C API**: `le_nvram_get_stats(&stats)` fills `le_nvram_stats_t`.

### Example: FRAM on SPI

```c
static bool fram_read(uint32_t offset, void* buf, size_t len)
{
    uint8_t cmd[3] = { 0x03, (uint8_t)(offset >> 8), (uint8_t)offset };
    spi_select(); spi_tx(cmd, 3); spi_rx(buf, len); spi_deselect();
    return true;
}

static bool fram_write(uint32_t offset, const void* buf, size_t len)
{
    uint8_t wren = 0x06, cmd[3] = { 0x02, (uint8_t)(offset >> 8), (uint8_t)offset };
    spi_select(); spi_tx(&wren, 1); spi_deselect();
    spi_select(); spi_tx(cmd, 3); spi_tx(buf, len); spi_deselect();
    return true;
}

static const le_nvram_device_t s_fram = { .size = 8192, .read = fram_read, .write = fram_write };

void le_port_init(void)
{
    le_nvram_init_bytes(&s_fram);
}
```

---

## 8. Timing Model & Scan Rate Verification

LogicElements enforces **deterministic timing**.

### The Circuit-Owned Scan Rate Rule
The scan rate is declared by the circuit designer in their schematic (e.g. `"scan_rate_hz": 1000` = 1 ms period, or `960` Hz for discrete power Fourier tracking).

The board only provides a **calibrated cost model**:
- **`LE_NS_PER_ABSTRACT_CYCLE`**: The estimated worst-case execution time in nanoseconds per compiler instruction cycle.
  - Fast Cortex-M7 @ 480 MHz: `~100 ns`
  - Cortex-M33 @ 150 MHz: `~250 ns`
  - Cortex-M4 @ 84 MHz: `~450 ns`
  - Cortex-M0+ / slow Flash: `~600 - 800 ns`

At program load time, `le_loader` calculates:
$$\text{Estimated Scan Time} = \text{Abstract Cycles} \times \text{LE\_NS\_PER\_ABSTRACT\_CYCLE} \times 1.25\text{ (Safety Margin)}$$
If the estimated scan time exceeds the declared scan period ($1 / \text{scan\_rate\_hz}$), the loader **rejects the program with `LE_ERR_TIMING_BUDGET`**. A circuit that would cause timing jitter or watchdog timeouts is never allowed to run.

---

### Three Execution Timing Paradigms for Board Implementers

Board developers can pace the execution cycle using any of three paradigms:

#### Paradigm A: Non-Blocking Cooperative Superloop (`le_vm_scan_due`) — **Recommended**
Ideal for bare-metal systems with interactive CLI/UART communications. The scan runs only when the microsecond boundary arrives; all slack time is used for communications, background compaction, or `__WFI()` (Wait For Interrupt):

```c
while (1) {
    uint32_t now_us = (uint32_t)hal->get_time_us();

    // Guard: Only run when the exact scan boundary arrives
    if (le_vm_scan_due(&vm, now_us)) {
        le_port_read_inputs(&vm.image);
        le_vm_step_us(&vm, now_us);
        le_port_write_outputs(&vm.image);
    }

    // Low-priority background tasks run freely during slack time
    le_comms_cli_pump(&comms, &cli, hal);
}
```

#### Paradigm B: Dedicated Hardware Timer / RTOS Interrupt (`set_timer_rate`)
For sub-millisecond protective relays (e.g. 960 Hz / 2400 Hz), jitter must be near zero. Implement `hal->set_timer_rate(rate_hz, period_us)` in your HAL table. Whenever a new program is loaded, the runtime automatically invokes this hook so you can reconfigure hardware timer ARR / reload registers:

```c
// In le_port.c:
static bool port_set_timer_rate(uint32_t rate_hz, uint32_t period_us)
{
    // Reconfigure hardware timer reload register:
    bsp_hardware_timer_set_frequency(TIM2, rate_hz);
    return true;
}

// In the Hardware Timer ISR / High-Priority RTOS Task:
void TIM2_IRQHandler(void)
{
    TIM2->SR = ~TIM_SR_UIF; // Clear interrupt flag
    uint32_t tick_us = (uint32_t)hal->get_time_us();

    le_port_read_inputs(&vm.image);
    le_vm_step_us(&vm, tick_us);
    le_port_write_outputs(&vm.image);
}
```

#### Paradigm C: Simple Blocking Spin-Wait (`le_vm_run_scan`)
If background communications aren't needed or you want a simple synchronous loop:
```c
while (1) {
    le_port_read_inputs(&vm.image);
    le_vm_run_scan(&vm); // Spin-waits until exact period_us boundary, then executes
    le_port_write_outputs(&vm.image);
}
```

---

## 9. Live Interactive CLI & Program Uploads over UART

LogicElements provides a unified background pump and an interactive command-line interface alongside a framed binary communications protocol over UART.

### Unified Ingestion via `le_comms_cli_pump`
Rather than requiring handwritten byte polling loops in application code, call `le_comms_cli_pump(&comms, &cli, hal)` during scan slack time:

```c
/* In your main execution loop: */
le_comms_cli_pump(&comms, &cli, hal);
```

The pump reads chunks up to `LE_COMMS_CLI_RX_CHUNK_SIZE` (default 32 bytes) from `hal->uart_read()`, automatically routes `0xAA` framed binary packets to `le_comms_process_byte()`, and delivers ASCII terminal characters to `le_cli_process_char()`.

### Buffered UART Drivers with `le_ringbuf_t`
In `le_port.c`, you can back `hal->uart_read` and `hal->uart_write` with the runtime's lock-free single-producer single-consumer circular buffer (`le_ringbuf_t`):

```c
#include "le_ringbuf.h"

static le_ringbuf_t s_uart_rx_ring;
static uint8_t      s_uart_rx_storage[LE_RINGBUF_DEFAULT_SIZE];

void bsp_uart_rx_isr(void)
{
    while (UART_HAS_RX_BYTE()) {
        uint8_t byte = UART_READ_BYTE();
        le_ringbuf_push(&s_uart_rx_ring, byte);
    }
}

static size_t port_uart_read(uint8_t* buf, size_t max_len)
{
    return le_ringbuf_pop_buf(&s_uart_rx_ring, buf, max_len);
}
```

### CLI Commands Available to Field Engineers
When connected via PuTTY, TeraTerm, or `le term`:
- `help` — Show available console commands.
- `info` — Display firmware version, platform name, physical I/O pin counts, RAM workspace.
- `status` — Show VM run/stop state, active configuration slot, cycle count, scan period, and timing margin.
- `caps` — Dump machine-readable `.leconfig` JSON profile for desktop IDE tools.
- `slots` — List all stored configuration slots with instruction counts, byte sizes, and CRC32 status.
- `select <slot>` — Select active program slot and load its retentive register setpoints.
- `swap <slot>` — Bump-free online swap to slot preserving live state.
- `start` / `stop` — Start or halt virtual machine execution.
- `regs` — Display live internal registers (`%B`, `%N`, `%F`, `%C`).
- `upload <slot> [xmodem]` — Upload new compiled `.lebin` program using XMODEM-CRC into the phantom staging slot.
- `upload <slot> hex` — Upload new compiled `.lebin` program by pasting a hex string.

---

## 10. Exposing Board Peripherals via Declarative Custom Nodes

If your board has unique hardware peripherals (e.g. RP2350 PIO stepper motor, CAN transceiver, hardware cryptographic accelerator, or OLED display), you can expose them as visual blocks in circuit diagrams without writing boilerplate switch statements or handwriting JSON metadata.

### 1. Declare the Node in `src/le_board_config.c`
Define `g_board_custom_nodes[]` in `src/le_board_config.c`:

```c
#include "le_custom_node.h"

static le_status_t relay_driver_handler(const uint16_t* args, int in_count, int out_count, le_process_image_t* img)
{
    bool energize = le_custom_get_bool(img, args, 0);
    bsp_set_physical_relay(energize);
    bool feedback = bsp_read_aux_contact();
    le_custom_set_bool(img, args, in_count, 0, feedback);
    return LE_OK;
}

const le_custom_node_t g_board_custom_nodes[] = {
    {
        .func_id      = 0,
        .type_id      = "BOARD_RELAY_DRIVER",
        .display_name = "Relay Driver",
        .category     = "Actuators",
        .description  = "Physical relay output with aux contact feedback",
        .inputs       = (const le_custom_port_t[]){ { "Energize", LE_PORT_TYPE_BOOL, 0.0f } },
        .in_count     = 1,
        .outputs      = (const le_custom_port_t[]){ { "TripFeedback", LE_PORT_TYPE_BOOL, 0.0f } },
        .out_count    = 1,
        .handler      = relay_driver_handler,
    }
};

const size_t g_board_custom_node_count = sizeof(g_board_custom_nodes) / sizeof(g_board_custom_nodes[0]);
```

### 2. Automatic HAL Delegation
In `le_port.c`, you can leave `.ext_call` as `NULL` in `s_my_mcu_hal`:
```c
const le_hal_t s_my_mcu_hal = {
    // ...
    .ext_call = NULL, /* Defaults automatically to le_custom_nodes_dispatch */
};
```
The runtime automatically:
1. Validates input and output argument counts against `.in_count` and `.out_count`.
2. Resolves normalized function IDs (e.g. `1` vs `0x81`).
3. Dispatches to `.handler`.
4. Serializes all custom nodes to JSON for the IDE and UART communications.

### 3. Automatic Target Profile Export (`caps` / `.leconfig`)
You do not need to handcraft a separate `<board>.leconfig` JSON file.
- Connect over serial and type `caps` (or `profile` / `export-config`).
- The runtime streams the complete `.leconfig` JSON specification directly from the compiled firmware metadata.
- Or call `le_config_generate_profile_json(buf, sizeof(buf))` from an automated test or export script.

### 4. Configurable Board Properties (`g_board_properties[]`)

Declare board-level hardware configuration properties (nominal frequency, Modbus unit ID, calibration constants) in `src/le_board_config.c`:

```c
#include "le_board_prop.h"

const le_board_prop_desc_t g_board_properties[] = {
    {
        .key          = "nominal_freq",
        .display_name = "Nominal Frequency",
        .category     = "Power System",
        .description  = "AC system base frequency (Hz)",
        .type         = LE_PROP_TYPE_FLOAT,
        .default_val  = { .val_float = 60.0f },
        .min_val      = 45.0f,
        .max_val      = 70.0f,
        .has_range    = true
    },
    {
        .key          = "modbus_address",
        .display_name = "Modbus Unit ID",
        .category     = "Communications",
        .description  = "RS-485 device slave address",
        .type         = LE_PROP_TYPE_INT,
        .default_val  = { .val_int = 1 },
        .min_val      = 1.0f,
        .max_val      = 247.0f,
        .has_range    = true
    }
};

const size_t g_board_property_count = sizeof(g_board_properties) / sizeof(g_board_properties[0]);
```

Access these properties anywhere in your board's C firmware with zero heap allocation:
```c
float freq = le_board_get_prop_float("nominal_freq", 60.0f);
int32_t mb_addr = le_board_get_prop_int("modbus_address", 1);
```

---

## 11. Board Bring-Up Verification Checklist

Use this checklist to verify your port before deploying to production:

- [ ] **Compilation**: Core runtime (`src/runtime/`) and your port compile with 0 warnings.
- [ ] **RAM Workspace**: `LE_RAM_WORKSPACE_BYTES` is sized comfortably within MCU SRAM.
- [ ] **Pin Aliases**: All inputs in `INPUT_MAP` and outputs in `OUTPUT_MAP` match your `.leconfig`.
- [ ] **Safety Interlock**: Calling `le_port_deenergize_outputs()` zeroes all physical outputs.
- [ ] **Safe Values**: After `le_vm_stop()`, the main loop still writes the outputs, so that those with a `safe_state` or `safe_value` take it.
- [ ] **Program Storage**: Flash sector erase and programming work for all $(N+1)$ slots.
- [ ] **Phantom Slot**: Uploading a corrupted binary into the phantom slot is rejected with bad CRC without touching the active program.
- [ ] **Kept Values**: A retained register, set and then saved by `le_nvram_service`, is back after a power cycle. `status` reports it as kept.
- [ ] **Power Fail (if the board has a warning)**: A value changed just before the power goes off is back.
- [ ] **Timing Achievability**: Loading a test program at 1 kHz confirms estimated execution time fits within 1000 µs.
- [ ] **Communications Pump**: `le_comms_cli_pump()` cleanly routes packets and terminal keystrokes during slack time.
- [ ] **CLI Inspection**: Running `caps` over UART prints valid JSON matching your `.leconfig`.
