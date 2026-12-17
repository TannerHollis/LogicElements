/**
 * @file test_event_recorder.cpp
 * @brief Tests the event recorder from the circuit file to the rows a host downloads.
 *
 * Most tests compile a circuit, load it into a VM, step it with a known input pattern, download
 * the record over the real serial protocol, and compare every row with the expected values.
 */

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

/** Everything a host reads about one record, as numbers. */
struct Record {
    le_event_rec_status_t status;
    std::vector<uint64_t> times;
    std::vector<std::vector<double>> rows;
};

static bool download(Bench& b, uint8_t index, Record& out)
{
    out = Record();
    out.status = b.status(index);
    if (out.status.state != LE_EVENT_REC_COMPLETE) return false;
    std::vector<uint8_t> raw(le_host_event_record_bytes(&out.status));
    if (le_host_event_read(b.host, &out.status, raw.data(), raw.size(), 200) != 0) return false;
    for (uint16_t r = 0; r < out.status.sample_count; r++) {
        uint64_t time = 0;
        std::vector<double> row;
        for (uint16_t c = 0; c < out.status.channel_count; c++) {
            double value = 0, imag = 0;
            if (!le_host_event_value(&out.status, raw.data(), r, c, &time, &value, &imag)) return false;
            row.push_back(value);
        }
        out.times.push_back(time);
        out.rows.push_back(row);
    }
    return true;
}

static std::string net(const char* from, const char* from_port, const char* to, const char* to_port)
{
    return std::string("{\"output\":{\"name\":\"") + from + "\",\"port\":\"" + from_port +
           "\"},\"inputs\":[{\"name\":\"" + to + "\",\"port\":\"" + to_port + "\"}]}";
}

static std::string circuit(const std::string& elements, const std::string& nets, const std::string& recorder)
{
    return "{\"name\":\"T\",\"elements\":[" + elements + "],\"nets\":[" + nets + "],\"event_recorder\":" + recorder + "}";
}

static const std::string INPUTS =
    "{\"name\":\"IN0\",\"type\":\"DIGITALINPUT\",\"address\":\"%IN0\"},"
    "{\"name\":\"IN1\",\"type\":\"DIGITALINPUT\",\"address\":\"%IN1\"},"
    "{\"name\":\"IN2\",\"type\":\"DIGITALINPUT\",\"address\":\"%IN2\"},"
    "{\"name\":\"OUT0\",\"type\":\"DIGITALOUTPUT\",\"address\":\"%OUT0\"}";

/** IN0 -> OUT0, with the given recorder settings. */
static std::string wire(const std::string& recorder)
{
    return circuit(INPUTS, net("IN0", "out", "OUT0", "in"), recorder);
}

/** A chain of gates whose middle values the optimizer would fold or share registers for. */
static std::string chain(const std::string& recorder)
{
    return circuit(
        INPUTS + ",{\"name\":\"A\",\"type\":\"AND\"},{\"name\":\"N\",\"type\":\"NOT\"},{\"name\":\"X\",\"type\":\"XOR\"},"
                 "{\"name\":\"O\",\"type\":\"OR\"},{\"name\":\"SPARE\",\"type\":\"OR\"}",
        net("IN0", "out", "A", "a") + "," + net("IN1", "out", "A", "b") + "," + net("A", "out", "N", "in") + "," +
            net("N", "out", "X", "a") + "," + net("IN2", "out", "X", "b") + "," + net("X", "out", "O", "a") + "," +
            net("IN0", "out", "O", "b") + "," + net("O", "out", "OUT0", "in") + "," +
            net("IN1", "out", "SPARE", "a") + "," + net("IN2", "out", "SPARE", "b"),
        recorder);
}

/* ---- Tests ---------------------------------------------------------------------------------- */

