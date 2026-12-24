/**
 * @file test_safe_outputs.cpp
 * @brief Safe values of outputs: from the circuit file to the process image of a stopped program.
 */

#include "le_comms.h"
#include "le_compiler.h"
#include "le_hal.h"
extern "C" const le_hal_t* le_hal_get_sim(void);
#include "le_loader.h"
#include "le_opcodes.h"
#include "le_process_image.h"
#include "le_vm.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_passed = 0, g_failed = 0;
#define CHECK(cond) do { if (cond) g_passed++; else { g_failed++; std::printf("  [FAIL] line %d: %s\n", __LINE__, #cond); } } while (0)

static const char* const ELEMENTS =
    R"({"name":"IN0","type":"DIGITALINPUT","address":"%DIN0"},{"name":"LEVEL","type":"ANALOGINPUT","channel":0,"mode":"float","raw_min":0,"raw_max":128,"scale_min":0,"scale_max":128},)"
    R"({"name":"MOTOR","type":"DIGITALOUTPUT","address":"%DOUT0","safe_state":0},)"
    R"({"name":"BRAKE","type":"DIGITALOUTPUT","address":"%DOUT1","safe_state":1},)"
    R"({"name":"LAMP","type":"DIGITALOUTPUT","address":"%DOUT2"},)"
    R"({"name":"VALVE","type":"ANALOGOUTPUT","channel":0,"safe_value":"HALF * 5"},)"
    R"({"name":"METER","type":"ANALOGOUTPUT","channel":1},)"
    R"({"name":"HOLD","type":"OR"},{"name":"OFF","type":"NOT"})";

static std::string net(const char* from, const char* to, const char* port)
{
    return std::string(R"({"output":{"name":")") + from + R"(","port":"out"},"inputs":[{"name":")" + to + R"(","port":")" + port + "\"}]}";
}

/** MOTOR and LAMP follow IN0, BRAKE is the opposite, and VALVE and METER follow LEVEL. */
static std::string circuit(const std::string& elements = ELEMENTS)
{
    return R"({"name":"T","variables":{"HALF":0.5},"elements":[)" + elements + R"(],"nets":[)" + net("IN0", "MOTOR", "in") + "," +
           net("IN0", "LAMP", "in") + "," + net("IN0", "OFF", "in") + "," + net("OFF", "BRAKE", "in") + "," +
           net("LEVEL", "VALVE", "in") + "," + net("LEVEL", "METER", "in") + "]}";
}

struct Bench {
    le_vm_t vm;
    le_compile_result_t result;
    std::vector<uint8_t> program;
    uint32_t now = 1000;

    Bench() { std::memset(&result, 0, sizeof(result)); le_vm_init(&vm); }
    ~Bench() { le_compile_result_free(&result); }
    bool compile(const std::string& json, int level = 2)
    {
        le_compile_result_free(&result);
        le_compiler_options_t opts = le_compiler_options_init((le_opt_level_t)level);
        if (le_compile_json_ex(json.c_str(), nullptr, &opts, &result) != 0 || !result.success) return false;
        program.assign(result.binary_data, result.binary_data + result.binary_size);
        return true;
    }
    bool error_has(const char* text) const { return result.error_message && std::strstr(result.error_message, text); }
    /** Compiled programs start by themselves. Without the flag, the firmware decides when. */
    void remove_autostart()
    {
        le_container_header_t header;
        std::memcpy(&header, program.data(), sizeof(header));
        header.flags &= (uint16_t)~LE_FLAG_AUTOSTART;
        header.header_crc32 = 0;
        header.header_crc32 = le_crc32((const uint8_t*)&header, sizeof(header));
        std::memcpy(program.data(), &header, sizeof(header));
    }
    bool load()
    {
        le_vm_stop(&vm);
        remove_autostart();
        return le_loader_load(&vm, program.data(), program.size()) == LE_OK && !vm.running;
    }
    void input(bool on, float level)
    {
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), on);
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_AIN(0), level);
    }
    bool step() { now += 1000; return le_vm_step_us(&vm, now) == LE_OK; }
    bool out(int i) const { return le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(i)); }
    float aout(int i) const { return le_pi_get_aout(&vm.image, (uint16_t)i); }
    /** The three digital outputs as digits, then the analog ones. */
    bool is(const char* digital, float valve, float meter) const
    {
        for (int i = 0; i < 3; i++) if (out(i) != (digital[i] == '1')) return false;
        return aout(0) == valve && aout(1) == meter;
    }
};

