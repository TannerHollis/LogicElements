/**
 * @file bench.h
 * @brief A board in this process: the compiler, a VM, and the real serial protocol between them.
 */

#ifndef BENCH_H
#define BENCH_H

#include "le_compiler.h"
#include "le_event_rec.h"
#include "le_hal.h"
#include "le_loader.h"
#include "le_storage.h"
#include "le_vm.h"
extern "C" {
#include "le_host_comms.h"
const le_hal_t* le_hal_get_sim(void);
}

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

static int g_passed = 0;
static int g_failed = 0;

#define CHECK(cond) do { \
    if (cond) { g_passed++; } \
    else { printf("  [FAIL] %s:%d: %s\n", __func__, __LINE__, #cond); g_failed++; } \
} while (0)
#define REQUIRE(cond) do { const bool ok_ = (cond); CHECK(ok_ && #cond); if (!ok_) return; } while (0)

/* ---- A serial cable between the host library and the board in this process ------------------ */

static le_comms_t* g_board = nullptr;
static std::deque<uint8_t> g_to_host;
static int g_corrupt_at = -1;   /**< Damages the byte sent after this many bytes. */

struct le_serial { int unused; };
static le_serial g_port;

extern "C" le_serial_t* le_serial_open(const char*, uint32_t) { return &g_port; }
extern "C" void le_serial_close(le_serial_t*) {}
extern "C" int le_serial_flush(le_serial_t*) { return 0; }
extern "C" int le_serial_list_ports(char[][64], size_t) { return 0; }
extern "C" int le_serial_write(le_serial_t*, const uint8_t* data, size_t len)
{
    for (size_t i = 0; i < len; i++) le_comms_process_byte(g_board, data[i]);
    return (int)len;
}
extern "C" int le_serial_read(le_serial_t*, uint8_t* buffer, size_t max_len, uint32_t)
{
    size_t n = 0;
    while (n < max_len && !g_to_host.empty()) {
        buffer[n++] = g_to_host.front();
        g_to_host.pop_front();
    }
    return (int)n;
}
static size_t board_uart_write(const uint8_t* buf, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        uint8_t b = buf[i];
        if (g_corrupt_at == 0) b ^= 0x55;
        if (g_corrupt_at >= 0) g_corrupt_at--;
        g_to_host.push_back(b);
    }
    return len;
}

/* ---- A board running one program ------------------------------------------------------------ */

struct Bench {
    le_vm_t vm;
    le_storage_t storage;
    le_comms_t comms;
    le_host_comms_t* host = nullptr;
    le_compile_result_t result;
    std::vector<uint8_t> program;
    uint32_t now = 1000;

    Bench()
    {
        memset(&result, 0, sizeof(result));
        le_vm_init(&vm);
        le_storage_init(&storage, g_le_hal);
        le_comms_init(&comms, &vm, &storage);
        g_board = &comms;
        g_to_host.clear();
        host = le_host_open("loopback", 115200);
    }
    ~Bench()
    {
        le_host_close(host);
        le_compile_result_free(&result);
        g_board = nullptr;
    }
    bool compile(const std::string& json, const char* board = nullptr, int level = 2,
                 bool multi_rate = false, int target_version = 13)
    {
        le_compile_result_free(&result);
        le_compiler_options_t opts = le_compiler_options_init((le_opt_level_t)level);
        opts.enable_multi_rate = multi_rate;
        opts.rate_med_div = 4;
        opts.rate_slow_div = 10;
        opts.target_version = target_version;
        if (le_compile_json_ex(json.c_str(), board, &opts, &result) != 0 || !result.success) return false;
        program.assign(result.binary_data, result.binary_data + result.binary_size);
        return true;
    }
    std::string error() const { return result.error_message ? result.error_message : ""; }
    bool error_has(const char* text) const { return error().find(text) != std::string::npos; }
    bool load()
    {
        if (le_loader_load(&vm, program.data(), program.size()) != LE_OK) return false;
        le_vm_start(&vm);
        return true;
    }
    void input(int i, bool v) { le_process_image_set_bool(&vm.image, (uint16_t)LE_ADDR_MAKE_DIN(i), v); }
    bool step()
    {
        now += 1000;
        return le_vm_step_us(&vm, now) == LE_OK;
    }
    le_event_rec_status_t status(uint8_t index = 0)
    {
        le_event_rec_status_t s;
        memset(&s, 0, sizeof(s));
        CHECK(le_host_event_status(host, index, &s, 200) == 0);
        return s;
    }
};

static std::string net(const char* from, const char* from_port, const char* to, const char* to_port)
{
    return std::string("{\"output\":{\"name\":\"") + from + "\",\"port\":\"" + from_port +
           "\"},\"inputs\":[{\"name\":\"" + to + "\",\"port\":\"" + to_port + "\"}]}";
}

#endif /* BENCH_H */
