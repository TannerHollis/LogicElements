/**
 * @file le_board_config.c
 * @brief Where the program slots are in the flash, and the custom nodes of the RP2040 port.
 */

#include "le_custom_node.h"
#include "le_storage.h"
#include "le_port_flash.h"

#define PLACE(id, position, blocks) {                             \
    .slot_id    = (id),                                           \
    .medium     = LE_MEDIUM_INTERNAL_FLASH,                       \
    .phys_addr  = PORT_FLASH_START + (position) * FLASH_SECTOR_SIZE, \
    .size_bytes = (blocks) * FLASH_SECTOR_SIZE,                   \
    .erase_size = FLASH_SECTOR_SIZE,                              \
    .page_size  = FLASH_PAGE_SIZE,                                \
}

#if (LE_MAX_CONFIG_SLOTS != 4) || (LE_SLOT_SIZE_BYTES != 4096)
#error "Each slot has one block of 4096 bytes here. Change the table, and PORT_FLASH_BLOCKS."
#endif

const le_storage_sector_t g_board_storage_sectors[] = {
    PLACE(0, 0u, 1u),
    PLACE(1, 1u, 1u),
    PLACE(2, 2u, 1u),
    PLACE(3, 3u, 1u),
    PLACE(LE_SLOT_PHANTOM, 4u, 1u),      /* receives uploads */
    PLACE(LE_SLOT_START_RECORD, 5u, 2u), /* which slot to start with */
};
const size_t g_board_storage_sector_count = sizeof(g_board_storage_sectors) / sizeof(g_board_storage_sectors[0]);

static le_status_t rp2040_stepper_handler(const uint16_t* args, int in_count, int out_count, le_process_image_t* img)
{
    (void)in_count; (void)out_count;
    bool enable = le_custom_get_bool(img, args, 0);
    bool dir    = le_custom_get_bool(img, args, 1);
    (void)dir;
    le_custom_set_bool(img, args, in_count, 0, enable);
    return LE_OK;
}

static const le_custom_port_t s_stepper_inputs[] = {
    { "StepEnable", LE_PORT_TYPE_BOOL, 0.0f },
    { "Direction",  LE_PORT_TYPE_BOOL, 1.0f }
};
static const le_custom_port_t s_stepper_outputs[] = {
    { "StepActive", LE_PORT_TYPE_BOOL, 0.0f }
};

const le_custom_node_t g_board_custom_nodes[] = {
    {
        .func_id      = 0,
        .type_id      = "RP2040_PIO_Stepper",
        .display_name = "PIO Stepper Driver",
        .category     = "RP2040 Peripherals",
        .description  = "Deterministic PIO state machine step/dir generator",
        .inputs       = s_stepper_inputs,
        .in_count     = 2,
        .outputs      = s_stepper_outputs,
        .out_count    = 1,
        .handler      = rp2040_stepper_handler
    }
};

const size_t g_board_custom_node_count = sizeof(g_board_custom_nodes) / sizeof(g_board_custom_nodes[0]);

