/**
 * @file test_big_program.cpp
 * @brief A program over 64 KB, on a board with one 128 KB slot that runs from flash and takes uploads in RAM.
 *
 * The runtime is built with LE_MAX_CONFIG_SLOTS=1, LE_SLOT_SIZE_BYTES=128 KB and
 * LE_STORAGE_PARTITION_RAM_UPLOAD. The compiler is the shared library, with its own copy of the runtime.
 * The program goes through the serial protocol, as from the IDE.
 */
#include "le_compiler.h"
#include "le_comms.h"
#include "le_config.h"
#include "le_hal.h"
#include "le_storage.h"
#include "le_vm.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
const le_hal_t* le_hal_get_sim(void);
void le_sim_capture_tx_reset(void);
size_t le_sim_capture_tx_len(void);
void le_sim_capture_tx_get(uint8_t* out, size_t cap);
void le_sim_set_echo(bool on);
}

static int g_passed = 0;
static int g_failed = 0;
#define CHECK(cond, msg) do { if (cond) g_passed++; else { g_failed++; std::printf("  [FAIL] line %d: %s\n", __LINE__, msg); } } while (0)

static le_vm_t s_vm;
static le_storage_t s_storage;
static le_comms_t s_comms;

/* What the board answered last */
static uint8_t s_last_cmd;

