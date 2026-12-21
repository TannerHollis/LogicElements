/**
 * @file le_board_config.h
 * @brief Settings of the runtime for the STM32F401RE (Nucleo).
 *
 * Keep them equal to those in `stm32f401.leconfig`. `tools/firmware/check_profiles.py` compares them.
 * All other settings have the defaults in `src/runtime/include/le_config.h`.
 */

#ifndef LE_BOARD_CONFIG_STM32_H
#define LE_BOARD_CONFIG_STM32_H

/* Memory for signals and states */
#define LE_RAM_WORKSPACE_BYTES          2048

/* Slots for programs */
#define LE_MAX_CONFIG_SLOTS             3
#define LE_SLOT_SIZE_BYTES              2048

/* This port keeps programs and retained values in RAM so far */
#define LE_STORAGE_BACKEND              LE_STORAGE_BACKEND_RAM
#define LE_NVRAM_BACKEND                LE_NVRAM_BACKEND_RAM

/* The most pins that a program may use. The port connects four inputs and four outputs; see its tables of pins. */
#define LE_MAX_DIGITAL_IN               16
#define LE_MAX_DIGITAL_OUT              16
#define LE_MAX_ANALOG_IN                16
#define LE_MAX_ANALOG_OUT               2

/* Estimated time for one unit of work, in nanoseconds */
#define LE_NS_PER_ABSTRACT_CYCLE        600

#endif /* LE_BOARD_CONFIG_STM32_H */
