/**
 * @file le_board_config.h
 * @brief Settings of the runtime for the Raspberry Pi Pico (RP2040).
 *
 * Keep them equal to those in `rp2040_pico.leconfig`. `tools/firmware/check_profiles.py` compares them.
 * All other settings have the defaults in `src/runtime/include/le_config.h`.
 */

#ifndef LE_BOARD_CONFIG_RP2040_H
#define LE_BOARD_CONFIG_RP2040_H

/* Memory for signals and states */
#define LE_RAM_WORKSPACE_BYTES          4096

/* Slots for programs */
#define LE_MAX_CONFIG_SLOTS             4
#define LE_SLOT_SIZE_BYTES              4096

/* Programs are in the flash, and run from there without a copy in RAM */
#define LE_STORAGE_BACKEND              LE_STORAGE_BACKEND_FLASH
#define LE_STORAGE_PARTITION_MODE       LE_STORAGE_PARTITION_ZERO_RAM

/* This port keeps retained values in RAM so far */
#define LE_NVRAM_BACKEND                LE_NVRAM_BACKEND_RAM

/* The most pins that a program may use. The port connects four inputs and four outputs; see its tables of pins. */
#define LE_MAX_DIGITAL_IN               16
#define LE_MAX_DIGITAL_OUT              16
#define LE_MAX_ANALOG_IN                3
#define LE_MAX_ANALOG_OUT               0

/* Estimated time for one unit of work, in nanoseconds */
#define LE_NS_PER_ABSTRACT_CYCLE        400

#endif /* LE_BOARD_CONFIG_RP2040_H */