static void test_stop_and_start()
{
    Bench b;
    for (int level = 0; level <= 2; level++) {
        CHECK(b.compile(circuit(), level) && b.load());
        CHECK(b.is("010", 2.5f, 0.0f)); /* loaded, but not started */
        le_vm_start(&b.vm);
        b.input(true, 7.0f);
        CHECK(b.step() && b.is("101", 7.0f, 7.0f));
        le_vm_stop(&b.vm);
        CHECK(b.is("011", 2.5f, 7.0f)); /* LAMP and METER have no safe value, and stay */
        CHECK(b.step() && b.is("011", 2.5f, 7.0f));
        le_vm_stop(&b.vm);
        CHECK(b.is("011", 2.5f, 7.0f));
        le_vm_start(&b.vm);
        CHECK(b.step() && b.is("101", 7.0f, 7.0f));
        le_vm_stop(&b.vm);
    }
}

static void test_reset()
{
    Bench b;
    CHECK(b.compile(circuit()) && b.load());
    le_vm_start(&b.vm);
    b.input(true, 7.0f);
    CHECK(b.step());
    le_vm_stop(&b.vm);
    le_vm_reset(&b.vm);
    CHECK(b.is("010", 2.5f, 0.0f));
    le_vm_start(&b.vm);
    le_vm_reset(&b.vm); /* the next scan decides */
    CHECK(b.is("000", 0.0f, 0.0f));
}

/** An output that the circuit reads back must not take its safe value for one of its own. */
static void test_output_that_holds_itself()
{
    const std::string json = R"({"name":"T","elements":[{"name":"IN0","type":"DIGITALINPUT","address":"%DIN0"},)"
        R"({"name":"HOLD","type":"OR"},{"name":"MOTOR","type":"DIGITALOUTPUT","address":"%DOUT0","safe_state":1}],"nets":[)" +
        net("IN0", "HOLD", "in_0") + "," + net("MOTOR", "HOLD", "in_1") + "," + net("HOLD", "MOTOR", "in") + "]}";
    Bench b;
    CHECK(b.compile(json) && b.load() && b.out(0));
    le_vm_start(&b.vm);
    CHECK(b.step() && !b.out(0)); /* nobody pressed START */
    le_vm_stop(&b.vm);
    CHECK(b.out(0));
    le_vm_start(&b.vm);
    CHECK(b.step() && !b.out(0));
    le_process_image_set_bool(&b.vm.image, LE_ADDR_MAKE_DIN(0), true);
    CHECK(b.step() && b.out(0));
    le_process_image_set_bool(&b.vm.image, LE_ADDR_MAKE_DIN(0), false);
    CHECK(b.step() && b.out(0));
}

static void test_failed_scan()
{
    Bench b;
    CHECK(b.compile(circuit()) && b.load());
    le_vm_start(&b.vm);
    b.input(true, 7.0f);
    CHECK(b.step());
    std::vector<le_instruction_t> code(b.vm.instructions, b.vm.instructions + b.vm.instruction_count);
    const le_instruction_t* good = b.vm.instructions;
    code.back().opcode = 0xFE; /* reserved */
    b.vm.instructions = code.data();
    CHECK(!b.step() && b.vm.running && !b.out(0) && b.out(1) && b.aout(0) == 2.5f);
    CHECK(!b.step() && !b.out(0) && b.out(1) && b.aout(0) == 2.5f);
    b.vm.instructions = good;
    CHECK(b.step() && b.is("101", 7.0f, 7.0f));
}

static void test_pulses_and_forced_outputs()
{
    Bench b;
    CHECK(b.compile(circuit()) && b.load());
    le_vm_start(&b.vm);
    CHECK(b.step());
    CHECK(le_vm_pulse(&b.vm, LE_ADDR_MAKE_DOUT(1), 2) == LE_OK);
    le_vm_stop(&b.vm);
    for (int i = 0; i < 5; i++) CHECK(b.step() && b.out(1)); /* the end of the pulse must not release the brake */
    CHECK(b.vm.pulse_count == 0);
    le_process_image_set_bool(&b.vm.image, LE_ADDR_MAKE_DOUT(1), false); /* on purpose, by hand */
    CHECK(b.step() && !b.out(1));
}

