/**
 * @file le_board_config.c
 * @brief The custom nodes of the RP2040 port.
 *
 * The slots are in RAM for now, one after the other. That is the default of the runtime, so
 * there is no table of flash sectors here.
 */

#include "le_custom_node.h"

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