static void feed(uint8_t cmd, uint8_t seq, const uint8_t* payload, uint16_t len)
{
    uint8_t header[5] = { LE_COMMS_SYNC_BYTE, cmd, seq, (uint8_t)len, (uint8_t)(len >> 8) };
    uint16_t crc = 0xFFFF;
    auto add = [&](uint8_t b) {
        crc ^= (uint16_t)b << 8;
        for (int j = 0; j < 8; j++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    };
    for (int i = 1; i < 5; i++) add(header[i]);
    for (uint16_t i = 0; i < len; i++) add(payload[i]);
    le_sim_capture_tx_reset();
    for (uint8_t b : header) le_comms_process_byte(&s_comms, b);
    for (uint16_t i = 0; i < len; i++) le_comms_process_byte(&s_comms, payload[i]);
    le_comms_process_byte(&s_comms, (uint8_t)crc);
    le_comms_process_byte(&s_comms, (uint8_t)(crc >> 8));
    uint8_t tx[8] = {0};
    const size_t n = le_sim_capture_tx_len();
    le_sim_capture_tx_get(tx, sizeof(tx));
    s_last_cmd = n >= 2 ? tx[1] : 0;
}

/** Uploads @p prog to slot 0, in pieces of 120 bytes. True if the board took every piece and the end. */
static bool upload(const std::vector<uint8_t>& prog)
{
    const uint32_t total = (uint32_t)prog.size();
    uint8_t begin[5] = { (uint8_t)total, (uint8_t)(total >> 8), (uint8_t)(total >> 16), (uint8_t)(total >> 24), 0 };
    uint8_t seq = 1;
    feed(LE_CMD_PROG_BEGIN, seq++, begin, 5);
    if (s_last_cmd != LE_CMD_ACK) return false;
    for (uint32_t at = 0; at < total; at += 120) {
        const uint32_t n = total - at < 120 ? total - at : 120;
        uint8_t piece[124] = { (uint8_t)at, (uint8_t)(at >> 8), (uint8_t)(at >> 16), (uint8_t)(at >> 24) };
        std::memcpy(&piece[4], &prog[at], n);
        feed(LE_CMD_PROG_CHUNK, seq++, piece, (uint16_t)(n + 4));
        if (s_last_cmd != LE_CMD_ACK) return false;
    }
    feed(LE_CMD_PROG_END, seq, nullptr, 0);
    return s_last_cmd == LE_CMD_ACK;
}

/** A circuit of @p groups latches and timers, and @p chains of float arithmetic, 150 elements each. */
static std::string circuit(int groups, int chains)
{
    std::string e, n;
    auto el = [&](const std::string& s) { e += (e.empty() ? "" : ",") + s; };
    auto net = [&](const std::string& from, const std::string& port, const std::string& to, const std::string& in) {
        n += (n.empty() ? "" : ",") + std::string("{\"output\":{\"name\":\"") + from + "\",\"port\":\"" + port +
             "\"},\"inputs\":[{\"name\":\"" + to + "\",\"port\":\"" + in + "\"}]}";
    };
    for (int k = 0; k < 2; k++) el("{\"name\":\"I" + std::to_string(k) + "\",\"type\":\"DIGITALINPUT\",\"address\":\"%DIN" + std::to_string(k) + "\"}");
    el("{\"name\":\"A0\",\"type\":\"ANALOGINPUT\",\"channel\":0}");
    el("{\"name\":\"Q0\",\"type\":\"DIGITALOUTPUT\",\"address\":\"%DOUT0\"}");
    el("{\"name\":\"ANY\",\"type\":\"OR\"}");
    for (int g = 0; g < groups; g++) {
        const std::string s = "G" + std::to_string(g);
        el("{\"name\":\"" + s + "T\",\"type\":\"TON\",\"preset\":" + std::to_string(20 + g % 7) + "}");
        el("{\"name\":\"" + s + "L\",\"type\":\"SR\"}");
        el("{\"name\":\"" + s + "R\",\"type\":\"BOOLREGISTER\"}");
        net("I0", "out", s + "T", "in");
        net(s + "T", "out", s + "L", "set");
        net("I1", "out", s + "L", "reset");
        net(s + "L", "out", s + "R", "in");
    }
    net("G0L", "out", "ANY", "a");
    net("G" + std::to_string(groups - 1) + "L", "out", "ANY", "b");
    net("ANY", "out", "Q0", "in");
    for (int c = 0; c < chains; c++) {
        std::string prev = "A0";
        for (int k = 0; k < 150; k++) {
            const std::string s = "F" + std::to_string(c) + "_" + std::to_string(k);
            el("{\"name\":\"" + s + "\",\"type\":\"" + (k % 2 ? "MUL" : "ADD") + "\"}");
            el("{\"name\":\"" + s + "K\",\"type\":\"CONSTANT\",\"dataType\":\"Float\",\"value\":" + std::to_string(1.0 + (k % 7) * 0.001) + "}");
            net(prev, "out", s, "a");
            net(s + "K", "out", s, "b");
            prev = s;
        }
        el("{\"name\":\"FR" + std::to_string(c) + "\",\"type\":\"FLOATREGISTER\"}");
        net(prev, "out", "FR" + std::to_string(c), "in");
    }
    return "{\"name\":\"Big\",\"scan_rate_hz\":100,\"elements\":[" + e + "],\"nets\":[" + n + "]}";
}

static const char* k_board = R"({
  "device": { "name": "One big slot", "firmware_version": "1", "protocol_version": 4 },
  "limits": { "workspace_bytes": 393216, "config_slots": 1, "slot_size_bytes": 131072, "ns_per_abstract_cycle": 50 },
  "features": { "protection": true, "complex": true, "analog": true, "dsp": true, "serial_bus": false },
  "pin_map": { "digital": { "inputs": { "%DIN0": {}, "%DIN1": {} }, "outputs": { "%DOUT0": {} } },
               "analog": { "inputs": { "%AIN0": {} }, "outputs": {} } }
})";

static std::vector<uint8_t> compile(int groups, int chains)
{
    le_compile_result_t res;
    const std::string json = circuit(groups, chains);
    const int rc = le_compile_json(json.c_str(), k_board, &res);
    std::vector<uint8_t> out;
    if (rc == 0 && res.success) out.assign(res.binary_data, res.binary_data + res.binary_size);
    else std::printf("  compile: %s\n", res.error_message ? res.error_message : "?");
    le_compile_result_free(&res);
    return out;
}