static void test_rows_match_the_scans()
{
    for (int level = 0; level <= 2; level++) {
        Bench b;
        REQUIRE(b.compile(chain(R"({"enabled":true,"trigger":"O","trigger_edge":"rising","levels":[
            {"rate_div":1,"length":40,"pre_trigger":10,"registers":["IN0","IN1","IN2","A","N","X","O","SPARE","OUT0"]}]})"),
            nullptr, level));
        REQUIRE(b.load());
        CHECK(b.status().state == LE_EVENT_REC_ARMED);

        std::vector<std::vector<double>> expected;
        std::vector<uint64_t> times;
        int trigger_scan = -1;
        bool before = true;
        for (int i = 0; i < 200; i++) {
            /* Nothing for 25 scans: X = NOT(AND(1,1)) XOR 0 = 0 needs IN0, which would turn O on. Use IN2 = 1. */
            bool in0 = i >= 25 && ((i * 7) & 4), in1 = (i % 3) == 0, in2 = i < 25 || (i % 5) < 2;
            b.input(0, in0); b.input(1, in1); b.input(2, in2);
            REQUIRE(b.step());
            bool a = in0 && in1, n = !a, x = n != in2, o = x || in0;
            expected.push_back({double(in0), double(in1), double(in2), double(a), double(n), double(x), double(o),
                                double(in1 || in2), double(o)});
            times.push_back(b.now);
            if (i > 0 && o && !before && trigger_scan < 0) trigger_scan = i;
            before = o;
        }
        REQUIRE(trigger_scan >= 10);

        Record rec;
        REQUIRE(download(b, 0, rec));
        REQUIRE(rec.rows.size() == 40);
        CHECK(rec.status.trigger_row == 10);
        CHECK(rec.status.row_bytes == 8 + 9);
        CHECK(rec.status.trigger_time_us == times[trigger_scan]);
        CHECK(rec.status.board_time_us == times.back());
        bool same = true;
        for (int r = 0; r < 40; r++) {
            int scan = trigger_scan - 10 + r;
            same = same && rec.times[r] == times[scan] && rec.rows[r] == expected[scan];
        }
        CHECK(same);
    }
}

/** Records one signal at a time, so that its register is worth reusing for the others. */
static void test_each_signal_alone()
{
    const char* names[] = {"A", "N", "X", "O", "SPARE"};
    for (int level = 0; level <= 3; level++) {
        for (int k = 0; k < 5; k++) {
            Bench b;
            REQUIRE(b.compile(chain(std::string(R"({"trigger":"IN0","levels":[{"length":60,"pre_trigger":0,"registers":[")") +
                                    names[k] + "\"]}]}"), nullptr, level));
            REQUIRE(b.load());
            std::vector<double> expected;
            for (int i = 0; i < 64; i++) {
                bool in0 = i > 0 && ((i * 5) & 3) != 0, in1 = (i % 3) == 0, in2 = (i % 5) < 2;
                b.input(0, in0); b.input(1, in1); b.input(2, in2);
                REQUIRE(b.step());
                bool a = in0 && in1, n = !a, x = n != in2;
                const bool values[] = {a, n, x, x || in0, in1 || in2};
                if (i > 0) expected.push_back(values[k]);
            }
            Record rec;
            REQUIRE(download(b, 0, rec));
            bool same = rec.rows.size() == 60;
            for (int r = 0; same && r < 60; r++) same = rec.rows[r][0] == expected[r];
            if (!same) printf("  %s at -O%d\n", names[k], level);
            CHECK(same);
        }
    }
}

static void test_fused_instructions()
{
    Bench b;
    REQUIRE(b.compile(circuit(
        INPUTS + R"(,{"name":"AI","type":"ANALOGINPUT","channel":0,"mode":"raw"},{"name":"P","type":"MUL"},
            {"name":"K","type":"CONSTANT","dataType":"float","value":3.0},{"name":"SUM","type":"ADD"},
            {"name":"SQ","type":"MUL"},{"name":"AO","type":"ANALOGOUTPUT","channel":0})",
        net("IN0", "out", "OUT0", "in") + "," + net("AI", "out", "P", "a") + "," + net("K", "out", "P", "b") + "," +
            net("P", "out", "SUM", "a") + "," + net("AI", "out", "SUM", "b") + "," + net("SUM", "out", "SQ", "a") + "," +
            net("SUM", "out", "SQ", "b") + "," + net("SQ", "out", "AO", "in"),
        R"({"trigger":"IN0","levels":[{"length":8,"pre_trigger":0,"registers":["P"]}]})")));
    REQUIRE(b.load());
    for (int i = 0; i < 12; i++) {
        b.input(0, i > 0);
        le_process_image_set_float(&b.vm.image, LE_ADDR_MAKE_AIN(0), (float)i);
        REQUIRE(b.step());
    }
    Record rec;
    REQUIRE(download(b, 0, rec));
    for (int r = 0; r < 8; r++) CHECK(rec.rows[r][0] == (r + 1) * 3.0);
}