/** A pulse holds an output against the running program, and never leaves a trace. */
static void test_pulse_holds_an_output()
{
    const uint16_t motor = LE_ADDR_MAKE_DOUT(0), lamp = LE_ADDR_MAKE_DOUT(2);
    for (int level = 0; level <= 2; level++) {
        Bench b;
        CHECK(b.compile(circuit(), level) && b.load());
        CHECK(le_vm_pulse(&b.vm, motor, 3) == LE_ERR_NOT_RUNNING && !b.out(0)); /* a stopped program keeps its outputs */
        CHECK(b.vm.pulse_count == 0);
        le_vm_start(&b.vm);
        CHECK(b.step() && b.is("010", 0.0f, 0.0f));
        CHECK(le_vm_pulse(&b.vm, motor, 3) == LE_OK);
        for (int i = 0; i < 3; i++) CHECK(b.step() && b.is("110", 0.0f, 0.0f)); /* this output only */
        CHECK(b.step() && b.is("010", 0.0f, 0.0f) && b.vm.pulse_count == 0);

        /* The program wants it on by the end, or all along: then it stays on */
        CHECK(le_vm_pulse(&b.vm, motor, 3) == LE_OK);
        CHECK(b.step());
        b.input(true, 0.0f);
        for (int i = 0; i < 6; i++) CHECK(b.step() && b.out(0));
        CHECK(le_vm_pulse(&b.vm, motor, 3) == LE_OK);
        for (int i = 0; i < 6; i++) CHECK(b.step() && b.out(0));
        b.input(false, 0.0f);

        /* A second pulse starts the time again, and still knows what the program wants */
        CHECK(b.step() && le_vm_pulse(&b.vm, motor, 3) == LE_OK && b.step() && b.step());
        CHECK(le_vm_pulse(&b.vm, motor, 3) == LE_OK && b.vm.pulse_count == 1);
        for (int i = 0; i < 3; i++) CHECK(b.step() && b.out(0));
        CHECK(b.step() && !b.out(0));

        /* A stop ends it, also for an output without a safe value */
        CHECK(le_vm_pulse(&b.vm, motor, 50) == LE_OK && le_vm_pulse(&b.vm, lamp, 50) == LE_OK);
        CHECK(b.step() && b.is("111", 0.0f, 0.0f));
        le_vm_stop(&b.vm);
        CHECK(b.is("010", 2.5f, 0.0f) && b.vm.pulse_count == 0);
        le_vm_start(&b.vm);
        CHECK(b.step() && b.is("010", 0.0f, 0.0f));

        /* So does a reset */
        CHECK(le_vm_pulse(&b.vm, lamp, 50) == LE_OK && b.step() && b.out(2));
        le_vm_reset(&b.vm);
        CHECK(!b.out(2) && b.step() && !b.out(2));

        /* So does a scan that fails */
        CHECK(le_vm_pulse(&b.vm, lamp, 50) == LE_OK && b.step() && b.out(2));
        std::vector<le_instruction_t> code(b.vm.instructions, b.vm.instructions + b.vm.instruction_count);
        const le_instruction_t* good = b.vm.instructions;
        for (le_instruction_t& i : code) i.opcode = 0xFE; /* reserved */
        b.vm.instructions = code.data();
        CHECK(!b.step() && !b.out(2) && b.vm.pulse_count == 0);
        b.vm.instructions = good;
        CHECK(b.step() && b.is("010", 0.0f, 0.0f));

        /* And another program, which mustn't take the pulse for a value of the old one */
        CHECK(le_vm_pulse(&b.vm, lamp, 50) == LE_OK && b.step() && b.out(2));
        const std::vector<uint8_t> next = b.program;
        CHECK(le_loader_swap_online(&b.vm, next.data(), next.size()) == LE_OK && b.vm.running);
        CHECK(!b.out(2) && b.vm.pulse_count == 0 && b.step() && !b.out(2));
        CHECK(le_vm_pulse(&b.vm, lamp, 50) == LE_OK && b.step() && b.out(2));
        CHECK(le_loader_load(&b.vm, next.data(), next.size()) == LE_OK && b.vm.pulse_count == 0);
        le_vm_start(&b.vm);
        CHECK(b.step() && !b.out(2));
    }
}

