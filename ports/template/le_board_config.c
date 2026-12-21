/**
 * @file le_board_config.c
 * @brief Board Port Storage and NVRAM declarative configuration.
 */

#include "le_storage.h"

/**
 * Where the slots are. In flash, each one starts a new sector, because erasing a sector
 * must not touch the slot next to it.
 */
#if (LE_STORAGE_BACKEND == LE_STORAGE_BACKEND_RAM)
#define SLOTS_AT      0u           /* offset in the array in le_port.c */
#define SLOT_MEDIUM   LE_MEDIUM_RAM
#define SLOT_ERASE    0u
#define SLOT_PAGE     1u
#define SLOT_STRIDE   LE_SLOT_SIZE_BYTES
#else
#define SLOTS_AT      0x08060000UL /* TODO: a part of your flash that the firmware doesn't use */
#define SLOT_MEDIUM   LE_MEDIUM_INTERNAL_FLASH
#define SLOT_ERASE    LE_STORAGE_SECTOR_SIZE
#define SLOT_PAGE     LE_STORAGE_PAGE_SIZE
#define SLOT_STRIDE   ((LE_SLOT_SIZE_BYTES + LE_STORAGE_SECTOR_SIZE - 1u) / LE_STORAGE_SECTOR_SIZE * LE_STORAGE_SECTOR_SIZE)
#endif

#define SLOT(id, position) {                                   \
    .slot_id    = (id),                                        \
    .medium     = SLOT_MEDIUM,                                 \
    .phys_addr  = SLOTS_AT + (uint32_t)(position) * SLOT_STRIDE, \
    .size_bytes = LE_SLOT_SIZE_BYTES,                          \
    .erase_size = SLOT_ERASE,                                  \
    .page_size  = SLOT_PAGE,                                   \
}

#if (LE_MAX_CONFIG_SLOTS != 3)
#error "Give the table below one line for each slot, and then change this check."
#endif

const le_storage_sector_t g_board_storage_sectors[] = {
    SLOT(0, 0),
    SLOT(1, 1),
    SLOT(2, 2),
    SLOT(LE_SLOT_PHANTOM, 3), /* the hidden slot that receives uploads */
#if (LE_STORAGE_BACKEND == LE_STORAGE_BACKEND_FLASH)
    /* Which slot to start with. Two blocks, so that a power failure can't destroy the last record. */
    {
        .slot_id    = LE_SLOT_START_RECORD,
        .medium     = SLOT_MEDIUM,
        .phys_addr  = SLOTS_AT + 4u * SLOT_STRIDE,
        .size_bytes = 2u * LE_STORAGE_SECTOR_SIZE,
        .erase_size = SLOT_ERASE,
        .page_size  = SLOT_PAGE,
    },
#endif
};

const size_t g_board_storage_sector_count = sizeof(g_board_storage_sectors) / sizeof(g_board_storage_sectors[0]);

const le_storage_sector_t g_board_nvram_sector = {
    .slot_id      = 0,
    .medium       = (LE_NVRAM_BACKEND == LE_NVRAM_BACKEND_RAM) ? LE_MEDIUM_RAM :
                    (LE_NVRAM_BACKEND == LE_NVRAM_BACKEND_FRAM) ? LE_MEDIUM_DIRECT_NVRAM : LE_MEDIUM_INTERNAL_FLASH,
    .phys_addr    = (uint32_t)(LE_MAX_CONFIG_SLOTS + 1) * LE_SLOT_SIZE_BYTES,
    .size_bytes   = LE_NVRAM_TOTAL_BYTES,
    .erase_size   = (LE_NVRAM_BACKEND == LE_NVRAM_BACKEND_RAM || LE_NVRAM_BACKEND == LE_NVRAM_BACKEND_FRAM) ? 0 : LE_NVRAM_BLOCK_SIZE,
    .page_size    = (LE_NVRAM_BACKEND == LE_NVRAM_BACKEND_RAM || LE_NVRAM_BACKEND == LE_NVRAM_BACKEND_FRAM) ? 1 : LE_NVRAM_PAGE_SIZE,
    .hw_sector_id = 0,
};

#include "le_custom_node.h"
#include "le_board_prop.h"

/**
 * @brief Declarative board-level configuration properties table.
 * Declare hardware implementation parameters (frequencies, addresses, calibrators) here.
 */
const le_board_prop_desc_t g_board_properties[] = {
    /* Example:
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
    */
    { 0 }
};

const size_t g_board_property_count = 0;

/**
 * @brief Declarative custom nodes table.
 * Declare board peripherals or custom C algorithms here.
 */
const le_custom_node_t g_board_custom_nodes[] = {
    /* Example:
    {
        .func_id      = 0,
        .type_id      = "MY_BOARD_PWM",
        .display_name = "Board PWM",
        .category     = "Peripherals",
        .description  = "Hardware PWM duty cycle generator",
        .inputs       = (const le_custom_port_t[]){ { "Duty", LE_PORT_TYPE_FLOAT, 0.0f }, { "Enable", LE_PORT_TYPE_BOOL, 0.0f } },
        .in_count     = 2,
        .outputs      = (const le_custom_port_t[]){ { "Active", LE_PORT_TYPE_BOOL, 0.0f } },
        .out_count    = 1,
        .handler      = my_pwm_handler
    }
    */
    { 0 }
};

const size_t g_board_custom_node_count = 0;