static void test_recording_changes_no_outputs()
{
    const std::string rec = R"({"trigger":"N","levels":[{"length":20,"registers":["A","N","X","SPARE"]}]})";
    Bench plain, recorded;
    REQUIRE(plain.compile(chain("{\"enabled\":false}")) && plain.load());
    REQUIRE(recorded.compile(chain(rec)) && recorded.load());
    bool same = true;
    for (int i = 0; i < 64; i++) {
        for (Bench* b : {&plain, &recorded}) {
            for (int k = 0; k < 3; k++) b->input(k, (i * 5 >> k) & 1);
            REQUIRE(b->step());
        }
        same = same && le_process_image_get_bool(&plain.vm.image, LE_ADDR_MAKE_DOUT(0)) ==
                       le_process_image_get_bool(&recorded.vm.image, LE_ADDR_MAKE_DOUT(0));
    }
    CHECK(same);
    CHECK(recorded.result.binary_size > plain.result.binary_size);
}

static void test_early_trigger_and_division()
{
    /* A trigger on the second scan leaves fewer samples from before it */
    Bench b;
    REQUIRE(b.compile(wire(R"({"trigger":"IN0","levels":[
        {"length":8,"pre_trigger":4,"registers":["IN0"]},
        {"level":3,"rate_div":4,"length":8,"pre_trigger":2,"registers":["IN0"]}]})")));
    REQUIRE(b.load());
    b.input(0, false);
    b.step();
    b.input(0, true);
    for (int i = 0; i < 60; i++) b.step();

    Record fast, slow;
    REQUIRE(download(b, 0, fast) && download(b, 1, slow));
    CHECK(fast.status.level_count == 2 && fast.status.level_id == 1 && slow.status.level_id == 3);
    CHECK(fast.rows.size() == 5 && fast.status.trigger_row == 1);
    CHECK(fast.rows[0][0] == 0 && fast.rows[1][0] == 1);
    CHECK(fast.times[fast.status.trigger_row] == fast.status.trigger_time_us);
    REQUIRE(slow.rows.size() >= 6);
    CHECK(slow.times[1] - slow.times[0] == 4000);
    CHECK(slow.times[slow.status.trigger_row] >= slow.status.trigger_time_us);
    CHECK(fast.status.record_id != slow.status.record_id);
}

static void test_triggers_per_level()
{
    Bench b;
    REQUIRE(b.compile(wire(R"({"trigger":"IN0","trigger_edge":"falling","levels":[
        {"length":4,"pre_trigger":0,"registers":["IN0"]},
        {"length":4,"pre_trigger":0,"trigger":"IN1","trigger_edge":"both","registers":["%IN1"]}]})")));
    REQUIRE(b.load());
    b.input(0, true); /* already on when the program starts, which is no edge */
    b.input(1, true);
    for (int i = 0; i < 5; i++) b.step();
    CHECK(b.status(0).state == LE_EVENT_REC_ARMED);
    CHECK(b.status(1).state == LE_EVENT_REC_ARMED);
    b.input(1, false);
    b.step();
    CHECK(b.status(0).state == LE_EVENT_REC_ARMED);
    CHECK(b.status(1).state == LE_EVENT_REC_CAPTURING);
    CHECK(b.status(1).record_id == 0);
    b.input(0, false);
    for (int i = 0; i < 5; i++) b.step();
    CHECK(b.status(0).state == LE_EVENT_REC_COMPLETE);
    CHECK(b.status(1).state == LE_EVENT_REC_COMPLETE);
}