/** A circuit that holds its own output on sees what it wrote, not the pulse. */
static void test_pulse_does_not_latch()
{
    const std::string json = R"({"name":"T","elements":[{"name":"IN0","type":"DIGITALINPUT","address":"%DIN0"},)"
        R"({"name":"HOLD","type":"OR"},{"name":"MOTOR","type":"DIGITALOUTPUT","address":"%DOUT0"}],"nets":[)" +
        net("IN0", "HOLD", "in_0") + "," + net("MOTOR", "HOLD", "in_1") + "," + net("HOLD", "MOTOR", "in") + "]}";
    Bench b;
    CHECK(b.compile(json) && b.load());
    le_vm_start(&b.vm);
    CHECK(b.step() && le_vm_pulse(&b.vm, LE_ADDR_MAKE_DOUT(0), 2) == LE_OK);
    CHECK(b.step() && b.out(0) && b.step() && b.out(0));
    CHECK(b.step() && !b.out(0) && b.step() && !b.out(0));
}

/** The output belongs to a group that runs in every fourth scan. */
static void test_pulse_and_slow_groups()
{
    Bench b;
    CHECK(b.compile(circuit()) && b.load());
    b.vm.rate_fast_count = 1;
    b.vm.rate_med_count = 0;
    b.vm.rate_slow_div = 4;
    b.input(true, 0.0f);
    le_vm_start(&b.vm);
    for (int i = 0; i < 8; i++) CHECK(b.step());
    CHECK(b.out(0) && b.out(2));
    for (int start = 0; start < 4; start++) {
        CHECK(b.step() && le_vm_pulse(&b.vm, LE_ADDR_MAKE_DOUT(0), 2) == LE_OK && le_vm_pulse(&b.vm, LE_ADDR_MAKE_DOUT(2), 2) == LE_OK);
        for (int i = 0; i < 4; i++) CHECK(b.step() && b.out(0) && b.out(2)); /* no gap until the group runs again */
    }
}

static void test_swap()
{
    Bench b;
    CHECK(b.compile(circuit()) && b.load());
    le_vm_start(&b.vm);
    b.input(true, 7.0f);
    CHECK(b.step());
    std::vector<uint8_t> old = b.program; /* the running program has to stay where it is */
    CHECK(le_loader_load(&b.vm, old.data(), old.size()) == LE_OK && b.vm.running);
    b.input(true, 7.0f);
    CHECK(b.step());
    std::string elements = ELEMENTS;
    elements.replace(elements.find("\"safe_state\":0"), 14, "\"safe_state\":1");
    CHECK(b.compile(circuit(elements)));
    b.remove_autostart();
    CHECK(le_loader_swap_online(&b.vm, b.program.data(), b.program.size()) == LE_OK);
    CHECK(b.vm.running && b.is("101", 7.0f, 7.0f)); /* a running machine doesn't notice */
    le_vm_stop(&b.vm);
    CHECK(b.is("111", 2.5f, 7.0f)); /* the new program's value */
    CHECK(le_loader_swap_online(&b.vm, old.data(), old.size()) == LE_OK);
    CHECK(!b.vm.running && !b.out(0) && b.out(1) && b.aout(0) == 2.5f);
}

static void test_values_survive_the_program_file()
{
    Bench b;
    CHECK(b.compile(circuit()) && b.load());
    le_vm_start(&b.vm);
    b.input(true, 7.0f);
    CHECK(b.step());
    std::memset(b.program.data(), 0xFF, b.program.size()); /* flash was erased for an upload */
    le_vm_stop(&b.vm);
    CHECK(b.is("011", 2.5f, 7.0f));
}

