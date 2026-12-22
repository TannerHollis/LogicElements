/**
 * @file test_pico_port.c
 * @brief Uploads to the port in ports/rp2040, restarts, and power failures.
 *
 * The port and the runtime are the real ones. Only the Pico SDK is replaced: its flash is an array
 * with the rules of the chip, and its USB port is a pair of buffers. The power can fail at each
 * operation on the flash, which then is done by half.
 */
#include "le_cli.h"
#include "le_comms.h"
#include "le_port.h"
#include "le_port_flash.h"
#include "le_storage.h"
#include "le_vm.h"
#include "pico_stub.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The compiler gives every array the same name */
#define le_default_program built_in
#include "built_in.h"
#undef le_default_program
#undef LE_DEFAULT_PROGRAM_H
#define le_default_program first
#include "first.h"
#undef le_default_program
#undef LE_DEFAULT_PROGRAM_H
#define le_default_program second
#include "second.h"
#undef le_default_program

static int s_checks = 0;
static int s_failed = 0;
#define CHECK(cond, ...) do { s_checks++; if (!(cond)) { s_failed++; \
    if (s_failed < 20) { printf("  [FAIL] line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

/* ------------------------------ The fake Pico ------------------------------ */

uint8_t stub_flash[PICO_FLASH_SIZE_BYTES];
/* The linker script of the SDK gives the end of the firmware. As initialized data, this is in front of
 * stub_flash in memory, so the firmware seems to end before the programs. */
char __flash_binary_end = 1;
uint64_t stub_time_us;
static bool s_interrupts_off;
static long s_ops_left = -1; /* until the power fails; negative means never */
static jmp_buf s_power_failure;

uint32_t save_and_disable_interrupts(void) { s_interrupts_off = true; return 0; }
void restore_interrupts(uint32_t status) { (void)status; s_interrupts_off = false; }

static bool power_fails_now(void) { return s_ops_left >= 0 && s_ops_left-- == 0; }

static void flash_rules(uint32_t at, size_t len, uint32_t unit)
{
    CHECK(s_interrupts_off, "interrupts are off while the flash is busy");
    CHECK(at % unit == 0 && len % unit == 0 && len > 0, "whole blocks or pages: %u, %u", (unsigned)at, (unsigned)len);
    CHECK(at >= PORT_FLASH_START && at + len <= PICO_FLASH_SIZE_BYTES, "outside of the programs: %u", (unsigned)at);
}

void flash_range_erase(uint32_t at, size_t len)
{
    flash_rules(at, len, FLASH_SECTOR_SIZE);
    bool fails = power_fails_now();
    memset(&stub_flash[at], 0xFF, fails ? len / 2 : len);
    if (fails) longjmp(s_power_failure, 1);
}

void flash_range_program(uint32_t at, const uint8_t* data, size_t len)
{
    flash_rules(at, len, FLASH_PAGE_SIZE);
    bool fails = power_fails_now();
    for (size_t i = 0; i < (fails ? len / 32 : len); i++) stub_flash[at + i] &= data[i]; /* only an erase sets bits */
    if (fails) longjmp(s_power_failure, 1);
}

static uint8_t s_to_board[512], s_from_board[1024];
static size_t s_to_len, s_to_at, s_from_len;

static int usb_in(char* buf, int len)
{
    size_t n = s_to_len - s_to_at;
    if (n > (size_t)len) n = (size_t)len;
    memcpy(buf, &s_to_board[s_to_at], n);
    s_to_at += n;
    return n ? (int)n : -3; /* PICO_ERROR_NO_DATA */
}
static void usb_out(const char* buf, int len)
{
    for (int i = 0; i < len && s_from_len < sizeof(s_from_board); i++) s_from_board[s_from_len++] = (uint8_t)buf[i];
}
stdio_driver_t stdio_usb = { usb_out, usb_in };
bool stdio_usb_init(void) { return true; }

/* ----------------------- The board, as in main.c ----------------------- */

static le_vm_t s_vm;
static le_storage_t s_storage;
static le_comms_t s_comms;
static le_cli_t s_cli;

static void restart(void)
{
    s_ops_left = -1;
    s_interrupts_off = false;
    s_to_len = s_to_at = 0;
    memset(&s_vm, 0, sizeof(s_vm));
    memset(&s_storage, 0, sizeof(s_storage));
    memset(&s_comms, 0, sizeof(s_comms));
    memset(&s_cli, 0, sizeof(s_cli));
    const le_hal_t* hal = get_my_mcu_hal();
    le_hal_set(hal);
    hal->init();
    le_vm_init(&s_vm);
    le_storage_init(&s_storage, hal);
    le_comms_init(&s_comms, &s_vm, &s_storage);
    le_cli_init(&s_cli, &s_vm, &s_storage);
    le_storage_autostart_or_demo(&s_vm, &s_storage, 0, built_in, sizeof(built_in), NULL);
}

static void loop(void)
{
    stub_time_us += 10000;
    uint32_t now_us = (uint32_t)stub_time_us;
    if (le_vm_scan_due(&s_vm, now_us)) le_vm_step_us(&s_vm, now_us);
    le_comms_cli_pump(&s_comms, &s_cli, get_my_mcu_hal());
}

/** Whether exactly this program runs, wherever it is. */
static bool runs(const uint8_t* program)
{
    if (!s_vm.running || s_vm.last_step_status != LE_OK) return false;
    const uint8_t* at = built_in;
    if (s_vm.instructions < (const le_instruction_t*)built_in || (const uint8_t*)s_vm.instructions >= built_in + sizeof(built_in))
        at = &stub_flash[PORT_FLASH_START + s_storage.active_slot * FLASH_SECTOR_SIZE];
    size_t size = program == built_in ? sizeof(built_in) : program == first ? sizeof(first) : sizeof(second);
    return memcmp(at, program, size) == 0;
}

/* --------------------------- The computer --------------------------- */

static uint16_t crc16(uint16_t crc, const uint8_t* p, size_t n)
{
    while (n--) {
        crc ^= (uint16_t)(*p++ << 8);
        for (int i = 0; i < 8; i++) crc = (uint16_t)((crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1);
    }
    return crc;
}

/** Sends one packet, and returns whether the board says yes. */
static bool ask(uint8_t cmd, const uint8_t* payload, size_t len)
{
    s_to_len = s_to_at = s_from_len = 0;
    s_to_board[s_to_len++] = LE_COMMS_SYNC_BYTE;
    s_to_board[s_to_len++] = cmd;
    s_to_board[s_to_len++] = 7;
    s_to_board[s_to_len++] = (uint8_t)len;
    s_to_board[s_to_len++] = 0;
    if (len > 0) memcpy(&s_to_board[s_to_len], payload, len);
    s_to_len += len;
    uint16_t crc = crc16(0xFFFF, &s_to_board[1], s_to_len - 1);
    s_to_board[s_to_len++] = (uint8_t)crc;
    s_to_board[s_to_len++] = (uint8_t)(crc >> 8);
    loop();
    return s_from_len >= 7 && s_from_board[0] == LE_COMMS_SYNC_BYTE && s_from_board[1] == LE_CMD_ACK;
}

static bool upload(uint8_t slot, const uint8_t* program, size_t size)
{
    uint8_t begin[5] = { (uint8_t)size, (uint8_t)(size >> 8), 0, 0, slot };
    if (!ask(LE_CMD_PROG_BEGIN, begin, sizeof(begin))) return false;
    for (size_t at = 0; at < size; at += 64) {
        uint8_t piece[68] = { (uint8_t)at, (uint8_t)(at >> 8), (uint8_t)(at >> 16), (uint8_t)(at >> 24) };
        size_t n = size - at < 64 ? size - at : 64;
        memcpy(&piece[4], program + at, n);
        if (!ask(LE_CMD_PROG_CHUNK, piece, n + 4)) return false;
    }
    return ask(LE_CMD_PROG_END, NULL, 0);
}

static bool upload_and_select(uint8_t slot, const uint8_t* program, size_t size)
{
    return upload(slot, program, size) && ask(LE_CMD_SELECT_SLOT, &slot, 1) && ask(LE_CMD_CONTROL, (const uint8_t[]){ 1 }, 1);
}

/* ------------------------------ The tests ------------------------------ */

static void test_first_upload(void)
{
    memset(stub_flash, 0xFF, sizeof(stub_flash));
    restart();
    CHECK(runs(built_in), "an empty board runs the built-in program");
    CHECK(upload(1, first, sizeof(first)), "the first upload is accepted");
    CHECK(runs(built_in), "an upload alone doesn't change what runs");
    restart();
    CHECK(runs(built_in), "not after a restart either");
    CHECK(ask(LE_CMD_SELECT_SLOT, (const uint8_t[]){ 1 }, 1) && ask(LE_CMD_CONTROL, (const uint8_t[]){ 1 }, 1), "the slot can be selected");
    CHECK(runs(first), "then the upload runs");
    restart();
    CHECK(runs(first) && s_storage.active_slot == 1, "and it still runs after a restart");
    CHECK(!upload(1, second, sizeof(second)), "the slot that runs is refused");
}

static void test_terminal(void)
{
    const char* line = "swap 2\r";
    CHECK(upload(2, second, sizeof(second)), "upload for the swap");
    memcpy(s_to_board, line, strlen(line));
    s_to_len = strlen(line);
    s_to_at = 0;
    loop();
    CHECK(runs(second), "a swap in the terminal");
    restart();
    CHECK(runs(second) && s_storage.active_slot == 2, "the board remembers a swap, too");
}

static void test_largest_program(void)
{
    /* The last piece ends at the end of the slot. Its page must not reach into the next one. */
    static uint8_t full[LE_SLOT_SIZE_BYTES];
    static uint8_t before[FLASH_SECTOR_SIZE];
    uint8_t hidden = le_storage_get_phantom_slot(&s_storage);
    memset(full, 0x5A, sizeof(full));
    memcpy(before, &stub_flash[PORT_FLASH_START + 5u * FLASH_SECTOR_SIZE], sizeof(before));
    for (uint32_t at = 0; at < sizeof(full); at += 60) {
        size_t n = sizeof(full) - at < 60 ? sizeof(full) - at : 60;
        CHECK(le_storage_write_chunk(&s_storage, hidden, at, &full[at], n), "piece at %u", (unsigned)at);
    }
    CHECK(memcmp(&stub_flash[PORT_FLASH_START + 4u * FLASH_SECTOR_SIZE], full, sizeof(full)) == 0, "a full slot is stored");
    CHECK(memcmp(&stub_flash[PORT_FLASH_START + 5u * FLASH_SECTOR_SIZE], before, sizeof(before)) == 0, "and its neighbor is untouched");
}

/** Each round uploads the other program to another slot, with a power failure at each step of it. */
static void test_power_failures(void)
{
    static uint8_t saved[PORT_FLASH_BLOCKS * FLASH_SECTOR_SIZE];
    int failures = 0;
    int old_ones = 0;
    int new_ones = 0;
    for (int round = 0; round < 70; round++) {
        restart();
        uint8_t old_slot = s_storage.active_slot;
        uint8_t slot = (uint8_t)((old_slot + 1 + round % 3) % LE_MAX_CONFIG_SLOTS); /* not in step with the records */
        const uint8_t* old = runs(first) ? first : second;
        const uint8_t* new = old == first ? second : first;
        size_t size = new == first ? sizeof(first) : sizeof(second);
        CHECK(runs(old), "round %d starts with an upload", round);
        memcpy(saved, &stub_flash[PORT_FLASH_START], sizeof(saved));

        for (volatile long at = 0;; at++) {
            memcpy(&stub_flash[PORT_FLASH_START], saved, sizeof(saved));
            restart();
            s_ops_left = at;
            if (setjmp(s_power_failure) == 0) {
                CHECK(upload_and_select(slot, new, size), "round %d: upload", round);
                break; /* finished before the power failed */
            }
            failures++;
            restart();
            CHECK((runs(old) && s_storage.active_slot == old_slot) || (runs(new) && s_storage.active_slot == slot),
                  "round %d, failure at %ld: the old slot or the new one runs", round, (long)at);
            if (runs(old)) old_ones++; else new_ones++;
            /* The board is still usable */
            uint8_t next = (uint8_t)((s_storage.active_slot + 1) % LE_MAX_CONFIG_SLOTS);
            CHECK(upload_and_select(next, new, size), "round %d, failure at %ld: upload again", round, (long)at);
            restart();
            CHECK(runs(new) && s_storage.active_slot == next, "round %d, failure at %ld: and it stays", round, (long)at);
        }
        restart();
        CHECK(runs(new) && s_storage.active_slot == slot, "round %d ends with the new upload", round);
    }
    printf("%d power failures: %d times the old program ran on, %d times the new one\n", failures, old_ones, new_ones);
}

static void test_damaged_slot(void)
{
    /* The selected slot is damaged: slot 0 runs, and a new upload to the damaged one brings it back */
    restart();
    if (s_storage.active_slot == 0) upload_and_select(1, first, sizeof(first));
    if (s_storage.active_slot != 1) { upload_and_select(0, second, sizeof(second)); upload_and_select(1, first, sizeof(first)); }
    upload(0, second, sizeof(second));
    stub_flash[PORT_FLASH_START + 1u * FLASH_SECTOR_SIZE + 100u] ^= 0x10;
    restart();
    CHECK(runs(second) && s_storage.active_slot == 0, "slot 0 replaces a damaged slot");
    CHECK(upload(1, first, sizeof(first)), "the damaged slot can be repaired");
    restart();
    CHECK(runs(first) && s_storage.active_slot == 1, "and then it starts again");
}

int main(void)
{
    test_first_upload();
    test_terminal();
    test_largest_program();
    test_power_failures();
    test_damaged_slot();
    printf("Port for the Pico: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed == 0 ? 0 : 1;
}