static void test_trigger_block()
{
    auto build = [](const char* block, const char* recorder) {
        return circuit(INPUTS + ",{\"name\":\"TR\",\"type\":\"EVENT_REC_TRIG\"" + block + "}",
                       net("IN0", "out", "OUT0", "in") + "," + net("IN2", "out", "TR", "trig"), recorder);
    };
    Bench b;
    REQUIRE(b.compile(build("", R"({"levels":[{"registers":["IN0"]}]})")) && b.load());
    CHECK(b.status().trigger_address == LE_ADDR_MAKE_DIN(2));
    REQUIRE(b.compile(build(",\"target_level\":1,\"trigger_edge\":\"falling\"",
                            R"({"trigger":"IN1","levels":[{"registers":["IN0"]},{"registers":["IN0"]}]})")) && b.load());
    CHECK(b.status(0).trigger_address == LE_ADDR_MAKE_DIN(2) && b.status(0).trigger_edge == LE_SER_EDGE_FALLING);
    CHECK(b.status(1).trigger_address == LE_ADDR_MAKE_DIN(1) && b.status(1).trigger_edge == LE_SER_EDGE_RISING);
}

static void test_arm_again()
{
    Bench b;
    REQUIRE(b.compile(wire(R"({"trigger":"IN0","levels":[{"length":4,"pre_trigger":1,"registers":["IN0"]}]})")));
    REQUIRE(b.load());
    auto pulse = [&] {
        b.input(0, false);
        for (int i = 0; i < 3; i++) b.step();
        b.input(0, true);
        for (int i = 0; i < 6; i++) b.step();
    };
    pulse();
    Record first, second;
    REQUIRE(download(b, 0, first));
    pulse(); /* a finished record stays until it is dropped */
    REQUIRE(download(b, 0, second));
    CHECK(second.status.record_id == first.status.record_id && second.times == first.times);

    CHECK(le_host_event_arm(b.host, LE_EVENT_ALL_LEVELS, 200) == 0);
    CHECK(b.status().state == LE_EVENT_REC_ARMED);
    std::vector<uint8_t> raw(256);
    CHECK(le_host_event_read(b.host, &first.status, raw.data(), raw.size(), 200) == -4);
    b.step();
    CHECK(b.status().state == LE_EVENT_REC_ARMED); /* IN0 is still on: no new edge */
    pulse();
    REQUIRE(download(b, 0, second));
    CHECK(second.status.record_id == first.status.record_id + 1);
    CHECK(second.times[0] > first.times.back());
    CHECK(second.status.trigger_row == 1);

    /* Loading again doesn't reuse numbers either */
    REQUIRE(b.load());
    CHECK(b.status().state == LE_EVENT_REC_ARMED);
    pulse();
    CHECK(b.status().record_id == first.status.record_id + 2);

    CHECK(le_host_event_arm(b.host, 1, 200) == -4);
    CHECK(b.status(7).state == LE_EVENT_REC_OFF);
}

static void test_damaged_packet_is_read_again()
{
    Bench b;
    REQUIRE(b.compile(wire(R"({"trigger":"IN0","levels":[{"length":100,"pre_trigger":0,"registers":["IN0"]}]})")));
    REQUIRE(b.load());
    b.step();
    b.input(0, true);
    for (int i = 0; i < 110; i++) b.step();
    Record good;
    REQUIRE(download(b, 0, good));
    REQUIRE(good.rows.size() == 100);

    std::vector<uint8_t> clean(900), again(900);
    CHECK(le_host_event_read(b.host, &good.status, clean.data(), clean.size(), 200) == 0);
    g_corrupt_at = 200;
    CHECK(le_host_event_read(b.host, &good.status, again.data(), again.size(), 200) == 0);
    CHECK(g_corrupt_at == -1);
    CHECK(clean == again);
    CHECK(le_host_event_read(b.host, &good.status, again.data(), 899, 200) == -1);
}

