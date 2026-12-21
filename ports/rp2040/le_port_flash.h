/**
 * @file le_port_flash.h
 * @brief The part of the flash that holds programs: the last blocks, far away from the firmware.
 *
 * Copying new firmware to the board leaves them as they are.
 */

#ifndef LE_PORT_FLASH_H
#define LE_PORT_FLASH_H

#include "hardware/flash.h"

/** Four slots, the hidden slot, and two blocks for the record of the slot to start with. */
#define PORT_FLASH_BLOCKS 7u

/** Counted from the start of the flash. */
#define PORT_FLASH_START  (PICO_FLASH_SIZE_BYTES - PORT_FLASH_BLOCKS * FLASH_SECTOR_SIZE)

#endif /* LE_PORT_FLASH_H */
