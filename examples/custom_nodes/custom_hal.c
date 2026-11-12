/**
 * @file custom_hal.c
 * @brief Adopter hardware abstraction layer implementation for custom nodes.
 *
 * Demonstrates how a microcontroller port declares custom nodes using the
 * strongly-typed g_board_custom_nodes table in C. The runtime engine
 * automatically validates arity, dispatches execution, and synthesizes
 * the JSON metadata string on-the-fly.
 */

#include <stdio.h>
#include <string.h>
#include "le_hal.h"
#include "le_custom_node.h"
#include "custom_nodes.h"

/* ========================================================================== */
/* Hardware Driver Implementations (or Simulator Stubs)                       */
/* ========================================================================== */

static float s_simulated_pwm_duty = 0.0f;
static bool  s_simulated_pwm_active = false;
static int32_t s_simulated_encoder_ticks = 0;
static float s_simulated_filter_state = 0.0f;

bool hardware_pwm_set(float duty_percent, bool enable)
{
    if (enable) {
        if (duty_percent < 0.0f) duty_percent = 0.0f;
        if (duty_percent > 100.0f) duty_percent = 100.0f;
        s_simulated_pwm_duty = duty_percent;
        s_simulated_pwm_active = true;
        /* On hardware: __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, (uint32_t)duty); */
    } else {
        s_simulated_pwm_duty = 0.0f;
        s_simulated_pwm_active = false;
        /* On hardware: __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, 0); */
    }
    return s_simulated_pwm_active;
}

int32_t hardware_encoder_read(bool reset)
{
    if (reset) {
        s_simulated_encoder_ticks = 0;
        /* On hardware: __HAL_TIM_SET_COUNTER(&htim3, 0); */
    } else {
        s_simulated_encoder_ticks += 4; /* Simulate rotation increments */
    }
    return s_simulated_encoder_ticks;
}

float hardware_filter_apply(float raw_input)
{
    const float alpha = 0.10f;
    s_simulated_filter_state += alpha * (raw_input - s_simulated_filter_state);
    return s_simulated_filter_state;
}

/* ========================================================================== */
/* Node Execution Handlers                                                    */
/* ========================================================================== */

static le_status_t pwm_node_handler(const uint16_t* args, int in_count, int out_count, le_process_image_t* img)
{
    (void)out_count;
    float duty = le_custom_get_float(img, args, 0);
    bool enable = le_custom_get_bool(img, args, 1);

    bool active = hardware_pwm_set(duty, enable);

    le_custom_set_bool(img, args, in_count, 0, active);
    return LE_OK;
}

static le_status_t encoder_node_handler(const uint16_t* args, int in_count, int out_count, le_process_image_t* img)
{
    (void)out_count;
    bool reset = le_custom_get_bool(img, args, 0);

    int32_t count = hardware_encoder_read(reset);

    le_custom_set_float(img, args, in_count, 0, (float)count);
    return LE_OK;
}

static le_status_t filter_node_handler(const uint16_t* args, int in_count, int out_count, le_process_image_t* img)
{
    (void)out_count;
    float raw = le_custom_get_float(img, args, 0);

    float filtered = hardware_filter_apply(raw);

    le_custom_set_float(img, args, in_count, 0, filtered);
    return LE_OK;
}

/* ========================================================================== */
/* Declarative Custom Nodes Table                                             */
/* ========================================================================== */

static const le_custom_port_t s_pwm_inputs[] = {
    { "duty", LE_PORT_TYPE_FLOAT, 0.0f },
    { "enable", LE_PORT_TYPE_BOOL, 0.0f }
};
static const le_custom_port_t s_pwm_outputs[] = {
    { "active", LE_PORT_TYPE_BOOL, 0.0f }
};

static const le_custom_port_t s_encoder_inputs[] = {
    { "reset", LE_PORT_TYPE_BOOL, 0.0f }
};
static const le_custom_port_t s_encoder_outputs[] = {
    { "position", LE_PORT_TYPE_FLOAT, 0.0f }
};

static const le_custom_port_t s_filter_inputs[] = {
    { "raw", LE_PORT_TYPE_FLOAT, 0.0f }
};
static const le_custom_port_t s_filter_outputs[] = {
    { "filtered", LE_PORT_TYPE_FLOAT, 0.0f }
};

const le_custom_node_t g_board_custom_nodes[] = {
    {
        .func_id      = 0x81,
        .type_id      = "BOARD_PWM",
        .display_name = "Hardware PWM",
        .category     = "Motion",
        .description  = "Hardware PWM duty cycle generator (0..100%)",
        .inputs       = s_pwm_inputs,
        .in_count     = 2,
        .outputs      = s_pwm_outputs,
        .out_count    = 1,
        .handler      = pwm_node_handler
    },
    {
        .func_id      = 0x82,
        .type_id      = "BOARD_ENCODER",
        .display_name = "Quadrature Encoder",
        .category     = "Motion",
        .description  = "Quadrature encoder pulse counter",
        .inputs       = s_encoder_inputs,
        .in_count     = 1,
        .outputs      = s_encoder_outputs,
        .out_count    = 1,
        .handler      = encoder_node_handler
    },
    {
        .func_id      = 0x83,
        .type_id      = "BOARD_FILTER",
        .display_name = "Low-Pass Filter",
        .category     = "DSP",
        .description  = "Hardware low-pass filter",
        .inputs       = s_filter_inputs,
        .in_count     = 1,
        .outputs      = s_filter_outputs,
        .out_count    = 1,
        .handler      = filter_node_handler
    }
};

const size_t g_board_custom_node_count = sizeof(g_board_custom_nodes) / sizeof(g_board_custom_nodes[0]);

/**
 * @brief Configures custom node handlers into the target HAL table.
 * @param hal Pointer to mutable HAL structure to configure.
 */
void custom_board_register_hal_callbacks(le_hal_t* hal)
{
    if (hal) {
        hal->ext_call = le_custom_nodes_dispatch;
    }
}