static void test_numbers_and_outputs_of_blocks()
{
    Bench b;
    const std::string elements = INPUTS + R"(,
        {"name":"AI","type":"ANALOGINPUT","channel":0,"mode":"raw"},
        {"name":"CNT","type":"CTU","preset":7},
        {"name":"CB","type":"HDL_BLOCK","inputs":[{"name":"v","type":"float"}],
         "outputs":[{"name":"Twice","type":"float"},{"name":"High","type":"bool"}],
         "code":"float Twice = v * 2.0f; bool High = v > 10.0f;"})";
    const std::string nets = net("IN0", "out", "OUT0", "in") + "," + net("AI", "out", "CB", "v") + "," +
                             net("IN1", "out", "CNT", "cu");
    REQUIRE(b.compile(circuit(elements, nets, R"({"trigger":"CB.High","levels":[
        {"length":10,"pre_trigger":3,"registers":["AI","AIN0","CB.Twice","CNT","CNT.cv"]}]})")));
    REQUIRE(b.load());
    for (int i = 0; i < 30; i++) {
        le_process_image_set_float(&b.vm.image, LE_ADDR_MAKE_AIN(0), i * 0.75f);
        b.input(1, i & 1);
        REQUIRE(b.step());
    }
    Record rec;
    REQUIRE(download(b, 0, rec));
    REQUIRE(rec.rows.size() == 10);
    for (int r = 0; r < 10; r++) {
        int i = 14 - 3 + r; /* 14 * 0.75 is the first value above 10 */
        int count = std::min((i + 1) / 2, 7); /* the counter stops at its preset */
        CHECK(rec.rows[r][0] == i * 0.75 && rec.rows[r][1] == i * 0.75 && rec.rows[r][2] == i * 1.5);
        CHECK(rec.rows[r][3] == (count >= 7 ? 1.0 : 0.0));
        CHECK(rec.rows[r][4] == count);
    }
    CHECK(!b.compile(circuit(elements, nets, R"({"trigger":"IN0","levels":[{"registers":["CB"]}]})")));
    CHECK(b.error_has("2 outputs"));
    CHECK(!b.compile(circuit(elements, nets, R"({"trigger":"IN0","levels":[{"registers":["CB.Nope"]}]})")));
    CHECK(b.error_has("Nope"));
    CHECK(!b.compile(circuit(elements, nets, R"({"trigger":"AI","levels":[{"registers":["IN0"]}]})")));
    CHECK(b.error_has("isn't a digital signal"));
}

static void test_signals_behind_tags_and_aliases()
{
    Bench b;
    std::string json = circuit(
        INPUTS + R"(,{"name":"A","type":"AND"},{"name":"S","type":"TAG","direction":"send","tag_name":"T"},
                    {"name":"R","type":"TAG","direction":"receive","tag_name":"T"})",
        net("IN0", "out", "A", "a") + "," + net("IN1", "out", "A", "b") + "," + net("A", "out", "S", "in") + "," +
            net("R", "out", "OUT0", "in"),
        R"({"trigger":"Start","levels":[{"length":6,"pre_trigger":2,"registers":["R","S","A","in1","Start"]}]})");
    json.insert(1, "\"aliases\":{\"Start\":\"%IN0\"},");
    REQUIRE(b.compile(json) && b.load());
    b.input(1, true);
    for (int i = 0; i < 12; i++) {
        b.input(0, i >= 4);
        b.step();
    }
    Record rec;
    REQUIRE(download(b, 0, rec));
    for (size_t r = 0; r < rec.rows.size(); r++) {
        double on = r >= 2 ? 1.0 : 0.0;
        CHECK((rec.rows[r] == std::vector<double>{on, on, on, 1.0, on}));
    }
}

static void test_signals_at_several_rates()
{
    /* S runs in fewer scans than the fast gates around it, whose registers must not overlap its own */
    std::string json = circuit(
        INPUTS + R"(,{"name":"F1","type":"XOR"},{"name":"F2","type":"NOT"},{"name":"F3","type":"AND"},{"name":"F4","type":"XOR"},
            {"name":"S","type":"AND","rate":2},{"name":"K","type":"CTU","preset":100},
            {"name":"OUT1","type":"DIGITALOUTPUT","address":"%OUT1"})",
        net("IN0", "out", "F1", "a") + "," + net("IN2", "out", "F1", "b") + "," + net("F1", "out", "F2", "in") + "," +
            net("F2", "out", "F3", "a") + "," + net("IN2", "out", "F3", "b") + "," + net("F3", "out", "F4", "a") + "," +
            net("F1", "out", "F4", "b") + "," + net("F4", "out", "OUT0", "in") + "," +
            net("IN1", "out", "S", "a") + "," + net("IN1", "out", "S", "b") + "," + net("S", "out", "K", "cu") + "," +
            net("K", "q", "OUT1", "in"),
        R"({"trigger":"IN0","levels":[{"length":100,"pre_trigger":0,"registers":["S"]}]})");
    json.insert(1, "\"scan_rate_hz\":1000,");
    Bench b;
    REQUIRE(b.compile(json, nullptr, 2, true));
    REQUIRE(b.load());
    b.input(1, true); /* S stays on */
    for (int i = 0; i < 50; i++) b.step();
    for (int i = 0; i < 120; i++) {
        b.input(0, (i % 2) == 0);
        b.input(2, (i % 3) == 0);
        b.step();
    }
    Record rec;
    REQUIRE(download(b, 0, rec));
    bool steady = true;
    for (const auto& row : rec.rows) steady = steady && row[0] == 1.0;
    CHECK(steady);
}

