/**
 * @file main.c
 * @brief A complete main loop. It works with every port, and only calls the functions in le_port.h.
 *
 * It needs a built-in program, which runs until you select a slot with an upload. The compiler writes it as a C array:
 *   le compile my_circuit.json -c program.h
 */

#include "le_cli.h"
#include "le_comms.h"
#include "le_hal.h"
#include "le_nvram.h"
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
        /* Saves what changed, between scans. It can take as long as an erase of flash, so a board
         * with a fast scan runs the scan from a timer interrupt instead of this loop. */
        le_nvram_service((uint32_t)(hal->get_time_us() / 1000u));
    }
}
