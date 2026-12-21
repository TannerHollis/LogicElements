/**
 * @file le_board_config.c
 * @brief The custom nodes of the STM32 port: none yet.
 *
 * The slots are in RAM for now, one after the other. That is the default of the runtime, so
 * there is no table of flash sectors here. For slots in flash, start from the one in
 * `ports/template/le_board_config.c`, with the sectors of your chip.
 */

#include "le_custom_node.h"

const le_custom_node_t g_board_custom_nodes[] = { { 0 } };
const size_t g_board_custom_node_count = 0;