static void test_circuit_errors()
{
    Bench b;
    auto rejects = [&](const char* recorder, const char* text) {
        bool ok = !b.compile(wire(recorder)) && b.error_has(text);
        if (!ok) printf("  [%s] gave: %s\n", recorder, b.error().c_str());
        return ok;
    };
    CHECK(rejects(R"({"trigger":"IN0","levels":[{"registers":["NOPE"]}]})", "no signal named 'NOPE'"));
    CHECK(rejects(R"({"trigger":"NOPE","levels":[{"registers":["IN0"]}]})", "no signal named 'NOPE'"));
    CHECK(rejects(R"({"trigger":"IN0","levels":[{"registers":["%B5"]}]})", "Use the name of the element"));
    CHECK(rejects(R"({"trigger":"IN0","levels":[{"registers":["%OUT9"]}]})", "doesn't use '%OUT9'"));
    CHECK(rejects(R"({"trigger":"IN0","levels":[{"registers":["%Q0"]}]})", "Write '%OUT0'"));
    CHECK(rejects(R"({"trigger":"IN0","trigger_edge":"up","levels":[{"registers":["IN0"]}]})", "'up'"));
    CHECK(rejects(R"({"trigger":"IN0","levels":[{"length":0,"registers":["IN0"]}]})", "\"length\""));
    CHECK(rejects(R"({"trigger":"IN0","levels":[{"length":1e12,"registers":["IN0"]}]})", "\"length\""));
    CHECK(rejects(R"({"trigger":"IN0","levels":[{"length":8,"pre_trigger":8,"registers":["IN0"]}]})", "8 samples"));
    CHECK(rejects(R"({"trigger":"IN0","levels":[{"registers":["IN0","IN0","IN0","IN0","IN0","IN0","IN0","IN0","IN0",
                     "IN0","IN0","IN0","IN0","IN0","IN0","IN0","IN0"]}]})", "The limit is 16"));
    CHECK(rejects(R"({"trigger":"IN0","levels":[{"registers":["IN0"]},{"registers":["IN0"]},{"registers":["IN0"]},
                     {"registers":["IN0"]},{"registers":["IN0"]}]})", "The limit is 4"));

    /* Incomplete settings are a warning, so that a half-finished circuit still runs */
    CHECK(b.compile(wire(R"({"trigger":"IN0","levels":[{"registers":[]}]})")));
    CHECK(b.result.warnings && strstr(b.result.warnings, "no signals"));
    CHECK(b.compile(wire(R"({"levels":[{"registers":["IN0"]}]})")));
    CHECK(b.result.warnings && strstr(b.result.warnings, "no trigger"));
    REQUIRE(b.load());
    CHECK(b.status().level_count == 0);
}