/** A new program starts from its own values, and not from whatever the last one left in memory. */
static void test_load_starts_clean()
{
    Bench b;
    std::string plain = R"({"name":"T","elements":[{"name":"IN0","type":"DIGITALINPUT","address":"%DIN0"},)"
        R"({"name":"MEMO","type":"LATCH"},{"name":"O","type":"DIGITALOUTPUT","address":"%DOUT0"}],"nets":[)" +
        net("IN0", "MEMO", "set") + "," + net("MEMO", "O", "in") + "]}";
    CHECK(b.compile(plain) && b.load());
    for (uint32_t i = 0; i < b.vm.regs_len; i++) b.vm.ram_workspace[i] = 0xFF;
    CHECK(b.load());
    for (uint32_t i = 0; i < b.vm.regs_len; i++) CHECK(b.vm.ram_workspace[i] == (i < b.vm.init_regs_len ? b.vm.init_regs[i] : 0));
    le_vm_start(&b.vm);
    CHECK(b.step() && !b.out(0));
}

static void test_circuit_errors_and_listing()
{
    Bench b;
    auto with = [](const char* from, const char* to) {
        std::string e = ELEMENTS;
        return circuit(e.replace(e.find(from), std::strlen(from), to));
    };
    CHECK(!b.compile(with("\"safe_state\":1", "\"safe_state\":2")) && b.error_has("BRAKE") && b.error_has("0 or 1"));
    CHECK(!b.compile(with("HALF * 5", "1/0")) && b.error_has("VALVE"));
    CHECK(!b.compile(with("HALF * 5", "1e60")) && b.error_has("VALVE"));
    CHECK(b.compile(with("\"safe_state\":1", "\"safe_state\":true")) && b.load() && b.out(1));
    CHECK(!b.compile(with("\"channel\":1", "\"channel\":1,\"safe_state\":1")) && b.error_has("safe_state"));
    CHECK(b.compile(circuit()));
    char* text = nullptr;
    char* problem = nullptr;
    CHECK(le_disassemble_bin(b.program.data(), b.program.size(), -1, -1, -1, nullptr, &text, &problem) == 0);
    CHECK(text && std::strstr(text, "Safe Outputs:") && std::strstr(text, "= on") && std::strstr(text, "= off") && std::strstr(text, "= 2.5"));
    le_compiler_free_buffer(text);
    le_compiler_free_buffer(problem);
}

static void test_damaged_chunk_is_refused()
{
    Bench b;
    CHECK(b.compile(R"({"name":"T","elements":[{"name":"IN0","type":"DIGITALINPUT","address":"%DIN0"},{"name":"O","type":"DIGITALOUTPUT","address":"%DOUT0"}],"nets":[)" +
                    net("IN0", "O", "in") + "]}"));
    auto refused = [&](const std::vector<uint8_t>& payload) {
        std::vector<uint8_t> file = b.program;
        size_t size = file.size();
        file.resize(size + 256);
        if (le_loader_append_chunk(file.data(), &size, file.size(), LE_CHUNK_TAG_SAFE, payload.data(), payload.size()) != LE_OK) return false;
        const bool valid = le_loader_validate(file.data(), size, nullptr) == LE_OK;
        return le_loader_load(&b.vm, file.data(), size) != LE_OK && !valid;
    };
    auto entry = [](uint16_t address) {
        le_safe_output_t e{};
        e.address = address;
        e.value = 1;
        std::vector<uint8_t> bytes(sizeof(e));
        std::memcpy(bytes.data(), &e, sizeof(e));
        return bytes;
    };
    CHECK(refused({1, 2, 3}));
    CHECK(refused(entry(LE_ADDR_MAKE_DOUT(60))));
    CHECK(refused(entry(LE_ADDR_MAKE_AOUT(3))));
    CHECK(refused(entry(LE_ADDR_MAKE_BOOL_REG(0))));
    b.remove_autostart();
    CHECK(!refused(entry(LE_ADDR_MAKE_DOUT(0))) && b.out(0));
    CHECK(b.load() && !b.out(0)); /* a program without safe values forgets the old ones */
    le_vm_stop(&b.vm);
    CHECK(!b.out(0));
}

int main()
{
    le_hal_set(le_hal_get_sim());
    test_stop_and_start();
    test_reset();
    test_output_that_holds_itself();
    test_failed_scan();
    test_pulses_and_forced_outputs();
    test_pulse_holds_an_output();
    test_pulse_does_not_latch();
    test_pulse_and_slow_groups();
    test_swap();
    test_values_survive_the_program_file();
    test_load_starts_clean();
    test_circuit_errors_and_listing();
    test_damaged_chunk_is_refused();
    std::printf("Safe outputs: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