/** Runs @p scans scans 10 ms apart, with IN0 on. The number that failed. */
static int run(int scans)
{
    static uint32_t now = 0;
    int bad = 0;
    le_process_image_set_bool(&s_vm.image, LE_ADDR_MAKE_DIN(0), true);
    for (int i = 0; i < scans; i++) {
        now += 10000;
        if (le_vm_scan_due(&s_vm, now) && le_vm_step_us(&s_vm, now) != LE_OK) bad++;
    }
    return bad;
}

/** As after a restart: new runtime objects, and the flash as it was. */
static void restart(const le_hal_t* hal)
{
    le_vm_init(&s_vm);
    le_storage_init(&s_storage, hal);
    le_comms_init(&s_comms, &s_vm, &s_storage);
    le_storage_autostart_or_demo(&s_vm, &s_storage, 0, nullptr, 0, nullptr);
}

int main()
{
    std::printf("Running test_big_program (%u slot of %u KB, partition mode %d)...\n",
                (unsigned)LE_MAX_CONFIG_SLOTS, (unsigned)(LE_SLOT_SIZE_BYTES / 1024), LE_STORAGE_PARTITION_MODE);
    const le_hal_t* hal = le_hal_get_sim();
    hal->init();
    le_sim_set_echo(false); /* the board answers each piece of the upload */
    le_hal_set(hal);
    restart(hal);
    CHECK(!s_vm.running, "An empty board runs nothing");

    const std::vector<uint8_t> big = compile(200, 55);
    CHECK(big.size() > 65536 && big.size() <= LE_SLOT_SIZE_BYTES, ("The program is over 64 KB: " + std::to_string(big.size())).c_str());

    CHECK(upload(big), "The board takes it over the serial port");
    CHECK(s_vm.running && s_vm.instruction_count > 8000, "And runs it, as the only slot");
    le_slot_info_t info;
    CHECK(le_storage_get_slot_info(&s_storage, 0, &info) && info.program_size == big.size(), "The slot reports the size of the whole file");

    CHECK(run(100) == 0, "100 scans");
    CHECK(le_process_image_get_bool(&s_vm.image, LE_ADDR_MAKE_DOUT(0)), "The timers ran out and set the latches and the output");

    /* The upload was in RAM: the flash behind the slot was never written */
    const le_storage_sector_t* sec = le_storage_get_sector(0);
    const uint8_t* flash = hal->storage_get_xip_ptr(sec, 0);
    bool blank = true;
    for (uint32_t i = 0; i < LE_SLOT_SIZE_BYTES && flash; i++) blank &= flash[LE_SLOT_SIZE_BYTES + i] == 0;
    CHECK(flash && blank, "No flash was used for the upload");
    CHECK(flash && std::memcmp(flash, big.data(), big.size()) == 0, "The slot in flash holds the program");

    restart(hal);
    CHECK(s_vm.running && s_vm.instruction_count > 8000, "After a restart it runs again, from flash");
    CHECK(run(100) == 0 && le_process_image_get_bool(&s_vm.image, LE_ADDR_MAKE_DOUT(0)), "And works");

    /* A damaged upload is refused, and the program keeps running */
    std::vector<uint8_t> bad = big;
    bad[big.size() / 2] ^= 0x40;
    CHECK(!upload(bad), "A damaged upload is refused");
    CHECK(s_vm.running && run(10) == 0, "And the program keeps running");
    CHECK(std::memcmp(flash, big.data(), big.size()) == 0, "From the flash it had");

    /* A smaller program replaces it, and nothing of the bigger one is left behind */
    const std::vector<uint8_t> small = compile(2, 0);
    CHECK(!small.empty() && upload(small), "A small program replaces the big one");
    CHECK(s_vm.running && s_vm.instruction_count < 50, "And runs");
    CHECK(le_storage_get_slot_info(&s_storage, 0, &info) && info.program_size == small.size(), "The slot reports its size");

    std::printf("\n Test Summary: %d/%d passed (%d failed)\n", g_passed, g_passed + g_failed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