static void test_board_limits()
{
    const std::string json = wire(R"({"trigger":"IN0","levels":[{"length":200,"registers":["IN0"]}]})"); /* 1800 bytes */
    const char* small = R"({"device":{"name":"Small"},"limits":{"workspace_bytes":1024}})";
    const char* large = R"({"device":{"name":"Large"},"limits":{"workspace_bytes":2048}})";
    const char* none = R"({"device":{"name":"None"},"features":{"event_recorder":false}})";
    Bench b;
    CHECK(b.compile(json, large));
    CHECK(!b.compile(json, small));
    CHECK(b.error_has("1800 bytes event recorder samples"));
    CHECK(!b.compile(json, none));
    CHECK(b.error_has("doesn't support it"));
    CHECK(!b.compile(json, nullptr, 2, false, 12));
    CHECK(b.error_has("container version 12"));

    /* The board checks as well */
    REQUIRE(b.compile(wire(R"({"trigger":"IN0","levels":[{"length":60000,"registers":["IN0"]}]})")));
    CHECK(le_loader_load(&b.vm, b.program.data(), b.program.size()) == LE_ERR_CAPACITY);
}

static void test_damaged_settings_are_refused()
{
    Bench b;
    REQUIRE(b.compile(wire(R"({"trigger":"IN0","levels":[{"length":8,"registers":["IN0"]}]})")));
    std::vector<uint8_t> good = b.program;
    for (size_t i = 0; i < good.size(); i++) {
        b.program = good;
        b.program[i] ^= 0x10;
        le_loader_load(&b.vm, b.program.data(), b.program.size()); /* must not crash or write out of bounds */
    }
    le_evrc_header_t header{};
    header.version = LE_EVRC_VERSION;
    header.level_count = 1;
    le_evrc_level_t level{};
    level.level_id = 1; level.trigger_edge = 1; level.rate_div = 1; level.capacity = 8; level.pre_trigger = 2;
    level.channel_count = 2;
    uint8_t chunk[sizeof(header) + sizeof(level) + 4] = {0};
    memcpy(chunk, &header, sizeof(header));
    memcpy(chunk + sizeof(header), &level, sizeof(level));
    le_event_rec_cfg_t cfg;
    CHECK(le_event_rec_parse_chunk(chunk, sizeof(chunk), &cfg) == LE_OK);
    CHECK(le_event_rec_pool_bytes(&cfg) == 8 * (8 + 1 + 1));
    for (size_t len = 0; len < sizeof(chunk); len++) CHECK(le_event_rec_parse_chunk(chunk, len, &cfg) != LE_OK);
    chunk[0] = LE_EVRC_VERSION + 1;
    CHECK(le_event_rec_parse_chunk(chunk, sizeof(chunk), &cfg) == LE_ERR_INVALID_VERSION);
}

static void test_program_without_recorder()
{
    Bench b;
    REQUIRE(b.compile(wire(R"({"trigger":"IN0","levels":[{"length":4,"registers":["IN0"]}]})")) && b.load());
    CHECK(b.status().level_count == 1);
    REQUIRE(b.compile(wire("{\"enabled\":false}")) && b.load());
    CHECK(b.status().level_count == 0 && b.status().state == LE_EVENT_REC_OFF);
    CHECK(b.step());
}

static void test_reset_waits_for_a_new_trigger()
{
    Bench b;
    REQUIRE(b.compile(wire(R"({"trigger":"IN0","levels":[{"length":4,"pre_trigger":1,"registers":["IN0"]}]})")) && b.load());
    auto pulse = [&] {
        b.input(0, false);
        b.step();
        b.step();
        b.input(0, true);
        for (int i = 0; i < 6; i++) b.step();
    };
    pulse();
    const uint32_t first = b.status().record_id;
    CHECK(first != 0);
    le_vm_reset(&b.vm);
    CHECK(b.status().state == LE_EVENT_REC_ARMED && b.status().sample_count == 0);
    b.input(0, true); /* on right after the reset, which is no edge */
    b.step();
    CHECK(b.status().state == LE_EVENT_REC_ARMED);
    pulse();
    Record rec;
    REQUIRE(download(b, 0, rec));
    CHECK(rec.status.record_id == first + 1);
    CHECK(rec.rows.size() == 4 && rec.rows[0][0] == 0 && rec.rows[1][0] == 1);
}

