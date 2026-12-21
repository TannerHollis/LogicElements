/**
 * @file test_port_storage.c
 * @brief Uploads a program to every slot through the storage of the port in ports/template.
 *
 * The table of slots and the memory behind it are written by hand in each port, and nothing else
 * notices if they don't fit together.
 */
#include "le_hal.h"
#include "le_port.h"
#include "le_storage.h"
#include "le_vm.h"
#include "program.h"
#include <stdio.h>

static le_vm_t s_vm;
static le_storage_t s_storage;
static int s_failed = 0;

static void check(bool ok, uint8_t slot, const char* what)
{
    if (ok) return;
    printf("  [FAIL] slot %u: %s\n", slot, what);
    s_failed++;
}

static bool stage(void)
{
    uint8_t hidden = le_storage_get_phantom_slot(&s_storage);
    for (size_t at = 0; at < sizeof(le_default_program); at += 64) {
        size_t n = sizeof(le_default_program) - at;
        if (n > 64) n = 64;
        if (!le_storage_write_chunk(&s_storage, hidden, (uint32_t)at, le_default_program + at, n)) return false;
    }
    return true;
}

int main(void)
{
    const le_hal_t* hal = get_my_mcu_hal();
    le_hal_set(hal);
    if (hal->init) hal->init();
    le_vm_init(&s_vm);
    le_storage_init(&s_storage, hal);
    check(le_storage_autostart_or_demo(&s_vm, &s_storage, 0, le_default_program, sizeof(le_default_program), NULL) == LE_OK,
          0, "the built-in program starts while the slot is empty");

    /* Slot 0 is the active one at first, so it comes last */
    for (uint8_t i = 1; i <= LE_MAX_CONFIG_SLOTS; i++) {
        uint8_t slot = (uint8_t)(i % LE_MAX_CONFIG_SLOTS);
        check(stage(), slot, "the pieces are accepted");
        check(le_storage_commit_upload(&s_storage, slot, sizeof(le_default_program)) == LE_OK, slot, "the upload is committed");
        check(le_storage_activate_slot(&s_storage, slot, &s_vm), slot, "the program is loaded");
    }

    /* Nothing was written over a neighbor, and the port finds everything again after a restart */
    le_storage_init(&s_storage, hal);
    for (uint8_t slot = 0; slot < LE_MAX_CONFIG_SLOTS; slot++) {
        check(le_storage_verify_slot(&s_storage, slot, NULL) == LE_OK, slot, "the program is still there");
    }

    printf("Storage of the port: %d slots, %d failed\n", LE_MAX_CONFIG_SLOTS, s_failed);
    return s_failed == 0 ? 0 : 1;
}
