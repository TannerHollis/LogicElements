/**
 * @file bench.c
 * @brief A test bench for the guide: a host that owns the clock and the inputs of one virtual machine.
 *
 * bench.py calls these functions. They add nothing to the runtime; they only make it reachable from Python.
 */

#include "le_comms.h"
#include "le_hal.h"
#include "le_loader.h"
#include "le_process_image.h"
#include "le_rt.h"
#include "le_storage.h"
#include "le_vm.h"
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define BENCH_API __declspec(dllexport)
#else
#define BENCH_API
#endif

const le_hal_t* le_hal_get_sim(void);

static le_vm_t  s_vm;
static uint8_t* s_program; /* The loader points into this buffer, so it must outlive the program. */

BENCH_API int bench_load(const uint8_t* bytes, size_t size)
{
    uint8_t* copy = (uint8_t*)malloc(size ? size : 1);
    if (!copy) return LE_ERR_CAPACITY;
    memcpy(copy, bytes, size);

    le_hal_set(le_hal_get_sim());
    le_vm_init(&s_vm);
    int status = le_loader_load(&s_vm, copy, size);
    free(s_program);
    s_program = copy;
    if (status == LE_OK) le_vm_start(&s_vm);
    return status;
}

/** Replaces the running program and keeps its state, as a board does for an online swap. */
BENCH_API int bench_swap(const uint8_t* bytes, size_t size)
{
    uint8_t* copy = (uint8_t*)malloc(size ? size : 1);
    if (!copy) return LE_ERR_CAPACITY;
    memcpy(copy, bytes, size);
    int status = le_loader_swap_online(&s_vm, copy, size);
    if (status != LE_OK) { free(copy); return status; }
    free(s_program);
    s_program = copy;
    return status;
}

BENCH_API void bench_set_period(uint32_t us)          { le_vm_set_scan_period_us(&s_vm, us); }
BENCH_API void bench_enforce(int on)                  { le_vm_set_enforce_fixed_rate(&s_vm, on != 0); }
BENCH_API uint32_t bench_period(void)                 { return s_vm.scan_period_us; }
BENCH_API int  bench_step(uint32_t now_us)            { return le_vm_step_us(&s_vm, now_us); }
BENCH_API uint32_t bench_cycles(void)                 { return s_vm.cycle_count; }
BENCH_API void bench_reset(void)                      { le_vm_reset(&s_vm); }
BENCH_API void bench_start(void)                      { le_vm_start(&s_vm); }

BENCH_API void  bench_set_bool(uint16_t a, int v)     { le_process_image_set_bool(&s_vm.image, a, v != 0); }
BENCH_API int   bench_get_bool(uint16_t a)            { return le_process_image_get_bool(&s_vm.image, a); }
BENCH_API void  bench_set_float(uint16_t a, float v)  { le_process_image_set_float(&s_vm.image, a, v); }
BENCH_API float bench_get_float(uint16_t a)           { return le_process_image_get_float(&s_vm.image, a); }
BENCH_API void  bench_set_int(uint16_t a, int32_t v)  { le_process_image_set_int(&s_vm.image, a, v); }
BENCH_API int32_t bench_get_int(uint16_t a)           { return le_process_image_get_int(&s_vm.image, a); }

BENCH_API void bench_get_complex(uint16_t a, float* re, float* im)
{
    le_complex_t c = le_process_image_get_complex(&s_vm.image, a);
    *re = c.r;
    *im = c.i;
}

BENCH_API int bench_lookup(const char* name)
{
    uint16_t address;
    return le_alias_lookup(&s_vm, name, &address) == LE_OK ? (int)address : -1;
}

BENCH_API int bench_pulse(const char* name, float seconds) { return le_alias_pulse_for(&s_vm, name, seconds); }

/* --- A board on the other end of a serial line --- */

static le_hal_t     s_hal;
static le_storage_t s_storage;
static le_comms_t   s_comms;
static uint8_t      s_reply[8192];
static size_t       s_reply_len;

static size_t capture_uart(const uint8_t* buf, size_t len)
{
    if (s_reply_len + len > sizeof(s_reply)) return 0;
    memcpy(s_reply + s_reply_len, buf, len);
    s_reply_len += len;
    return len;
}

/** Starts a simulated board: empty slots, no program, and a UART that bench_exchange() reads. */
BENCH_API void bench_board(void)
{
    const le_hal_t* sim = le_hal_get_sim();
    s_hal = *sim;
    s_hal.uart_write = capture_uart;
    s_hal.init();
    le_hal_set(&s_hal);
    le_storage_init(&s_storage, &s_hal);
    le_vm_init(&s_vm);
    le_comms_init(&s_comms, &s_vm, &s_storage);
}

/** Feeds bytes to the board's packet parser and returns the length of what the board sent back. */
BENCH_API int bench_exchange(const uint8_t* bytes, size_t size, uint8_t* reply, size_t room)
{
    s_reply_len = 0;
    for (size_t i = 0; i < size; i++) le_comms_process_byte(&s_comms, bytes[i]);
    if (s_reply_len > room) return -1;
    memcpy(reply, s_reply, s_reply_len);
    return (int)s_reply_len;
}