static void test_swap_starts_the_new_recorder()
{
    Bench b;
    REQUIRE(b.compile(wire(R"({"trigger":"IN0","levels":[{"length":40,"registers":["IN0"]}]})")) && b.load());
    for (int i = 0; i < 10; i++) b.step();
    const std::vector<uint8_t> running = b.program; /* the old program must stay in memory */
    REQUIRE(le_loader_load(&b.vm, running.data(), running.size()) == LE_OK);
    le_vm_start(&b.vm);
    REQUIRE(b.compile(wire(R"({"trigger":"IN1","levels":[{"length":4,"pre_trigger":0,"registers":["IN1","OUT0"]}]})")));
    REQUIRE(le_loader_swap_online(&b.vm, b.program.data(), b.program.size()) == LE_OK);
    CHECK(b.status().trigger_address == LE_ADDR_MAKE_DIN(1) && b.status().capacity == 4);
    b.input(0, true);
    b.input(1, false);
    b.step();
    b.input(1, true);
    for (int i = 0; i < 5; i++) b.step();
    Record rec;
    REQUIRE(download(b, 0, rec));
    CHECK((rec.rows[0] == std::vector<double>{1.0, 1.0}));
}

static void test_clock()
{
    le_event_rec_t rec;
    memset(&rec, 0, sizeof(rec));
    CHECK(le_event_rec_tick(&rec, 0xFFFFFF00u) == 0xFFFFFF00u);
    CHECK(le_event_rec_tick(&rec, 0x00000100u) == 0x100000100ull);   /* the 32-bit time wrapped */
    CHECK(le_event_rec_tick(&rec, 0x00000080u) == 0x100000100ull);   /* and went back a little */
    CHECK(le_event_rec_tick(&rec, 0x00000090u) == 0x100000110ull);
}

static void test_complex_channel()
{
    le_event_rec_status_t s;
    memset(&s, 0, sizeof(s));
    s.sample_count = 1;
    s.channel_count = 3;
    s.channels[0] = (uint16_t)0x4000;
    s.channels[1] = LE_ADDR_MAKE_CMPLX(0);
    s.channels[2] = (uint16_t)0x6000;
    s.row_bytes = 8 + 1 + 8 + 4;
    uint8_t row[21] = {0};
    float pair[2] = {1.5f, -2.5f};
    int32_t number = -123456789;
    memcpy(row + 9, pair, 8);
    memcpy(row + 17, &number, 4);
    double value = 0, imag = 0;
    CHECK(le_host_event_value(&s, row, 0, 1, nullptr, &value, &imag) && value == 1.5 && imag == -2.5);
    CHECK(le_host_event_value(&s, row, 0, 2, nullptr, &value, &imag) && value == number && imag == 0);
    CHECK(!le_host_event_value(&s, row, 0, 3, nullptr, &value, &imag));
    CHECK(!le_host_event_value(&s, row, 1, 0, nullptr, &value, &imag));
}

#if !LE_ENABLE_EVENT_REC
/** The program runs, and the host learns that the board can't record. */
static void test_board_without_recorder()
{
    Bench b;
    REQUIRE(b.compile(wire(R"({"trigger":"IN0","levels":[{"length":4,"registers":["IN0"]}]})")) && b.load());
    b.input(0, true);
    CHECK(b.step() && le_process_image_get_bool(&b.vm.image, LE_ADDR_MAKE_DOUT(0)));
    le_event_rec_status_t s;
    CHECK(le_host_event_status(b.host, 0, &s, 200) == -3);
    CHECK(le_host_event_arm(b.host, 0, 200) == -3);
}
#endif

int main()
{
    le_hal_t hal = *le_hal_get_sim();
    hal.uart_write = board_uart_write;
    le_hal_set(&hal);

#if !LE_ENABLE_EVENT_REC
    test_board_without_recorder();
#else
    test_rows_match_the_scans();
    test_each_signal_alone();
    test_fused_instructions();
    test_recording_changes_no_outputs();
    test_early_trigger_and_division();
    test_triggers_per_level();
    test_trigger_block();
    test_arm_again();
    test_damaged_packet_is_read_again();
    test_numbers_and_outputs_of_blocks();
    test_signals_behind_tags_and_aliases();
    test_signals_at_several_rates();
    test_circuit_errors();
    test_board_limits();
    test_damaged_settings_are_refused();
    test_program_without_recorder();
    test_reset_waits_for_a_new_trigger();
    test_swap_starts_the_new_recorder();
    test_clock();
    test_complex_channel();
#endif

    printf("Event recorder: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
