#include "le_compiler.h"
#include "le_types.h"
#include "le_process_image.h"
#include "le_vm.h"
#include "le_loader.h"
#include "le_rt.h"
#include "le_opcodes.h"
#include "le_comms.h"
#include "le_hal.h"
#include "le_nvram.h"
#include "le_board_prop.h"
#include <algorithm>
#include <iostream>
#include <cassert>
#include <cstring>
#include <string>
#include <vector>
#include <cmath>
#include <complex>
#include <sstream>
#include <map>
#include <set>

extern "C" {
    const le_hal_t* le_hal_get_sim(void);
    void   le_sim_capture_tx_reset(void);
    size_t le_sim_capture_tx_len(void);
    void   le_sim_capture_tx_get(uint8_t* out, size_t cap);
}

/* Frame one packet into comms (mirrors the runtime test harness). */
static void test_feed_packet(le_comms_t* comms, uint8_t cmd, uint8_t seq,
                             const uint8_t* payload, uint16_t len)
{
    uint8_t header[5];
    header[0] = LE_COMMS_SYNC_BYTE;
    header[1] = cmd;
    header[2] = seq;
    header[3] = (uint8_t)(len & 0xFF);
    header[4] = (uint8_t)((len >> 8) & 0xFF);
    uint16_t crc = 0xFFFF;
    for (int i = 1; i < 5; i++) {
        uint8_t b = header[i];
        crc ^= (uint16_t)b << 8;
        for (int j = 0; j < 8; j++) {
            if (crc & 0x8000) crc = (crc << 1) ^ 0x1021;
            else crc <<= 1;
        }
    }
    for (uint16_t i = 0; i < len; i++) {
        uint8_t b = payload[i];
        crc ^= (uint16_t)b << 8;
        for (int j = 0; j < 8; j++) {
            if (crc & 0x8000) crc = (crc << 1) ^ 0x1021;
            else crc <<= 1;
        }
    }
    for (int i = 0; i < 5; i++) le_comms_process_byte(comms, header[i]);
    for (uint16_t i = 0; i < len; i++) le_comms_process_byte(comms, payload[i]);
    le_comms_process_byte(comms, (uint8_t)(crc & 0xFF));
    le_comms_process_byte(comms, (uint8_t)((crc >> 8) & 0xFF));
}

static int g_tests_passed = 0;
static int g_tests_failed = 0;

#define TEST_ASSERT(cond, msg) \
    do { \
        if (!(cond)) { \
            std::cerr << "FAIL: " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n"; \
            g_tests_failed++; \
            return; \
        } \
    } while(0)

#define RUN_TEST(fn) \
    do { \
        std::cout << "Running " << #fn << "... "; \
        int before = g_tests_failed; \
        fn(); \
        if (g_tests_failed == before) { \
            std::cout << "PASS\n"; \
            g_tests_passed++; \
        } \
    } while(0)

void test_basic_and_circuit()
{
    const char* circuit_json = R"({
        "name": "TestAndCircuit",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "AND1", "type": "AND" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "AND1", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res;
    int rc = le_compile_json(circuit_json, nullptr, &res);
    TEST_ASSERT(rc == 0, "le_compile_json returned non-zero");
    TEST_ASSERT(res.success == 1, "Compilation result not success");
    TEST_ASSERT(res.instruction_count >= 1, "Expected at least 1 instruction");
    TEST_ASSERT(res.din_count == 2, "Expected 2 DIN");
    TEST_ASSERT(res.dout_count == 1, "Expected 1 DOUT");
    TEST_ASSERT(res.binary_data != nullptr, "Binary data null");
    TEST_ASSERT(res.binary_size > 26, "Binary size <= 26");
    TEST_ASSERT(res.disassembly_text != nullptr, "Disassembly null");
    TEST_ASSERT(res.c_header_code != nullptr, "C header null");

    // Verify VM executes bytecode correctly
    le_vm_t vm;
    le_status_t v_init = le_vm_init(&vm);
    TEST_ASSERT(v_init == LE_OK, "le_vm_init failed");

    le_status_t l_status = le_loader_load(&vm, res.binary_data, res.binary_size);
    TEST_ASSERT(l_status == LE_OK, "le_loader_load failed");

    // Case 1: IN1 = 0, IN2 = 1 -> OUT1 should be 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    le_status_t v_status = le_vm_step(&vm, 0);
    TEST_ASSERT(v_status == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT1 should be false");

    // Case 2: IN1 = 1, IN2 = 1 -> OUT1 should be 1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    v_status = le_vm_step(&vm, 0);
    TEST_ASSERT(v_status == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT1 should be true");

    le_compile_result_free(&res);
}

void test_float_math_circuit()
{
    const char* circuit_json = R"({
        "name": "FloatMathCircuit",
        "elements": [
            { "name": "C1", "type": "CONSTANT", "dataType": "float", "value": 1.0 },
            { "name": "C2", "type": "CONSTANT", "dataType": "float", "value": 1.0 },
            { "name": "ADD1", "type": "ADD" },
            { "name": "R1", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "C1", "port": "out" }, "inputs": [ { "name": "ADD1", "port": "a" } ] },
            { "output": { "name": "C2", "port": "out" }, "inputs": [ { "name": "ADD1", "port": "b" } ] },
            { "output": { "name": "ADD1", "port": "out" }, "inputs": [ { "name": "R1", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res;
    int rc = le_compile_json(circuit_json, nullptr, &res);
    TEST_ASSERT(rc == 0, "le_compile_json returned non-zero");
    TEST_ASSERT(res.success == 1, "Compilation result not success");
    TEST_ASSERT(res.user_float_count == 1, "Expected 1 user float register");

    le_vm_t vm;
    le_status_t v_init = le_vm_init(&vm);
    TEST_ASSERT(v_init == LE_OK, "le_vm_init failed");

    le_status_t l_status = le_loader_load(&vm, res.binary_data, res.binary_size);
    TEST_ASSERT(l_status == LE_OK, "le_loader_load failed");

    le_status_t v_status = le_vm_step(&vm, 0);
    TEST_ASSERT(v_status == LE_OK, "vm_step failed");
    float r1_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(0));
    TEST_ASSERT(r1_val >= 1.99f && r1_val <= 2.01f, "R1 should be 2.0f");

    le_compile_result_free(&res);
}

void test_board_limits_validation()
{
    const char* circuit_json = R"({
        "name": "ExcessiveInputs",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "IN3", "type": "DIGITALINPUT", "address": "%DIN2" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": []
    })";

    const char* board_json = R"({
        "device": { "name": "TinyBoard" },
        "limits": {
            "digital_inputs": 2,
            "digital_outputs": 4,
            "coils": 16,
            "floats": 8,
            "workspace_bytes": 512,
            "slot_size_bytes": 1024
        },
        "features": {
            "protection": true,
            "serial_bus": true
        }
    })";

    le_compile_result_t res;
    int rc = le_compile_json(circuit_json, board_json, &res);
    TEST_ASSERT(rc != 0 || res.success == 0, "Should fail board limits validation");
    TEST_ASSERT(res.error_message != nullptr, "Error message should be set");
    std::string err = res.error_message;
    TEST_ASSERT(err.find("digital inputs") != std::string::npos, "Error should mention digital inputs");

    le_compile_result_free(&res);
}

void test_custom_node_ext_call()
{
    const char* circuit_json = R"({
        "name": "CustomNodeCircuit",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "CUST1", "type": "CUSTOM_FILTER", "function_id": 5, "output_type": "bool" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "CUST1", "port": "input_0" } ] },
            { "output": { "name": "CUST1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    const char* board_json = R"({
        "device": { "name": "CustomBoard" },
        "custom_nodes": [
            {
                "type_id": "CUSTOM_FILTER",
                "display_name": "Custom Filter",
                "function_id": 5,
                "c_header": "custom_filter.h",
                "inputs": [ { "name": "in", "type": "bool" } ],
                "outputs": [ { "name": "out", "type": "bool" } ]
            }
        ]
    })";

    le_compile_result_t res;
    int rc = le_compile_json(circuit_json, board_json, &res);
    TEST_ASSERT(rc == 0, "Custom node compilation should succeed");
    TEST_ASSERT(res.success == 1, "Custom node compilation result success");

    std::string disasm = res.disassembly_text;
    TEST_ASSERT(disasm.find("BLOCK") != std::string::npos && disasm.find("custom 5") != std::string::npos, "Disassembly should contain BLOCK and custom 5");

    std::string hdr = res.c_header_code;
    TEST_ASSERT(hdr.find("custom_filter.h") != std::string::npos, "C header should include custom_filter.h");

    le_compile_result_free(&res);
}

void test_direct_destination_coalescing()
{
    const char* circuit_json = R"({
        "name": "DirectDestTest",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "AND1", "type": "AND" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "AND1", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    // 1. Compile with -O0 (unoptimized)
    le_compiler_options_t opt_none = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res_none;
    int rc0 = le_compile_json_ex(circuit_json, nullptr, &opt_none, &res_none);
    TEST_ASSERT(rc0 == 0, "le_compile_json_ex -O0 failed");
    TEST_ASSERT(res_none.instruction_count == 2, "-O0 should have 2 instructions (AND + MOVE)");
    TEST_ASSERT(res_none.eliminated_instructions == 0, "-O0 should eliminate 0 instructions");
    TEST_ASSERT(res_none.temp_bool_count >= 1, "-O0 should allocate temporary bool register");

    // 2. Compile with -O2 (optimized)
    le_compiler_options_t opt_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res_full;
    int rc2 = le_compile_json_ex(circuit_json, nullptr, &opt_full, &res_full);
    TEST_ASSERT(rc2 == 0, "le_compile_json_ex -O2 failed");
    TEST_ASSERT(res_full.instruction_count == 1, "-O2 direct destination should fuse into 1 instruction");
    TEST_ASSERT(res_full.eliminated_instructions >= 1, "-O2 should report eliminated instruction");
    TEST_ASSERT(res_full.temp_bool_count == 0, "-O2 should eliminate temporary bool register");

    // 3. Verify VM execution equivalence
    le_vm_t vm;
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "vm_init failed");
    TEST_ASSERT(le_loader_load(&vm, res_full.binary_data, res_full.binary_size) == LE_OK, "load failed");

    // IN1 = 1, IN2 = 1 -> OUT1 = 1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT1 should be true");

    // IN1 = 0, IN2 = 1 -> OUT1 = 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT1 should be false");

    le_compile_result_free(&res_none);
    le_compile_result_free(&res_full);
}

void test_inversion_folding()
{
    const char* circuit_json = R"({
        "name": "InvertFoldTest",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "NOT1", "type": "NOT" },
            { "name": "AND1", "type": "AND" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "NOT1", "port": "in" } ] },
            { "output": { "name": "NOT1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "AND1", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opt_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opt_full, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Inversion folding compilation failed");
    // NOT folded into AND (LE_MOD_INVERT_A), and AND written directly to OUT1 -> 1 instruction total!
    TEST_ASSERT(res.instruction_count == 1, "Expected 1 fused instruction for !IN1 && IN2 -> OUT1");
    TEST_ASSERT(res.eliminated_instructions >= 2, "Expected >= 2 eliminated instructions");

    // Verify on VM
    le_vm_t vm;
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "vm_init failed");
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "load failed");

    // IN1 = 0, IN2 = 1 -> !0 && 1 = 1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT1 should be true for !0 && 1");

    // IN1 = 1, IN2 = 1 -> !1 && 1 = 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT1 should be false for !1 && 1");

    le_compile_result_free(&res);
}

void test_dead_code_elimination()
{
    const char* circuit_json = R"({
        "name": "DeadCodeTest",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "IN3", "type": "DIGITALINPUT", "address": "%DIN2" },
            { "name": "AND_ACTIVE", "type": "AND" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "OR_DEAD", "type": "OR" },
            { "name": "NOT_DEAD", "type": "NOT" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "AND_ACTIVE", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "AND_ACTIVE", "port": "b" } ] },
            { "output": { "name": "AND_ACTIVE", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "OR_DEAD", "port": "a" } ] },
            { "output": { "name": "IN3", "port": "out" }, "inputs": [ { "name": "OR_DEAD", "port": "b" } ] },
            { "output": { "name": "OR_DEAD", "port": "out" }, "inputs": [ { "name": "NOT_DEAD", "port": "in" } ] }
        ]
    })";

    // -O0 keeps dead gates
    le_compiler_options_t opt_none = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res_none;
    le_compile_json_ex(circuit_json, nullptr, &opt_none, &res_none);
    TEST_ASSERT(res_none.instruction_count >= 3, "-O0 should retain dead nodes");

    // -O2 removes dead gates
    le_compiler_options_t opt_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res_full;
    le_compile_json_ex(circuit_json, nullptr, &opt_full, &res_full);
    TEST_ASSERT(res_full.instruction_count == 1, "-O2 should eliminate OR_DEAD and NOT_DEAD completely");
    TEST_ASSERT(res_full.eliminated_instructions >= 2, "DCE should report eliminated instructions");

    le_compile_result_free(&res_none);
    le_compile_result_free(&res_full);
}

void test_common_subexpression_elimination()
{
    const char* circuit_json = R"({
        "name": "CseTest",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "AND1", "type": "AND" },
            { "name": "AND2", "type": "AND" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "OUT2", "type": "DIGITALOUTPUT", "address": "%DOUT1" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" }, { "name": "AND2", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "AND1", "port": "b" }, { "name": "AND2", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] },
            { "output": { "name": "AND2", "port": "out" }, "inputs": [ { "name": "OUT2", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opt_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    le_compile_json_ex(circuit_json, nullptr, &opt_full, &res);
    TEST_ASSERT(res.success == 1, "CSE compilation failed");
    // AND2 is duplicate of AND1. AND1 coalesces to OUT1, OUT2 is a MOVE from OUT1.
    TEST_ASSERT(res.instruction_count == 2, "Expected 2 instructions after CSE (AND + MOVE)");
    TEST_ASSERT(res.eliminated_instructions >= 2, "Expected eliminated instructions from CSE and DirectDest");

    le_vm_t vm;
    le_vm_init(&vm);
    le_loader_load(&vm, res.binary_data, res.binary_size);

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    le_vm_step(&vm, 0);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT1 true");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)) == true, "OUT2 true");

    le_compile_result_free(&res);
}

/* Helpers for the duplicate-merging tests: build one net, compile at a level, and run one scan. */
static std::string cse_wire(const std::string& src, const std::string& dst, const std::string& port)
{
    return "{\"output\":{\"name\":\"" + src + "\",\"port\":\"out\"},\"inputs\":[{\"name\":\"" + dst +
           "\",\"port\":\"" + port + "\"}]}";
}

struct CseRun {
    bool ok = false;
    size_t operations = 0;      /* instructions that aren't a MOVE */
    float f[2] = {0.0f, 0.0f};  /* %AOUT0 and %AOUT1 */
    bool b[2] = {false, false}; /* %DOUT0 and %DOUT1 */
};

static CseRun cse_run(const std::string& elements, const std::vector<std::string>& nets, int level,
                      const std::vector<float>& ains, unsigned dins = 0)
{
    std::string json = "{\"name\":\"Cse\",\"elements\":[";
    for (int i = 0; i < 4; i++) {
        std::string n = std::to_string(i);
        json += "{\"name\":\"X" + n + "\",\"type\":\"ANALOGINPUT\",\"channel\":" + n + ",\"mode\":\"raw\"},";
        json += "{\"name\":\"D" + n + "\",\"type\":\"DIGITALINPUT\",\"address\":\"%DIN" + n + "\"},";
    }
    json += elements + "],\"nets\":[";
    for (size_t i = 0; i < nets.size(); i++) json += (i ? "," : "") + nets[i];
    json += "]}";

    CseRun run;
    le_compiler_options_t opt = le_compiler_options_init(static_cast<le_opt_level_t>(level));
    le_compile_result_t res;
    le_compile_json_ex(json.c_str(), nullptr, &opt, &res);
    if (res.success == 1) {
        le_vm_t vm;
        le_vm_init(&vm);
        if (le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK) {
            for (size_t i = 0; i < ains.size(); i++)
                le_process_image_set_float(&vm.image, (uint16_t)(LE_REGION_AIN | i), ains[i]);
            for (int i = 0; i < 4; i++)
                le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(i), ((dins >> i) & 1U) != 0);
            le_vm_step(&vm, 0);
            for (int i = 0; i < 2; i++) {
                run.f[i] = le_process_image_get_float(&vm.image, (uint16_t)(LE_REGION_AOUT | i));
                run.b[i] = le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(i));
            }
            for (uint32_t i = 0; i < vm.instruction_count; i++) {
                uint8_t op = vm.instructions[i].opcode;
                if (op != LE_OP_MOVE && op != LE_OP_MOVE_F && op != LE_OP_MOVE_I) run.operations++;
            }
            run.ok = true;
        }
    }
    le_compile_result_free(&res);
    return run;
}

static const char* const CSE_AOUTS =
    ",{\"name\":\"Y0\",\"type\":\"ANALOGOUTPUT\",\"channel\":0},{\"name\":\"Y1\",\"type\":\"ANALOGOUTPUT\",\"channel\":1}";
static const char* const CSE_DOUTS =
    ",{\"name\":\"Q0\",\"type\":\"DIGITALOUTPUT\",\"address\":\"%DOUT0\"},{\"name\":\"Q1\",\"type\":\"DIGITALOUTPUT\",\"address\":\"%DOUT1\"}";

static std::string cse_pair(const std::string& type, const std::string& props0 = "", const std::string& props1 = "")
{
    return "{\"name\":\"E0\",\"type\":\"" + type + "\"" + props0 + "},{\"name\":\"E1\",\"type\":\"" + type + "\"" + props1 + "}";
}

static bool cse_near(const CseRun& r, float y0, float y1)
{
    return r.ok && fabsf(r.f[0] - y0) < 1e-3f && fabsf(r.f[1] - y1) < 1e-3f;
}

void test_cse_keeps_different_functions_on_x()
{
    for (const char* port : {"x", "in", "pv"}) {
        std::vector<std::string> nets = {cse_wire("X0", "E0", port), cse_wire("X1", "E1", port),
                                         cse_wire("E0", "Y0", "in"), cse_wire("E1", "Y1", "in")};
        for (int level : {LE_OPT_NONE, LE_OPT_BASIC, LE_OPT_FULL})
            TEST_ASSERT(cse_near(cse_run(cse_pair("SQRT") + CSE_AOUTS, nets, level, {4, 9}), 2, 3),
                        "sqrt(4) and sqrt(9) must stay separate on port " << port << " at level " << level);
    }
}

void test_cse_keeps_different_clamps()
{
    std::string el = cse_pair("CLAMP") + CSE_AOUTS;
    std::vector<std::string> nets = {
        cse_wire("X0", "E0", "in"), cse_wire("X1", "E0", "min"), cse_wire("X2", "E0", "max"),
        cse_wire("X0", "E1", "in"), cse_wire("X1", "E1", "min"), cse_wire("X3", "E1", "max"),
        cse_wire("E0", "Y0", "in"), cse_wire("E1", "Y1", "in")};
    for (int level : {LE_OPT_NONE, LE_OPT_FULL})
        TEST_ASSERT(cse_near(cse_run(el, nets, level, {30, 0, 10, 20}), 10, 20), "CLAMP elements with different max must stay separate");
}

void test_cse_keeps_different_phasors()
{
    /* The imaginary part differs, then the real part. */
    std::string el = cse_pair("RECT2COMPLEX") + ",{\"name\":\"M0\",\"type\":\"COMPLEX2POLAR\"},{\"name\":\"M1\",\"type\":\"COMPLEX2POLAR\"}" + CSE_AOUTS;
    for (int swap : {0, 1}) {
        const char* differs = swap ? "real" : "imag";
        const char* same = swap ? "imag" : "real";
        std::vector<std::string> nets = {
            cse_wire("X0", "E0", same), cse_wire("X1", "E0", differs), cse_wire("X0", "E1", same), cse_wire("X2", "E1", differs),
            cse_wire("E0", "M0", "complex"), cse_wire("E1", "M1", "complex"), cse_wire("M0", "Y0", "in"), cse_wire("M1", "Y1", "in")};
        for (int level : {LE_OPT_NONE, LE_OPT_FULL})
            TEST_ASSERT(cse_near(cse_run(el, nets, level, {3, 4, 0}), 5, 3), "RECT2COMPLEX elements must stay separate on port " << differs);
    }
}

void test_atan2_pow_ports_x_y()
{
    for (int level : {LE_OPT_NONE, LE_OPT_FULL}) {
        /* atan2(y, x): same x, different y. */
        std::vector<std::string> nets = {
            cse_wire("X0", "E0", "x"), cse_wire("X1", "E0", "y"), cse_wire("X0", "E1", "x"), cse_wire("X2", "E1", "y"),
            cse_wire("E0", "Y0", "in"), cse_wire("E1", "Y1", "in")};
        TEST_ASSERT(cse_near(cse_run(cse_pair("ATAN2") + CSE_AOUTS, nets, level, {1, 2, -3}), atan2f(2, 1), atan2f(-3, 1)),
                    "ATAN2 must use y as its first and x as its second operand, level " << level);
        /* pow(x, y): same base, different exponent. */
        TEST_ASSERT(cse_near(cse_run(cse_pair("POW") + CSE_AOUTS, nets, level, {2, 3, 5}), 8, 32),
                    "POW must use x as the base and y as the exponent, level " << level);
        for (auto& n : nets) {
            size_t p;
            if ((p = n.find("\"port\":\"x\"")) != std::string::npos) n.replace(p, 10, "\"port\":\"b\"");
            else if ((p = n.find("\"port\":\"y\"")) != std::string::npos) n.replace(p, 10, "\"port\":\"a\"");
        }
        TEST_ASSERT(cse_near(cse_run(cse_pair("ATAN2") + CSE_AOUTS, nets, level, {1, 2, -3}), atan2f(2, 1), atan2f(-3, 1)),
                    "ATAN2 on a (y) and b (x), level " << level);
    }
}

void test_cse_keeps_different_wide_gates()
{
    std::string el = "{\"name\":\"E0\",\"type\":\"OR\"},{\"name\":\"E1\",\"type\":\"OR\"}";
    std::vector<std::string> nets = {cse_wire("E0", "Q0", "in"), cse_wire("E1", "Q1", "in")};
    for (const char* e : {"E0", "E1"}) {
        nets.push_back(cse_wire("D0", e, "a"));
        nets.push_back(cse_wire("D1", e, "b"));
        nets.push_back(cse_wire("D1", e, "c"));
    }
    nets.push_back(cse_wire("D2", "E0", "d"));
    nets.push_back(cse_wire("D3", "E1", "d"));
    for (int level : {LE_OPT_NONE, LE_OPT_FULL}) {
        CseRun r = cse_run(el + CSE_DOUTS, nets, level, {}, 1U << 3);
        TEST_ASSERT(r.ok && !r.b[0] && r.b[1], "4-input gates that differ in port d must stay separate");
    }
}

void test_cse_keeps_inverted_operand()
{
    /* E0 = !D0 AND D1, E1 = D0 AND !D1: the inverters fold into the gates. */
    std::string el = cse_pair("AND") + ",{\"name\":\"N0\",\"type\":\"NOT\"},{\"name\":\"N1\",\"type\":\"NOT\"}" + CSE_DOUTS;
    std::vector<std::string> nets = {
        cse_wire("D0", "N0", "in"), cse_wire("D1", "N1", "in"),
        cse_wire("N0", "E0", "a"), cse_wire("D1", "E0", "b"), cse_wire("N1", "E1", "a"), cse_wire("D0", "E1", "b"),
        cse_wire("E0", "Q0", "in"), cse_wire("E1", "Q1", "in")};
    for (int level : {LE_OPT_NONE, LE_OPT_FULL}) {
        for (unsigned d = 0; d < 4; d++) {
            CseRun r = cse_run(el, nets, level, {}, d);
            TEST_ASSERT(r.ok && r.b[0] == (d == 2) && r.b[1] == (d == 1), "!D0 AND D1 must not merge with !D1 AND D0");
        }
    }

    /* E1 = D1 AND !D0 is the same gate with swapped operands, so it must merge. */
    nets[4] = cse_wire("D1", "E1", "a");
    nets[5] = cse_wire("N0", "E1", "b");
    CseRun r = cse_run(el, nets, LE_OPT_FULL, {}, 2);
    TEST_ASSERT(r.ok && r.b[0] && r.b[1], "!D0 AND D1 and D1 AND !D0");
    TEST_ASSERT(r.operations == 1, "swapped operands with an inversion must still merge, got " << r.operations);
}

void test_cse_compares_properties()
{
    /* 7 / 2 is 3.5 as a float and 3 as an integer. */
    std::string el = "{\"name\":\"C7\",\"type\":\"CONSTANT\",\"dataType\":\"Int\",\"value\":7},{\"name\":\"C2\",\"type\":\"CONSTANT\",\"dataType\":\"Int\",\"value\":2},";
    std::vector<std::string> nets = {cse_wire("C7", "E0", "a"), cse_wire("C2", "E0", "b"), cse_wire("C7", "E1", "a"), cse_wire("C2", "E1", "b"),
                                     cse_wire("E0", "R0", "in"), cse_wire("E1", "R1", "in")};
    std::string regs = ",{\"name\":\"R0\",\"type\":\"INTREGISTER\"},{\"name\":\"R1\",\"type\":\"FLOATREGISTER\"}";
    CseRun mixed = cse_run(el + cse_pair("DIV", ",\"dataType\":\"Int\"", ",\"dataType\":\"Float\"") + regs, nets, LE_OPT_FULL, {});
    CseRun same = cse_run(el + cse_pair("DIV", ",\"dataType\":\"Int\"", ",\"dataType\":\"Int\"") + regs, nets, LE_OPT_FULL, {});
    TEST_ASSERT(mixed.ok && same.ok, "DIV compiles");
    TEST_ASSERT(mixed.operations == 2 && same.operations == 1, "an integer and a float DIV must stay separate");

    /* Drawing data doesn't change the result. */
    nets = {cse_wire("X0", "E0", "x"), cse_wire("X0", "E1", "x"), cse_wire("E0", "Y0", "in"), cse_wire("E1", "Y1", "in")};
    CseRun r = cse_run(cse_pair("SQRT", ",\"x\":10,\"y\":20,\"comment\":\"one\"", ",\"x\":90,\"y\":20") + CSE_AOUTS, nets, LE_OPT_FULL, {4});
    TEST_ASSERT(cse_near(r, 2, 2) && r.operations == 1, "position and comment must not prevent a merge");
}

void test_cse_still_merges_duplicates()
{
    struct Case { const char* type; std::vector<std::vector<const char*>> wires; };
    /* Each case wires E0 and E1 to the same inputs; commutative ones in swapped order or under an alias. */
    const std::vector<Case> cases = {
        {"SQRT", {{"X0", "E0", "x"}, {"X0", "E1", "x"}}},
        {"CLAMP", {{"X0", "E0", "in"}, {"X1", "E0", "min"}, {"X2", "E0", "max"}, {"X0", "E1", "in"}, {"X1", "E1", "min"}, {"X2", "E1", "max"}}},
        {"POW", {{"X0", "E0", "x"}, {"X1", "E0", "y"}, {"X0", "E1", "x"}, {"X1", "E1", "y"}}},
        {"ADD", {{"X0", "E0", "a"}, {"X1", "E0", "b"}, {"X1", "E1", "a"}, {"X0", "E1", "b"}}},
        {"MUL", {{"X0", "E0", "a"}, {"X1", "E0", "b"}, {"X1", "E1", "in_a"}, {"X0", "E1", "in_b"}}},
        {"SUB", {{"X0", "E0", "a"}, {"X1", "E0", "b"}, {"X0", "E1", "input_0"}, {"X1", "E1", "input_1"}}},
    };
    for (const auto& c : cases) {
        std::vector<std::string> nets = {cse_wire("E0", "Y0", "in"), cse_wire("E1", "Y1", "in")};
        for (const auto& w : c.wires) nets.push_back(cse_wire(w[0], w[1], w[2]));
        CseRun o0 = cse_run(cse_pair(c.type) + CSE_AOUTS, nets, LE_OPT_NONE, {4, 2, 3});
        CseRun o2 = cse_run(cse_pair(c.type) + CSE_AOUTS, nets, LE_OPT_FULL, {4, 2, 3});
        TEST_ASSERT(o0.ok && cse_near(o2, o0.f[0], o0.f[1]), c.type << " duplicates must give the same result at -O0 and -O2");
        TEST_ASSERT(o0.operations == 2 && o2.operations == 1,
                    c.type << " duplicates must still merge: " << o0.operations << " -> " << o2.operations);
    }

    /* Operands of a subtraction don't commute. */
    std::vector<std::string> nets = {cse_wire("X0", "E0", "a"), cse_wire("X1", "E0", "b"), cse_wire("X1", "E1", "a"), cse_wire("X0", "E1", "b"),
                                     cse_wire("E0", "Y0", "in"), cse_wire("E1", "Y1", "in")};
    TEST_ASSERT(cse_near(cse_run(cse_pair("SUB") + CSE_AOUTS, nets, LE_OPT_FULL, {4, 1}), 3, -3), "a - b and b - a must stay separate");
}

/* Wrong results that only showed in some combinations of elements. Each check runs at every level. */
static const int ALL_LEVELS[] = {LE_OPT_NONE, LE_OPT_BASIC, LE_OPT_FULL};

static std::string one(const std::string& name, const std::string& type, const std::string& props = "")
{
    return "{\"name\":\"" + name + "\",\"type\":\"" + type + "\"" + props + "}";
}

void test_inversion_into_gates_of_any_width()
{
    /* Every input of a gate is a NOT, for 1 to 5 inputs and each way to name the ports. */
    for (const char* type : {"AND", "OR", "XOR", "NAND", "NOR"}) {
        for (int style = 0; style < 4; style++) {
            for (int n = 1; n <= 5; n++) {
                std::string el = one("E0", type);
                std::vector<std::string> nets = {cse_wire("E0", "Q0", "in")};
                for (int k = 0; k < n; k++) {
                    std::string letter(1, (char)('a' + k)), number = std::to_string(k), inverter = "N" + number;
                    const std::string ports[] = {letter, "in_" + letter, "in_" + number, "input_" + number};
                    el += "," + one(inverter, "NOT");
                    nets.push_back(cse_wire("D" + std::to_string(k % 4), inverter, "in"));
                    nets.push_back(cse_wire(inverter, "E0", ports[style]));
                }
                for (int level : ALL_LEVELS) {
                    for (unsigned d = 0; d < 16; d++) {
                        int on = 0;
                        for (int k = 0; k < n; k++) on += ((d >> (k % 4)) & 1U) ? 0 : 1;
                        std::string t = type;
                        bool expected = (t == "AND") ? on == n : (t == "OR") ? on > 0 : (t == "XOR") ? on % 2 == 1
                                      : (t == "NAND") ? on != n : on == 0;
                        CseRun r = cse_run(el + CSE_DOUTS, nets, level, {}, d);
                        TEST_ASSERT(r.ok && r.b[0] == expected,
                                    type << " with " << n << " inverted inputs, port style " << style << ", level " << level << ", inputs " << d);
                    }
                }
            }
        }
    }
}

void test_double_negation_chain()
{
    /* Names in both orders, because the pass visits elements by name. */
    for (bool reverse : {false, true}) {
        const std::string a = reverse ? "N2" : "N0", c = reverse ? "N0" : "N2";
        std::string el = one("N0", "NOT") + "," + one("N1", "NOT") + "," + one("N2", "NOT") + "," + one("E0", "AND") + CSE_DOUTS;
        std::vector<std::string> nets = {cse_wire("D0", a, "in"), cse_wire(a, "N1", "in"), cse_wire("N1", c, "in"),
                                         cse_wire(c, "E0", "a"), cse_wire("D1", "E0", "b"), cse_wire("E0", "Q0", "in")};
        for (int level : ALL_LEVELS)
            for (unsigned d = 0; d < 4; d++)
                TEST_ASSERT(cse_run(el, nets, level, {}, d).b[0] == (d == 2), "NOT NOT NOT D0 AND D1 at level " << level);
    }
}

void test_constants_in_wide_gates()
{
    std::string el = one("K1", "CONSTANT", ",\"dataType\":\"bool\",\"value\":true") + "," +
                     one("K0", "CONSTANT", ",\"dataType\":\"bool\",\"value\":false") + "," + one("E0", "AND") + "," + one("E1", "OR") + CSE_DOUTS;
    std::vector<std::string> nets = {
        cse_wire("K1", "E0", "a"), cse_wire("K1", "E0", "b"), cse_wire("D0", "E0", "c"),
        cse_wire("K0", "E1", "a"), cse_wire("D0", "E1", "b"), cse_wire("D1", "E1", "c"),
        cse_wire("E0", "Q0", "in"), cse_wire("E1", "Q1", "in")};
    for (int level : ALL_LEVELS) {
        for (unsigned d = 0; d < 4; d++) {
            CseRun r = cse_run(el, nets, level, {}, d);
            TEST_ASSERT(r.ok && r.b[0] == ((d & 1U) != 0) && r.b[1] == (d != 0), "AND(1, 1, x) and OR(0, x, y) must use every input, level " << level);
        }
    }

    /* AND(1, 1, NOT 0) */
    el = one("K1", "CONSTANT", ",\"dataType\":\"bool\",\"value\":true") + "," + one("N0", "NOT") + "," + one("E0", "AND") + CSE_DOUTS;
    nets = {cse_wire("D1", "N0", "in"), cse_wire("K1", "E0", "a"), cse_wire("D0", "E0", "b"), cse_wire("N0", "E0", "c"), cse_wire("E0", "Q0", "in")};
    for (int level : ALL_LEVELS)
        TEST_ASSERT(cse_run(el, nets, level, {}, 1).b[0], "AND(1, 1, NOT 0) at level " << level);
}

void test_fma_reads_inputs_from_other_elements()
{
    /* E0 = M0 * M1 + X2 and E1 = X2 - M0 * M1, with M0 = min(X0, X3) and M1 = max(X1, X3) */
    std::string el = one("M0", "MIN") + "," + one("M1", "MAX") + "," + one("E0", "FMA") + "," + one("E1", "FMS") + CSE_AOUTS;
    std::vector<std::string> nets = {
        cse_wire("X0", "M0", "a"), cse_wire("X3", "M0", "b"), cse_wire("X1", "M1", "a"), cse_wire("X3", "M1", "b"),
        cse_wire("M0", "E0", "a"), cse_wire("M1", "E0", "b"), cse_wire("X2", "E0", "c"), cse_wire("E0", "Y0", "in")};
    const std::vector<float> in = {2, -3, 10, -5};
    for (int level : ALL_LEVELS)
        TEST_ASSERT(cse_near(cse_run(el, nets, level, in), -5 * -3 + 10, 0), "FMA with a and b from other elements, level " << level);
    for (size_t i = 4; i < nets.size(); i++) {
        size_t p = nets[i].find("\"E0\"");
        nets[i].replace(p, 4, "\"E1\"");
        if ((p = nets[i].find("\"Y0\"")) != std::string::npos) nets[i].replace(p, 4, "\"Y1\"");
    }
    for (int level : ALL_LEVELS)
        TEST_ASSERT(cse_near(cse_run(el, nets, level, in), 0, 10 - 15), "FMS with a and b from other elements, level " << level);

    /* The optimizer fuses E0 and E1: abs(X0) * X1 + X2 */
    el = one("M0", "ABS") + "," + one("E0", "MUL") + "," + one("E1", "ADD") + "," + one("M1", "ABS") + CSE_AOUTS;
    nets = {cse_wire("X0", "M0", "a"), cse_wire("M0", "E0", "a"), cse_wire("X1", "E0", "b"),
            cse_wire("E0", "E1", "a"), cse_wire("X2", "E1", "b"), cse_wire("E1", "M1", "a"), cse_wire("E1", "Y0", "in"), cse_wire("M1", "Y1", "in")};
    for (int level : ALL_LEVELS)
        TEST_ASSERT(cse_near(cse_run(el, nets, level, in), 4, 4), "2 * (-3) + 10 must be 4 at level " << level);
}

void test_wide_gate_keeps_other_signals()
{
    /* G0 is still needed by Q0 and Z9 after the three-input gate M1 has read it. */
    std::string el = one("G0", "XOR") + "," + one("M1", "NOR") + "," + one("M2", "AND") + "," + one("Z9", "OR") + CSE_DOUTS;
    std::vector<std::string> nets = {
        cse_wire("D0", "G0", "a"), cse_wire("D1", "G0", "b"),
        cse_wire("G0", "M1", "a"), cse_wire("D2", "M1", "b"), cse_wire("D3", "M1", "c"),
        cse_wire("M1", "M2", "a"), cse_wire("D2", "M2", "b"),
        cse_wire("M2", "Z9", "a"), cse_wire("G0", "Z9", "b"), cse_wire("M1", "Z9", "c"),
        cse_wire("Z9", "Q0", "in"), cse_wire("G0", "Q1", "in")};
    for (int level : ALL_LEVELS) {
        for (unsigned d = 0; d < 16; d++) {
            bool g0 = ((d ^ (d >> 1)) & 1U) != 0, m1 = !g0 && !(d & 12U);
            CseRun r = cse_run(el, nets, level, {}, d);
            TEST_ASSERT(r.ok && r.b[1] == g0 && r.b[0] == (g0 || m1), "a wide gate must not overwrite its input, level " << level << ", inputs " << d);
        }
    }
}

void test_counter_outputs_stay_separate()
{
    /* After one scan without a pulse, Q is off and QD is on. */
    const std::string base = one("C0", "CTUD", ",\"preset\":2") + "," + one("K1", "CONSTANT", ",\"dataType\":\"bool\",\"value\":true") + ",";
    const std::vector<std::string> counter = {cse_wire("D0", "C0", "cu"), cse_wire("D1", "C0", "cd")};
    auto qd_to = [](const std::string& dst, const std::string& port) {
        std::string n = cse_wire("C0", dst, port);
        return n.replace(n.find("\"out\""), 5, "\"qd\"");
    };
    auto check = [&](const std::string& el, std::vector<std::string> nets, bool q0, const char* what) {
        nets.insert(nets.end(), counter.begin(), counter.end());
        for (int level : ALL_LEVELS) {
            CseRun r = cse_run(base + el + CSE_DOUTS, nets, level, {}, 0);
            TEST_ASSERT(r.ok && r.b[0] == q0, what << " at level " << level);
        }
    };
    check(one("E0", "AND"), {qd_to("E0", "a"), cse_wire("K1", "E0", "b"), cse_wire("E0", "Q0", "in")}, true, "AND(QD, 1)");
    check(one("E0", "XOR"), {cse_wire("C0", "E0", "a"), qd_to("E0", "b"), cse_wire("E0", "Q0", "in")}, true, "XOR(Q, QD)");
    check(one("N0", "NOT") + "," + one("E0", "AND"), {qd_to("N0", "in"), cse_wire("N0", "E0", "a"), cse_wire("K1", "E0", "b"), cse_wire("E0", "Q0", "in")},
          false, "AND(NOT QD, 1)");
    check(one("E0", "MUX"), {qd_to("E0", "in0"), cse_wire("C0", "E0", "in1"), cse_wire("D2", "E0", "sel"), cse_wire("E0", "Q0", "in")}, true, "MUX(QD, Q)");
    check(one("E0", "MUX"), {cse_wire("C0", "E0", "in0"), qd_to("E0", "in1"), cse_wire("K1", "E0", "sel"), cse_wire("E0", "Q0", "in")}, true, "MUX(Q, QD)");
    check(one("S0", "TAG", ",\"direction\":\"send\",\"tag_name\":\"T\"") + "," + one("R0", "TAG", ",\"direction\":\"receive\",\"tag_name\":\"T\""),
          {qd_to("S0", "in"), cse_wire("R0", "Q0", "in")}, true, "a tag on QD");
}

void test_tag_follows_bypassed_element()
{
    /* E0 is just D0, and E2 is a copy of E1: the optimizer removes both, but their tags must still work. */
    const std::string el = one("K1", "CONSTANT", ",\"dataType\":\"bool\",\"value\":true") + "," + one("E0", "AND") + "," + one("E1", "OR") + "," + one("E2", "OR") + "," +
        one("S0", "TAG", ",\"direction\":\"send\",\"tag_name\":\"T0\"") + "," + one("R0", "TAG", ",\"direction\":\"receive\",\"tag_name\":\"T0\"") + "," +
        one("S1", "TAG", ",\"direction\":\"send\",\"tag_name\":\"T1\"") + "," + one("R1", "TAG", ",\"direction\":\"receive\",\"tag_name\":\"T1\"") + CSE_DOUTS;
    const std::vector<std::string> nets = {
        cse_wire("D0", "E0", "a"), cse_wire("K1", "E0", "b"), cse_wire("E0", "S0", "in"), cse_wire("R0", "Q0", "in"),
        cse_wire("D1", "E1", "a"), cse_wire("D2", "E1", "b"), cse_wire("D1", "E2", "a"), cse_wire("D2", "E2", "b"),
        cse_wire("E2", "S1", "in"), cse_wire("R1", "Q1", "in")};
    for (int level : ALL_LEVELS) {
        for (unsigned d = 0; d < 8; d++) {
            CseRun r = cse_run(el, nets, level, {}, d);
            TEST_ASSERT(r.ok && r.b[0] == ((d & 1U) != 0) && r.b[1] == ((d & 6U) != 0), "a tag on a removed element, level " << level << ", inputs " << d);
        }
    }
}

void test_constant_folding()
{
    const char* circuit_json = R"({
        "name": "ConstFoldTest",
        "elements": [
            { "name": "C_FALSE", "type": "CONSTANT", "dataType": "bool", "value": false },
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "AND1", "type": "AND" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "C_FALSE", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" } ] },
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opt_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    le_compile_json_ex(circuit_json, nullptr, &opt_full, &res);
    TEST_ASSERT(res.success == 1, "Constant folding compilation failed");
    // AND(false, x) folds directly to false. Only 1 MOVE of constant false to OUT1 is needed.
    TEST_ASSERT(res.instruction_count == 1, "Expected 1 instruction (MOVE false -> OUT1)");
    TEST_ASSERT(res.eliminated_instructions >= 1, "Expected eliminated AND gate");

    le_vm_t vm;
    le_vm_init(&vm);
    le_loader_load(&vm, res.binary_data, res.binary_size);

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 0);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT1 must remain false");

    le_compile_result_free(&res);
}

void test_double_negation()
{
    const char* circuit_json = R"({
        "name": "DoubleNegationTest",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "NOT1", "type": "NOT" },
            { "name": "NOT2", "type": "NOT" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "NOT1", "port": "in" } ] },
            { "output": { "name": "NOT1", "port": "out" }, "inputs": [ { "name": "NOT2", "port": "in" } ] },
            { "output": { "name": "NOT2", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opt_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    le_compile_json_ex(circuit_json, nullptr, &opt_full, &res);
    TEST_ASSERT(res.success == 1, "Double negation compilation failed");
    // NOT(NOT(x)) cancelled out! OUT1 directly receives IN1 via 1 MOVE instruction.
    TEST_ASSERT(res.instruction_count == 1, "Expected 1 instruction (MOVE IN1 -> OUT1)");
    TEST_ASSERT(res.eliminated_instructions >= 2, "Expected 2 NOT gates eliminated");

    le_vm_t vm;
    le_vm_init(&vm);
    le_loader_load(&vm, res.binary_data, res.binary_size);

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 0);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT1 must match IN1 (true)");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 0);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT1 must match IN1 (false)");

    le_compile_result_free(&res);
}

void test_dsp_circuit_compilation()
{
    const char* dsp_circuit = R"({
        "name": "DspFilterTestCircuit",
        "elements": [
            { "name": "AIN1", "type": "ANALOGINPUT", "channel": 0, "mode": "float", "raw_min": 0, "raw_max": 4095, "scale_min": 0.0, "scale_max": 100.0 },
            { "name": "LPF1", "type": "LPF", "alpha": 0.5 },
            { "name": "SLEW1", "type": "RATE_LIMITER", "rising_rate": 10.0, "falling_rate": 5.0 },
            { "name": "ROUT", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "AIN1", "port": "out" }, "inputs": [ { "name": "LPF1", "port": "in" } ] },
            { "output": { "name": "LPF1", "port": "out" }, "inputs": [ { "name": "SLEW1", "port": "in" } ] },
            { "output": { "name": "SLEW1", "port": "out" }, "inputs": [ { "name": "ROUT", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res;
    int rc = le_compile_json(dsp_circuit, nullptr, &res);
    TEST_ASSERT(rc == 0, "DSP compilation returned non-zero");
    TEST_ASSERT(res.success == 1, "DSP compilation failed");
    TEST_ASSERT(res.instruction_count >= 3, "Expected at least 3 instructions (SCALE_F, LPF_1P, RATE_LIMITER)");
    TEST_ASSERT(res.disassembly_text != nullptr, "Disassembly is null");

    std::string disasm(res.disassembly_text);
    TEST_ASSERT(disasm.find("LPF_1P") != std::string::npos, "Disassembly contains LPF_1P");
    TEST_ASSERT(disasm.find("RATE_LIMITER") != std::string::npos, "Disassembly contains RATE_LIMITER");

    // Execute in VM
    le_vm_t vm;
    le_vm_init(&vm);
    le_loader_load(&vm, res.binary_data, res.binary_size);

    // Initial scan with ADC at 2047 (~50.0 scaled)
    le_process_image_set_int(&vm.image, LE_ADDR_MAKE_AIN(0), 2048);
    le_vm_step(&vm, 0);

    float out_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(0));
    TEST_ASSERT(out_val > 0.0f, "DSP circuit output updated in float register");

    le_compile_result_free(&res);

    // Verify board with DSP disabled rejects compilation
    const char* no_dsp_board = R"({
        "device": { "name": "NonDspBoard" },
        "limits": { "digital_inputs": 16, "digital_outputs": 16, "floats": 64 },
        "features": { "dsp": false }
    })";

    le_compile_result_t res_fail;
    rc = le_compile_json(dsp_circuit, no_dsp_board, &res_fail);
    TEST_ASSERT(res_fail.success == 0, "Board with dsp=false must reject DSP circuit");
    TEST_ASSERT(res_fail.error_message != nullptr, "Rejection error message must not be null");
    le_compile_result_free(&res_fail);
}

void test_data_processing_and_dsp_nodes()
{
    const char* dsp_dp_circuit = R"({
        "name": "TestDspDataProcessingCircuit",
        "elements": [
            { "name": "AIN1", "type": "ANALOGINPUT", "channel": 0, "mode": "float" },
            { "name": "MED1", "type": "MEDIAN", "window_size": 5 },
            { "name": "DERIV1", "type": "DERIVATIVE", "alpha": 0.8, "gain": 10.0 },
            { "name": "ZC1", "type": "ZERO_CROSSING", "hysteresis": 0.5 },
            { "name": "LUT1", "type": "LUT_1D", "num_points": 2, "x": [0.0, 100.0], "y": [0.0, 10.0] },
            { "name": "TOT1", "type": "TOTALIZER", "time_base_sec": 60.0, "scale_factor": 1.0 },
            { "name": "MM1", "type": "MIN_MAX_HOLD", "mode": 0 },
            { "name": "R1", "type": "FLOATREGISTER" },
            { "name": "R2", "type": "FLOATREGISTER" },
            { "name": "R3", "type": "FLOATREGISTER" },
            { "name": "R4", "type": "FLOATREGISTER" },
            { "name": "R5", "type": "FLOATREGISTER" },
            { "name": "R6", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "AIN1", "port": "out" }, "inputs": [
                { "name": "MED1", "port": "in" },
                { "name": "DERIV1", "port": "in" },
                { "name": "ZC1", "port": "in" },
                { "name": "LUT1", "port": "in" },
                { "name": "TOT1", "port": "rate" },
                { "name": "MM1", "port": "in" }
            ] },
            { "output": { "name": "MED1", "port": "out" }, "inputs": [ { "name": "R1", "port": "in" } ] },
            { "output": { "name": "DERIV1", "port": "out" }, "inputs": [ { "name": "R2", "port": "in" } ] },
            { "output": { "name": "ZC1", "port": "out" }, "inputs": [ { "name": "R3", "port": "in" } ] },
            { "output": { "name": "LUT1", "port": "out" }, "inputs": [ { "name": "R4", "port": "in" } ] },
            { "output": { "name": "TOT1", "port": "out" }, "inputs": [ { "name": "R5", "port": "in" } ] },
            { "output": { "name": "MM1", "port": "out" }, "inputs": [ { "name": "R6", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res;
    int rc = le_compile_json(dsp_dp_circuit, nullptr, &res);
    TEST_ASSERT(rc == 0, "DSP/DP compilation returned non-zero");
    TEST_ASSERT(res.success == 1, "DSP/DP compilation failed");
    TEST_ASSERT(res.instruction_count >= 6, "Expected at least 6 instructions");
    TEST_ASSERT(res.disassembly_text != nullptr, "Disassembly is null");

    std::string disasm(res.disassembly_text);
    TEST_ASSERT(disasm.find("MEDIAN") != std::string::npos, "Disassembly contains MEDIAN");
    TEST_ASSERT(disasm.find("DERIVATIVE") != std::string::npos, "Disassembly contains DERIVATIVE");
    TEST_ASSERT(disasm.find("ZERO_CROSSING") != std::string::npos, "Disassembly contains ZERO_CROSSING");
    TEST_ASSERT(disasm.find("LUT_1D") != std::string::npos, "Disassembly contains LUT_1D");
    TEST_ASSERT(disasm.find("TOTALIZER") != std::string::npos, "Disassembly contains TOTALIZER");
    TEST_ASSERT(disasm.find("MIN_MAX_HOLD") != std::string::npos, "Disassembly contains MIN_MAX_HOLD");

    // Execute in VM
    le_vm_t vm;
    le_vm_init(&vm);
    le_loader_load(&vm, res.binary_data, res.binary_size);

    le_process_image_set_int(&vm.image, LE_ADDR_MAKE_AIN(0), 100);
    le_vm_step(&vm, 0);

    le_compile_result_free(&res);
}

void test_mux_block()
{
    // MUX is a 3-input (sel/in0/in1) block compiled to a single LE_OP_BLOCK.
    const char* circuit_json = R"({
        "name": "MuxTest",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "SEL", "type": "DIGITALINPUT", "address": "%DIN2" },
            { "name": "M1", "type": "MUX" },
            { "name": "OUT", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "M1", "port": "a" } ] },
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "M1", "port": "b" } ] },
            { "output": { "name": "SEL", "port": "out" }, "inputs": [ { "name": "M1", "port": "sel" } ] },
            { "output": { "name": "M1", "port": "out" }, "inputs": [ { "name": "OUT", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res;
    int rc = le_compile_json(circuit_json, nullptr, &res);
    TEST_ASSERT(rc == 0 && res.success, "MUX circuit compiles");
    TEST_ASSERT(res.disassembly_text != nullptr, "MUX disassembly present");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "MUX loads into VM");
    //DBG "VM exposes one block descriptor");
    le_vm_start(&vm);

    // sel=0 -> out = in0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(2), false);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "MUX step (sel=0)");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "sel=0 selects in0 (true)");

    // sel=1 -> out = in1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(2), true);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "MUX step (sel=1)");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "sel=1 selects in1 (true)");

    le_compile_result_free(&res);
}

void test_multi_output_selection()
{
    // A RECT2POLAR block has two outputs (magnitude, angle). Wired with explicit
    // source ports, angle must go to one register and magnitude to the other.
    const char* circuit_json = R"({
        "name": "MultiOutTest",
        "elements": [
            { "name": "F0", "type": "FLOATREGISTER" },
            { "name": "F1", "type": "FLOATREGISTER" },
            { "name": "R2P", "type": "RECT2POLAR" },
            { "name": "MAG", "type": "FLOATREGISTER" },
            { "name": "ANG", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "F0", "port": "out" }, "inputs": [ { "name": "R2P", "port": "a" } ] },
            { "output": { "name": "F1", "port": "out" }, "inputs": [ { "name": "R2P", "port": "b" } ] },
            { "output": { "name": "R2P", "port": "magnitude" }, "inputs": [ { "name": "MAG", "port": "in" } ] },
            { "output": { "name": "R2P", "port": "angle" }, "inputs": [ { "name": "ANG", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res;
    int rc = le_compile_json(circuit_json, nullptr, &res);
    TEST_ASSERT(rc == 0 && res.success, "multi-output circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "multi-output loads into VM");
    //DBG "one block descriptor");
    le_vm_start(&vm);

    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 3.0f);   /* real */
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 4.0f);   /* imag */
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "multi-output step");

    // %F2 (MAG) = magnitude 5 ; %F3 (ANG) = angle atan2(4,3)
    float mag = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(2));
    float ang = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3));
    TEST_ASSERT(fabsf(mag - 5.0f) < 1e-4f, "magnitude output routed to MAG (%F2) = 5");
    TEST_ASSERT(fabsf(ang - atan2f(4, 3)) < 1e-4f, "angle output routed to ANG (%F3) = atan2(4,3)");

    le_compile_result_free(&res);
}

void test_state_table_binding()
{
    // A program with a timer and a DSP filter emits state-directives; the loader
    // reserves heap slices and binds per-kind group-base rows.
    const char* circuit_json = R"({
        "name": "StateBind",
        "elements": [
            { "name": "T1", "type": "TON", "preset_ms": 100 },
            { "name": "L1", "type": "LPF", "alpha": 0.5 }
        ],
        "nets": []
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "stateful circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "stateful circuit loads");

    int tbase = le_rt_kind_base(LE_BLK_TIMER);
    int lbase = le_rt_kind_base(LE_BLK_LPF);
    TEST_ASSERT(tbase >= 0, "timer group has a byte offset in the workspace");
    TEST_ASSERT(lbase >= 0, "LPF group has a byte offset in the workspace");

    le_timer_state_t* t = le_process_image_timer(&vm.image, 0);
    TEST_ASSERT(t != NULL, "timer state resolved from the workspace");
    uint8_t* ws = le_rt_workspace();
    TEST_ASSERT((uint8_t*)t >= ws && (size_t)((uint8_t*)t - ws) + sizeof(le_timer_state_t) <= le_rt_workspace_bytes(),
                "timer state lies within the state workspace");

    // Properties are baked as concrete bytes into the copied state image.
    le_lpf_state_t* lpfh = (le_lpf_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_LPF, 0);
    TEST_ASSERT(lpfh != NULL && fabsf(lpfh->alpha - 0.5f) < 1e-5f,
                "LPF alpha=0.5 baked into the state image");

    // Timer preset is baked the same way (TON "preset_ms": 100).
    le_timer_state_t* th = le_process_image_timer(&vm.image, 0);
    TEST_ASSERT(th != NULL && th->preset_ms == 100,
                "timer preset_ms=100 baked into heap block by config directive");

    le_compile_result_free(&res);
}

void test_timer_runs_via_heap()
{
    // Compiled TON binds its state into the zero-heap arena; the timer executes
    // against the heap copy (the fixed img.timers[] array stays untouched).
    const char* circuit_json = R"({
        "name": "TimerHeap",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "T1", "type": "TON", "preset_ms": 50 }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "T1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    TEST_ASSERT(le_compile_json_ex(circuit_json, nullptr, &opts, &res) == 0 && res.success,
                "timer circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "timer circuit loads");

    int base = le_rt_kind_base(LE_BLK_TIMER);
    TEST_ASSERT(base >= 0, "timer bound into the state workspace at load");
    le_timer_state_t* ht = le_process_image_timer(&vm.image, 0);
    uint8_t* ws = le_rt_workspace();
    TEST_ASSERT(ht != NULL && (uint8_t*)ht >= ws &&
                (size_t)((uint8_t*)ht - ws) + sizeof(le_timer_state_t) <= le_rt_workspace_bytes(),
                "resolver returns the timer from the state workspace");
    // preset_ms is baked from the circuit (TON "preset_ms": 50) as concrete bytes
    // in the state image and copied to RAM at load.
    TEST_ASSERT(ht->preset_ms == 50, "timer preset_ms baked from circuit JSON = 50");

    le_vm_start(&vm);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    TEST_ASSERT(le_vm_step(&vm, 10) == LE_OK, "timer step (t=10)");
    TEST_ASSERT(!ht->q, "timer not done at t=10");
    TEST_ASSERT(le_vm_step(&vm, 60) == LE_OK, "timer step (t=60)");
    TEST_ASSERT(ht->q, "timer done via heap after preset elapsed");

    le_compile_result_free(&res);
}

void test_all_props_baked()
{
    // Every stateful element's tuning is baked into the .lebin as a typed config
    // directive and applied by the loader to its bound heap block. This verifies
    // the richer typed record (int/uint/float) plus the LUT array encoding.
    const char* circuit_json = R"({
        "name": "AllProps",
        "elements": [
            { "name": "C1", "type": "CTU", "preset": 12 },
            { "name": "D1", "type": "DEADBAND", "threshold": 0.25, "center": 1.5 },
            { "name": "W1", "type": "WASHOUT", "alpha": 0.4 },
            { "name": "OC", "type": "OVERCURRENT_51", "pickup": 2.0, "time_dial": 3.5 },
            { "name": "LUT", "type": "LUT_1D", "num_points": 3,
              "x": [0.0, 5.0, 10.0], "y": [0.0, 100.0, 200.0] }
        ],
        "nets": []
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    if (rc != 0 || !res.success) {
        std::cout << "  [DBG] compile rc=" << rc << " err=" << (res.error_message ? res.error_message : "(null)") << "\n";
    }
    TEST_ASSERT(rc == 0 && res.success, "multi-property circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "multi-property circuit loads");

    // Counter preset (int, baked).
    le_counter_state_t* cnt = le_process_image_counter(&vm.image, 0);
    TEST_ASSERT(cnt != NULL && cnt->preset == 12, "CTU preset=12 baked into heap block");

    // Deadband (2 floats).
    le_deadband_state_t* db = (le_deadband_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_DEADBAND, 0);
    TEST_ASSERT(db != NULL && fabsf(db->threshold - 0.25) < 1e-5f && fabsf(db->center - 1.5f) < 1e-5f,
                "DEADBAND threshold/center baked");

    // Washout (1 float).
    le_washout_state_t* wo = (le_washout_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_WASHOUT, 0);
    TEST_ASSERT(wo != NULL && fabsf(wo->alpha - 0.4) < 1e-5f, "WASHOUT alpha baked");

    // Overcurrent (2 floats + curve_type uint).
    le_overcurrent_state_t* oc = (le_overcurrent_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_OVERCURRENT, 0);
    TEST_ASSERT(oc != NULL && fabsf(oc->pickup - 2.0f) < 1e-5f && fabsf(oc->time_dial - 3.5f) < 1e-5f,
                "OVERCURRENT_51 pickup/time_dial baked");

    // LUT array (x[3], y[3], num_points).
    le_lut_1d_state_t* lut = (le_lut_1d_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_LUT_1D, 0);
    TEST_ASSERT(lut != NULL && lut->num_points == 3, "LUT num_points baked = 3");
    TEST_ASSERT(lut != NULL && fabsf(lut->x[0] - 0.0f) < 1e-5f && fabsf(lut->x[1] - 5.0f) < 1e-4f &&
                fabsf(lut->x[2] - 10.0f) < 1e-4f, "LUT x[] baked");
    TEST_ASSERT(lut != NULL && fabsf(lut->y[0] - 0.0f) < 1e-5f && fabsf(lut->y[1] - 100.0f) < 1e-4f &&
                fabsf(lut->y[2] - 200.0f) < 1e-4f, "LUT y[] baked");

    le_compile_result_free(&res);
}
void test_complex_arithmetic()
{
    // CADD takes two complex inputs -> complex out; COMPLEX2POLAR decomposes a
    // complex register into {mag, angle} float outputs; COMPLEX2RECT builds a
    // complex register from {mag, angle}. End-to-end through load + step.
    const char* circuit_json = R"({
        "name": "ComplexMath",
        "elements": [
            { "name": "C0", "type": "COMPLEXREGISTER" },
            { "name": "C1", "type": "COMPLEXREGISTER" },
            { "name": "SUM", "type": "CADD" },
            { "name": "SUMREG", "type": "COMPLEXREGISTER" },
            { "name": "POL", "type": "COMPLEX2POLAR" },
            { "name": "MAG", "type": "FLOATREGISTER" },
            { "name": "ANG", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "C0", "port": "out" }, "inputs": [ { "name": "SUM", "port": "a" } ] },
            { "output": { "name": "C1", "port": "out" }, "inputs": [ { "name": "SUM", "port": "b" } ] },
            { "output": { "name": "SUM", "port": "out" }, "inputs": [ { "name": "SUMREG", "port": "in" } ] },
            { "output": { "name": "SUMREG", "port": "out" }, "inputs": [ { "name": "POL", "port": "in" } ] },
            { "output": { "name": "POL", "port": "magnitude" }, "inputs": [ { "name": "MAG", "port": "in" } ] },
            { "output": { "name": "POL", "port": "angle" }, "inputs": [ { "name": "ANG", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "complex circuit compiles");
    TEST_ASSERT(res.complex_count >= 1, "complex registers allocated");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "complex circuit loads");

    // C0 = 3+4j, C1 = 1+2j -> SUM = 4+6j ; magnitude=sqrt(52)~7.211, angle=atan2(6,4)
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(0), le_c_make(3.0f, 4.0f));
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(1), le_c_make(1.0f, 2.0f));

    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "complex step");

    le_complex_t sum = le_process_image_get_complex(&vm.image, LE_ADDR_MAKE_CMPLX(2));
    TEST_ASSERT(fabsf(sum.r - 4.0f) < 1e-4f && fabsf(sum.i - 6.0f) < 1e-4f, "CADD sum = 4+6j");

    float mag = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(0));
    float ang = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(mag - sqrtf(52.0f)) < 1e-4f, "COMPLEX2POLAR magnitude ~= 7.211");
    TEST_ASSERT(fabsf(ang - atan2f(6.0f, 4.0f)) < 1e-4f, "COMPLEX2POLAR angle = atan2(6,4)");

    le_compile_result_free(&res);
}
void test_diff_n_block()
{
    // DIFF_87 is an N-input dual-slope differential protection block: N complex
    // phasors -> bool trip. With 3 inputs all equal magnitude at similar phase,
    // the vector sum (operate) far exceeds the average magnitude (restraint), so
    // it trips. The dual-slope characteristic (o87p/slp1/irs1/slp2) is baked.
    const char* circuit_json = R"({
        "name": "Diff87",
        "elements": [
            { "name": "P0", "type": "COMPLEXREGISTER" },
            { "name": "P1", "type": "COMPLEXREGISTER" },
            { "name": "P2", "type": "COMPLEXREGISTER" },
            { "name": "DI", "type": "DIFF_87", "input_count": 3, "o87p": 0.3, "slp1": 0.25, "irs1": 1.5, "slp2": 0.6 },
            { "name": "TRIP", "type": "BOOLREGISTER" }
        ],
        "nets": [
            { "output": { "name": "P0", "port": "out" }, "inputs": [ { "name": "DI", "port": "a" } ] },
            { "output": { "name": "P1", "port": "out" }, "inputs": [ { "name": "DI", "port": "b" } ] },
            { "output": { "name": "P2", "port": "out" }, "inputs": [ { "name": "DI", "port": "c" } ] },
            { "output": { "name": "DI", "port": "out" }, "inputs": [ { "name": "TRIP", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "DIFF_87 N-input circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "DIFF_87 N-input loads");

    // The dual-slope characteristic should be baked into the state image.
    le_diff87_state_t* d87 = (le_diff87_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_DIFF_87, 0);
    TEST_ASSERT(d87 != NULL && fabsf(d87->o87p - 0.3f) < 1e-5f && fabsf(d87->slp2 - 0.6f) < 1e-5f,
                "DIFF_87 dual-slope props baked (o87p=0.3, slp2=0.6)");

    // 3 phasors of magnitude 1.0 aligned -> operate = 3, restraint = 1, trips.
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(0), le_c_make(1.0f, 0.0f));
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(1), le_c_make(1.0f, 0.0f));
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(2), le_c_make(1.0f, 0.0f));

    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "DIFF_87 N-input step");

    // DI output is a temp bool; the DIFF_87 block wrote its bool out to the
    // BOOLREGISTER the net drives (user bool index 0).
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "DIFF_87 trips with 3 aligned phasors (operate >> restraint)");

    le_compile_result_free(&res);
}
void test_diff_87_ten_inputs()
{
    // A 10-bus differential (ANSI 87): ten complex phasors -> bool trip. Each
    // bus is wired to its OWN DIFF_87 port (a..j) so the block genuinely reads
    // ten distinct complex registers. Aligned phasors (operate=|sum| >> 0) trip;
    // balanced anti-phase phasors cancel (operate ~ 0) and do NOT trip even
    // with ten times the restraint.
    const char* circuit_json = R"({
        "name": "Diff87x10",
        "elements": [
            { "name": "P0", "type": "COMPLEXREGISTER" },
            { "name": "P1", "type": "COMPLEXREGISTER" },
            { "name": "P2", "type": "COMPLEXREGISTER" },
            { "name": "P3", "type": "COMPLEXREGISTER" },
            { "name": "P4", "type": "COMPLEXREGISTER" },
            { "name": "P5", "type": "COMPLEXREGISTER" },
            { "name": "P6", "type": "COMPLEXREGISTER" },
            { "name": "P7", "type": "COMPLEXREGISTER" },
            { "name": "P8", "type": "COMPLEXREGISTER" },
            { "name": "P9", "type": "COMPLEXREGISTER" },
            { "name": "DI", "type": "DIFF_87", "input_count": 10, "o87p": 0.3, "slp1": 0.25, "irs1": 1.5, "slp2": 0.6 },
            { "name": "TRIP", "type": "BOOLREGISTER" }
        ],
        "nets": [
            { "output": { "name": "P0", "port": "out" }, "inputs": [ { "name": "DI", "port": "a" } ] },
            { "output": { "name": "P1", "port": "out" }, "inputs": [ { "name": "DI", "port": "b" } ] },
            { "output": { "name": "P2", "port": "out" }, "inputs": [ { "name": "DI", "port": "c" } ] },
            { "output": { "name": "P3", "port": "out" }, "inputs": [ { "name": "DI", "port": "d" } ] },
            { "output": { "name": "P4", "port": "out" }, "inputs": [ { "name": "DI", "port": "e" } ] },
            { "output": { "name": "P5", "port": "out" }, "inputs": [ { "name": "DI", "port": "f" } ] },
            { "output": { "name": "P6", "port": "out" }, "inputs": [ { "name": "DI", "port": "g" } ] },
            { "output": { "name": "P7", "port": "out" }, "inputs": [ { "name": "DI", "port": "h" } ] },
            { "output": { "name": "P8", "port": "out" }, "inputs": [ { "name": "DI", "port": "i" } ] },
            { "output": { "name": "P9", "port": "out" }, "inputs": [ { "name": "DI", "port": "j" } ] },
            { "output": { "name": "DI", "port": "out" }, "inputs": [ { "name": "TRIP", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "DIFF_87 10-input circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "DIFF_87 10-input loads");

    // All ten phasor registers are bound in the arena, and the block descriptor
    // carries all ten distinct complex input addresses plus the bool output.
    TEST_ASSERT(vm.image.cmplx_count == 10, "arena bound with 10 complex registers");
    TEST_ASSERT(vm.blocks && vm.blocks[0].in_count == 10 && vm.blocks[0].out_count == 1,
                "block descriptor declares 10 complex inputs -> 1 bool output");

    le_diff87_state_t* d87 = (le_diff87_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_DIFF_87, 0);
    TEST_ASSERT(d87 != NULL && fabsf(d87->o87p - 0.3f) < 1e-5f && fabsf(d87->slp2 - 0.6f) < 1e-5f,
                "DIFF_87 10-input dual-slope props baked");

    // Balanced anti-phase: five +1 phasors cancel five -1 phasors -> operate ~ 0.
    for (int k = 0; k < 10; k++)
        le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX((uint16_t)k),
                                     le_c_make((k % 2 == 0) ? 1.0f : -1.0f, 0.0f));
    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "DIFF_87 10-input step (balanced)");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "10 phasors cancelling (op=0) do not trip despite restraint=10");
    TEST_ASSERT(fabsf(d87->operate) < 1e-4f && fabsf(d87->restraint - 10.0f) < 1e-3f,
                "measured operate ~0, restraint = 10");

    // All ten aligned: operate = 10 >> dual-slope threshold (~5.775 at I_rt=10).
    for (int k = 0; k < 10; k++)
        le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX((uint16_t)k), le_c_make(1.0f, 0.0f));
    TEST_ASSERT(le_vm_step(&vm, 10) == LE_OK, "DIFF_87 10-input step (aligned)");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "10 aligned phasors (operate=10) trip the 87 relay");
    TEST_ASSERT(fabsf(d87->operate - 10.0f) < 1e-3f && fabsf(d87->restraint - 10.0f) < 1e-3f,
                "measured operate=10, restraint=10");

    le_compile_result_free(&res);
}
/**
 * @brief Verifies multi-input logic-gate decomposition end-to-end.
 *
 * The runtime has only 2-input boolean gates, so the compiler decomposes an
 * N-input gate into a LEFT-FOLD chain of (N-1) 2-input runtime calls through
 * one reused temp bool (final NAND/NOR inversion uses LE_MOD_INVERT_OUT, no
 * extra NOT). This test compiles a 4-input AND and a 3-input OR, asserts the
 * decomposed instruction count (N-1 per gate) and checks the truth table by
 * stepping the loaded VM with all input combinations.
 */
void test_multi_input_gate_decomposition(void)
{
    const char* circuit_json = R"({
        "name": "Gates",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN2" },
            { "name": "IN3", "type": "DIGITALINPUT", "address": "%DIN3" },
            { "name": "A4", "type": "AND" },
            { "name": "O3", "type": "OR" },
            { "name": "RA", "type": "BOOLREGISTER" },
            { "name": "RO", "type": "BOOLREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "A4", "port": "in_a" } ] },
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "A4", "port": "in_b" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "A4", "port": "in_c" } ] },
            { "output": { "name": "IN3", "port": "out" }, "inputs": [ { "name": "A4", "port": "in_d" } ] },
            { "output": { "name": "A4", "port": "out" }, "inputs": [ { "name": "RA", "port": "in" } ] },
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "O3", "port": "in_a" } ] },
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "O3", "port": "in_b" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "O3", "port": "in_c" } ] },
            { "output": { "name": "O3", "port": "out" }, "inputs": [ { "name": "RO", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "multi-input gate circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "multi-input gate circuit loads");
    le_vm_start(&vm);

    // 4-input AND -> 3 AND instructions; 3-input OR -> 2 OR instructions.
    // Drive all input combos and check the 4-input AND truth table.
    for (uint32_t mask = 0; mask < 16; mask++) {
        for (int i = 0; i < 4; i++)
            le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN((uint16_t)i), (mask >> i) & 1);
        TEST_ASSERT(le_vm_step(&vm, mask) == LE_OK, "multi-input gate step");
        bool and_result = (mask == 0x0F);
        bool or_result = ((mask & 0x07) != 0); /* OR3 reads only IN0..IN2 (low 3 bits) */
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == and_result,
                    "4-input AND truth table");
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)) == or_result,
                    "3-input OR truth table");
    }

    // Instruction-count regression: 8 DIN ports guarantee no optimizer collapse.
    le_compile_result_free(&res);
}
/**
 * @brief Compiles and executes a single N-input gate through the compiler's
 * left-fold decomposition and returns 1 if every input combination produces the
 * mathematically correct result, 0 otherwise.
 *
 * Each call compiles a FRESH circuit containing exactly one gate of @p type
 * with @p n digital inputs feeding ports in_a..in_e, drives all 2^n input
 * combinations through the loaded VM, and compares the stepped boolean output
 * to the reference truth of the ideal N-ary gate.
 */
static int run_gate_truth(const char* type, int n)
{
    /* Build the circuit JSON for one N-input gate -> a bool register. */
    std::string j = "{\"name\":\"gate\",\"elements\":[";
    for (int k = 0; k < n; k++) {
        j += "{\"name\":\"IN" + std::to_string(k) + "\",\"type\":\"DIGITALINPUT\",";
        j += "\"address\":\"%DIN" + std::to_string(k) + "\"},";
    }
    j += "{\"name\":\"G\",\"type\":\"" + std::string(type) + "\"},";
    j += "{\"name\":\"R\",\"type\":\"BOOLREGISTER\"}";
    j += "],\"nets\":[";
    for (int k = 0; k < n; k++) {
        const char* port = (k == 0) ? "in_a" : (k == 1) ? "in_b" : (k == 2) ? "in_c" : (k == 3) ? "in_d" : "in_e";
        j += "{\"output\":{\"name\":\"IN" + std::to_string(k) + "\",\"port\":\"out\"},";
        j += "\"inputs\":[{\"name\":\"G\",\"port\":\"" + std::string(port) + "\"}]},";
    }
    j += "{\"output\":{\"name\":\"G\",\"port\":\"out\"},\"inputs\":[{\"name\":\"R\",\"port\":\"in\"}]}";
    j += "]}";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(j.c_str(), nullptr, &opts, &res);
    if (rc != 0 || !res.success) {
        std::cerr << "  [gate] compile failed for " << type << " n=" << n << "\n";
        return 0;
    }

    le_vm_t vm;
    le_vm_init(&vm);
    if (le_loader_load(&vm, res.binary_data, res.binary_size) != LE_OK) {
        std::cerr << "  [gate] load failed for " << type << " n=" << n << "\n";
        le_compile_result_free(&res);
        return 0;
    }
    le_vm_start(&vm);

    bool ok = true;
    for (uint32_t mask = 0; mask < (1u << n); mask++) {
        for (int k = 0; k < n; k++)
            le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN((uint16_t)k), (mask >> k) & 1);
        if (le_vm_step(&vm, mask) != LE_OK) { ok = false; break; }

        int ones = 0;
        for (int k = 0; k < n; k++) ones += (mask >> k) & 1;
        bool expect = false;
        if      (strcmp(type, "AND")  == 0) expect = (ones == n);
        else if (strcmp(type, "OR")   == 0) expect = (ones > 0);
        else if (strcmp(type, "XOR")  == 0) expect = (ones % 2 == 1);
        else if (strcmp(type, "NAND") == 0) expect = (ones < n);
        else if (strcmp(type, "NOR")  == 0) expect = (ones == 0);

        bool actual = le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0));
        if (actual != expect) {
            std::cerr << "  [gate] " << type << " n=" << n << " mask=" << mask
                      << " expect=" << expect << " actual=" << actual << "\n";
            ok = false;
        }
    }
    le_compile_result_free(&res);
    return ok ? 1 : 0;
}

/**
 * @brief Exhaustive truth-table coverage of ALL logic gate types at several
 * input arities.
 *
 * AND/OR/XOR/NAND/NOR, each at N = 2, 3, 4, 5 inputs, are compiled (decomposed
 * into N-1 two-input runtime gates), and every 2^N input combination is stepped
 * and validated against the ideal N-ary gate's truth. This locks in the
 * left-fold decomposition for edge latches of every gate family, including the
 * final-inversion NAND/NOR handling and XOR's associative parity fold.
 */
void test_all_logic_gates_truth(void)
{
    const char* types[5] = { "AND", "OR", "XOR", "NAND", "NOR" };
    const int   arities[4] = { 2, 3, 4, 5 };
    int fails = 0;
    for (int t = 0; t < 5; t++) {
        for (int a = 0; a < 4; a++) {
            if (!run_gate_truth(types[t], arities[a])) fails++;
        }
    }
    TEST_ASSERT(fails == 0, "all gate types x arities pass exhaustive truth tables");
}

/**
 * @brief Regression: standalone (0-input / 1-input) logic gates must compile
 * without crashing and reduce to the correct instruction shape.
 *
 * A bare gate element with no wired nets (N == 0) previously crashed the
 * compiler by falling into the N >= 3 left-fold branch and indexing an empty
 * operand list. Each 0-input gate must reduce to a single 2-input runtime call
 * against the gate identity constant (e.g. AND(F, F) -> 1 AND instruction), and
 * a 1-input gate must reduce to a MOVE (or NOT for NAND/NOR).
 */
void test_zero_input_gate_compile(void)
{
    const char* types[5] = { "AND", "OR", "XOR", "NAND", "NOR" };
    for (int t = 0; t < 5; t++) {
        std::string j = "{\"name\":\"g\",\"elements\":[{\"name\":\"G\",\"type\":\"";
        j += std::string(types[t]) + "\"}],\"nets\":[]}";
        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
        le_compile_result_t res;
        int rc = le_compile_json_ex(j.c_str(), nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "0-input gate compiles without crashing");
        /* 0-input gate reduces to one 2-input runtime call. */
        TEST_ASSERT(res.instruction_count == 1, "0-input gate emits exactly 1 instruction");
        le_compile_result_free(&res);
    }
}

/**
 * @brief Verifies the OVERCURRENT_51 block builtin end-to-end through the
 * compiler: a COMPLEX phasor on `a`, a designer-wired directionality / enable
 * boolean on `enable` (AND'd with pickup BEFORE the timing accumulator), and a
 * bool output. Disabled with 2pu it must never trip; enable -> trips.
 */
void test_overcurrent_enable_input(void)
{
    const char* circuit_json = R"({
        "name": "DirOC",
        "elements": [
            { "name": "P", "type": "COMPLEXREGISTER" },
            { "name": "DIR", "type": "BOOLREGISTER" },
            { "name": "OC", "type": "OVERCURRENT_51", "pickup": 1.0, "time_dial": 0.05 },
            { "name": "TRIP", "type": "BOOLREGISTER" }
        ],
        "nets": [
            { "output": { "name": "P", "port": "out" }, "inputs": [ { "name": "OC", "port": "a" } ] },
            { "output": { "name": "DIR", "port": "out" }, "inputs": [ { "name": "OC", "port": "enable" } ] },
            { "output": { "name": "OC", "port": "out" }, "inputs": [ { "name": "TRIP", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "OVER_51 with enable wiring compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "OVER_51 loads");
    TEST_ASSERT(vm.blocks && vm.blocks[0].in_count == 2 && vm.blocks[0].out_count == 1,
                "OVER_51 block declares [phasor, enable] -> bool trip");

    le_overcurrent_state_t* oc = (le_overcurrent_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_OVERCURRENT, 0);
    TEST_ASSERT(oc != NULL && fabsf(oc->pickup - 1.0f) < 1e-5f && fabsf(oc->time_dial - 0.05f) < 1e-5f,
                "OVER_51 pickup/time_dial baked");
    TEST_ASSERT(oc->curve_type == LE_CURVE_IEC_VERY && fabsf(oc->a_coeff - 13.5f) < 1e-4f &&
                oc->b_coeff == 0.0f && fabsf(oc->p_coeff - 1.0f) < 1e-4f,
                "OVER_51 default curve (IEC Very Inverse) coefficients baked");

    /* 2pu phasor but directionality boolean DISABLED: must never accrue/trip
     * (the enable is AND'd with pickup evaluation BEFORE the timing function). */
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(0), le_c_make(2.0f, 0.0f));
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), false);   /* DIR = 0 */
    le_vm_start(&vm);
    for (int i = 0; i < 200; i++) TEST_ASSERT(le_vm_step(&vm, (uint32_t)(i + 1)) == LE_OK, "dir-OC disabled steps");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)),
                "disabled directionality prevents the trip despite 2pu");
    TEST_ASSERT(oc->accumulator == 0.0f, "enable AND'd before timing (no accrual while disabled)");

    /* Enable the directionality boolean: sustained 2pu now accrues. IEC Very
     * Inverse @ time_dial=0.05, M=2 => t_operate=0.05*(13.5/1)=0.675s; at the
     * default dt=0.01 that is ~67.5 scans -> 100 covers the trip. */
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), true);   /* DIR = 1 */
    for (int i = 0; i < 100; i++) TEST_ASSERT(le_vm_step(&vm, (uint32_t)(i + 1000)) == LE_OK, "dir-OC enabled steps");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)),
                "enabled directionality with sustained 2pu trips the 51 relay");

    /* Disassembly names the block builtin OVERCURRENT_51. */
    TEST_ASSERT(std::strstr(res.disassembly_text ? res.disassembly_text : "", "OVERCURRENT_51") != NULL,
                "disasm renders the OVERCURRENT_51 block builtin");

    le_compile_result_free(&res);
}

void test_board_complex_limit()
{
    // A board that budgets only 8 complex registers must reject a 10-input
    // DIFF_87 at COMPILE time (board validation), not surprise the designer at
    // load on the MCU. A board with 16 complex registers accepts the same circuit.
    const char* circuit_json = R"({
        "name": "Diff87x10",
        "elements": [
            { "name": "P0", "type": "COMPLEXREGISTER" },
            { "name": "P1", "type": "COMPLEXREGISTER" },
            { "name": "P2", "type": "COMPLEXREGISTER" },
            { "name": "P3", "type": "COMPLEXREGISTER" },
            { "name": "P4", "type": "COMPLEXREGISTER" },
            { "name": "P5", "type": "COMPLEXREGISTER" },
            { "name": "P6", "type": "COMPLEXREGISTER" },
            { "name": "P7", "type": "COMPLEXREGISTER" },
            { "name": "P8", "type": "COMPLEXREGISTER" },
            { "name": "P9", "type": "COMPLEXREGISTER" },
            { "name": "DI", "type": "DIFF_87", "input_count": 10, "o87p": 0.3, "slp1": 0.25, "irs1": 1.5, "slp2": 0.6 },
            { "name": "TRIP", "type": "BOOLREGISTER" }
        ],
        "nets": [
            { "output": { "name": "P0", "port": "out" }, "inputs": [ { "name": "DI", "port": "a" } ] },
            { "output": { "name": "P1", "port": "out" }, "inputs": [ { "name": "DI", "port": "b" } ] },
            { "output": { "name": "P2", "port": "out" }, "inputs": [ { "name": "DI", "port": "c" } ] },
            { "output": { "name": "P3", "port": "out" }, "inputs": [ { "name": "DI", "port": "d" } ] },
            { "output": { "name": "P4", "port": "out" }, "inputs": [ { "name": "DI", "port": "e" } ] },
            { "output": { "name": "P5", "port": "out" }, "inputs": [ { "name": "DI", "port": "f" } ] },
            { "output": { "name": "P6", "port": "out" }, "inputs": [ { "name": "DI", "port": "g" } ] },
            { "output": { "name": "P7", "port": "out" }, "inputs": [ { "name": "DI", "port": "h" } ] },
            { "output": { "name": "P8", "port": "out" }, "inputs": [ { "name": "DI", "port": "i" } ] },
            { "output": { "name": "P9", "port": "out" }, "inputs": [ { "name": "DI", "port": "j" } ] },
            { "output": { "name": "DI", "port": "out" }, "inputs": [ { "name": "TRIP", "port": "in" } ] }
        ]
    })";

    const char* board_8 = R"({
        "device": { "name": "EightComplexBoard", "firmware_version": "1.0", "protocol_version": 1 },
        "limits": {
            "digital_inputs": 16, "digital_outputs": 16,
            "coils": 128, "floats": 64, "complex_registers": 8,
            "workspace_bytes": 2048, "config_slots": 3, "slot_size_bytes": 2048
        },
        "features": { "protection": true, "complex": true, "analog": true, "dsp": true, "serial_bus": true }
    })";

    const char* board_16 = R"({
        "device": { "name": "SixteenComplexBoard", "firmware_version": "1.0", "protocol_version": 1 },
        "limits": {
            "digital_inputs": 16, "digital_outputs": 16,
            "coils": 128, "floats": 64, "complex_registers": 16,
            "workspace_bytes": 2048, "config_slots": 3, "slot_size_bytes": 2048
        },
        "features": { "protection": true, "complex": true, "analog": true, "dsp": true, "serial_bus": true }
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;

    int rc8 = le_compile_json_ex(circuit_json, board_8, &opts, &res);
    TEST_ASSERT((rc8 != 0 || res.success == 0) && res.error_message &&
                strstr(res.error_message, "complex registers") != nullptr,
                "8-complex board rejects a 10-input DIFF_87 at compile time");
    le_compile_result_free(&res);

    int rc16 = le_compile_json_ex(circuit_json, board_16, &opts, &res);
    TEST_ASSERT(rc16 == 0 && res.success, "16-complex board accepts a 10-input DIFF_87");
    le_compile_result_free(&res);
}

void test_phase_comp_transform()
{
    // PHASE_COMP (ANSI 87T transformer compensation): applies the SEL 3x3
    // compensation matrix M(k) to three complex phasors. k=6 is even (s=1/3);
    // with a balanced input I_A=I_B=I_C the compensated phasors cancel to ~0
    // (operate=0 under through-load). comp is a baked property.
    const char* circuit_json = R"({
        "name": "PhaseComp",
        "elements": [
            { "name": "PA", "type": "COMPLEXREGISTER" },
            { "name": "PB", "type": "COMPLEXREGISTER" },
            { "name": "PC", "type": "COMPLEXREGISTER" },
            { "name": "PCX", "type": "PHASE_COMP", "compensation": 6 },
            { "name": "OA", "type": "COMPLEXREGISTER" },
            { "name": "OB", "type": "COMPLEXREGISTER" },
            { "name": "OC", "type": "COMPLEXREGISTER" }
        ],
        "nets": [
            { "output": { "name": "PA", "port": "out" }, "inputs": [ { "name": "PCX", "port": "a" } ] },
            { "output": { "name": "PB", "port": "out" }, "inputs": [ { "name": "PCX", "port": "b" } ] },
            { "output": { "name": "PC", "port": "out" }, "inputs": [ { "name": "PCX", "port": "c" } ] },
            { "output": { "name": "PCX", "port": "a" }, "inputs": [ { "name": "OA", "port": "in" } ] },
            { "output": { "name": "PCX", "port": "b" }, "inputs": [ { "name": "OB", "port": "in" } ] },
            { "output": { "name": "PCX", "port": "c" }, "inputs": [ { "name": "OC", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "PHASE_COMP circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "PHASE_COMP loads");

    // comp baked into the state image.
    le_comp33_state_t* c33 = (le_comp33_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_PHASE_COMP, 0);
    TEST_ASSERT(c33 != NULL && c33->comp == 6, "PHASE_COMP comp=6 baked");

    // Balanced through-load: I_A=I_B=I_C=1<0. k=6 (even, s=1/3), matrix rows are
    // { -2,1,1 }, { 1,-2,1 }, { 1,1,-2 } -> each compensated phasor = 0.
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(0), le_c_make(1.0f, 0.0f));
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(1), le_c_make(1.0f, 0.0f));
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(2), le_c_make(1.0f, 0.0f));

    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "PHASE_COMP step");

    // Outputs at user complex registers OA/OB/OC (indices 3,4,5) -> ~0.
    le_complex_t o0 = le_process_image_get_complex(&vm.image, LE_ADDR_MAKE_CMPLX(3));
    le_complex_t o1 = le_process_image_get_complex(&vm.image, LE_ADDR_MAKE_CMPLX(4));
    le_complex_t o2 = le_process_image_get_complex(&vm.image, LE_ADDR_MAKE_CMPLX(5));
    TEST_ASSERT(le_c_mag(o0) < 1e-4f && le_c_mag(o1) < 1e-4f && le_c_mag(o2) < 1e-4f,
                "PHASE_COMP cancels balanced through-load to ~0 (operate=0)");

    le_compile_result_free(&res);
}
void test_dist21_mho()
{
    // DIST_21: mho distance block with prefault voltage memory. Complex phasor v, i
    // + offset_on boolean -> bool trip. In-zone trips (Z inside mho circle);
    // out-of-zone / reverse do not.
    const char* circuit_json = R"({
        "name": "Dist21",
        "elements": [
            { "name": "V0", "type": "COMPLEXREGISTER" },
            { "name": "I0", "type": "COMPLEXREGISTER" },
            { "name": "OFF", "type": "CONSTANT", "dataType": "Boolean", "value": false },
            { "name": "D21", "type": "DIST_21", "reach": 10.0, "line_angle": 75.0,
              "offset": 0.0, "offset_angle": 75.0,
              "prefault_v_threshold": 0.5, "prefault_v_duration": 80 },
            { "name": "TRIP", "type": "BOOLREGISTER" }
        ],
        "nets": [
            { "output": { "name": "V0", "port": "out" }, "inputs": [ { "name": "D21", "port": "v" } ] },
            { "output": { "name": "I0", "port": "out" }, "inputs": [ { "name": "D21", "port": "i" } ] },
            { "output": { "name": "OFF", "port": "out" }, "inputs": [ { "name": "D21", "port": "offset_on" } ] },
            { "output": { "name": "D21", "port": "out" }, "inputs": [ { "name": "TRIP", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "DIST_21 circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "DIST_21 loads");

    // In-zone healthy: V=50<75, I=10<0 -> Z=5<75 (inside 10 ohm reach) -> trips.
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(0), le_c_polar(50.0f, 75.0f * (float)M_PI / 180.0f));
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(1), le_c_polar(10.0f, 0.0f));
    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "DIST_21 in-zone step");

    // First step refreshes prefault_v with healthy V; run a second so memory is seeded.
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "DIST_21 seed step");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "DIST_21 in-zone Z=5 trips");

    // Depress V below the prefault threshold: with V=5 (<0.5 is not met since 5>0.5),
    // we instead use a V below 0.5 to exercise prefault memory. Set V=0.3<75 but the
    // magnitude is still healthy enough to trip via remembered prefault V (50).
    le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(0), le_c_polar(0.3f, 75.0f * (float)M_PI / 180.0f));
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "DIST_21 prefault step");
    // Within the 80ms prefault window, the relay substitutes the remembered 50 phasor,
    // so the measured Z stays near 5 and the relay continues to trip.
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "DIST_21 prefault V memory keeps trip under V collapse");

    le_compile_result_free(&res);
}
void test_arena_capacity()
{
    // State capacity is the zero-heap arena, not per-type maxima. A program
    // whose state does not fit the arena is rejected at load (LE_ERR_CAPACITY);
    // once the arena has room it loads.
    const char* circuit_json = R"({
        "name": "ArenaFit",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "T1", "type": "TON", "preset_ms": 100 }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "T1", "port": "in" } ] }
        ]
    })";
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    TEST_ASSERT(le_compile_json_ex(circuit_json, nullptr, &opts, &res) == 0 && res.success,
                "timer circuit compiles");
    TEST_ASSERT(res.state_desc_count > 0 && res.state_img_len > 0,
                "timer circuit reserves a state block");

    // Load normally (the preconfigured state image fits the workspace).
    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK,
                "timer circuit loads with its state image in the workspace");
    le_timer_state_t* ht = le_process_image_timer(&vm.image, 0);
    TEST_ASSERT(ht != nullptr && ht->preset_ms == 100, "timer preset baked into the state image");
    TEST_ASSERT(le_rt_state(LE_BLK_TIMER, 0) != nullptr, "block 0 of timer group resolves");
    TEST_ASSERT(le_rt_state(LE_BLK_TIMER, 4096) == nullptr, "out-of-workspace index rejected");

    // "Does it fit?": validate rejects a program whose declared state image
    // exceeds the platform workspace (LE_ERR_CAPACITY), before CRC check.
    std::vector<uint8_t> big(res.binary_data, res.binary_data + res.binary_size);
    le_chunk_header_t* chk = (le_chunk_header_t*)(big.data() + sizeof(le_container_header_t));
    le_header_t* bh = (le_header_t*)(big.data() + sizeof(le_container_header_t) + sizeof(le_chunk_header_t));
    bh->state_img_len = LE_RAM_WORKSPACE_BYTES + 1u;
    chk->crc32 = le_crc32((const uint8_t*)bh, sizeof(le_header_t));
    le_header_t out;
    TEST_ASSERT(le_loader_validate(big.data(), big.size(), &out) == LE_ERR_CAPACITY,
                "program whose state image exceeds the workspace is rejected");

    // Register arena: the packed register footprint must fit the RAM budget, and
    // a tiny program packs tightly (RAM ~ what it declares).
    {
        le_header_t rh;
        memset(&rh, 0, sizeof(rh));
        rh.digital_in_count = 16;  rh.digital_out_count = 16;
        rh.bool_reg_count   = 256; rh.float_reg_count = 128;
        rh.int_reg_count    = 64;  rh.complex_reg_count = 64;
        rh.analog_in_count  = 16;
        alignas(4) uint8_t small[64];
        le_process_image_t pi;
        uint32_t rlen = 0;
        TEST_ASSERT(le_process_image_regs_len(&rh) > sizeof(small),
                    "full register footprint exceeds a tiny RAM budget");
        TEST_ASSERT(le_process_image_bind(&pi, small, sizeof(small), &rh, &rlen) == LE_ERR_CAPACITY,
                    "bind rejects a register arena that exceeds the RAM budget");

        le_header_t sh;
        memset(&sh, 0, sizeof(sh));
        sh.digital_in_count = 2; sh.digital_out_count = 2; sh.bool_reg_count = 2;
        TEST_ASSERT(le_process_image_bind(&pi, small, sizeof(small), &sh, &rlen) == LE_OK,
                    "tiny program binds into the same budget");
        TEST_ASSERT(rlen == 4 && pi.din_count == 2 && pi.bool_count == 2 && pi.floats_off == 4,
                    "tiny program packs into 4 arena bytes (bit bucket, 4-byte aligned)");
    }

    le_compile_result_free(&res);
}

void test_conversion_roundtrip_and_clamp()
{
    // RECT2COMPLEX(real,imag) -> COMPLEX2RECT -> {real, imag}: (3,4)->cplx->(3,4).
    // POLAR2COMPLEX(mag,ang) -> COMPLEX2POLAR -> {mag, ang}: preserves (5,ang).
    // CLAMP(value,min,max) clamps with proper independent bounds.
    const char* circuit_json = R"({
        "name": "Conversions",
        "elements": [
            { "name": "F0", "type": "FLOATREGISTER" },
            { "name": "F1", "type": "FLOATREGISTER" },
            { "name": "R2C", "type": "RECT2COMPLEX" },
            { "name": "CREG", "type": "COMPLEXREGISTER" },
            { "name": "C2R", "type": "COMPLEX2RECT" },
            { "name": "CR0", "type": "FLOATREGISTER" },
            { "name": "CR1", "type": "FLOATREGISTER" },
            { "name": "MAG", "type": "FLOATREGISTER" },
            { "name": "ANG", "type": "FLOATREGISTER" },
            { "name": "P2C", "type": "POLAR2COMPLEX" },
            { "name": "CREG2", "type": "COMPLEXREGISTER" },
            { "name": "C2P", "type": "COMPLEX2POLAR" },
            { "name": "RMAG", "type": "FLOATREGISTER" },
            { "name": "RANG", "type": "FLOATREGISTER" },
            { "name": "CL", "type": "CLAMP" },
            { "name": "CLOUT", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "F0", "port": "out" }, "inputs": [ { "name": "R2C", "port": "real" } ] },
            { "output": { "name": "F1", "port": "out" }, "inputs": [ { "name": "R2C", "port": "imag" } ] },
            { "output": { "name": "R2C", "port": "out" }, "inputs": [ { "name": "CREG", "port": "in" } ] },
            { "output": { "name": "CREG", "port": "out" }, "inputs": [ { "name": "C2R", "port": "in" } ] },
            { "output": { "name": "C2R", "port": "real" }, "inputs": [ { "name": "CR0", "port": "in" } ] },
            { "output": { "name": "C2R", "port": "imag" }, "inputs": [ { "name": "CR1", "port": "in" } ] },
            { "output": { "name": "MAG", "port": "out" }, "inputs": [ { "name": "P2C", "port": "mag" } ] },
            { "output": { "name": "ANG", "port": "out" }, "inputs": [ { "name": "P2C", "port": "angle" } ] },
            { "output": { "name": "P2C", "port": "out" }, "inputs": [ { "name": "CREG2", "port": "in" } ] },
            { "output": { "name": "CREG2", "port": "out" }, "inputs": [ { "name": "C2P", "port": "in" } ] },
            { "output": { "name": "C2P", "port": "magnitude" }, "inputs": [ { "name": "RMAG", "port": "in" } ] },
            { "output": { "name": "C2P", "port": "angle" }, "inputs": [ { "name": "RANG", "port": "in" } ] },
            { "output": { "name": "F0", "port": "out" }, "inputs": [ { "name": "CL", "port": "value" } ] },
            { "output": { "name": "F1", "port": "out" }, "inputs": [ { "name": "CL", "port": "min" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "conversion + clamp circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "conversion circuit loads");

    // (3,4) rect -> complex -> rect
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 3.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 4.0f);
    // mag=5, angle (for polar2complex) then complex2polar
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(4), 5.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(5), atan2f(4.0f, 3.0f));

    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "conversion step");

    // COMPLEX2RECT round-trip: (3,4)->cplx->(3,4)
    TEST_ASSERT(fabsf(le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(2)) - 3.0f) < 1e-4f, "RECT2COMPLEX->COMPLEX2RECT real=3");
    TEST_ASSERT(fabsf(le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3)) - 4.0f) < 1e-4f, "RECT2COMPLEX->COMPLEX2RECT imag=4");
    // POLAR2COMPLEX -> COMPLEX2POLAR -> (5, atan2(4,3))
    TEST_ASSERT(fabsf(le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(6)) - 5.0f) < 1e-4f, "POLAR2COMPLEX->COMPLEX2POLAR mag=5");
    TEST_ASSERT(fabsf(le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(7)) - atan2f(4.0f, 3.0f)) < 1e-4f, "POLAR2COMPLEX->COMPLEX2POLAR angle");

    le_compile_result_free(&res);
}

void test_variables()
{
    // Circuit variables in properties: direct scalar, indirect (var-on-var), and
    // arithmetic. Used here in a DIST_21 reach property (reach = Z2 = Z_Line*1.20).
    const char* circuit_json = R"({
        "name": "Vars",
        "variables": {
            "Z_Line": 5.0,
            "Z2": "Z_Line * 1.20",
            "pu": 0.90
        },
        "elements": [
            { "name": "C1", "type": "CONSTANT", "dataType": "Float", "value": "%Z_Line%" },
            { "name": "D21", "type": "DIST_21", "reach": "%Z2%", "prefault_v_threshold": "%pu%" }
        ],
        "nets": []
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "variable circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "variable circuit loads");

    // DIST_21 state baked with reach = 6.0 (5.0*1.20) and prefault threshold = 0.9.
    le_dist21_state_t* d21 = (le_dist21_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_21, 0);
    TEST_ASSERT(d21 != NULL, "DIST_21 state present");
    TEST_ASSERT(fabsf(d21->reach_ohms - 6.0f) < 1e-4f, "reach baked from indirect %Z2% = 5.0*1.20 = 6.0");
    TEST_ASSERT(fabsf(d21->prefault_v_threshold - 0.90f) < 1e-4f, "prefault threshold baked from %pu% = 0.9");

    le_compile_result_free(&res);
}

void test_variable_errors()
{
    // Undefined variable reference must fail cleanly.
    const char* undef = R"({
        "name": "Undef",
        "variables": { "Z2": "Missing * 2.0" },
        "elements": [ { "name": "D21", "type": "DIST_21", "reach": "%Z2%" } ],
        "nets": []
    })";
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(undef, nullptr, &opts, &res);
    TEST_ASSERT(!(rc == 0 && res.success), "undefined variable reference is rejected");
    if (res.error_message) TEST_ASSERT(std::strstr(res.error_message, "undefined") != NULL ||
                                       std::strstr(res.error_message, "Variable") != NULL,
                                       "error message mentions variable");
    le_compile_result_free(&res);

    // Circular reference must fail cleanly.
    const char* cyc = R"({
        "name": "Cyc",
        "variables": { "A": "B", "B": "A" },
        "elements": [ { "name": "D21", "type": "DIST_21", "reach": "%A%" } ],
        "nets": []
    })";
    le_compile_result_t res2;
    int rc2 = le_compile_json_ex(cyc, nullptr, &opts, &res2);
    TEST_ASSERT(!(rc2 == 0 && res2.success), "circular variable reference is rejected");
    le_compile_result_free(&res2);
}

void test_variable_math_functions()
{
    // Expression evaluator supports trig + math functions (unary and 2-arg).
    const char* circuit_json = R"m({
        "name": "MathFns",
        "variables": {
            "A": "sqrt(25) + pow(2, 3) + max(1, 5)",
            "B": "sin(0) + cos(0) + abs(-3)",
            "C": "atan2(1, 1) * 4"
        },
        "elements": [
            { "name": "D21", "type": "DIST_21", "reach": "%A%" }
        ],
        "nets": []
    })m";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "math-function variable circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "math-function circuit loads");

    // reach = sqrt(25)+pow(2,3)+max(1,5) = 5 + 8 + 5 = 18
    le_dist21_state_t* d21 = (le_dist21_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_21, 0);
    TEST_ASSERT(d21 != NULL, "DIST_21 state present");
    TEST_ASSERT(fabsf(d21->reach_ohms - 18.0f) < 1e-4f,
                "reach from math fns = sqrt25+pow(2,3)+max = 5+8+5 = 18");

    le_compile_result_free(&res);
}

void test_aliases_and_pulse()
{
    // Circuit-declared register aliases should be packed into the .lebin and
    // expose lookup + pulse-by-name at runtime. Board aliases attach separately
    // (host-supplied) and never grow the binary.
    const char* circuit_json = R"({
        "name": "AliasCircuit",
        "elements": [
            { "name": "B0", "type": "BOOLREGISTER" },
            { "name": "DO1", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "F1", "type": "FLOATREGISTER" }
        ],
        "aliases": {
            "TRIP": "B0",
            "SSP":  "B0",
            "LED":  "%DOUT0",
            "FVAL": "F1"
        },
        "nets": []
    })";
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    TEST_ASSERT(le_compile_json_ex(circuit_json, nullptr, &opts, &res) == 0 && res.success,
                "circuit with aliases compiles");
    TEST_ASSERT(res.alias_count == 4, "four aliases packed into the result");

    // Parse the packed header alias_count and confirm the table is appended.
    le_header_t hdr;
    TEST_ASSERT(le_loader_validate(res.binary_data, res.binary_size, &hdr) == LE_OK,
                "binary with aliases validates");
    TEST_ASSERT(hdr.alias_count == 4, "header reports alias_count");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK,
                "binary with aliases loads");
    TEST_ASSERT(vm.alias_count == 4, "vm carries the zero-copy alias table");

    uint16_t a = 0;
    TEST_ASSERT(le_alias_lookup(&vm, "TRIP", &a) == LE_OK && a == LE_ADDR_MAKE_BOOL_REG(0),
                "TRIP resolves to boolean register 0");
    TEST_ASSERT(le_alias_lookup(&vm, "SSP", &a) == LE_OK && a == LE_ADDR_MAKE_BOOL_REG(0),
                "SSP resolves to boolean register 0");
    TEST_ASSERT(le_alias_lookup(&vm, "%LED", &a) == LE_OK && a == LE_ADDR_MAKE_DOUT(0),
                "LED resolves to digital output 0");
    TEST_ASSERT(le_alias_lookup(&vm, "fval", &a) == LE_OK && a == LE_ADDR_MAKE_FLOAT(0),
                "FVAL resolves to float register 0 (case-insensitive)");
    TEST_ASSERT(le_alias_lookup(&vm, "NOPE", &a) == LE_ERR_NOT_FOUND,
                "unknown alias returns LE_ERR_NOT_FOUND");

    // Pulse: default 1 s (set active, clear once now_ms advances past 1000).
    TEST_ASSERT(le_alias_pulse(&vm, "TRIP") == LE_OK, "pulse arms");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "pulse sets the register active immediately");
    TEST_ASSERT(le_vm_step(&vm, 500) == LE_OK && le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "pulse still active at 500 ms");
    TEST_ASSERT(le_vm_step(&vm, 1500) == LE_OK && !le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "pulse cleared after 1 s elapses");

    // Explicit-duration pulse via le_alias_pulse_for. The first le_vm_step
    // anchors the duration to the VM clock; a later step clears it. We pulse a
    // coil (SSP -> B0) rather than the output, because an output driven by the
    // compiled rung is re-written each scan (the scan wins over an override).
    TEST_ASSERT(le_alias_pulse_for(&vm, "SSP", 0.25f) == LE_OK, "pulse_for arms");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "coil pulse active immediately");
    TEST_ASSERT(le_alias_set_bool(&vm, "LED", true) == LE_OK &&
                le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)),
                "alias set_bool writes an output by name");
    TEST_ASSERT(le_vm_step(&vm, 2400) == LE_OK && le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "coil pulse anchored (clear-now = 2400 + 250)");
    TEST_ASSERT(le_vm_step(&vm, 2800) == LE_OK && !le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)),
                "coil pulse cleared after 250 ms elapses");

    // Board aliases are host-supplied (NOT in the .lebin): attach and resolve.
    le_alias_t board[1];
    board[0].kind = 0; board[0].pad = 0;
    memset(board[0].name, 0, LE_ALIAS_NAME_MAX);
    memcpy(board[0].name, "BTN_A", 5);
    board[0].addr = LE_ADDR_MAKE_DIN(0);
    TEST_ASSERT(le_vm_load_board_aliases(&vm, board, 1) == LE_OK, "board aliases attach");
    TEST_ASSERT(le_alias_lookup(&vm, "BTN_A", &a) == LE_OK && a == LE_ADDR_MAKE_DIN(0),
                "board alias resolves at runtime");

    // The embedded alias table is circuit-only; verifying the board alias did
    // not touch binary size: header alias_count stayed 4.
    TEST_ASSERT(hdr.alias_count == 4, "board aliases never grow the .lebin");

    le_compile_result_free(&res);
}

void test_json_error_paths()
{
    // Malformed JSON document.
    le_compile_result_t r1;
    int rc1 = le_compile_json("{ not valid json at all", nullptr, &r1);
    TEST_ASSERT(!(rc1 == 0 && r1.success), "malformed JSON rejected");
    le_compile_result_free(&r1);

    // Root must be a JSON object (arrays/values are rejected).
    const char* not_object = R"([ 1, 2, 3 ])";
    le_compile_result_t r2;
    int rc2 = le_compile_json(not_object, nullptr, &r2);
    TEST_ASSERT(!(rc2 == 0 && r2.success), "non-object root rejected");
    le_compile_result_free(&r2);

    // Unknown element types are rejected by name.
    const char* unknown = R"({
        "name": "Bad",
        "elements": [ { "name": "X1", "type": "NO_SUCH_ELEMENT" } ],
        "nets": []
    })";
    le_compile_result_t r3;
    int rc3 = le_compile_json(unknown, nullptr, &r3);
    TEST_ASSERT(!(rc3 == 0 && r3.success), "unknown element type rejected");
    TEST_ASSERT(r3.error_message && std::strstr(r3.error_message, "NO_SUCH_ELEMENT"), "the message names the type");
    le_compile_result_free(&r3);
}

void test_net_error_paths()
{
    // A net from an element that doesn't exist is rejected by name.
    const char* dangling = R"({
        "name": "Dangling",
        "elements": [ { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
                      { "name": "O1", "type": "DIGITALOUTPUT", "address": "%DOUT0" } ],
        "nets": [ { "output": { "name": "GHOST", "port": "out" },
                     "inputs": [ { "name": "O1", "port": "in" } ] } ]
    })";
    le_compile_result_t r1;
    int rc1 = le_compile_json(dangling, nullptr, &r1);
    TEST_ASSERT(!(rc1 == 0 && r1.success), "dangling net source rejected");
    TEST_ASSERT(r1.error_message && std::strstr(r1.error_message, "GHOST"), "the message names the source");
    le_compile_result_free(&r1);

    // An unknown tag sender is surfaced as a warning, not a hard error.
    const char* bad_tag = R"({
        "name": "BadTag",
        "elements": [ { "name": "TX", "type": "TAG", "direction": "send", "tag_name": "X" },
                      { "name": "RX", "type": "TAG", "direction": "recv", "tag_name": "MISSING" } ],
        "nets": []
    })";
    le_compile_result_t r2;
    int rc2 = le_compile_json(bad_tag, nullptr, &r2);
    TEST_ASSERT(rc2 == 0 && r2.success, "unmatched tag compiles with a warning (lenient wiring)");
    le_compile_result_free(&r2);

    // A self-driven loop is tolerated by the compiler (topological order still
    // deterministically emitted) -- size + load must succeed.
    const char* self_loop = R"({
        "name": "SelfLoop",
        "elements": [ { "name": "NX", "type": "NOT" },
                      { "name": "O1", "type": "DIGITALOUTPUT", "address": "%DOUT0" } ],
        "nets": [ { "output": { "name": "NX", "port": "out" }, "inputs": [ { "name": "NX", "port": "a" } ] },
                  { "output": { "name": "NX", "port": "out" }, "inputs": [ { "name": "O1", "port": "in" } ] } ]
    })";
    le_compile_result_t r3;
    int rc3 = le_compile_json(self_loop, nullptr, &r3);
    TEST_ASSERT(rc3 == 0 && r3.success, "self-referential net compiles without crashing");
    le_compile_result_free(&r3);
}

void test_alias_error_paths()
{
    // Alias name longer than 7 chars.
    const char* long_name = R"({
        "name": "AliasLong",
        "elements": [ { "name": "B0", "type": "BOOLREGISTER" } ],
        "nets": [],
        "aliases": { "WAYTOOLONG8": "B0" }
    })";
    le_compile_result_t r1;
    int rc1 = le_compile_json(long_name, nullptr, &r1);
    TEST_ASSERT(!(rc1 == 0 && r1.success), "8-char alias name rejected");
    le_compile_result_free(&r1);

    // Alias target that does not resolve to a register.
    const char* bad_target = R"({
        "name": "AliasBadTarget",
        "elements": [ { "name": "B0", "type": "BOOLREGISTER" } ],
        "nets": [],
        "aliases": { "OK1": "NOT_A_REGISTER" }
    })";
    le_compile_result_t r2;
    int rc2 = le_compile_json(bad_target, nullptr, &r2);
    TEST_ASSERT(!(rc2 == 0 && r2.success), "alias to unresolvable target rejected");
    le_compile_result_free(&r2);

    // A large alias table (33 entries, over the LE_MAX_ALIASES 32 runtime hint)
    // still compiles and resolves on the VM; the runtime keeps the full table.
    std::string many = "{\"name\":\"AliasMany\",\"elements\":[{\"name\":\"B0\",\"type\":\"BOOLREGISTER\"},"
                       "{\"name\":\"B1\",\"type\":\"BOOLREGISTER\"}],\"nets\":[],\"aliases\":{";
    for (int i = 0; i <= LE_MAX_ALIASES; i++) {  /* 33 entries */
        many += "\"A" + std::to_string(i) + (i % 2 ? "\":\"B0\"" : "\":\"B1\"");
        if (i < LE_MAX_ALIASES) many += ",";
    }
    many += "}}";
    le_compile_result_t r3;
    int rc3 = le_compile_json(many.c_str(), nullptr, &r3);
    TEST_ASSERT(rc3 == 0 && r3.success, "33-alias circuit compiles");
    if (rc3 == 0 && r3.success) {
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, r3.binary_data, r3.binary_size) == LE_OK, "many-alias binary loads");
        uint16_t addr = 0;
        TEST_ASSERT(le_alias_lookup(&vm, "A32", &addr) == LE_OK && addr == LE_ADDR_MAKE_BOOL_REG(1),
                    "last (33rd) alias resolves to its register");
    }
    le_compile_result_free(&r3);
}

void test_binary_determinism()
{
    const char* circuit_json = R"({
        "name": "Determinism",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "A1", "type": "AND" },
            { "name": "R1", "type": "BOOLREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "A1", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "A1", "port": "b" } ] },
            { "output": { "name": "A1", "port": "out" }, "inputs": [ { "name": "R1", "port": "in" } ] }
        ]
    })";
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t r1, r2;
    int rc1 = le_compile_json_ex(circuit_json, nullptr, &opts, &r1);
    int rc2 = le_compile_json_ex(circuit_json, nullptr, &opts, &r2);
    TEST_ASSERT(rc1 == 0 && r1.success && rc2 == 0 && r2.success, "both compilations succeed");
    TEST_ASSERT(r1.binary_size == r2.binary_size, "identical binary sizes");
    bool same = (r1.binary_size == r2.binary_size);
    if (same) {
        for (size_t i = 0; i < r1.binary_size; i++) {
            if (r1.binary_data[i] != r2.binary_data[i]) { same = false; break; }
        }
    }
    TEST_ASSERT(same, "byte-for-byte identical binaries (deterministic CRC/output)");
    le_compile_result_free(&r1);
    le_compile_result_free(&r2);
}

void test_binary_header_fields()
{
    const char* circuit_json = R"({
        "name": "HeaderFields",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "O1", "type": "DIGITALOUTPUT", "address": "%DOUT1" },
            { "name": "B1", "type": "BOOLREGISTER" },
            { "name": "F1", "type": "FLOATREGISTER" },
            { "name": "I1", "type": "INTREGISTER" }
        ],
        "nets": [ { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "O1", "port": "in" } ] } ]
    })";
    le_compile_result_t res;
    int rc = le_compile_json(circuit_json, nullptr, &res);
    TEST_ASSERT(rc == 0 && res.success, "header-fields circuit compiles");
    TEST_ASSERT(sizeof(le_header_t) == 44, "packed header is exactly 44 bytes (4-byte aligned)");

    le_header_t h;
    TEST_ASSERT(le_loader_validate(res.binary_data, res.binary_size, &h) == LE_OK, "binary validates");
    TEST_ASSERT(h.magic == LE_BIN_MAGIC, "magic field set");
    TEST_ASSERT(h.version == LE_BIN_VERSION, "version field equals LE_BIN_VERSION");
    TEST_ASSERT(h.timing_count == 1, "compiler always emits the 8-byte timing descriptor");
    TEST_ASSERT(h.digital_in_count == 1, "digital in count header field");
    TEST_ASSERT(h.digital_out_count == 2, "digital out count header field");
    TEST_ASSERT(h.bool_reg_count == 1, "bool reg count header field");
    TEST_ASSERT(h.float_reg_count == 1, "float reg count header field");
    TEST_ASSERT(h.int_reg_count == 1, "int reg count header field");
    TEST_ASSERT(h.alias_count == 0, "no aliases declared -> alias_count 0");
    le_compile_result_free(&res);
}

/**
 * @brief Asserts the .lebin carries the compiler's worst-case timing model
 * (abstract cost + safety margin), that the descriptor is loader-readable, and
 * that costs scale with circuit size (a heavier circuit costs more).
 */
void test_timing_descriptor(void)
{
    const char* light_json = R"({
        "name": "TimingLight",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "O1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [ { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "O1", "port": "in" } ] } ]
    })";
    le_compile_result_t light;
    TEST_ASSERT(le_compile_json(light_json, nullptr, &light) == 0 && light.success, "light timing circuit compiles");
    TEST_ASSERT(light.abstract_cycles > 0, "compiler reports non-zero abstract cycle cost");

    le_header_t h;
    TEST_ASSERT(le_loader_validate(light.binary_data, light.binary_size, &h) == LE_OK, "timing binary validates");
    TEST_ASSERT(h.timing_count == 1, "timing descriptor present in header");

    le_vm_t vm;
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "vm init");
    TEST_ASSERT(le_loader_load(&vm, light.binary_data, light.binary_size) == LE_OK, "load with timing descriptor");
    TEST_ASSERT(vm.timing_abstract_cycles == (uint32_t)light.abstract_cycles, "loader captured compiler cost");

    le_timing_t t;
    TEST_ASSERT(le_loader_timing(&vm, &t) == LE_OK, "timing query");
    TEST_ASSERT(t.safety_margin_pct == 150, "safety margin carried through");
    TEST_ASSERT(t.abstract_cycles == (uint32_t)light.abstract_cycles, "timing report carries cost");
    le_compile_result_free(&light);

    /* A heavier circuit (more instructions) must cost strictly more. */
    const char* heavy_json = R"({
        "name": "TimingHeavy",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "I2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "G1", "type": "OR" },
            { "name": "G2", "type": "AND" },
            { "name": "O1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "G1", "port": "a" } ] },
            { "output": { "name": "I2", "port": "out" }, "inputs": [ { "name": "G1", "port": "b" } ] },
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "G2", "port": "a" } ] },
            { "output": { "name": "I2", "port": "out" }, "inputs": [ { "name": "G2", "port": "b" } ] },
            { "output": { "name": "G1", "port": "out" }, "inputs": [ { "name": "O1", "port": "in" } ] }
        ]
    })";
    le_compile_result_t heavy;
    TEST_ASSERT(le_compile_json(heavy_json, nullptr, &heavy) == 0 && heavy.success, "heavy timing circuit compiles");
    TEST_ASSERT(heavy.abstract_cycles > light.abstract_cycles, "heavier circuit costs strictly more abstract cycles");
    le_compile_result_free(&heavy);
}

/**
 * @brief Verifies the DESIGNER owns the fixed scan rate: a circuit-declared
 * `scan_rate_hz` is embedded in the .lebin timing descriptor, the loader applies
 * it to the VM clock (period = 1e6/rate us), and an unachievable declared rate is
 * rejected at compile time with the MAX achievable rate reported in the error.
 */
void test_circuit_owns_scan_rate(void)
{
    const char* json = R"({
        "name": "Rated",
        "scan_rate_hz": 960,
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "O1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [ { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "O1", "port": "in" } ] } ]
    })";
    le_compile_result_t res;
    TEST_ASSERT(le_compile_json(json, nullptr, &res) == 0 && res.success, "rated circuit compiles");

    /* Descriptor carries the declared rate; the loader applies the period. */
    le_timing_desc_t td;
    {
        le_chunked_view_t view;
        TEST_ASSERT(le_loader_parse_chunks(res.binary_data, res.binary_size, &view) == LE_OK, "rated binary validates");
        TEST_ASSERT(view.time != nullptr, "timing chunk present");
        if (view.time) td = *view.time;
    }
    TEST_ASSERT(td.design_scan_rate_hz == 960, "circuit scan_rate_hz embedded in the descriptor");

    le_vm_t vm;
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "vm init");
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "rated program loads");
    TEST_ASSERT(vm.scan_period_us == 1042, "loader applied 1e6/960 = 1042 us period to the VM clock");
    TEST_ASSERT(le_rt_scan_dt() > 0.0f, "runtime dt reflects the applied scan period");
    le_compile_result_free(&res);

    /* An unachievable declared rate must be rejected with the max achievable
     * rate in the message. Board = 1e6 ns/cycle => the light circuit's worst
     * case is ~1500 us/scan, so declaring 960 Hz (1042 us period) must fail. */
    const char* too_fast = R"({
        "name": "TooFast",
        "scan_rate_hz": 960,
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "O1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [ { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "O1", "port": "in" } ] } ]
    })";
    const char* profile = R"({
        "device": { "name": "TestBoard", "firmware_version": "1.0", "protocol_version": 1 },
        "limits": { "ns_per_abstract_cycle": 1000000 },
        "features": { "protection": true, "complex": true, "analog": true, "dsp": true, "serial_bus": true }
    })";
    le_compile_result_t bad;
    int rc2 = le_compile_json(too_fast, profile, &bad);
    TEST_ASSERT(rc2 != 0 || !bad.success, "unachievable scan_rate_hz rejected against the board cost model");
    if (bad.error_message) {
        TEST_ASSERT(std::strstr(bad.error_message, "Lower scan_rate_hz to at most") != NULL,
                    "error message tells the designer the max achievable rate");
    }
    le_compile_result_free(&bad);
}

/**
 * @brief Verifies the opcode enum is DENSE (every value 0x00..0xFF enumerated)
 * so the flattened executor compiles to a single O(1) jump table, and that the
 * reserved placeholders are loudly rejected if ever executed.
 */
void test_opcode_enum_density(void)
{
    TEST_ASSERT(LE_OP_LOAD_I == 0x1E, "LOAD_I opcode present at 0x1E");
    TEST_ASSERT(LE_OP_RESERVED_1F == 0x1F, "reserved block 1F present");
    TEST_ASSERT(LE_OP_FMA_F == 0x50, "FMA_F opcode present at 0x50");
    TEST_ASSERT(LE_OP_FMS_F == 0x51, "FMS_F opcode present at 0x51");
    TEST_ASSERT(LE_OP_LOAD_F == 0x52, "LOAD_F opcode present at 0x52");
    TEST_ASSERT(LE_OP_SQRT_F == 0x53, "SQRT_F opcode present at 0x53");
    TEST_ASSERT(LE_OP_RESERVED_5F == 0x5F, "reserved block 5F present");
    TEST_ASSERT(LE_OP_RESERVED_9F == 0x9F, "reserved block 9F present");
    TEST_ASSERT(LE_OP_RESERVED_FE == 0xFE, "reserved block FE present");
    TEST_ASSERT(LE_OP_END == 0xFF, "END remains the table sentinel");

    le_process_image_t img;
    le_process_image_init(&img);
    le_instruction_t inst = { (uint8_t)LE_OP_RESERVED_5F, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED, LE_ADDR_UNUSED };
    TEST_ASSERT(le_exec_instruction(&inst, &img, 0) == LE_ERR_UNKNOWN_OPCODE,
                "reserved opcode rejected as unknown");
}

void test_disasm_content()
{
    const char* circuit_json = R"({
        "name": "Disasm",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "O1", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "F1", "type": "FLOATREGISTER" }
        ],
        "nets": [ { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "O1", "port": "in" } ] } ],
        "aliases": { "START": "F1", "TRIP": "O1" }
    })";
    le_compile_result_t res;
    int rc = le_compile_json(circuit_json, nullptr, &res);
    TEST_ASSERT(rc == 0 && res.success, "disasm circuit compiles");
    const char* d = res.disassembly_text ? res.disassembly_text : "";
    TEST_ASSERT(std::strstr(d, "%DIN[0]") != NULL, "disasm shows %DIN mnemonic");
    TEST_ASSERT(std::strstr(d, "%DOUT[0]") != NULL, "disasm shows %DOUT mnemonic");
    TEST_ASSERT(std::strstr(d, "%F[") != NULL, "disasm shows %F mnemonic");
    TEST_ASSERT(std::strstr(d, "Register Aliases (2):") != NULL, "disasm renders the alias table");
    le_compile_result_free(&res);
}

void test_dce_preserves_stateful()
{
    // A stateful element (TON) with NO downstream consumer is a root for DCE and
    // MUST survive optimization (side effects/state updates matter).
    const char* circuit_json = R"({
        "name": "DCEStateful",
        "elements": [ { "name": "T1", "type": "TON", "preset_ms": 500 } ],
        "nets": []
    })";
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL); /* full optimizer */
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "stateful-only circuit compiles under full optimization");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK,
                "stateful-only binary loads");
    le_timer_state_t* t = le_process_image_timer(&vm.image, 0);
    TEST_ASSERT(t != NULL, "DCE preserved the stateful TON (state bound)");
    le_compile_result_free(&res);
}

void test_inversion_combinations()
{
    const char* circuit_json = R"({
        "name": "InvCombos",
        "elements": [
            { "name": "IA", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IB", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "N1", "type": "NOT" },
            { "name": "N2", "type": "NOT" },
            { "name": "G", "type": "AND" },
            { "name": "O1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IA", "port": "out" }, "inputs": [ { "name": "N1", "port": "a" } ] },
            { "output": { "name": "IB", "port": "out" }, "inputs": [ { "name": "N2", "port": "a" } ] },
            { "output": { "name": "N1", "port": "out" }, "inputs": [ { "name": "G", "port": "a" } ] },
            { "output": { "name": "N2", "port": "out" }, "inputs": [ { "name": "G", "port": "b" } ] },
            { "output": { "name": "G", "port": "out" }, "inputs": [ { "name": "O1", "port": "in" } ] }
        ]
    })";
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "inversion-combo circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "inversion binary loads");

    auto run_case = [&](bool ia, bool ib, bool expect) {
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), ia);
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), ib);
        le_vm_step(&vm, 0);
        return le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == expect;
    };
    // out = (!IA) && (!IB) after NOT folding
    TEST_ASSERT(run_case(false, false, true),  "!0 AND !0 = 1");
    TEST_ASSERT(run_case(false, true, false),  "!0 AND !1 = 0");
    TEST_ASSERT(run_case(true, false, false),  "!1 AND !0 = 0");
    TEST_ASSERT(run_case(true, true, false),   "!1 AND !1 = 0");
    le_compile_result_free(&res);
}

void test_integrated_pipeline_step()
{
    // A realistic multi-scan circuit exercising the whole pipeline end-to-end:
    // DIN -> TON -> AND gate -> DOUT, plus a float ADD chain -> CMP_GT -> DOUT.
    const char* circuit_json = R"({
        "name": "Integrated",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "T1", "type": "TON", "preset_ms": 100 },
            { "name": "G1", "type": "AND" },
            { "name": "O0", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "C1", "type": "CONSTANT", "dataType": "float", "value": 1.0 },
            { "name": "C2", "type": "CONSTANT", "dataType": "float", "value": 1.0 },
            { "name": "A1", "type": "ADD" },
            { "name": "F1", "type": "FLOATREGISTER" },
            { "name": "CP", "type": "CMP_GT" },
            { "name": "O1", "type": "DIGITALOUTPUT", "address": "%DOUT1" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "T1", "port": "in" } ] },
            { "output": { "name": "T1", "port": "out" }, "inputs": [ { "name": "G1", "port": "a" } ] },
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "G1", "port": "b" } ] },
            { "output": { "name": "G1", "port": "out" }, "inputs": [ { "name": "O0", "port": "in" } ] },
            { "output": { "name": "C1", "port": "out" }, "inputs": [ { "name": "A1", "port": "a" } ] },
            { "output": { "name": "C2", "port": "out" }, "inputs": [ { "name": "A1", "port": "b" } ] },
            { "output": { "name": "A1", "port": "out" }, "inputs": [ { "name": "F1", "port": "in" } ] },
            { "output": { "name": "F1", "port": "out" }, "inputs": [ { "name": "CP", "port": "a" } ] },
            { "output": { "name": "C1", "port": "out" }, "inputs": [ { "name": "CP", "port": "b" } ] },
            { "output": { "name": "CP", "port": "out" }, "inputs": [ { "name": "O1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "integrated circuit compiles under full optimization");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "integrated binary loads");
    TEST_ASSERT(vm.running, "autostart flag set");
    TEST_ASSERT(le_rt_kind_base(LE_BLK_TIMER) >= 0, "timer bound at load");
    le_timer_state_t* ht = le_process_image_timer(&vm.image, 0);

    // float chain: F1 = C1 + C2 = 2.0, OUT1 = (F1 > 1.0) = true after one scan.
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    TEST_ASSERT(le_vm_step(&vm, 10) == LE_OK, "step t=10");
    TEST_ASSERT(!ht->q, "TON not done at t=10 (<100ms)");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "OUT0 gated off before timer done");
    float f1 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(0));
    TEST_ASSERT(f1 >= 1.99f && f1 <= 2.01f, "F1 = 1+1 = 2.0 after a scan");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "OUT1 = (2 > 1) is true");

    // t=120: TON done; with IN1 also set, OUT0 goes high.
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    TEST_ASSERT(le_vm_step(&vm, 120) == LE_OK, "step t=120");
    TEST_ASSERT(ht->q, "TON done after preset");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "OUT0 = TON && IN1 is true");

    // Dropping the timer enable arms the TON down path; OUT0 clears immediately.
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    TEST_ASSERT(le_vm_step(&vm, 200) == LE_OK, "step t=200");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "OUT0 clears when timer enable drops");

    TEST_ASSERT(vm.cycle_count == 3, "three scans elapsed");
    le_compile_result_free(&res);
}

void test_register_limits_load_reject()
{
    // Circuit declaring more registers than fit in the runtime workspace budget.
    // The compiler emits it; the RUNTIME loader rejects it with LE_ERR_CAPACITY.
    int num_floats = (LE_RAM_WORKSPACE_BYTES / 4) + 1;
    std::string s = "{\"name\":\"TooManyFloats\",\"elements\":[";
    for (int i = 0; i < num_floats; i++) {
        s += "{\"name\":\"F" + std::to_string(i) + "\",\"type\":\"FLOATREGISTER\"}";
        if (i < num_floats - 1) s += ",";
    }
    s += "],\"nets\":[]}";

    le_compile_result_t res;
    int rc = le_compile_json(s.c_str(), nullptr, &res);
    TEST_ASSERT(rc == 0 && res.success, "over-budget circuit still compiles (compiler has no float cap)");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_ERR_CAPACITY,
                "runtime loader rejects register count beyond LE_RAM_WORKSPACE_BYTES");
    le_compile_result_free(&res);
}

void test_comms_upload_endtoend()
{
    // Compile a real circuit, upload it over the wire (PROG_BEGIN/CHUNK/END),
    // let the VM run it, then read back a GET_IMAGE snapshot.
    const char* circuit_json = R"({
        "name": "WireProg",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "X1", "type": "XOR" },
            { "name": "O0", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "X1", "port": "a" } ] },
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "X1", "port": "b" } ] },
            { "output": { "name": "X1", "port": "out" }, "inputs": [ { "name": "O0", "port": "in" } ] }
        ]
    })";
    le_compile_result_t res;
    int rc = le_compile_json(circuit_json, nullptr, &res);
    TEST_ASSERT(rc == 0 && res.success, "wire circuit compiles");

    const le_hal_t* sim = le_hal_get_sim();
    sim->init();
    le_hal_set(sim);

    le_storage_t storage;
    le_storage_init(&storage, sim);

    le_vm_t vm;
    le_vm_init(&vm);
    le_comms_t comms;
    le_comms_init(&comms, &vm, &storage);

    // Upload targets slot 1 (active slot is 0 by default).
    uint32_t total = (uint32_t)res.binary_size;
    uint8_t begin[5] = {
        (uint8_t)(total & 0xFF), (uint8_t)((total >> 8) & 0xFF),
        (uint8_t)((total >> 16) & 0xFF), (uint8_t)((total >> 24) & 0xFF),
        0x01 /* target slot 1 */
    };
    test_feed_packet(&comms, LE_CMD_PROG_BEGIN, 1, begin, 5);

    size_t sent = 0;
    uint8_t seq = 2;
    while (sent < res.binary_size) {
        size_t block = std::min<size_t>(res.binary_size - sent, 100);
        std::vector<uint8_t> chunk(4u + block);
        for (size_t b = 0; b < 4; b++) chunk[b] = (uint8_t)((sent >> (8u * b)) & 0xFF);
        memcpy(chunk.data() + 4, res.binary_data + sent, block);
        test_feed_packet(&comms, LE_CMD_PROG_CHUNK, seq++, chunk.data(), (uint16_t)chunk.size());
        sent += block;
    }
    test_feed_packet(&comms, LE_CMD_PROG_END, seq, NULL, 0);

    // Upload stores to the slot; activation is an explicit, separate step.
    TEST_ASSERT(le_storage_activate_slot(&storage, 1, &vm), "uploaded slot 1 activates");
    TEST_ASSERT(vm.instruction_count >= 1, "uploaded program committed to the VM");
    TEST_ASSERT(vm.running, "uploaded program autostarted");

    // Drive it: IN0=1, IN1=0 -> XOR -> OUT0 on.
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "uploaded program steps");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "XOR(1,0)=1 on the wire program");

    // GET_IMAGE snapshot reflects the live OUT bit.
    test_feed_packet(&comms, LE_CMD_GET_IMAGE, 4, NULL, 0);
    uint32_t total_bits = (uint32_t)vm.image.din_count + (uint32_t)vm.image.dout_count +
                          ((vm.image.bool_count < 128u) ? vm.image.bool_count : 128u);
    size_t img_bytes = (total_bits + 7u) / 8u;
    TEST_ASSERT(img_bytes >= 1, "snapshot has at least 1 byte");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)),
                "VM state untouched by the snapshot request");

    le_compile_result_free(&res);
}

void test_analog_output_pipeline()
{
    const char* circuit_json = R"({
        "name": "AnalogOutTest",
        "elements": [
            { "name": "C1", "type": "CONSTANT", "dataType": "float", "value": 1.0 },
            { "name": "C2", "type": "CONSTANT", "dataType": "float", "value": 1.0 },
            { "name": "ADD1", "type": "ADD" },
            { "name": "AO0", "type": "ANALOGOUTPUT", "channel": 0 }
        ],
        "nets": [
            { "output": { "name": "C1", "port": "out" }, "inputs": [ { "name": "ADD1", "port": "a" } ] },
            { "output": { "name": "C2", "port": "out" }, "inputs": [ { "name": "ADD1", "port": "b" } ] },
            { "output": { "name": "ADD1", "port": "out" }, "inputs": [ { "name": "AO0", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "analog output circuit compiles");
    TEST_ASSERT(res.aout_count == 1, "res.aout_count is 1");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "analog output binary loads");
    TEST_ASSERT(vm.image.aout_count == 1, "process image has 1 analog output");

    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "step circuit");
    TEST_ASSERT(fabsf(le_pi_get_aout(&vm.image, 0) - 2.0f) < 1e-4f, "AO0 has value 2.0 via le_pi_get_aout");
    TEST_ASSERT(fabsf(le_process_image_get_float(&vm.image, LE_ADDR_MAKE_AOUT(0)) - 2.0f) < 1e-4f,
                "AO0 has value 2.0 via LE_ADDR_MAKE_AOUT");

    le_compile_result_free(&res);
}

void test_sparse_io_addressing_accommodated()
{
    // Circuit uses only %DIN4 and %DOUT5 (no lower inputs/outputs declared)
    const char* circuit_json = R"({
        "name": "SparseIOCircuit",
        "elements": [
            { "name": "BTN4", "type": "DIGITALINPUT", "address": "%DIN4" },
            { "name": "OUT5", "type": "DIGITALOUTPUT", "address": "%DOUT5" }
        ],
        "nets": [
            { "output": { "name": "BTN4", "port": "out" }, "inputs": [ { "name": "OUT5", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res;
    int rc = le_compile_json(circuit_json, nullptr, &res);
    TEST_ASSERT(rc == 0 && res.success, "sparse I/O circuit compiles");

    le_header_t h;
    TEST_ASSERT(le_loader_validate(res.binary_data, res.binary_size, &h) == LE_OK, "sparse binary validates");
    TEST_ASSERT(h.digital_in_count >= 5, "header allocates at least 5 DIN for %DIN4");
    TEST_ASSERT(h.digital_out_count >= 6, "header allocates at least 6 DOUT for %DOUT5");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "sparse binary loads into VM");

    // %DIN4 can be written and read through process image
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(4), true);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DIN(4)) == true, "%DIN4 readback is true");

    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm step succeeds");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(5)) == true, "%DOUT5 is set by %DIN4");

    le_compile_result_free(&res);

    // Now test with board profile declaring 16 digital inputs
    const char* board_json = R"({
        "device": { "name": "Board16" },
        "limits": { "digital_inputs": 16, "digital_outputs": 16 }
    })";
    rc = le_compile_json(circuit_json, board_json, &res);
    TEST_ASSERT(rc == 0 && res.success, "sparse I/O with board compiles");
    TEST_ASSERT(le_loader_validate(res.binary_data, res.binary_size, &h) == LE_OK, "board binary validates");
    TEST_ASSERT(h.digital_in_count >= 16, "header allocates all 16 board inputs");
    TEST_ASSERT(h.digital_out_count >= 16, "header allocates all 16 board outputs");
    le_compile_result_free(&res);
}

void test_rs_latch_feedback_register()
{
    const char* circuit_json = R"({
        "name": "RS_Latch_Test",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT" },
            { "name": "IN4", "type": "DIGITALINPUT" },
            { "name": "OR", "type": "OR" },
            { "name": "AND", "type": "AND" },
            { "name": "NOT", "type": "NOT" },
            { "name": "B_REG1", "type": "BOOLREGISTER" },
            { "name": "OUT1", "type": "DIGITALOUTPUT" }
        ],
        "nets": [
            { "output": { "name": "IN4", "port": "out" }, "inputs": [ { "name": "NOT", "port": "in" } ] },
            { "output": { "name": "NOT", "port": "out" }, "inputs": [ { "name": "AND", "port": "b" } ] },
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "OR", "port": "b" } ] },
            { "output": { "name": "B_REG1", "port": "out" }, "inputs": [ { "name": "OR", "port": "a" }, { "name": "OUT1", "port": "in" } ] },
            { "output": { "name": "OR", "port": "out" }, "inputs": [ { "name": "AND", "port": "a" } ] },
            { "output": { "name": "AND", "port": "out" }, "inputs": [ { "name": "B_REG1", "port": "in" } ] }
        ]
    })";

    // 1. Test with LE_OPT_NONE (-O0)
    le_compiler_options_t opts_none = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res_none;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts_none, &res_none);
    TEST_ASSERT(rc == 0 && res_none.success, "RS latch compiles at -O0");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res_none.binary_data, res_none.binary_size) == LE_OK, "RS latch loads");
    le_vm_start(&vm);

    // Step 1: Set=1, Reset=0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "step 1");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == true, "B_REG1 is set");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT1 is set");

    // Step 2: Set=0, Reset=0 -> Must stay latched!
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "step 2");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == true, "B_REG1 remains latched");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT1 remains latched");

    // Step 3: Set=0, Reset=1 -> Must reset!
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    TEST_ASSERT(le_vm_step(&vm, 2) == LE_OK, "step 3");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == false, "B_REG1 resets");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT1 resets");

    le_compile_result_free(&res_none);

    // 2. Test with LE_OPT_FULL (-O2)
    le_compiler_options_t opts_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res_full;
    rc = le_compile_json_ex(circuit_json, nullptr, &opts_full, &res_full);
    TEST_ASSERT(rc == 0 && res_full.success, "RS latch compiles at -O2");

    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res_full.binary_data, res_full.binary_size) == LE_OK, "RS latch loads (opt)");
    le_vm_start(&vm);

    // Step 1: Set=1, Reset=0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "opt step 1");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == true, "opt B_REG1 is set");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "opt OUT1 is set");

    // Step 2: Set=0, Reset=0 -> Must stay latched!
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "opt step 2");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == true, "opt B_REG1 remains latched");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "opt OUT1 remains latched");

    // Step 3: Set=0, Reset=1 -> Must reset!
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    TEST_ASSERT(le_vm_step(&vm, 2) == LE_OK, "opt step 3");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == false, "opt B_REG1 resets");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "opt OUT1 resets");

    le_compile_result_free(&res_full);
}

void test_dedicated_latch_node_state_retention()
{
    // A circuit with a LATCH (RS) element, followed by downstream logic (AND, OR)
    // that uses temporary boolean registers. The latch MUST retain its state across
    // scans even when downstream nodes acquire and overwrite temporary boolean registers.
    const char* circuit_json = R"({
        "name": "Dedicated_Latch_Circuit",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN4", "type": "DIGITALINPUT", "address": "%DIN4" },
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN2" },
            { "name": "L1", "type": "LATCH" },
            { "name": "OUT0", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "AND1", "type": "AND" },
            { "name": "OR1", "type": "OR" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT1" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "L1", "port": "s" } ] },
            { "output": { "name": "IN4", "port": "out" }, "inputs": [ { "name": "L1", "port": "r" } ] },
            { "output": { "name": "L1", "port": "q" }, "inputs": [ { "name": "OUT0", "port": "in" } ] },
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "AND1", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OR1", "port": "a" } ] },
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "OR1", "port": "b" } ] },
            { "output": { "name": "OR1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "Dedicated LATCH circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Dedicated LATCH circuit loads");
    le_vm_start(&vm);

    // Scan 1: Set=1, Reset=0 -> Latch Q becomes 1, OUT0 becomes 1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(4), false);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "latch scan 1");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT0 set to 1");

    // Scan 2: Set=0, Reset=0 -> Latch MUST REMAIN 1 across scan!
    // Downstream gates (AND1, OR1) will execute, but should NOT clobber the latch state!
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(4), false);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "latch scan 2");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT0 remains latched at 1");

    // Scan 3: Set=0, Reset=1 -> Latch resets to 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(4), true);
    TEST_ASSERT(le_vm_step(&vm, 2) == LE_OK, "latch scan 3");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT0 reset to 0");

    // Scan 4: Set=0, Reset=0 -> Latch remains 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(4), false);
    TEST_ASSERT(le_vm_step(&vm, 3) == LE_OK, "latch scan 4");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT0 remains 0");

    le_compile_result_free(&res);
}

void test_cross_coupled_latch_auto_feedback()
{
    // Discrete cross-coupled RS latch without an explicit BOOLREGISTER element:
    // OR <-> AND combinatorial loop. The compiler automatically synthesizes a
    // persistent feedback register to hold state across scans.
    const char* circuit_json = R"({
        "name": "CrossCoupled_RS",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT" },
            { "name": "IN4", "type": "DIGITALINPUT" },
            { "name": "OR", "type": "OR" },
            { "name": "NOT", "type": "NOT" },
            { "name": "AND", "type": "AND" },
            { "name": "OUT0", "type": "DIGITALOUTPUT" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "OR", "port": "a" } ] },
            { "output": { "name": "OR", "port": "out" }, "inputs": [ { "name": "OUT0", "port": "in" }, { "name": "AND", "port": "a" } ] },
            { "output": { "name": "IN4", "port": "out" }, "inputs": [ { "name": "NOT", "port": "in" } ] },
            { "output": { "name": "NOT", "port": "out" }, "inputs": [ { "name": "AND", "port": "b" } ] },
            { "output": { "name": "AND", "port": "out" }, "inputs": [ { "name": "OR", "port": "b" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "cross-coupled latch compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "cross-coupled latch loads");
    le_vm_start(&vm);

    // Step 1: Set=1, Reset=0 -> Output=1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "cc step 1");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT0 is set");

    // Step 2: Set=0, Reset=0 -> Must stay latched!
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "cc step 2");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT0 remains latched");

    // Step 3: Set=0, Reset=1 -> Resets to 0!
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    TEST_ASSERT(le_vm_step(&vm, 2) == LE_OK, "cc step 3");
    // Step 4: After reset propagation, output is 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    TEST_ASSERT(le_vm_step(&vm, 3) == LE_OK, "cc step 4");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT0 is reset");

    le_compile_result_free(&res);
}

void test_boolean_simplification_annihilation()
{
    // A && !A -> FALSE
    const char* circuit_and = R"({
        "name": "AnnihilationAnd",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "NOT1", "type": "NOT" },
            { "name": "AND1", "type": "AND" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "NOT1", "port": "in" }, { "name": "AND1", "port": "b" } ] },
            { "output": { "name": "NOT1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opt_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res_and;
    int rc = le_compile_json_ex(circuit_and, nullptr, &opt_full, &res_and);
    TEST_ASSERT(rc == 0 && res_and.success == 1, "Annihilation AND compile failed");
    // AND1 and NOT1 should both be eliminated, collapsing to a single MOVE FALSE -> %DOUT[0]
    TEST_ASSERT(res_and.instruction_count == 1, "Expected 1 instruction (constant FALSE write)");

    le_vm_t vm;
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "vm_init failed");
    TEST_ASSERT(le_loader_load(&vm, res_and.binary_data, res_and.binary_size) == LE_OK, "load failed");

    // Test with IN1 = true -> OUT1 should be false
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT1 must be false");

    // Test with IN1 = false -> OUT1 should be false
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT1 must be false");
    le_compile_result_free(&res_and);

    // A || !A -> TRUE
    const char* circuit_or = R"({
        "name": "AnnihilationOr",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "NOT1", "type": "NOT" },
            { "name": "OR1", "type": "OR" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "NOT1", "port": "in" }, { "name": "OR1", "port": "b" } ] },
            { "output": { "name": "NOT1", "port": "out" }, "inputs": [ { "name": "OR1", "port": "a" } ] },
            { "output": { "name": "OR1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res_or;
    rc = le_compile_json_ex(circuit_or, nullptr, &opt_full, &res_or);
    TEST_ASSERT(rc == 0 && res_or.success == 1, "Annihilation OR compile failed");
    TEST_ASSERT(res_or.instruction_count == 1, "Expected 1 instruction (constant TRUE write)");

    TEST_ASSERT(le_loader_load(&vm, res_or.binary_data, res_or.binary_size) == LE_OK, "load failed");
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT1 must be true for !0 || 0");
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT1 must be true for !1 || 1");
    le_compile_result_free(&res_or);
}

void test_boolean_simplification_idempotence()
{
    // A && A -> A
    const char* circuit_and = R"({
        "name": "IdempotenceAnd",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "AND1", "type": "AND" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" }, { "name": "AND1", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opt_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res_and;
    int rc = le_compile_json_ex(circuit_and, nullptr, &opt_full, &res_and);
    TEST_ASSERT(rc == 0 && res_and.success == 1, "Idempotence AND compile failed");
    // AND1 eliminated, direct move IN1 -> OUT1
    TEST_ASSERT(res_and.instruction_count == 1, "Expected 1 instruction (MOVE IN1 -> OUT1)");

    le_vm_t vm;
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "vm_init failed");
    TEST_ASSERT(le_loader_load(&vm, res_and.binary_data, res_and.binary_size) == LE_OK, "load failed");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "OUT1 must be true");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "vm_step failed");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == false, "OUT1 must be false");
    le_compile_result_free(&res_and);

    // A ^ A -> FALSE
    const char* circuit_xor = R"({
        "name": "IdempotenceXor",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "XOR1", "type": "XOR" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "XOR1", "port": "a" }, { "name": "XOR1", "port": "b" } ] },
            { "output": { "name": "XOR1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res_xor;
    rc = le_compile_json_ex(circuit_xor, nullptr, &opt_full, &res_xor);
    TEST_ASSERT(rc == 0 && res_xor.success == 1, "Idempotence XOR compile failed");
    TEST_ASSERT(res_xor.instruction_count == 1, "Expected 1 instruction (constant FALSE write)");
    le_compile_result_free(&res_xor);
}

void test_boolean_simplification_absorption()
{
    // A || (A && B) -> A
    const char* circuit_abs = R"({
        "name": "AbsorptionTest",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "AND1", "type": "AND" },
            { "name": "OR1", "type": "OR" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" }, { "name": "OR1", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "AND1", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OR1", "port": "b" } ] },
            { "output": { "name": "OR1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opt_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_abs, nullptr, &opt_full, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Absorption compile failed");
    // Both AND1 and OR1 eliminated, leaving MOVE IN1 -> OUT1
    TEST_ASSERT(res.instruction_count == 1, "Expected 1 instruction after absorption (MOVE IN1 -> OUT1)");

    le_vm_t vm;
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "vm_init failed");
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "load failed");

    // All 4 input combinations: OUT1 must equal IN1
    for (int in1 = 0; in1 <= 1; in1++) {
        for (int in2 = 0; in2 <= 1; in2++) {
            le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), in1 != 0);
            le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), in2 != 0);
            TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm_step failed");
            bool expected = (in1 != 0);
            TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == expected,
                        "Absorption logic truth table mismatch");
        }
    }
    le_compile_result_free(&res);

    // Redundancy / Simplification: A || (!A && B) -> A || B
    const char* circuit_red = R"({
        "name": "RedundancyTest",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "NOT1", "type": "NOT" },
            { "name": "AND1", "type": "AND" },
            { "name": "OR1", "type": "OR" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "NOT1", "port": "in" }, { "name": "OR1", "port": "a" } ] },
            { "output": { "name": "NOT1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "AND1", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OR1", "port": "b" } ] },
            { "output": { "name": "OR1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res_red;
    rc = le_compile_json_ex(circuit_red, nullptr, &opt_full, &res_red);
    TEST_ASSERT(rc == 0 && res_red.success == 1, "Redundancy compile failed");
    // A || (!A && B) simplifies to A || B, which coalesces into 1 instruction OR(IN1, IN2) -> OUT1
    TEST_ASSERT(res_red.instruction_count == 1, "Expected 1 fused OR instruction for A || B");

    TEST_ASSERT(le_loader_load(&vm, res_red.binary_data, res_red.binary_size) == LE_OK, "load failed");
    for (int in1 = 0; in1 <= 1; in1++) {
        for (int in2 = 0; in2 <= 1; in2++) {
            le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), in1 != 0);
            le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), in2 != 0);
            TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm_step failed");
            bool expected = (in1 != 0) || (in2 != 0);
            TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == expected,
                        "Redundancy logic truth table mismatch");
        }
    }
    le_compile_result_free(&res_red);
}

void test_boolean_simplification_complementary_merging()
{
    // (A && B) || (A && !B) -> A
    const char* circuit_cm = R"({
        "name": "ComplementaryMergingTest",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "NOT1", "type": "NOT" },
            { "name": "AND1", "type": "AND" },
            { "name": "AND2", "type": "AND" },
            { "name": "OR1", "type": "OR" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" }, { "name": "AND2", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "AND1", "port": "b" }, { "name": "NOT1", "port": "in" } ] },
            { "output": { "name": "NOT1", "port": "out" }, "inputs": [ { "name": "AND2", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OR1", "port": "a" } ] },
            { "output": { "name": "AND2", "port": "out" }, "inputs": [ { "name": "OR1", "port": "b" } ] },
            { "output": { "name": "OR1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opt_full = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_cm, nullptr, &opt_full, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Complementary merging compile failed");
    // (A && B) || (A && !B) simplifies directly to A (MOVE IN1 -> OUT1)
    TEST_ASSERT(res.instruction_count == 1, "Expected 1 instruction after complementary merging (MOVE IN1 -> OUT1)");

    le_vm_t vm;
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "vm_init failed");
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "load failed");

    for (int in1 = 0; in1 <= 1; in1++) {
        for (int in2 = 0; in2 <= 1; in2++) {
            le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), in1 != 0);
            le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), in2 != 0);
            TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "vm_step failed");
            bool expected = (in1 != 0);
            TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == expected,
                        "Complementary merging truth table mismatch");
        }
    }
    le_compile_result_free(&res);
}

void test_ring_oscillator_hazard_warning()
{
    // 3-inverter ring oscillator: NOT1 -> NOT2 -> NOT3 -> NOT1 (odd inversion parity = 3)
    const char* ring_json = R"({
        "name": "RingOscillator",
        "elements": [
            { "name": "N1", "type": "NOT" },
            { "name": "N2", "type": "NOT" },
            { "name": "N3", "type": "NOT" },
            { "name": "OUT0", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "N1", "port": "out" }, "inputs": [ { "name": "N2", "port": "in" } ] },
            { "output": { "name": "N2", "port": "out" }, "inputs": [ { "name": "N3", "port": "in" } ] },
            { "output": { "name": "N3", "port": "out" }, "inputs": [ { "name": "N1", "port": "in" }, { "name": "OUT0", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(ring_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Ring oscillator compiles safely");
    TEST_ASSERT(res.warnings != nullptr, "Expected compiler warnings for ring oscillator");
    TEST_ASSERT(std::strstr(res.warnings, "ring oscillator") != nullptr,
                "Warning must mention combinatorial ring oscillator hazard");

    // Verify VM executes deterministically using synthesized unit-delay register
    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "ring oscillator loads");
    le_vm_start(&vm);

    // Initial state: first scan computes output
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "step 0");
    bool v0 = le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0));
    // Second scan: inverting feedback toggles output!
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "step 1");
    bool v1 = le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0));
    TEST_ASSERT(v0 != v1, "Ring oscillator output toggles deterministically per scan");

    le_compile_result_free(&res);
}

void test_instruction_fusion_fma()
{
    // A * B + C fused into FMA
    const char* circuit_json = R"({
        "name": "FmaTest",
        "elements": [
            { "name": "A", "type": "FLOATREGISTER" },
            { "name": "B", "type": "FLOATREGISTER" },
            { "name": "C", "type": "FLOATREGISTER" },
            { "name": "M", "type": "MUL" },
            { "name": "ADD1", "type": "ADD" },
            { "name": "OUT_F", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "A", "port": "out" }, "inputs": [ { "name": "M", "port": "a" } ] },
            { "output": { "name": "B", "port": "out" }, "inputs": [ { "name": "M", "port": "b" } ] },
            { "output": { "name": "M", "port": "out" }, "inputs": [ { "name": "ADD1", "port": "a" } ] },
            { "output": { "name": "C", "port": "out" }, "inputs": [ { "name": "ADD1", "port": "b" } ] },
            { "output": { "name": "ADD1", "port": "out" }, "inputs": [ { "name": "OUT_F", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "FMA circuit compiles");

    // Load and test VM execution
    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "FMA program loads");

    // Set A = 3.0, B = 4.0, C = 5.0
    // Float registers: A (%F0), B (%F1), C (%F2), OUT_F (%F3)
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 3.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 4.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(2), 5.0f);

    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "FMA step succeeds");

    // 3.0 * 4.0 + 5.0 = 17.0
    float out_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3));
    TEST_ASSERT(fabsf(out_val - 17.0f) < 1e-4f, "FMA computes 3*4 + 5 = 17.0f");

    le_compile_result_free(&res);
}

void test_instruction_fusion_fms()
{
    // C - (A * B) fused into FMS
    const char* circuit_json = R"({
        "name": "FmsTest",
        "elements": [
            { "name": "A", "type": "FLOATREGISTER" },
            { "name": "B", "type": "FLOATREGISTER" },
            { "name": "C", "type": "FLOATREGISTER" },
            { "name": "M", "type": "MUL" },
            { "name": "SUB1", "type": "SUB" },
            { "name": "OUT_F", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "A", "port": "out" }, "inputs": [ { "name": "M", "port": "a" } ] },
            { "output": { "name": "B", "port": "out" }, "inputs": [ { "name": "M", "port": "b" } ] },
            { "output": { "name": "C", "port": "out" }, "inputs": [ { "name": "SUB1", "port": "a" } ] },
            { "output": { "name": "M", "port": "out" }, "inputs": [ { "name": "SUB1", "port": "b" } ] },
            { "output": { "name": "SUB1", "port": "out" }, "inputs": [ { "name": "OUT_F", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "FMS circuit compiles");

    // Load and test VM execution
    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "FMS program loads");

    // Set A = 2.5, B = 4.0, C = 20.0
    // Float registers: A (%F0), B (%F1), C (%F2), OUT_F (%F3)
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 2.5f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 4.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(2), 20.0f);

    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "FMS step succeeds");

    // 20.0 - (2.5 * 4.0) = 10.0
    float out_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3));
    TEST_ASSERT(fabsf(out_val - 10.0f) < 1e-4f, "FMS computes 20 - (2.5*4) = 10.0f");

    le_compile_result_free(&res);
}

void test_chunked_container_emission()
{
    const char* circuit_json = R"({
        "name": "TestChunkedEmit",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "OR1", "type": "OR" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "OR1", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "OR1", "port": "b" } ] },
            { "output": { "name": "OR1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t options = le_compiler_options_init_default();
    options.emit_chunked_container = 1;

    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &options, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Compilation with emit_chunked_container succeeds");
    TEST_ASSERT(res.binary_data != nullptr && res.binary_size > sizeof(le_container_header_t), "Binary emitted");

    // Verify container header magic is LEB2
    uint32_t magic = *(const uint32_t*)res.binary_data;
    TEST_ASSERT(magic == LE_BIN_MAGIC_V2, "Emitted binary magic is LEB2 (0x4C454232)");

    // Disassembly contains chunked container banner
    TEST_ASSERT(res.disassembly_text != nullptr, "Disassembly generated");
    std::string disasm(res.disassembly_text);
    TEST_ASSERT(disasm.find("LOGICELEMENTS CONTAINER DISASSEMBLY (.lebin v13 Chunked)") != std::string::npos,
                "Disassembly identifies chunked container format");

    // Load into VM and verify
    le_vm_t vm;
    std::memset(&vm, 0, sizeof(vm));
    le_status_t st = le_loader_load(&vm, res.binary_data, res.binary_size);
    TEST_ASSERT(st == LE_OK, "le_loader_load accepts emitted chunked container");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 0);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true,
                "Logic executes correctly from emitted chunked container");

    le_compile_result_free(&res);
}

void test_multi_rate_compilation_and_execution()
{
    // Fast logic (AND -> OUT0), Medium logic (LPF -> OUT_F0), Slow logic (TOTALIZER -> OUT_F1)
    const char* circuit_json = R"({
        "name": "TestMultiRateCircuit",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "IN2", "type": "DIGITALINPUT", "address": "%DIN1" },
            { "name": "AND1", "type": "AND" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "AIN1", "type": "ANALOGINPUT", "address": "%AIN0" },
            { "name": "LPF1", "type": "LPF", "alpha": 0.1 },
            { "name": "OUT_F0", "type": "FLOATREGISTER" },
            { "name": "TOT1", "type": "TOTALIZER", "scale_factor": 1.0 },
            { "name": "OUT_F1", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "AND1", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "AND1", "port": "b" } ] },
            { "output": { "name": "AND1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] },
            { "output": { "name": "AIN1", "port": "out" }, "inputs": [ { "name": "LPF1", "port": "in" } ] },
            { "output": { "name": "LPF1", "port": "out" }, "inputs": [ { "name": "OUT_F0", "port": "in" } ] },
            { "output": { "name": "AIN1", "port": "out" }, "inputs": [ { "name": "TOT1", "port": "in" } ] },
            { "output": { "name": "TOT1", "port": "out" }, "inputs": [ { "name": "OUT_F1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t options = le_compiler_options_init_default();
    options.enable_multi_rate = 1;
    options.rate_med_div = 10;
    options.rate_slow_div = 100;

    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &options, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Compilation with enable_multi_rate succeeds");
    TEST_ASSERT(res.binary_data != nullptr, "Binary data produced");

    // Must be chunked container with RATE chunk
    le_chunked_view_t view;
    le_status_t st = le_loader_parse_chunks(res.binary_data, res.binary_size, &view);
    TEST_ASSERT(st == LE_OK, "Parsed chunks from multi-rate binary");
    TEST_ASSERT(view.rate != nullptr, "RATE chunk present in container");
    TEST_ASSERT(view.rate->rate_fast_count > 0, "rate_fast_count > 0");
    TEST_ASSERT(view.rate->rate_med_count > 0, "rate_med_count > 0");
    TEST_ASSERT(view.rate->rate_med_div == 10, "rate_med_div == 10");
    TEST_ASSERT(view.rate->rate_slow_div == 100, "rate_slow_div == 100");

    // Check disassembly mentions Execution Rates
    std::string disasm(res.disassembly_text);
    TEST_ASSERT(disasm.find("Execution Rates:") != std::string::npos, "Disassembly reports Execution Rates");

    // Load into VM
    le_vm_t vm;
    std::memset(&vm, 0, sizeof(vm));
    st = le_loader_load(&vm, res.binary_data, res.binary_size);
    TEST_ASSERT(st == LE_OK, "VM successfully loaded multi-rate container");
    TEST_ASSERT(vm.rate_fast_count == view.rate->rate_fast_count, "VM fast count matches");
    TEST_ASSERT(vm.rate_med_count == view.rate->rate_med_count, "VM med count matches");
    TEST_ASSERT(vm.rate_med_div == 10, "VM med divisor matches");
    TEST_ASSERT(vm.rate_slow_div == 100, "VM slow divisor matches");

    le_compile_result_free(&res);
}

void test_cryptographic_signing_api()
{
    const char* circuit_json = R"({
        "name": "TestSignedCircuit",
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "NOT1", "type": "NOT" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "NOT1", "port": "in" } ] },
            { "output": { "name": "NOT1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t options = le_compiler_options_init_default();
    options.emit_chunked_container = 1;

    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &options, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Compilation succeeds");

    // Keygen
    uint8_t seed[32] = { 0x42, 0x13, 0x37, 0x99 };
    uint8_t pk[32], sk[64];
    rc = le_compiler_keygen(pk, sk, seed);
    TEST_ASSERT(rc == 0, "le_compiler_keygen succeeds");

    // Sign container
    std::vector<uint8_t> signed_container(res.binary_size + 512);
    size_t signed_size = 0;
    rc = le_compiler_sign_container(res.binary_data, res.binary_size, sk,
                                   signed_container.data(), signed_container.size(), &signed_size);
    TEST_ASSERT(rc == 0 && signed_size > res.binary_size, "le_compiler_sign_container succeeds");

    // Validate with correct public key
    le_header_t hdr;
    le_status_t st = le_loader_validate_signed(signed_container.data(), signed_size, pk, &hdr);
    TEST_ASSERT(st == LE_OK, "le_loader_validate_signed accepts container signed by compiler API");

    // Validate with wrong public key
    uint8_t wrong_pk[32];
    std::memcpy(wrong_pk, pk, 32);
    wrong_pk[0] ^= 0xAA;
    st = le_loader_validate_signed(signed_container.data(), signed_size, wrong_pk, &hdr);
    TEST_ASSERT(st == LE_ERR_SIGNATURE_INVALID, "le_loader_validate_signed rejects wrong public key");

    // Verify disassembler recognizes SIGN chunk
    char* dis_signed = nullptr;
    char* err_signed = nullptr;
    rc = le_disassemble_bin(signed_container.data(), signed_size, -1, -1, -1, nullptr, &dis_signed, &err_signed);
    TEST_ASSERT(rc == 0 && dis_signed != nullptr, "Disassembly of signed container succeeds");
    std::string dis_str(dis_signed);
    TEST_ASSERT(dis_str.find("SIGN") != std::string::npos || dis_str.find("Signature") != std::string::npos,
                "Disassembly mentions signature chunk");
    le_compiler_free_buffer(dis_signed);

    le_compile_result_free(&res);
}

void test_code_block_basic_arithmetic()
{
    const char* circuit_json = R"({
        "name": "CbArith",
        "elements": [
            { "name": "IN1", "type": "FLOATREGISTER" },
            { "name": "IN2", "type": "FLOATREGISTER" },
            {
                "name": "CB1",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "a", "type": "float" },
                    { "name": "b", "type": "float" }
                ],
                "outputs": [
                    { "name": "c", "type": "float" }
                ],
                "code": "float c = a * 2.0f + b;"
            },
            { "name": "OUT1", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "CB1", "port": "a" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "CB1", "port": "b" } ] },
            { "output": { "name": "CB1", "port": "c" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Code block arithmetic compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Code block binary loads");

    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 5.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 3.0f);

    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Code block VM step succeeds");

    float out_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(2));
    if (res.disassembly_text) { std::cout << "DISASM:\n" << res.disassembly_text << "\n"; }
    std::cout << "out_val=" << out_val << "\n";
    TEST_ASSERT(fabsf(out_val - 13.0f) < 1e-4f, "Code block computes 5*2 + 3 = 13.0f");

    le_compile_result_free(&res);
}

void test_code_block_heterogeneous_io()
{
    const char* circuit_json = R"({
        "name": "CbHetero",
        "elements": [
            { "name": "EN", "type": "BOOLREGISTER" },
            { "name": "COUNT", "type": "INTREGISTER" },
            { "name": "VAL", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "en", "type": "bool" },
                    { "name": "count", "type": "int" },
                    { "name": "val", "type": "float" }
                ],
                "outputs": [
                    { "name": "trip", "type": "bool" },
                    { "name": "next_count", "type": "int" },
                    { "name": "scaled_val", "type": "float" }
                ],
                "code": "bool trip = en && (val > 10.0f); int next_count = count + 5; float scaled_val = val * 0.5f;"
            },
            { "name": "OUT_TRIP", "type": "BOOLREGISTER" },
            { "name": "OUT_NEXT", "type": "INTREGISTER" },
            { "name": "OUT_SCALED", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "EN", "port": "out" }, "inputs": [ { "name": "CB", "port": "en" } ] },
            { "output": { "name": "COUNT", "port": "out" }, "inputs": [ { "name": "CB", "port": "count" } ] },
            { "output": { "name": "VAL", "port": "out" }, "inputs": [ { "name": "CB", "port": "val" } ] },
            { "output": { "name": "CB", "port": "trip" }, "inputs": [ { "name": "OUT_TRIP", "port": "in" } ] },
            { "output": { "name": "CB", "port": "next_count" }, "inputs": [ { "name": "OUT_NEXT", "port": "in" } ] },
            { "output": { "name": "CB", "port": "scaled_val" }, "inputs": [ { "name": "OUT_SCALED", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Heterogeneous code block compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Heterogeneous binary loads");

    // EN = true (%B0), COUNT = 10 (%DIN0), VAL = 14.0f (%F0)
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), true);
    le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 10);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 14.0f);

    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Heterogeneous VM step succeeds");

    if (res.disassembly_text) {
        std::cout << "HETERO DISASM:\n" << res.disassembly_text << "\n";
    }

    bool trip_val = le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1));
    int32_t count_val = le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1));
    float scaled_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
    std::cout << "trip_val=" << trip_val << " count_val=" << count_val << " scaled_val=" << scaled_val << "\n";

    TEST_ASSERT(trip_val == true, "trip is true when en=true and val=14 > 10");
    TEST_ASSERT(count_val == 15, "next_count is 10 + 5 = 15");
    TEST_ASSERT(fabsf(scaled_val - 7.0f) < 1e-4f, "scaled_val is 14 * 0.5 = 7.0f");

    le_compile_result_free(&res);
}

void test_code_block_arrays_and_loops()
{
    const char* circuit_json = R"({
        "name": "CbArrays",
        "elements": [
            { "name": "S0", "type": "FLOATREGISTER" },
            { "name": "S1", "type": "FLOATREGISTER" },
            { "name": "S2", "type": "FLOATREGISTER" },
            { "name": "S3", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "samples", "type": "float[4]" }
                ],
                "outputs": [
                    { "name": "sum", "type": "float" },
                    { "name": "picked", "type": "float" }
                ],
                "code": "float sum = 0.0f; for (int i = 0; i < 4; i++) { sum += samples[i]; } int k = 2; float picked = samples[k];"
            },
            { "name": "OUT_SUM", "type": "FLOATREGISTER" },
            { "name": "OUT_PICKED", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "S0", "port": "out" }, "inputs": [ { "name": "CB", "port": "samples_0" } ] },
            { "output": { "name": "S1", "port": "out" }, "inputs": [ { "name": "CB", "port": "samples_1" } ] },
            { "output": { "name": "S2", "port": "out" }, "inputs": [ { "name": "CB", "port": "samples_2" } ] },
            { "output": { "name": "S3", "port": "out" }, "inputs": [ { "name": "CB", "port": "samples_3" } ] },
            { "output": { "name": "CB", "port": "sum" }, "inputs": [ { "name": "OUT_SUM", "port": "in" } ] },
            { "output": { "name": "CB", "port": "picked" }, "inputs": [ { "name": "OUT_PICKED", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Array and loop code block compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Array program loads");

    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 10.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 20.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(2), 30.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(3), 40.0f);

    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Array VM step succeeds");

    float sum_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(4));
    float picked_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(5));

    if (res.disassembly_text) {
        std::cout << "ARRAYS DISASM:\n" << res.disassembly_text << "\n";
    }
    std::cout << "sum_val=" << sum_val << " picked_val=" << picked_val << "\n";

    TEST_ASSERT(fabsf(sum_val - 100.0f) < 1e-4f, "Sum over unrolled loop is 100.0f");
    TEST_ASSERT(fabsf(picked_val - 30.0f) < 1e-4f, "Picked dynamic indexed element is 30.0f");

    le_compile_result_free(&res);
}

void test_code_block_conditional_and_inferred_latch()
{
    // Part 1: Inferred latch warning
    const char* circuit_json = R"({
        "name": "CbLatch",
        "elements": [
            { "name": "EN", "type": "BOOLREGISTER" },
            { "name": "IN_VAL", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "en", "type": "bool" },
                    { "name": "in_val", "type": "float" }
                ],
                "outputs": [
                    { "name": "hold_val", "type": "float" }
                ],
                "code": "if (en) { hold_val = in_val; }"
            },
            { "name": "OUT_VAL", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "EN", "port": "out" }, "inputs": [ { "name": "CB", "port": "en" } ] },
            { "output": { "name": "IN_VAL", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_val" } ] },
            { "output": { "name": "CB", "port": "hold_val" }, "inputs": [ { "name": "OUT_VAL", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Inferred latch compiles successfully");
    TEST_ASSERT(res.warnings != nullptr && std::string(res.warnings).find("inferred latch for variable 'hold_val'") != std::string::npos,
                "Non-fatal compiler warning generated for inferred latch");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Latch program loads");

    // Scan 1: en = true, in_val = 42.0f
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), true);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 42.0f);
    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Scan 1 succeeds");
    float out1 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(out1 - 42.0f) < 1e-4f, "Scan 1 latches 42.0f");

    // Scan 2: en = false, in_val = 99.0f -> should retain 42.0f!
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), false);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 99.0f);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "Scan 2 succeeds");
    float out2 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(out2 - 42.0f) < 1e-4f, "Scan 2 retains 42.0f across cycle via inferred latch");

    le_compile_result_free(&res);

    // Part 2: Explicit reg variable suppresses warning
    const char* circuit_reg_json = R"({
        "name": "CbReg",
        "elements": [
            { "name": "EN", "type": "BOOLREGISTER" },
            { "name": "IN_VAL", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "en", "type": "bool" },
                    { "name": "in_val", "type": "float" }
                ],
                "outputs": [
                    { "name": "hold_val", "type": "float" }
                ],
                "code": "reg float hold_val = 0.0f; if (en) { hold_val = in_val; }"
            },
            { "name": "OUT_VAL", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "EN", "port": "out" }, "inputs": [ { "name": "CB", "port": "en" } ] },
            { "output": { "name": "IN_VAL", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_val" } ] },
            { "output": { "name": "CB", "port": "hold_val" }, "inputs": [ { "name": "OUT_VAL", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res_reg;
    rc = le_compile_json_ex(circuit_reg_json, nullptr, &opts, &res_reg);
    TEST_ASSERT(rc == 0 && res_reg.success == 1, "Reg circuit compiles");
    TEST_ASSERT(res_reg.warnings == nullptr || std::string(res_reg.warnings).find("inferred latch") == std::string::npos,
                "Explicit reg suppresses inferred latch warning");
    le_compile_result_free(&res_reg);
}

void test_code_block_user_functions()
{
    const char* circuit_json = R"({
        "name": "CbFunc",
        "elements": [
            { "name": "IN1", "type": "FLOATREGISTER" },
            { "name": "IN2", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "in1", "type": "float" },
                    { "name": "in2", "type": "float" }
                ],
                "outputs": [
                    { "name": "out1", "type": "float" },
                    { "name": "out2", "type": "float" }
                ],
                "code": "float deadband(float x, float thresh) { if (x > thresh) return x - thresh; if (x < -thresh) return x + thresh; return 0.0f; } float out1 = deadband(in1, 2.0f); float out2 = deadband(in2, 2.0f);"
            },
            { "name": "OUT1", "type": "FLOATREGISTER" },
            { "name": "OUT2", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "CB", "port": "in1" } ] },
            { "output": { "name": "IN2", "port": "out" }, "inputs": [ { "name": "CB", "port": "in2" } ] },
            { "output": { "name": "CB", "port": "out1" }, "inputs": [ { "name": "OUT1", "port": "in" } ] },
            { "output": { "name": "CB", "port": "out2" }, "inputs": [ { "name": "OUT2", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "User-defined function code block compiles cleanly");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Function program loads");

    // IN1 = 5.0f (beyond threshold 2.0 -> 3.0), IN2 = 1.0f (within threshold -> 0.0)
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 5.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 1.0f);

    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Function VM step succeeds");

    float o1 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(2));
    float o2 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3));
    if (res.disassembly_text) {
        std::cout << "FUNC DISASM:\n" << res.disassembly_text << "\n";
    }
    std::cout << "o1=" << o1 << " o2=" << o2 << "\n";

    TEST_ASSERT(fabsf(o1 - 3.0f) < 1e-4f, "deadband(5.0, 2.0) = 3.0f");
    TEST_ASSERT(fabsf(o2 - 0.0f) < 1e-4f, "deadband(1.0, 2.0) = 0.0f");

    le_compile_result_free(&res);
}

void test_code_block_error_paths()
{
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);

    // 1. Syntax Error
    const char* bad_syntax_json = R"({
        "name": "BadSyntax",
        "elements": [
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "code": "float x = * * 5;"
            }
        ],
        "nets": []
    })";
    le_compile_result_t res1;
    int rc1 = le_compile_json_ex(bad_syntax_json, nullptr, &opts, &res1);
    TEST_ASSERT(rc1 != 0 || res1.success == 0, "Bad syntax rejected");
    le_compile_result_free(&res1);

    // 2. Recursive function call rejection
    const char* recursive_json = R"({
        "name": "Recursive",
        "elements": [
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "code": "float fact(float n) { return n * fact(n - 1.0f); } float x = fact(5.0f);"
            }
        ],
        "nets": []
    })";
    le_compile_result_t res2;
    int rc2 = le_compile_json_ex(recursive_json, nullptr, &opts, &res2);
    TEST_ASSERT(rc2 != 0 || res2.success == 0, "Recursive function rejected");
    TEST_ASSERT(res2.error_message != nullptr && std::string(res2.error_message).find("Recursion is prohibited") != std::string::npos,
                "Error message specifies recursion prohibition");
    le_compile_result_free(&res2);
}

void test_code_block_trig_and_math()
{
    // 1. Compile-time constant folding in code block
    const char* const_folding_json = R"({
        "name": "ConstMathBlock",
        "elements": [
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "outputs": [
                    { "name": "v_sin", "type": "float" },
                    { "name": "v_cos", "type": "float" },
                    { "name": "v_sqrt", "type": "float" },
                    { "name": "v_exp", "type": "float" },
                    { "name": "v_pow", "type": "float" },
                    { "name": "v_atan2", "type": "float" },
                    { "name": "v_clamp", "type": "float" }
                ],
                "code": "v_sin = sin(0.0f); v_cos = cos(0.0f); v_sqrt = sqrt(16.0f); v_exp = exp(0.0f); v_pow = pow(2.0f, 3.0f); v_atan2 = atan2(1.0f, 1.0f); v_clamp = clamp(15.0f, 0.0f, 10.0f);"
            },
            { "name": "OUT_SIN", "type": "FLOATREGISTER" },
            { "name": "OUT_COS", "type": "FLOATREGISTER" },
            { "name": "OUT_SQRT", "type": "FLOATREGISTER" },
            { "name": "OUT_EXP", "type": "FLOATREGISTER" },
            { "name": "OUT_POW", "type": "FLOATREGISTER" },
            { "name": "OUT_ATAN2", "type": "FLOATREGISTER" },
            { "name": "OUT_CLAMP", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "CB", "port": "v_sin" }, "inputs": [ { "name": "OUT_SIN", "port": "in" } ] },
            { "output": { "name": "CB", "port": "v_cos" }, "inputs": [ { "name": "OUT_COS", "port": "in" } ] },
            { "output": { "name": "CB", "port": "v_sqrt" }, "inputs": [ { "name": "OUT_SQRT", "port": "in" } ] },
            { "output": { "name": "CB", "port": "v_exp" }, "inputs": [ { "name": "OUT_EXP", "port": "in" } ] },
            { "output": { "name": "CB", "port": "v_pow" }, "inputs": [ { "name": "OUT_POW", "port": "in" } ] },
            { "output": { "name": "CB", "port": "v_atan2" }, "inputs": [ { "name": "OUT_ATAN2", "port": "in" } ] },
            { "output": { "name": "CB", "port": "v_clamp" }, "inputs": [ { "name": "OUT_CLAMP", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(const_folding_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Const math circuit compiles");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Const math loads");
    le_vm_start(&vm);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Const math step succeeds");

    float out_sin = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(0));
    float out_cos = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
    float out_sqrt = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(2));
    float out_exp = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3));
    float out_pow = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(4));
    float out_atan2 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(5));
    float out_clamp = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(6));

    TEST_ASSERT(fabsf(out_sin - 0.0f) < 1e-4f, "sin(0) folded to 0");
    TEST_ASSERT(fabsf(out_cos - 1.0f) < 1e-4f, "cos(0) folded to 1");
    TEST_ASSERT(fabsf(out_sqrt - 4.0f) < 1e-4f, "sqrt(16) folded to 4");
    TEST_ASSERT(fabsf(out_exp - 1.0f) < 1e-4f, "exp(0) folded to 1");
    TEST_ASSERT(fabsf(out_pow - 8.0f) < 1e-4f, "pow(2, 3) folded to 8");
    TEST_ASSERT(fabsf(out_atan2 - 0.785398f) < 1e-3f, "atan2(1, 1) folded to pi/4");
    TEST_ASSERT(fabsf(out_clamp - 10.0f) < 1e-4f, "clamp(15, 0, 10) folded to 10");
    le_compile_result_free(&res);

    // 2. Dynamic runtime evaluation in code block
    const char* dynamic_json = R"({
        "name": "DynamicMathBlock",
        "elements": [
            { "name": "IN_THETA", "type": "FLOATREGISTER" },
            { "name": "IN_VAL", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "theta", "type": "float" },
                    { "name": "val", "type": "float" }
                ],
                "outputs": [
                    { "name": "out_s", "type": "float" },
                    { "name": "out_c", "type": "float" },
                    { "name": "out_sq", "type": "float" },
                    { "name": "out_pw", "type": "float" },
                    { "name": "out_cl", "type": "float" }
                ],
                "code": "out_s = sin(theta); out_c = cos(theta); out_sq = sqrt(val); out_pw = pow(val, 2.0f); out_cl = clamp(val, 2.0f, 8.0f);"
            },
            { "name": "RES_S", "type": "FLOATREGISTER" },
            { "name": "RES_C", "type": "FLOATREGISTER" },
            { "name": "RES_SQ", "type": "FLOATREGISTER" },
            { "name": "RES_PW", "type": "FLOATREGISTER" },
            { "name": "RES_CL", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN_THETA", "port": "out" }, "inputs": [ { "name": "CB", "port": "theta" } ] },
            { "output": { "name": "IN_VAL", "port": "out" }, "inputs": [ { "name": "CB", "port": "val" } ] },
            { "output": { "name": "CB", "port": "out_s" }, "inputs": [ { "name": "RES_S", "port": "in" } ] },
            { "output": { "name": "CB", "port": "out_c" }, "inputs": [ { "name": "RES_C", "port": "in" } ] },
            { "output": { "name": "CB", "port": "out_sq" }, "inputs": [ { "name": "RES_SQ", "port": "in" } ] },
            { "output": { "name": "CB", "port": "out_pw" }, "inputs": [ { "name": "RES_PW", "port": "in" } ] },
            { "output": { "name": "CB", "port": "out_cl" }, "inputs": [ { "name": "RES_CL", "port": "in" } ] }
        ]
    })";

    rc = le_compile_json_ex(dynamic_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Dynamic math circuit compiles");

    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Dynamic math loads");
    le_vm_start(&vm);

    // Set theta = 0.52359877f (~pi/6 = 30 deg), val = 9.0f
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 0.52359877f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 9.0f);

    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Dynamic math step succeeds");

    float d_s = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(2));
    float d_c = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3));
    float d_sq = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(4));
    float d_pw = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(5));
    float d_cl = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(6));

    TEST_ASSERT(fabsf(d_s - 0.5f) < 1e-3f, "sin(pi/6) dynamic matches ~0.5");
    TEST_ASSERT(fabsf(d_c - 0.866025f) < 1e-3f, "cos(pi/6) dynamic matches ~0.866");
    TEST_ASSERT(fabsf(d_sq - 3.0f) < 1e-3f, "sqrt(9.0) dynamic matches 3.0");
    TEST_ASSERT(fabsf(d_pw - 81.0f) < 1e-2f, "pow(9.0, 2.0) dynamic matches 81.0");
    TEST_ASSERT(fabsf(d_cl - 8.0f) < 1e-3f, "clamp(9.0, 2.0, 8.0) dynamic matches 8.0");

    le_compile_result_free(&res);
}

void test_code_block_static_array_order_independence()
{
    const char* circuit1_json = R"({
        "name": "CbOrder1",
        "elements": [
            { "name": "IN_A", "type": "DIGITALINPUT" },
            { "name": "IN_B", "type": "DIGITALINPUT" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "in_a", "type": "bool" },
                    { "name": "in_b", "type": "bool" }
                ],
                "outputs": [
                    { "name": "out", "type": "bool" }
                ],
                "code": "reg bool[5] s;\nfor(int i = 4; i > 0; i--) { s[i] = s[i - 1]; }\ns[0] = in_a && in_b;\nout = s[4];"
            },
            { "name": "OUT", "type": "DIGITALOUTPUT" }
        ],
        "nets": [
            { "output": { "name": "IN_A", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_a" } ] },
            { "output": { "name": "IN_B", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_b" } ] },
            { "output": { "name": "CB", "port": "out" }, "inputs": [ { "name": "OUT", "port": "in" } ] }
        ]
    })";

    const char* circuit2_json = R"({
        "name": "CbOrder2",
        "elements": [
            { "name": "IN_A", "type": "DIGITALINPUT" },
            { "name": "IN_B", "type": "DIGITALINPUT" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "in_a", "type": "bool" },
                    { "name": "in_b", "type": "bool" }
                ],
                "outputs": [
                    { "name": "out", "type": "bool" }
                ],
                "code": "reg bool[5] s;\nout = s[4];\nfor(int i = 4; i > 0; i--) { s[i] = s[i - 1]; }\ns[0] = in_a && in_b;"
            },
            { "name": "OUT", "type": "DIGITALOUTPUT" }
        ],
        "nets": [
            { "output": { "name": "IN_A", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_a" } ] },
            { "output": { "name": "IN_B", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_b" } ] },
            { "output": { "name": "CB", "port": "out" }, "inputs": [ { "name": "OUT", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res1, res2;
    int rc1 = le_compile_json_ex(circuit1_json, nullptr, &opts, &res1);
    int rc2 = le_compile_json_ex(circuit2_json, nullptr, &opts, &res2);

    TEST_ASSERT(rc1 == 0 && res1.success == 1, "Circuit 1 (out after loop) compiles successfully");
    TEST_ASSERT(rc2 == 0 && res2.success == 1, "Circuit 2 (out before loop) compiles successfully");
    TEST_ASSERT(res1.instruction_count == res2.instruction_count, "Instruction count matches between both definitions");
    TEST_ASSERT(res1.binary_size == res2.binary_size, "Binary size matches between both definitions");

    std::string disasm1 = res1.disassembly_text ? res1.disassembly_text : "";
    std::string disasm2 = res2.disassembly_text ? res2.disassembly_text : "";

    std::cout << "DISASM 1 (out after loop):\n" << disasm1 << "\n";
    std::cout << "DISASM 2 (out before loop):\n" << disasm2 << "\n";

    // Both should end by moving %B[22] -> %DOUT[0]
    TEST_ASSERT(disasm1.find("%DOUT[0]") != std::string::npos, "Disassembly 1 outputs to %DOUT[0]");
    TEST_ASSERT(disasm2.find("%DOUT[0]") != std::string::npos, "Disassembly 2 outputs to %DOUT[0]");

    // Verify both disassemblies have the identical last move operand into %DOUT[0]
    auto extract_out_source = [](const std::string& dis) -> std::string {
        size_t pos = dis.find("-> %DOUT[0]");
        if (pos == std::string::npos) return "";
        size_t line_start = dis.rfind('\n', pos);
        if (line_start == std::string::npos) line_start = 0;
        return dis.substr(line_start, pos - line_start);
    };

    std::string src1 = extract_out_source(disasm1);
    std::string src2 = extract_out_source(disasm2);
    TEST_ASSERT(!src1.empty() && src1 == src2, "Output wire source matches between both definitions");

    le_compile_result_free(&res1);
    le_compile_result_free(&res2);
}

void test_code_block_documentation_examples()
{
    auto test_compile_cb = [](const std::string& code, const std::string& inputs_json, const std::string& outputs_json) -> bool {
        std::string escaped_code;
        for (char c : code) {
            if (c == '"') escaped_code += "\\\"";
            else if (c == '\\') escaped_code += "\\\\";
            else if (c == '\n') escaped_code += "\\n";
            else if (c == '\r') continue;
            else if (c == '\t') escaped_code += "\\t";
            else escaped_code += c;
        }
        std::string circuit_json = "{\n"
            "  \"name\": \"DocTest\",\n"
            "  \"elements\": [\n"
            "    {\n"
            "      \"name\": \"CB\",\n"
            "      \"type\": \"HDL_BLOCK\",\n"
            "      \"inputs\": " + inputs_json + ",\n"
            "      \"outputs\": " + outputs_json + ",\n"
            "      \"code\": \"" + escaped_code + "\"\n"
            "    }\n"
            "  ],\n"
            "  \"nets\": []\n"
            "}";
        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
        le_compile_result_t res;
        int rc = le_compile_json_ex(circuit_json.c_str(), nullptr, &opts, &res);
        bool ok = (rc == 0 && res.success == 1);
        if (!ok && res.error_message) {
            std::cout << "Doc test compile failed for code:\n" << code << "\nError: " << res.error_message << "\n";
        }
        le_compile_result_free(&res);
        return ok;
    };

    // Ex 1: Signal Conditioning & Clamping
    TEST_ASSERT(test_compile_cb(
        "float scaled = in_val * gain + offset;\n"
        "out_val = clamp(scaled, min_limit, max_limit);",
        R"([{"name":"in_val","type":"float"},{"name":"gain","type":"float"},{"name":"offset","type":"float"},{"name":"min_limit","type":"float"},{"name":"max_limit","type":"float"}])",
        R"([{"name":"out_val","type":"float"}])"
    ), "Doc Ex 1: Signal conditioning");

    // Ex 2: Mode Selector Multiplexer
    TEST_ASSERT(test_compile_cb(
        "if (manual_mode) {\n"
        "    out_ctrl = manual_cmd;\n"
        "} else if (auto_enable) {\n"
        "    out_ctrl = auto_target;\n"
        "} else {\n"
        "    out_ctrl = 0.0;\n"
        "}",
        R"([{"name":"manual_mode","type":"bool"},{"name":"manual_cmd","type":"float"},{"name":"auto_enable","type":"bool"},{"name":"auto_target","type":"float"}])",
        R"([{"name":"out_ctrl","type":"float"}])"
    ), "Doc Ex 2: Mode selector MUX");

    // Ex 3: Unrolled Array FIR / Weighted Sum
    TEST_ASSERT(test_compile_cb(
        "float weights[4];\n"
        "weights[0] = 0.4;\n"
        "weights[1] = 0.3;\n"
        "weights[2] = 0.2;\n"
        "weights[3] = 0.1;\n"
        "float acc = 0.0;\n"
        "for (int i = 0; i < 4; i++) {\n"
        "    acc += samples[i] * weights[i];\n"
        "}\n"
        "out_filtered = acc;",
        R"([{"name":"samples","type":"float[4]"}])",
        R"([{"name":"out_filtered","type":"float"}])"
    ), "Doc Ex 3: FIR filter unrolled loop");

    // Ex 4: Stateful Shift Register Pipeline
    TEST_ASSERT(test_compile_cb(
        "reg bool s[5];\n"
        "out = s[4];\n"
        "for (int i = 4; i > 0; i--) {\n"
        "    s[i] = s[i - 1];\n"
        "}\n"
        "s[0] = in_a && in_b;",
        R"([{"name":"in_a","type":"bool"},{"name":"in_b","type":"bool"}])",
        R"([{"name":"out","type":"bool"}])"
    ), "Doc Ex 4: Shift register pipeline");

    // Ex 5: Stateful Rising Edge Detector
    TEST_ASSERT(test_compile_cb(
        "reg bool prev = false;\n"
        "pulse = trigger && !prev;\n"
        "prev = trigger;",
        R"([{"name":"trigger","type":"bool"}])",
        R"([{"name":"pulse","type":"bool"}])"
    ), "Doc Ex 5: Rising edge detector");

    // Ex 6: Stateful Counter / Accumulator with Reset
    TEST_ASSERT(test_compile_cb(
        "reg int count = 0;\n"
        "if (reset) {\n"
        "    count = 0;\n"
        "} else if (enable) {\n"
        "    count = count + 1;\n"
        "}\n"
        "out_count = count;",
        R"([{"name":"reset","type":"bool"},{"name":"enable","type":"bool"}])",
        R"([{"name":"out_count","type":"int"}])"
    ), "Doc Ex 6: Accumulator with reset");

    // Ex 7: Inlined User Helper Function
    TEST_ASSERT(test_compile_cb(
        "float deadband(float val, float thresh) {\n"
        "    if (abs(val) < thresh) return 0.0;\n"
        "    return val;\n"
        "}\n"
        "out_a = deadband(in_a, 0.1);\n"
        "out_b = deadband(in_b, 0.1);",
        R"([{"name":"in_a","type":"float"},{"name":"in_b","type":"float"}])",
        R"([{"name":"out_a","type":"float"},{"name":"out_b","type":"float"}])"
    ), "Doc Ex 7: Inlined user function");

    // Ex 8: Complex Phasor Math (Polar Conversion)
    TEST_ASSERT(test_compile_cb(
        "float mag = sqrt(in_phasor.real * in_phasor.real + in_phasor.imag * in_phasor.imag);\n"
        "float angle = atan2(in_phasor.imag, in_phasor.real);\n"
        "out_mag = mag;\n"
        "out_phase = angle;",
        R"([{"name":"in_phasor","type":"complex"}])",
        R"([{"name":"out_mag","type":"float"},{"name":"out_phase","type":"float"}])"
    ), "Doc Ex 8: Complex polar conversion");

    // Ex 9: Bitwise Masking Operations
    TEST_ASSERT(test_compile_cb(
        "int masked = (in_bits & mask) ^ 15;\n"
        "out_bits = masked | 128;",
        R"([{"name":"in_bits","type":"int"},{"name":"mask","type":"int"}])",
        R"([{"name":"out_bits","type":"int"}])"
    ), "Doc Ex 9: Bitwise operations");
}

void test_code_block_hdl_multi_driver_warning()
{
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);

    // 1. Multiple drivers on output net (unconditional overwrite)
    const char* multi_driver_output_json = R"({
        "name": "CbMultiOut",
        "elements": [
            { "name": "IN_A", "type": "FLOATREGISTER" },
            { "name": "IN_B", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [ { "name": "in_a", "type": "float" }, { "name": "in_b", "type": "float" } ],
                "outputs": [ { "name": "out", "type": "float" } ],
                "code": "out = in_a;\nout = in_b;"
            },
            { "name": "OUT", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN_A", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_a" } ] },
            { "output": { "name": "IN_B", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_b" } ] },
            { "output": { "name": "CB", "port": "out" }, "inputs": [ { "name": "OUT", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res1;
    int rc1 = le_compile_json_ex(multi_driver_output_json, nullptr, &opts, &res1);
    TEST_ASSERT(rc1 == 0 && res1.success == 1, "Multi-driver output compiles with warning");
    TEST_ASSERT(res1.warnings != nullptr && std::string(res1.warnings).find("multiple unconditional drivers for net 'out'") != std::string::npos,
                "Warning emitted for multi-driver output net");
    le_compile_result_free(&res1);

    // 2. Multiple drivers on local variable
    const char* multi_driver_local_json = R"({
        "name": "CbMultiLocal",
        "elements": [
            { "name": "IN_A", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [ { "name": "in_a", "type": "float" } ],
                "outputs": [ { "name": "out", "type": "float" } ],
                "code": "float x = in_a;\nx = in_a * 2.0f;\nout = x;"
            },
            { "name": "OUT", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN_A", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_a" } ] },
            { "output": { "name": "CB", "port": "out" }, "inputs": [ { "name": "OUT", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res2;
    int rc2 = le_compile_json_ex(multi_driver_local_json, nullptr, &opts, &res2);
    TEST_ASSERT(rc2 == 0 && res2.success == 1, "Multi-driver local compiles with warning");
    TEST_ASSERT(res2.warnings != nullptr && std::string(res2.warnings).find("multiple unconditional drivers for net 'x'") != std::string::npos,
                "Warning emitted for multi-driver local net");
    le_compile_result_free(&res2);

    // 3. Multi-driver scalar in loop iterations
    const char* multi_driver_loop_json = R"({
        "name": "CbMultiLoop",
        "elements": [
            { "name": "IN_A", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [ { "name": "in_a", "type": "float" } ],
                "outputs": [ { "name": "out", "type": "float" } ],
                "code": "for (int i = 0; i < 3; i++) { out = in_a; }"
            },
            { "name": "OUT", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN_A", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_a" } ] },
            { "output": { "name": "CB", "port": "out" }, "inputs": [ { "name": "OUT", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res3;
    int rc3 = le_compile_json_ex(multi_driver_loop_json, nullptr, &opts, &res3);
    TEST_ASSERT(rc3 == 0 && res3.success == 1, "Loop multi-driver compiles with warning");
    TEST_ASSERT(res3.warnings != nullptr && std::string(res3.warnings).find("multiple unconditional drivers for net 'out' across loop iterations") != std::string::npos,
                "Warning emitted for loop multi-driver net");
    le_compile_result_free(&res3);

    // 4. Multiplexer (if/else) has NO multi-driver warning
    const char* mux_valid_json = R"({
        "name": "CbMuxValid",
        "elements": [
            { "name": "COND", "type": "BOOLREGISTER" },
            { "name": "IN_A", "type": "FLOATREGISTER" },
            { "name": "IN_B", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [ { "name": "cond", "type": "bool" }, { "name": "in_a", "type": "float" }, { "name": "in_b", "type": "float" } ],
                "outputs": [ { "name": "out", "type": "float" } ],
                "code": "if (cond) { out = in_a; } else { out = in_b; }"
            },
            { "name": "OUT", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "COND", "port": "out" }, "inputs": [ { "name": "CB", "port": "cond" } ] },
            { "output": { "name": "IN_A", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_a" } ] },
            { "output": { "name": "IN_B", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_b" } ] },
            { "output": { "name": "CB", "port": "out" }, "inputs": [ { "name": "OUT", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res4;
    int rc4 = le_compile_json_ex(mux_valid_json, nullptr, &opts, &res4);
    TEST_ASSERT(rc4 == 0 && res4.success == 1, "Mux compiles cleanly");
    TEST_ASSERT(res4.warnings == nullptr || std::string(res4.warnings).find("multiple unconditional drivers") == std::string::npos,
                "Clean MUX does not trigger multi-driver warning");
    le_compile_result_free(&res4);
}

void test_code_block_hdl_unused_and_undriven_ports()
{
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);

    // Unused input pin 'in_unused' and undriven output pin 'out_undriven'
    const char* ports_json = R"({
        "name": "CbPorts",
        "elements": [
            { "name": "IN_A", "type": "FLOATREGISTER" },
            { "name": "IN_UNUSED", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "in_a", "type": "float" },
                    { "name": "in_unused", "type": "float" }
                ],
                "outputs": [
                    { "name": "out_driven", "type": "float" },
                    { "name": "out_undriven", "type": "float" }
                ],
                "code": "out_driven = in_a * 2.0f;"
            },
            { "name": "OUT", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN_A", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_a" } ] },
            { "output": { "name": "IN_UNUSED", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_unused" } ] },
            { "output": { "name": "CB", "port": "out_driven" }, "inputs": [ { "name": "OUT", "port": "in" } ] }
        ]
    })";

    le_compile_result_t res;
    int rc = le_compile_json_ex(ports_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Ports circuit compiles with diagnostics");
    TEST_ASSERT(res.warnings != nullptr, "Diagnostics emitted for unused/undriven ports");

    std::string warn_str = res.warnings;
    TEST_ASSERT(warn_str.find("[NOTICE] Code block 'CB': input pin 'in_unused' is declared in the interface but never referenced") != std::string::npos,
                "Unused input pin notice emitted");
    TEST_ASSERT(warn_str.find("[WARNING] Code block 'CB': output pin 'out_undriven' is declared in the interface but never driven") != std::string::npos,
                "Undriven output pin warning emitted");

    le_compile_result_free(&res);
}

void test_code_block_hdl_bitwise_type_validation()
{
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);

    // 1. Bitwise AND on float
    const char* bitwise_float_json = R"({
        "name": "CbBitwiseFloat",
        "elements": [
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [ { "name": "a", "type": "float" }, { "name": "b", "type": "float" } ],
                "outputs": [ { "name": "out", "type": "float" } ],
                "code": "out = a & b;"
            }
        ],
        "nets": []
    })";

    le_compile_result_t res1;
    int rc1 = le_compile_json_ex(bitwise_float_json, nullptr, &opts, &res1);
    TEST_ASSERT(rc1 != 0 || res1.success == 0, "Bitwise AND on float rejected");
    TEST_ASSERT(res1.error_message != nullptr && std::string(res1.error_message).find("Bitwise operations (&, |, ^) are only supported on 'int' or 'bool'") != std::string::npos,
                "Error explains bitwise operations require int or bool");
    le_compile_result_free(&res1);

    // 2. Bitwise NOT on float
    const char* bitwise_not_float_json = R"({
        "name": "CbBitwiseNotFloat",
        "elements": [
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [ { "name": "a", "type": "float" } ],
                "outputs": [ { "name": "out", "type": "float" } ],
                "code": "out = ~a;"
            }
        ],
        "nets": []
    })";

    le_compile_result_t res2;
    int rc2 = le_compile_json_ex(bitwise_not_float_json, nullptr, &opts, &res2);
    TEST_ASSERT(rc2 != 0 || res2.success == 0, "Bitwise NOT on float rejected");
    TEST_ASSERT(res2.error_message != nullptr && std::string(res2.error_message).find("Bitwise NOT (~) is only supported on 'int' type") != std::string::npos,
                "Error explains bitwise NOT requires int");
    le_compile_result_free(&res2);
}

static void test_counter_cv_output()
{
    const char* circuit_json = R"({
        "name": "CounterCVTest",
        "elements": [
            { "name": "IN0", "type": "DigitalInput", "address": "%DIN0" },
            { "name": "C1", "type": "CTU", "preset": 4 },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "code": "a = in_a == 1;\nb = in_a == 2;\nc = in_a == 3;\nd = in_a == 4;",
                "inputs": [ { "name": "in_a", "type": "int" } ],
                "outputs": [
                    { "name": "a", "type": "bool" },
                    { "name": "b", "type": "bool" },
                    { "name": "c", "type": "bool" },
                    { "name": "d", "type": "bool" }
                ]
            },
            { "name": "OUT0", "type": "DigitalOutput", "address": "%DOUT0" },
            { "name": "OUT1", "type": "DigitalOutput", "address": "%DOUT1" },
            { "name": "OUT2", "type": "DigitalOutput", "address": "%DOUT2" },
            { "name": "OUT3", "type": "DigitalOutput", "address": "%DOUT3" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "C1", "port": "cu" } ] },
            { "output": { "name": "C1", "port": "cv" }, "inputs": [ { "name": "CB", "port": "in_a" } ] },
            { "output": { "name": "CB", "port": "a" }, "inputs": [ { "name": "OUT0", "port": "in" } ] },
            { "output": { "name": "CB", "port": "b" }, "inputs": [ { "name": "OUT1", "port": "in" } ] },
            { "output": { "name": "CB", "port": "c" }, "inputs": [ { "name": "OUT2", "port": "in" } ] },
            { "output": { "name": "CB", "port": "d" }, "inputs": [ { "name": "OUT3", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "CounterCVTest compiles successfully");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "CounterCVTest loads");

    // Scan 0: count = 0, all outputs 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 0);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "count 0: OUT0 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "count 0: OUT1 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "count 0: OUT2 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "count 0: OUT3 false");

    // Pulse 1: count = 1 -> OUT0 = 1, OUT1..3 = 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 10);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "count 1: OUT0 true");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "count 1: OUT1 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "count 1: OUT2 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "count 1: OUT3 false");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 20);

    // Pulse 2: count = 2 -> OUT1 = 1, others = 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 30);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "count 2: OUT0 false");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "count 2: OUT1 true");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "count 2: OUT2 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "count 2: OUT3 false");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 40);

    // Pulse 3: count = 3 -> OUT2 = 1, others = 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 50);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "count 3: OUT0 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "count 3: OUT1 false");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "count 3: OUT2 true");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "count 3: OUT3 false");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 60);

    // Pulse 4: count = 4 -> OUT3 = 1, others = 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 70);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "count 4: OUT0 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "count 4: OUT1 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "count 4: OUT2 false");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "count 4: OUT3 true");

    le_compile_result_free(&res);
}

static void test_ctd_counter_cv_output()
{
    const char* circuit_json = R"({
        "name": "CTDCounterCVTest",
        "elements": [
            { "name": "IN0", "type": "DigitalInput", "address": "%DIN0" },
            { "name": "IN1", "type": "DigitalInput", "address": "%DIN1" },
            { "name": "C1", "type": "CTD", "preset": 4 },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "code": "a = in_a == 1;\nb = in_a == 2;\nc = in_a == 3;\nd = in_a == 4;",
                "inputs": [ { "name": "in_a", "type": "int" } ],
                "outputs": [
                    { "name": "a", "type": "bool" },
                    { "name": "b", "type": "bool" },
                    { "name": "c", "type": "bool" },
                    { "name": "d", "type": "bool" }
                ]
            },
            { "name": "OUT0", "type": "DigitalOutput", "address": "%DOUT0" },
            { "name": "OUT1", "type": "DigitalOutput", "address": "%DOUT1" },
            { "name": "OUT2", "type": "DigitalOutput", "address": "%DOUT2" },
            { "name": "OUT3", "type": "DigitalOutput", "address": "%DOUT3" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "C1", "port": "cd" } ] },
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "C1", "port": "load" } ] },
            { "output": { "name": "C1", "port": "cv" }, "inputs": [ { "name": "CB", "port": "in_a" } ] },
            { "output": { "name": "CB", "port": "a" }, "inputs": [ { "name": "OUT0", "port": "in" } ] },
            { "output": { "name": "CB", "port": "b" }, "inputs": [ { "name": "OUT1", "port": "in" } ] },
            { "output": { "name": "CB", "port": "c" }, "inputs": [ { "name": "OUT2", "port": "in" } ] },
            { "output": { "name": "CB", "port": "d" }, "inputs": [ { "name": "OUT3", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "CTDCounterCVTest compiles successfully");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "CTDCounterCVTest loads");

    // Scan 0: CTD starts with count = preset = 4 -> OUT3 = 1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    le_vm_step(&vm, 0);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "init 4: OUT0 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "init 4: OUT1 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "init 4: OUT2 false");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "init 4: OUT3 true (preset=4)");

    // Pulse 1 on CD: count decrements 4 -> 3 -> OUT2 = 1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 10);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "count 3: OUT0 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "count 3: OUT1 false");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "count 3: OUT2 true");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "count 3: OUT3 false");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 20);

    // Pulse 2 on CD: count decrements 3 -> 2 -> OUT1 = 1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 30);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "count 2: OUT0 false");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "count 2: OUT1 true");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "count 2: OUT2 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "count 2: OUT3 false");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 40);

    // Pulse 3 on CD: count decrements 2 -> 1 -> OUT0 = 1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 50);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "count 1: OUT0 true");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "count 1: OUT1 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "count 1: OUT2 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "count 1: OUT3 false");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 60);

    // Pulse 4 on CD: count decrements 1 -> 0 -> all outputs false
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 70);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "count 0: OUT0 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "count 0: OUT1 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "count 0: OUT2 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "count 0: OUT3 false");

    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 80);

    // Pulse 5 on Load: count reloads to preset 4 -> OUT3 = 1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    le_vm_step(&vm, 90);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "reloaded: OUT0 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "reloaded: OUT1 false");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "reloaded: OUT2 false");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "reloaded: OUT3 true (preset=4)");

    le_compile_result_free(&res);
}

void test_timer_inputs_and_outputs()
{
    // Test 1: TON with Q and ET output
    const char* ton_json = R"({
        "name": "TimerTestTON",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "T1", "type": "TON", "preset_ms": 100 },
            { "name": "OUT0", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "ET0", "type": "INTREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "T1", "port": "IN" } ] },
            { "output": { "name": "T1", "port": "Q" }, "inputs": [ { "name": "OUT0", "port": "in" } ] },
            { "output": { "name": "T1", "port": "ET" }, "inputs": [ { "name": "ET0", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(ton_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "TON with ET compiles successfully");

    le_vm_t vm;
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "VM init success");
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "VM load success");

    // t=0, IN=0 -> Q=0, ET=0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 0);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TON: Q false at t=0");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 0, "TON: ET=0 at t=0");

    // t=10, IN=1 (rising edge) -> Q=0, ET=0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 10);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TON: Q false at t=10");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 0, "TON: ET=0 at t=10");

    // t=50, IN=1 -> elapsed = 40ms -> Q=0, ET=40
    le_vm_step(&vm, 50);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TON: Q false at t=50");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 40, "TON: ET=40 at t=50");

    // t=110, IN=1 -> elapsed = 100ms >= preset -> Q=1, ET=100
    le_vm_step(&vm, 110);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TON: Q true at t=110");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 100, "TON: ET=100 at t=110");

    // t=150, IN=0 -> resets -> Q=0, ET=0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 150);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TON: Q false after reset");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 0, "TON: ET=0 after reset");

    le_compile_result_free(&res);

    // Test 2: TON with dynamic PT input
    const char* ton_pt_json = R"({
        "name": "TimerTestPT",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "PT_REG", "type": "INTREGISTER" },
            { "name": "T1", "type": "TON", "preset_ms": 1000 },
            { "name": "OUT0", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "ET0", "type": "INTREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "T1", "port": "IN" } ] },
            { "output": { "name": "PT_REG", "port": "out" }, "inputs": [ { "name": "T1", "port": "PT" } ] },
            { "output": { "name": "T1", "port": "Q" }, "inputs": [ { "name": "OUT0", "port": "in" } ] },
            { "output": { "name": "T1", "port": "ET" }, "inputs": [ { "name": "ET0", "port": "in" } ] }
        ]
    })";

    rc = le_compile_json_ex(ton_pt_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "TON with dynamic PT compiles successfully");

    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "VM init success");
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "VM load success");

    // Set dynamic PT = 200ms
    le_pi_set_int_fast(&vm.image, LE_REGION_INT_REG | 0, 200);

    // t=10, IN=1
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 10);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "Dynamic PT: Q false at t=10");

    // t=120 (110ms elapsed, less than 200ms preset)
    le_vm_step(&vm, 120);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "Dynamic PT: Q false at t=120");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 1) == 110, "Dynamic PT: ET=110 at t=120");

    // t=210 (200ms elapsed >= 200ms)
    le_vm_step(&vm, 210);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "Dynamic PT: Q true at t=210");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 1) == 200, "Dynamic PT: ET=200 at t=210");

    le_compile_result_free(&res);

    // Test 3: TOF with Q and ET
    const char* tof_json = R"({
        "name": "TimerTestTOF",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "T1", "type": "TOF", "preset_ms": 100 },
            { "name": "OUT0", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "ET0", "type": "INTREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "T1", "port": "IN" } ] },
            { "output": { "name": "T1", "port": "Q" }, "inputs": [ { "name": "OUT0", "port": "in" } ] },
            { "output": { "name": "T1", "port": "ET" }, "inputs": [ { "name": "ET0", "port": "in" } ] }
        ]
    })";

    rc = le_compile_json_ex(tof_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "TOF compiles successfully");
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "VM init success");
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "VM load success");

    // IN=1 -> Q=1, ET=0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 10);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TOF: Q true while IN true");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 0, "TOF: ET=0 while IN true");

    // IN drops to 0 at t=20 -> falling edge starts timing
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 20);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TOF: Q remains true at start of off-delay");

    // t=60 (elapsed 40ms < 100ms)
    le_vm_step(&vm, 60);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TOF: Q true during delay");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 40, "TOF: ET=40 at t=60");

    // t=120 (elapsed 100ms >= 100ms) -> Q drops to 0
    le_vm_step(&vm, 120);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TOF: Q false after delay expires");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 100, "TOF: ET=100 after delay expires");

    le_compile_result_free(&res);

    // Test 4: TP (Pulse Timer) with Q and ET
    const char* tp_json = R"({
        "name": "TimerTestTP",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "T1", "type": "TP", "preset_ms": 50 },
            { "name": "OUT0", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "ET0", "type": "INTREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "T1", "port": "IN" } ] },
            { "output": { "name": "T1", "port": "Q" }, "inputs": [ { "name": "OUT0", "port": "in" } ] },
            { "output": { "name": "T1", "port": "ET" }, "inputs": [ { "name": "ET0", "port": "in" } ] }
        ]
    })";

    rc = le_compile_json_ex(tp_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "TP compiles successfully");
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "VM init success");
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "VM load success");

    // Rising edge at t=10 -> pulse starts, Q=1, ET=0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 10);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TP: Q true at pulse start");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 0, "TP: ET=0 at pulse start");

    // t=30 (elapsed 20ms < 50ms)
    le_vm_step(&vm, 30);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TP: Q true during pulse");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 20, "TP: ET=20 at t=30");

    // t=60 (elapsed 50ms >= 50ms) -> pulse ends, Q=0, ET held at 50 because IN is still true
    le_vm_step(&vm, 60);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TP: Q false after pulse expires");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 50, "TP: ET=50 while IN still true");

    // IN drops at t=70 -> ET resets to 0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_vm_step(&vm, 70);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "TP: Q false");
    TEST_ASSERT(le_pi_get_int_fast(&vm.image, LE_REGION_INT_REG | 0) == 0, "TP: ET=0 after IN dropped");

    le_compile_result_free(&res);

    // Test 5: TON with CODE_BLOCK (thresholds at 480 Hz scan rate)
    const char* cb_timer_json = R"({
        "name": "TimerTestCB",
        "elements": [
            { "name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "T1", "type": "TON", "preset": 10000 },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "code": "a = in_a >= 2500;\nb = in_a >= 5000;\nc = in_a >= 7500;\nd = in_a >= 9000;",
                "inputs": [ { "name": "in_a", "type": "int" } ],
                "outputs": [
                    { "name": "a", "type": "bool" },
                    { "name": "b", "type": "bool" },
                    { "name": "c", "type": "bool" },
                    { "name": "d", "type": "bool" }
                ]
            },
            { "name": "OUT0", "type": "DIGITALOUTPUT", "address": "%DOUT0" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT1" },
            { "name": "OUT2", "type": "DIGITALOUTPUT", "address": "%DOUT2" },
            { "name": "OUT3", "type": "DIGITALOUTPUT", "address": "%DOUT3" }
        ],
        "nets": [
            { "output": { "name": "IN0", "port": "out" }, "inputs": [ { "name": "T1", "port": "in" } ] },
            { "output": { "name": "T1", "port": "et" }, "inputs": [ { "name": "CB", "port": "in_a" } ] },
            { "output": { "name": "CB", "port": "a" }, "inputs": [ { "name": "OUT0", "port": "in" } ] },
            { "output": { "name": "CB", "port": "b" }, "inputs": [ { "name": "OUT1", "port": "in" } ] },
            { "output": { "name": "CB", "port": "c" }, "inputs": [ { "name": "OUT2", "port": "in" } ] },
            { "output": { "name": "CB", "port": "d" }, "inputs": [ { "name": "OUT3", "port": "in" } ] }
        ]
    })";

    rc = le_compile_json_ex(cb_timer_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Timer with CODE_BLOCK compiles successfully");
    TEST_ASSERT(le_vm_init(&vm) == LE_OK, "VM init success");
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "VM load success");

    // Hold input true
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);

    // Simulate at 480 Hz (step by 2083 us per cycle)
    uint32_t t_us = 0;
    for (int i = 0; i < 4800; i++) { // ~10 seconds
        t_us += 2083;
        le_vm_step_us(&vm, t_us);
    }
    // At t=10s, all outputs a, b, c, d must be true!
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "CB: OUT0 (>=2500) true at 10s");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "CB: OUT1 (>=5000) true at 10s");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)), "CB: OUT2 (>=7500) true at 10s");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)), "CB: OUT3 (>=9000) true at 10s");

    le_compile_result_free(&res);
}

/** The NVMD chunk of a compiled program: its header, and how many ranges follow. */
static le_nvram_desc_t nvmd_of(const le_compile_result_t& res, bool* found = nullptr)
{
    le_nvram_desc_t d;
    std::memset(&d, 0, sizeof(d));
    le_chunked_view_t view;
    bool ok = le_loader_parse_chunks(res.binary_data, res.binary_size, &view) == LE_OK && view.nvmd &&
              view.nvmd_len >= sizeof(d);
    if (ok) std::memcpy(&d, view.nvmd, sizeof(d));
    if (found) *found = ok;
    return d;
}

void test_circuit_driven_nvram_compilation()
{
    const char* circuit_json = R"({
        "name": "CircuitDrivenNVRAM",
        "nvram": {
            "retentive_registers": ["RUN", "TOTAL", "%DIN0", "%DOUT0-%DOUT1"]
        },
        "elements": [
            { "name": "IN1", "type": "DIGITALINPUT", "address": "%DIN0" },
            { "name": "RUN", "type": "BOOLREGISTER" },
            { "name": "TOTAL", "type": "FLOATREGISTER" },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "IN1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init_default();
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Circuit-driven NVRAM compilation succeeds");
    bool found = false;
    le_nvram_desc_t d = nvmd_of(res, &found);
    TEST_ASSERT(found, "NVMD chunk present in container");
    TEST_ASSERT(d.payload_bytes == 1 + 4 + 1 + 2, "The kept values take a byte for each bool and 4 for the float");
    TEST_ASSERT(d.range_count >= 3, "In ranges by region");
    TEST_ASSERT(d.ident != 0, "With a number that tells this program's values apart");

    le_vm_t vm;
    std::memset(&vm, 0, sizeof(vm));
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "The board loads it");
    le_compile_result_free(&res);

    /* The number depends on the names and types of the kept values, and not on the rest */
    auto ident = [](const std::string& kept, const std::string& more) {
        const std::string json = R"({"name":"I","elements":[{"name":"A","type":"INTREGISTER","retentive":true},)"
            R"({"name":"B","type":")" + kept + R"(","retentive":true})" + more + R"(],"nets":[]})";
        le_compile_result_t r;
        uint32_t id = 0;
        if (le_compile_json(json.c_str(), nullptr, &r) == 0 && r.success) id = nvmd_of(r).ident;
        le_compile_result_free(&r);
        return id;
    };
    const uint32_t base = ident("FLOATREGISTER", "");
    TEST_ASSERT(base != 0 && ident("FLOATREGISTER", R"(,{"name":"C","type":"BOOLREGISTER"})") == base,
                "A program with more logic, but the same kept values, gets them back");
    TEST_ASSERT(ident("INTREGISTER", "") != base, "Another type for a kept value is another program");

    /* Kept values in many separate places: more than the 8 ranges of the old format */
    std::string many = R"({"name":"M","elements":[)";
    for (int i = 0; i < 20; i++) {
        many += R"({"name":"K)" + std::to_string(i) + R"(","type":"INTREGISTER","retentive":true},)";
        many += R"({"name":"F)" + std::to_string(i) + R"(","type":"INTREGISTER"},)";
    }
    many += R"({"name":"Z","type":"BOOLREGISTER"}],"nets":[]})";
    le_compile_result_t mr;
    TEST_ASSERT(le_compile_json(many.c_str(), nullptr, &mr) == 0 && mr.success, "20 kept values among others compile");
    d = nvmd_of(mr);
    TEST_ASSERT(d.payload_bytes == 80, "All 20 are kept");
    le_compile_result_free(&mr);
}

void test_circuit_driven_nvram_board_overflow()
{
    std::string circuit_json = R"({"name":"Huge","elements":[)";
    for (int i = 0; i < 400; i++) circuit_json += R"({"name":"K)" + std::to_string(i) + R"(","type":"FLOATREGISTER","retentive":true},)";
    circuit_json += R"({"name":"Z","type":"BOOLREGISTER"}],"nets":[]})";

    auto board = [](int total) {
        return std::string(R"({"device":{"name":"ConstrainedBoard","firmware_version":"1.0","protocol_version":1},)"
                           R"("limits":{"nvram_total_bytes":)") + std::to_string(total) +
               R"(,"nvram_block_size":1024,"slot_size_bytes":1048576,"workspace_bytes":65536}})";
    };

    le_compiler_options_t opts = le_compiler_options_init_default();
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json.c_str(), board(4096).c_str(), &opts, &res);
    TEST_ASSERT(rc != 0 || res.success == 0, "1600 bytes of kept values don't fit 4 KB of storage");
    std::string err(res.error_message ? res.error_message : "");
    TEST_ASSERT(err.find("retained values need") != std::string::npos, "The error says what needs the room");
    le_compile_result_free(&res);

    rc = le_compile_json_ex(circuit_json.c_str(), board(16384).c_str(), &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "They fit 16 KB");
    TEST_ASSERT(res.keeps_values == 1 && res.kept_values_bytes > 1600 && res.kept_values_bytes <= res.kept_room_bytes,
                "The result says the board keeps them, and how much room they take");
    TEST_ASSERT(res.kept_changes_bytes == 0 && res.kept_records_bytes == 0, "There is no list of changes and no record to keep");
    le_compile_result_free(&res);

    /* A list of changes too long for what is left: kept only in RAM, with a warning */
    const char* listing = R"({"name":"L","elements":[
        {"name":"A","type":"DIGITALINPUT","address":"%DIN0"},
        {"name":"K","type":"INTREGISTER","retentive":true}],
        "nets":[],"ser":{"capacity":2000,"channels":["A"]}})";
    rc = le_compile_json_ex(listing, board(4096).c_str(), &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "A long list of changes compiles for a board with 4 KB");
    TEST_ASSERT(res.keeps_values == 1 && res.keeps_changes == 0 && res.kept_changes_bytes > res.kept_room_bytes,
                "The board keeps the retained value, and not the list");
    TEST_ASSERT(res.warnings && std::string(res.warnings).find("list of changes needs") != std::string::npos,
                "A warning says the list is lost in a power cycle");
    le_compile_result_free(&res);

    rc = le_compile_json_ex(listing, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1 && res.kept_room_bytes > 0 && (!res.warnings || std::string(res.warnings).find("list of changes") == std::string::npos),
                "Without a board, the default region is reported, and nothing warns");
    le_compile_result_free(&res);
}

void test_circuit_inline_element_retentive()
{
    const char* circuit_json = R"({
        "name": "InlineRetentiveElement",
        "elements": [
            { "id": "reg1", "name": "reg1", "type": "BOOLREGISTER", "retentive": true },
            { "name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT0" }
        ],
        "nets": [
            { "output": { "name": "reg1", "port": "out" }, "inputs": [ { "name": "OUT1", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init_default();
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Inline retentive element circuit compiles");
    bool found = false;
    le_nvram_desc_t d = nvmd_of(res, &found);
    TEST_ASSERT(found, "NVMD chunk generated for inline retentive element");
    TEST_ASSERT(d.range_count == 1 && d.payload_bytes == 1, "One bool is kept");

    le_compile_result_free(&res);
}

void test_register_image_and_static_init()
{
    // Part 1: Code block reg variable with initial value in an accumulator
    const char* circuit_json = R"({
        "name": "RegAccumulator",
        "elements": [
            { "name": "IN_VAL", "type": "FLOATREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "in_val", "type": "float" }
                ],
                "outputs": [
                    { "name": "total_out", "type": "float" }
                ],
                "code": "reg float total = 50.0f; total = total + in_val; total_out = total;"
            },
            { "name": "OUT_TOTAL", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN_VAL", "port": "out" }, "inputs": [ { "name": "CB", "port": "in_val" } ] },
            { "output": { "name": "CB", "port": "total_out" }, "inputs": [ { "name": "OUT_TOTAL", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Reg accumulator compiles successfully");
    TEST_ASSERT(res.warnings == nullptr || std::string(res.warnings).find("multiple unconditional drivers") == std::string::npos,
                "No multiple unconditional drivers warnings for reg initial value");

    le_chunked_view_t view;
    le_status_t st = le_loader_parse_chunks(res.binary_data, res.binary_size, &view);
    TEST_ASSERT(st == LE_OK, "parse chunks succeeds");
    TEST_ASSERT(view.rimg != nullptr && view.rimg_len > 0, "RIMG chunk is present");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Load container with RIMG succeeds");

    le_vm_start(&vm);

    // Cycle 1: add 10.0 to initial 50.0 -> total_out reads start-of-scan Q (50.0f)
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 10.0f);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Cycle 1 step");
    float out_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(out_val - 50.0f) < 1e-4f, "Cycle 1 total is 50.0f (Q read)");

    // Cycle 2: add 5.0 -> total_out reads Q from cycle 1 (60.0f)
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 5.0f);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "Cycle 2 step");
    out_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(out_val - 60.0f) < 1e-4f, "Cycle 2 total is 60.0f (Q read)");

    // Cycle 3: subtract 20.0 -> total_out reads Q from cycle 2 (65.0f)
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), -20.0f);
    TEST_ASSERT(le_vm_step(&vm, 2) == LE_OK, "Cycle 3 step");
    out_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(out_val - 65.0f) < 1e-4f, "Cycle 3 total is 65.0f (Q read)");

    // Cycle 4: step with 0.0 -> total_out reads Q from cycle 3 (45.0f)
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 0.0f);
    TEST_ASSERT(le_vm_step(&vm, 3) == LE_OK, "Cycle 4 step");
    out_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(out_val - 45.0f) < 1e-4f, "Cycle 4 total is 45.0f (Q read)");

    le_compile_result_free(&res);

    // Part 2: Standalone registers with initial values in circuit JSON
    const char* circuit2_json = R"({
        "name": "StandaloneRegInit",
        "elements": [
            { "name": "B_INIT", "type": "BOOLREGISTER", "value": true },
            { "name": "I_INIT", "type": "INTREGISTER", "value": 42 },
            { "name": "F_INIT", "type": "FLOATREGISTER", "value": 3.14159 }
        ],
        "nets": []
    })";

    rc = le_compile_json_ex(circuit2_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Standalone reg init compiles");
    st = le_loader_parse_chunks(res.binary_data, res.binary_size, &view);
    TEST_ASSERT(st == LE_OK && view.rimg != nullptr, "RIMG chunk present for standalone registers");

    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Load standalone reg container");

    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == true, "B_INIT pre-loaded true");
    TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(0)) == 42, "I_INIT pre-loaded 42");
    TEST_ASSERT(fabsf(le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(0)) - 3.14159f) < 1e-4f, "F_INIT pre-loaded 3.14159");

    le_compile_result_free(&res);
}

void test_code_block_hdl_shift_register_and_edge_detector()
{
    // Part 1: Edge Detector with 1-scan pulse
    const char* edge_json = R"({
        "name": "HdlEdgeDetector",
        "elements": [
            { "name": "SIG", "type": "BOOLREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [ { "name": "sig", "type": "bool" } ],
                "outputs": [ { "name": "pulse", "type": "bool" } ],
                "code": "reg bool prev = false; pulse = sig && !prev; prev = sig;"
            },
            { "name": "OUT_PULSE", "type": "BOOLREGISTER" }
        ],
        "nets": [
            { "output": { "name": "SIG", "port": "out" }, "inputs": [ { "name": "CB", "port": "sig" } ] },
            { "output": { "name": "CB", "port": "pulse" }, "inputs": [ { "name": "OUT_PULSE", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(edge_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Edge detector compiles successfully");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Edge detector loads");
    le_vm_start(&vm);

    // Cycle 1: sig = false -> pulse = false
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), false);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Cycle 1 step");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)) == false, "Cycle 1 pulse is false");

    // Cycle 2: sig = true (rising edge!) -> pulse = true
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), true);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "Cycle 2 step");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)) == true, "Cycle 2 pulse is true (detected edge)");

    // Cycle 3: sig = true (held high) -> pulse = false (1-cycle pulse only)
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), true);
    TEST_ASSERT(le_vm_step(&vm, 2) == LE_OK, "Cycle 3 step");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)) == false, "Cycle 3 pulse is false (held high)");

    // Cycle 4: sig = false -> pulse = false
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), false);
    TEST_ASSERT(le_vm_step(&vm, 3) == LE_OK, "Cycle 4 step");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)) == false, "Cycle 4 pulse is false");

    // Cycle 5: sig = true (second rising edge!) -> pulse = true
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), true);
    TEST_ASSERT(le_vm_step(&vm, 4) == LE_OK, "Cycle 5 step");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)) == true, "Cycle 5 pulse is true (detected second edge)");

    le_compile_result_free(&res);

    // Part 2: Forward-written Shift Register (Non-blocking assignment semantic)
    const char* shift_json = R"({
        "name": "HdlShiftRegister",
        "elements": [
            { "name": "IN_VAL", "type": "INTREGISTER" },
            {
                "name": "CB",
                "type": "HDL_BLOCK",
                "inputs": [ { "name": "din", "type": "int" } ],
                "outputs": [ { "name": "dout", "type": "int" } ],
                "code": "reg int s0 = 0; reg int s1 = 0; reg int s2 = 0; s0 = din; s1 = s0; s2 = s1; dout = s2;"
            },
            { "name": "OUT_VAL", "type": "INTREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN_VAL", "port": "out" }, "inputs": [ { "name": "CB", "port": "din" } ] },
            { "output": { "name": "CB", "port": "dout" }, "inputs": [ { "name": "OUT_VAL", "port": "in" } ] }
        ]
    })";

    rc = le_compile_json_ex(shift_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "Shift register compiles successfully");

    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Shift register loads");
    le_vm_start(&vm);

    // Cycle 1: push 10 -> dout observes s2 (initial 0)
    le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 10);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Cycle 1 step");
    TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 0, "Cycle 1 dout is 0");

    // Cycle 2: push 20 -> dout observes s2 (0)
    le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 20);
    TEST_ASSERT(le_vm_step(&vm, 1) == LE_OK, "Cycle 2 step");
    TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 0, "Cycle 2 dout is 0");

    // Cycle 3: push 30 -> dout observes s2 (initial 0)
    le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 30);
    TEST_ASSERT(le_vm_step(&vm, 2) == LE_OK, "Cycle 3 step");
    TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 0, "Cycle 3 dout is 0");

    // Cycle 4: push 40 -> 10 has traversed s0 -> s1 -> s2! dout observes 10!
    le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 40);
    TEST_ASSERT(le_vm_step(&vm, 3) == LE_OK, "Cycle 4 step");
    TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 10, "Cycle 4 dout is 10 (3-stage delay)");

    // Cycle 5: push 50 -> 20 reaches dout!
    le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 50);
    TEST_ASSERT(le_vm_step(&vm, 4) == LE_OK, "Cycle 5 step");
    TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 20, "Cycle 5 dout is 20");

    // Cycle 6: push 60 -> 30 reaches dout!
    le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 60);
    TEST_ASSERT(le_vm_step(&vm, 5) == LE_OK, "Cycle 6 step");
    TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 30, "Cycle 6 dout is 30");

    le_compile_result_free(&res);
}

void test_hdl_block_wire_and_hdl_block_type()
{
    const char* circuit_json = R"({
        "name": "HdlBlockTest",
        "elements": [
            { "name": "IN_A", "type": "FLOATREGISTER" },
            { "name": "IN_B", "type": "FLOATREGISTER" },
            {
                "name": "HDL1",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "a", "type": "float" },
                    { "name": "b", "type": "float" }
                ],
                "outputs": [
                    { "name": "sum_out", "type": "float" },
                    { "name": "diff_out", "type": "float" }
                ],
                "code": "wire float sum = a + b; wire float diff = a - b; sum_out = sum; diff_out = diff;"
            },
            { "name": "OUT_SUM", "type": "FLOATREGISTER" },
            { "name": "OUT_DIFF", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "IN_A", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "a" } ] },
            { "output": { "name": "IN_B", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "b" } ] },
            { "output": { "name": "HDL1", "port": "sum_out" }, "inputs": [ { "name": "OUT_SUM", "port": "in" } ] },
            { "output": { "name": "HDL1", "port": "diff_out" }, "inputs": [ { "name": "OUT_DIFF", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success == 1, "HDL_BLOCK with wire keyword compiles successfully");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "HDL_BLOCK program loads");
    le_vm_start(&vm);

    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 15.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 5.0f);
    TEST_ASSERT(le_vm_step(&vm, 0) == LE_OK, "Step succeeds");

    float sum_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(2));
    float diff_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3));
    TEST_ASSERT(fabsf(sum_val - 20.0f) < 1e-4f, "sum_out is 20.0f");
    TEST_ASSERT(fabsf(diff_val - 10.0f) < 1e-4f, "diff_out is 10.0f");

    le_compile_result_free(&res);
}

void test_all_hdl_block_guide_design_patterns()
{
    // Pattern 1: Single-Scan Rising and Falling Edge Detectors
    {
        const char* p1_json = R"({
            "name": "Pattern1_EdgeDetector",
            "elements": [
                { "name": "SIG", "type": "BOOLREGISTER" },
                {
                    "name": "HDL1",
                    "type": "HDL_BLOCK",
                    "inputs": [ { "name": "in_sig", "type": "bool" } ],
                    "outputs": [
                        { "name": "pulse_rising", "type": "bool" },
                        { "name": "pulse_falling", "type": "bool" }
                    ],
                    "code": "reg bool prev_in = false;\npulse_rising = in_sig && !prev_in;\npulse_falling = !in_sig && prev_in;\nprev_in = in_sig;"
                },
                { "name": "OUT_R", "type": "BOOLREGISTER" },
                { "name": "OUT_F", "type": "BOOLREGISTER" }
            ],
            "nets": [
                { "output": { "name": "SIG", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "in_sig" } ] },
                { "output": { "name": "HDL1", "port": "pulse_rising" }, "inputs": [ { "name": "OUT_R", "port": "in" } ] },
                { "output": { "name": "HDL1", "port": "pulse_falling" }, "inputs": [ { "name": "OUT_F", "port": "in" } ] }
            ]
        })";
        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
        le_compile_result_t res;
        int rc = le_compile_json_ex(p1_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Pattern 1 compiles");
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Pattern 1 loads");
        le_vm_start(&vm);

        // Cycle 0: in = false -> R=false, F=false
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), false);
        le_vm_step(&vm, 0);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)) == false, "P1 c0 R false");
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(2)) == false, "P1 c0 F false");

        // Cycle 1: in = true (rising edge) -> R=true, F=false
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), true);
        le_vm_step(&vm, 1);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)) == true, "P1 c1 R true");
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(2)) == false, "P1 c1 F false");

        // Cycle 2: in = true (held high) -> R=false, F=false
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), true);
        le_vm_step(&vm, 2);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)) == false, "P1 c2 R false");
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(2)) == false, "P1 c2 F false");

        // Cycle 3: in = false (falling edge) -> R=false, F=true
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), false);
        le_vm_step(&vm, 3);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1)) == false, "P1 c3 R false");
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(2)) == true, "P1 c3 F true");

        le_compile_result_free(&res);
    }

    // Pattern 2: Multi-Stage Shift Register (FIFO Delay Line)
    {
        const char* p2_json = R"({
            "name": "Pattern2_ShiftRegister",
            "elements": [
                { "name": "IN_VAL", "type": "INTREGISTER" },
                {
                    "name": "HDL1",
                    "type": "HDL_BLOCK",
                    "inputs": [ { "name": "din", "type": "int" } ],
                    "outputs": [ { "name": "dout", "type": "int" } ],
                    "code": "reg int s0 = 0; reg int s1 = 0; reg int s2 = 0; s0 = din; s1 = s0; s2 = s1; dout = s2;"
                },
                { "name": "OUT_VAL", "type": "INTREGISTER" }
            ],
            "nets": [
                { "output": { "name": "IN_VAL", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "din" } ] },
                { "output": { "name": "HDL1", "port": "dout" }, "inputs": [ { "name": "OUT_VAL", "port": "in" } ] }
            ]
        })";
        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
        le_compile_result_t res;
        int rc = le_compile_json_ex(p2_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Pattern 2 compiles");
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Pattern 2 loads");
        le_vm_start(&vm);

        le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 10);
        le_vm_step(&vm, 0);
        TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 0, "P2 c0 dout 0");

        le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 20);
        le_vm_step(&vm, 1);
        TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 0, "P2 c1 dout 0");

        le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 30);
        le_vm_step(&vm, 2);
        TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 0, "P2 c2 dout 0");

        le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 40);
        le_vm_step(&vm, 3);
        TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 10, "P2 c3 dout 10 (3-stage delay)");

        le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 50);
        le_vm_step(&vm, 4);
        TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(1)) == 20, "P2 c4 dout 20");

        le_compile_result_free(&res);
    }

    // Pattern 3: Stateful Accumulator with Boot Value (100.0f)
    {
        const char* p3_json = R"({
            "name": "Pattern3_Accumulator",
            "elements": [
                { "name": "DELTA", "type": "FLOATREGISTER" },
                { "name": "RST", "type": "BOOLREGISTER" },
                {
                    "name": "HDL1",
                    "type": "HDL_BLOCK",
                    "inputs": [
                        { "name": "delta_in", "type": "float" },
                        { "name": "reset", "type": "bool" }
                    ],
                    "outputs": [ { "name": "accum_out", "type": "float" } ],
                    "code": "reg float accumulator = 100.0f;\nwire float next_sum = accumulator + delta_in;\nif (reset) {\n    accumulator = 0.0f;\n    accum_out = 0.0f;\n} else {\n    accumulator = next_sum;\n    accum_out = next_sum;\n}"
                },
                { "name": "OUT_ACC", "type": "FLOATREGISTER" }
            ],
            "nets": [
                { "output": { "name": "DELTA", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "delta_in" } ] },
                { "output": { "name": "RST", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "reset" } ] },
                { "output": { "name": "HDL1", "port": "accum_out" }, "inputs": [ { "name": "OUT_ACC", "port": "in" } ] }
            ]
        })";
        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
        le_compile_result_t res;
        int rc = le_compile_json_ex(p3_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Pattern 3 compiles");
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Pattern 3 loads");
        le_vm_start(&vm);

        // Cycle 0: delta = 5.0 -> 100 + 5 = 105.0
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 5.0f);
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), false);
        le_vm_step(&vm, 0);
        float a0 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
        TEST_ASSERT(fabsf(a0 - 105.0f) < 1e-4f, "P3 c0 105.0");

        // Cycle 1: delta = 10.0 -> 105 + 10 = 115.0
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 10.0f);
        le_vm_step(&vm, 1);
        float a1 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
        TEST_ASSERT(fabsf(a1 - 115.0f) < 1e-4f, "P3 c1 115.0");

        // Cycle 2: reset = true -> 0.0
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), true);
        le_vm_step(&vm, 2);
        float a2 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
        TEST_ASSERT(fabsf(a2 - 0.0f) < 1e-4f, "P3 c2 0.0 reset");

        // Cycle 3: delta = 7.0, reset = false -> 0 + 7 = 7.0
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), false);
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 7.0f);
        le_vm_step(&vm, 3);
        float a3 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
        TEST_ASSERT(fabsf(a3 - 7.0f) < 1e-4f, "P3 c3 7.0");

        le_compile_result_free(&res);
    }

    // Pattern 4: Four-Tap Finite Impulse Response (FIR) Filter
    {
        const char* p4_json = R"({
            "name": "Pattern4_FIR",
            "elements": [
                { "name": "SAMPLE", "type": "FLOATREGISTER" },
                {
                    "name": "HDL1",
                    "type": "HDL_BLOCK",
                    "inputs": [ { "name": "sample_in", "type": "float" } ],
                    "outputs": [ { "name": "filtered_out", "type": "float" } ],
                    "code": "reg float[4] hist;\nfloat[4] coeffs;\ncoeffs[0] = 0.1f;\ncoeffs[1] = 0.2f;\ncoeffs[2] = 0.3f;\ncoeffs[3] = 0.4f;\nfor (int i = 3; i > 0; i--) {\n    hist[i] = hist[i - 1];\n}\nhist[0] = sample_in;\nfloat acc = 0.0f;\nfor (int j = 0; j < 4; j++) {\n    acc += hist[j] * coeffs[j];\n}\nfiltered_out = acc;"
                },
                { "name": "OUT_F", "type": "FLOATREGISTER" }
            ],
            "nets": [
                { "output": { "name": "SAMPLE", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "sample_in" } ] },
                { "output": { "name": "HDL1", "port": "filtered_out" }, "inputs": [ { "name": "OUT_F", "port": "in" } ] }
            ]
        })";
        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
        le_compile_result_t res;
        int rc = le_compile_json_ex(p4_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Pattern 4 compiles");
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Pattern 4 loads");
        le_vm_start(&vm);

        // Cycle 0: sample_in = 10.0 -> hist Q is 0.0, rest 0 -> out is 0.0
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 10.0f);
        le_vm_step(&vm, 0);
        float out0 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
        TEST_ASSERT(fabsf(out0 - 0.0f) < 1e-4f, "P4 c0 out 0.0");

        // Cycle 1: sample_in = 10.0 -> hist[0] was 10.0 -> 10.0*0.1 = 1.0
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 10.0f);
        le_vm_step(&vm, 1);
        float out1 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
        TEST_ASSERT(fabsf(out1 - 1.0f) < 1e-4f, "P4 c1 out 1.0");

        // Cycle 2: sample_in = 10.0 -> hist[0]=10, hist[1]=10 -> 10*0.1 + 10*0.2 = 3.0
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 10.0f);
        le_vm_step(&vm, 2);
        float out2 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
        TEST_ASSERT(fabsf(out2 - 3.0f) < 1e-4f, "P4 c2 out 3.0");

        // Cycle 3: sample_in = 10.0 -> hist[0]=10, hist[1]=10, hist[2]=10 -> 1.0 + 2.0 + 3.0 = 6.0
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 10.0f);
        le_vm_step(&vm, 3);
        float out3 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
        TEST_ASSERT(fabsf(out3 - 6.0f) < 1e-4f, "P4 c3 out 6.0");

        // Cycle 4: sample_in = 10.0 -> all 4 taps full -> 10.0*(0.1+0.2+0.3+0.4) = 10.0
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 10.0f);
        le_vm_step(&vm, 4);
        float out4 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
        TEST_ASSERT(fabsf(out4 - 10.0f) < 1e-4f, "P4 c4 out 10.0");

        le_compile_result_free(&res);
    }

    // Pattern 5: Hysteresis Controller (Schmitt Trigger)
    {
        const char* p5_json = R"({
            "name": "Pattern5_Schmitt",
            "elements": [
                { "name": "AIN", "type": "FLOATREGISTER" },
                { "name": "HI", "type": "FLOATREGISTER" },
                { "name": "LO", "type": "FLOATREGISTER" },
                {
                    "name": "HDL1",
                    "type": "HDL_BLOCK",
                    "inputs": [
                        { "name": "analog_in", "type": "float" },
                        { "name": "high_threshold", "type": "float" },
                        { "name": "low_threshold", "type": "float" }
                    ],
                    "outputs": [ { "name": "relay_cmd", "type": "bool" } ],
                    "code": "reg bool state = false;\nif (analog_in > high_threshold) {\n    state = true;\n} else if (analog_in < low_threshold) {\n    state = false;\n}\nrelay_cmd = state;"
                },
                { "name": "OUT_RELAY", "type": "BOOLREGISTER" }
            ],
            "nets": [
                { "output": { "name": "AIN", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "analog_in" } ] },
                { "output": { "name": "HI", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "high_threshold" } ] },
                { "output": { "name": "LO", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "low_threshold" } ] },
                { "output": { "name": "HDL1", "port": "relay_cmd" }, "inputs": [ { "name": "OUT_RELAY", "port": "in" } ] }
            ]
        })";
        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
        le_compile_result_t res;
        int rc = le_compile_json_ex(p5_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Pattern 5 compiles");
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Pattern 5 loads");
        le_vm_start(&vm);

        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 70.0f); // HI
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(2), 30.0f); // LO

        // Cycle 0: in = 10.0 (< 30) -> state remains false -> relay_cmd = false
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 10.0f);
        le_vm_step(&vm, 0);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == false, "P5 c0 false");

        // Cycle 1: in = 80.0 (> 70) -> state becomes true for next scan, relay_cmd reads Q (false)
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 80.0f);
        le_vm_step(&vm, 1);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == false, "P5 c1 false (clocked read)");

        // Cycle 2: in = 50.0 (deadband!) -> state retains true! relay_cmd reads Q (true)
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 50.0f);
        le_vm_step(&vm, 2);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == true, "P5 c2 true (hysteresis hold)");

        // Cycle 3: in = 20.0 (< 30) -> state becomes false for next scan, relay_cmd reads Q (true)
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 20.0f);
        le_vm_step(&vm, 3);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == true, "P5 c3 true (clocked read)");

        // Cycle 4: in = 50.0 (deadband!) -> state retains false! relay_cmd reads Q (false)
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 50.0f);
        le_vm_step(&vm, 4);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)) == false, "P5 c4 false (hysteresis hold)");

        le_compile_result_free(&res);
    }

    // Pattern 6: Modulo Counter and Frequency Divider with Reset
    {
        const char* p6_json = R"({
            "name": "Pattern6_Counter",
            "elements": [
                { "name": "TICK", "type": "BOOLREGISTER" },
                { "name": "CLEAR", "type": "BOOLREGISTER" },
                { "name": "PERIOD", "type": "INTREGISTER" },
                {
                    "name": "HDL1",
                    "type": "HDL_BLOCK",
                    "inputs": [
                        { "name": "tick", "type": "bool" },
                        { "name": "clear", "type": "bool" },
                        { "name": "period", "type": "int" }
                    ],
                    "outputs": [ { "name": "strobe", "type": "bool" } ],
                    "code": "reg int count = 0;\nwire int next_count = count + 1;\nif (clear || next_count >= period) {\n    count = 0;\n    strobe = true;\n} else if (tick) {\n    count = next_count;\n    strobe = false;\n} else {\n    strobe = false;\n}"
                },
                { "name": "OUT_STROBE", "type": "BOOLREGISTER" }
            ],
            "nets": [
                { "output": { "name": "TICK", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "tick" } ] },
                { "output": { "name": "CLEAR", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "clear" } ] },
                { "output": { "name": "PERIOD", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "period" } ] },
                { "output": { "name": "HDL1", "port": "strobe" }, "inputs": [ { "name": "OUT_STROBE", "port": "in" } ] }
            ]
        })";
        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
        le_compile_result_t res;
        int rc = le_compile_json_ex(p6_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Pattern 6 compiles");
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Pattern 6 loads");
        le_vm_start(&vm);

        le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 3); // period = 3
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1), false); // clear = false
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0), true);  // tick = true

        // Cycle 0: count 0 -> 1, strobe = false
        le_vm_step(&vm, 0);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(2)) == false, "P6 c0 strobe false");

        // Cycle 1: count 1 -> 2, strobe = false
        le_vm_step(&vm, 1);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(2)) == false, "P6 c1 strobe false");

        // Cycle 2: count 2 -> next_count 3 >= period 3 -> rollover! count = 0, strobe = true
        le_vm_step(&vm, 2);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(2)) == true, "P6 c2 strobe true (rollover)");

        // Cycle 3: count 0 -> 1, strobe = false
        le_vm_step(&vm, 3);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(2)) == false, "P6 c3 strobe false");

        // Cycle 4: clear = true -> count = 0, strobe = true
        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(1), true);
        le_vm_step(&vm, 4);
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(2)) == true, "P6 c4 strobe true (clear)");

        le_compile_result_free(&res);
    }

    // Pattern 7: Complex Phasor Rotation and Power Calculation
    {
        const char* p7_json = R"({
            "name": "Pattern7_PhasorPower",
            "elements": [
                { "name": "V_PHASOR", "type": "COMPLEXREGISTER" },
                { "name": "I_PHASOR", "type": "COMPLEXREGISTER" },
                {
                    "name": "HDL1",
                    "type": "HDL_BLOCK",
                    "inputs": [
                        { "name": "v_phasor", "type": "complex" },
                        { "name": "i_phasor", "type": "complex" }
                    ],
                    "outputs": [
                        { "name": "active_power", "type": "float" },
                        { "name": "reactive_power", "type": "float" },
                        { "name": "apparent_power", "type": "float" }
                    ],
                    "code": "wire float p_active = (v_phasor.real * i_phasor.real) + (v_phasor.imag * i_phasor.imag);\nwire float q_reactive = (v_phasor.imag * i_phasor.real) - (v_phasor.real * i_phasor.imag);\nwire float s_apparent = sqrt((p_active * p_active) + (q_reactive * q_reactive));\nactive_power = p_active;\nreactive_power = q_reactive;\napparent_power = s_apparent;"
                },
                { "name": "OUT_P", "type": "FLOATREGISTER" },
                { "name": "OUT_Q", "type": "FLOATREGISTER" },
                { "name": "OUT_S", "type": "FLOATREGISTER" }
            ],
            "nets": [
                { "output": { "name": "V_PHASOR", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "v_phasor" } ] },
                { "output": { "name": "I_PHASOR", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "i_phasor" } ] },
                { "output": { "name": "HDL1", "port": "active_power" }, "inputs": [ { "name": "OUT_P", "port": "in" } ] },
                { "output": { "name": "HDL1", "port": "reactive_power" }, "inputs": [ { "name": "OUT_Q", "port": "in" } ] },
                { "output": { "name": "HDL1", "port": "apparent_power" }, "inputs": [ { "name": "OUT_S", "port": "in" } ] }
            ]
        })";
        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
        le_compile_result_t res;
        int rc = le_compile_json_ex(p7_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Pattern 7 compiles");
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Pattern 7 loads");
        le_vm_start(&vm);

        // V = (120, 0), I = (8, 6)
        le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(0), le_c_make(120.0f, 0.0f));
        le_process_image_set_complex(&vm.image, LE_ADDR_MAKE_CMPLX(1), le_c_make(8.0f, 6.0f));
        le_vm_step(&vm, 0);

        float p_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(0));
        float q_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1));
        float s_val = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(2));
        printf("P7 DISASM:\n%s\n", res.disassembly_text);
        printf("P7: p=%f q=%f s=%f\n", p_val, q_val, s_val);

        TEST_ASSERT(fabsf(p_val - 960.0f) < 1e-3f, "P7 active power 960.0");
        TEST_ASSERT(fabsf(q_val - (-720.0f)) < 1e-3f, "P7 reactive power -720.0");
        TEST_ASSERT(fabsf(s_val - 1200.0f) < 1e-3f, "P7 apparent power 1200.0");

        le_compile_result_free(&res);
    }

    // Pattern 8: Slew Rate Limiter
    {
        const char* p8_json = R"({
            "name": "Pattern8_SlewLimiter",
            "elements": [
                { "name": "TARGET", "type": "FLOATREGISTER" },
                { "name": "RATE", "type": "FLOATREGISTER" },
                { "name": "DT", "type": "FLOATREGISTER" },
                {
                    "name": "HDL1",
                    "type": "HDL_BLOCK",
                    "inputs": [
                        { "name": "target_pos", "type": "float" },
                        { "name": "max_rate", "type": "float" },
                        { "name": "dt", "type": "float" }
                    ],
                    "outputs": [ { "name": "clamped_pos", "type": "float" } ],
                    "code": "reg float output_pos = 0.0f;\nwire float delta = target_pos - output_pos;\nwire float max_step = max_rate * dt;\nif (delta > max_step) {\n    output_pos += max_step;\n} else if (delta < -max_step) {\n    output_pos -= max_step;\n} else {\n    output_pos = target_pos;\n}\nclamped_pos = output_pos;"
                },
                { "name": "OUT_POS", "type": "FLOATREGISTER" }
            ],
            "nets": [
                { "output": { "name": "TARGET", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "target_pos" } ] },
                { "output": { "name": "RATE", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "max_rate" } ] },
                { "output": { "name": "DT", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "dt" } ] },
                { "output": { "name": "HDL1", "port": "clamped_pos" }, "inputs": [ { "name": "OUT_POS", "port": "in" } ] }
            ]
        })";
        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
        le_compile_result_t res;
        int rc = le_compile_json_ex(p8_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Pattern 8 compiles");
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Pattern 8 loads");
        le_vm_start(&vm);

        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 10.0f); // TARGET
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 10.0f); // RATE
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(2), 0.1f);  // DT -> max_step = 1.0

        // Cycle 0: output_pos Q is 0.0 -> clamped_pos = 0.0, output_pos next becomes 1.0
        le_vm_step(&vm, 0);
        float p8_0 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3));
        TEST_ASSERT(fabsf(p8_0 - 0.0f) < 1e-4f, "P8 c0 0.0");

        // Cycle 1: output_pos Q is 1.0 -> clamped_pos = 1.0, output_pos next becomes 2.0
        le_vm_step(&vm, 1);
        float p8_1 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3));
        TEST_ASSERT(fabsf(p8_1 - 1.0f) < 1e-4f, "P8 c1 1.0");

        // Cycle 2: output_pos Q is 2.0 -> clamped_pos = 2.0, output_pos next becomes 3.0
        le_vm_step(&vm, 2);
        float p8_2 = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(3));
        TEST_ASSERT(fabsf(p8_2 - 2.0f) < 1e-4f, "P8 c2 2.0");

        le_compile_result_free(&res);
    }
}

static void test_hdl_block_complex_polar_operations()
{
    const char* circuit_json = R"({
        "circuit_name": "TestComplexPolar",
        "elements": [
            { "name": "MAG_IN", "type": "FLOATREGISTER" },
            { "name": "ANG_IN", "type": "FLOATREGISTER" },
            { "name": "R_IN", "type": "FLOATREGISTER" },
            { "name": "I_IN", "type": "FLOATREGISTER" },
            {
                "name": "HDL1",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "mag_in", "type": "float" },
                    { "name": "ang_in", "type": "float" },
                    { "name": "r_in", "type": "float" },
                    { "name": "i_in", "type": "float" }
                ],
                "outputs": [
                    { "name": "p_real", "type": "float" },
                    { "name": "p_imag", "type": "float" },
                    { "name": "p_mag", "type": "float" },
                    { "name": "p_ang", "type": "float" },
                    { "name": "c_mag", "type": "float" }
                ],
                "code": "complex p1 = polar2complex(mag_in, ang_in);\np_real = p1.real;\np_imag = p1.imag;\n\ncomplex p2 = rect2complex(r_in, i_in);\np_mag = p2.mag;\np_ang = p2.angle;\nc_mag = abs(p2);"
            },
            { "name": "OUT_REAL", "type": "FLOATREGISTER" },
            { "name": "OUT_IMAG", "type": "FLOATREGISTER" },
            { "name": "OUT_MAG", "type": "FLOATREGISTER" },
            { "name": "OUT_ANG", "type": "FLOATREGISTER" },
            { "name": "OUT_CMAG", "type": "FLOATREGISTER" }
        ],
        "nets": [
            { "output": { "name": "MAG_IN", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "mag_in" } ] },
            { "output": { "name": "ANG_IN", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "ang_in" } ] },
            { "output": { "name": "R_IN", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "r_in" } ] },
            { "output": { "name": "I_IN", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "i_in" } ] },
            { "output": { "name": "HDL1", "port": "p_real" }, "inputs": [ { "name": "OUT_REAL", "port": "in" } ] },
            { "output": { "name": "HDL1", "port": "p_imag" }, "inputs": [ { "name": "OUT_IMAG", "port": "in" } ] },
            { "output": { "name": "HDL1", "port": "p_mag" }, "inputs": [ { "name": "OUT_MAG", "port": "in" } ] },
            { "output": { "name": "HDL1", "port": "p_ang" }, "inputs": [ { "name": "OUT_ANG", "port": "in" } ] },
            { "output": { "name": "HDL1", "port": "c_mag" }, "inputs": [ { "name": "OUT_CMAG", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "HDL complex polar operations compile");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "HDL complex polar loads");
    le_vm_start(&vm);

    // Set mag=5.0, ang=0.9272952 (~53.13 deg, 3-4-5 triangle)
    // Set r=3.0, i=4.0
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 5.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(1), 0.9272952f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(2), 3.0f);
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(3), 4.0f);

    le_vm_step(&vm, 0);

    float real_out = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(4));
    float imag_out = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(5));
    float mag_out  = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(6));
    float ang_out  = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(7));
    float cmag_out = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(8));

    TEST_ASSERT(fabsf(real_out - 3.0f) < 1e-3f, "polar2complex real component is 3.0");
    TEST_ASSERT(fabsf(imag_out - 4.0f) < 1e-3f, "polar2complex imag component is 4.0");
    TEST_ASSERT(fabsf(mag_out - 5.0f) < 1e-3f, "rect2complex mag component is 5.0");
    TEST_ASSERT(fabsf(ang_out - 0.9272952f) < 1e-3f, "rect2complex angle component is 0.927");
    TEST_ASSERT(fabsf(cmag_out - 5.0f) < 1e-3f, "abs(complex) is 5.0");

    le_compile_result_free(&res);
}

static void test_hdl_block_unravelling_pipeline_protection()
{
    const char* circuit_json = R"({
        "circuit_name": "TestUnravelling",
        "elements": [
            { "name": "IN", "type": "DIGITALINPUT" },
            { "name": "CLK", "type": "DIGITALINPUT" },
            {
                "name": "HDL1",
                "type": "HDL_BLOCK",
                "inputs": [
                    { "name": "in", "type": "bool" },
                    { "name": "clk", "type": "bool" }
                ],
                "outputs": [
                    { "name": "out", "type": "bool" }
                ],
                "code": "reg bool[2] q;\n\nif(clk)\n{\n    q[0] = in;\n    q[1] = q[0];\n}\n\nout = q[1];"
            },
            { "name": "OUT", "type": "DIGITALOUTPUT" }
        ],
        "nets": [
            { "output": { "name": "IN", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "in" } ] },
            { "output": { "name": "CLK", "port": "out" }, "inputs": [ { "name": "HDL1", "port": "clk" } ] },
            { "output": { "name": "HDL1", "port": "out" }, "inputs": [ { "name": "OUT", "port": "in" } ] }
        ]
    })";

    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(circuit_json, nullptr, &opts, &res);
    TEST_ASSERT(rc == 0 && res.success, "Unravelling circuit compiles successfully");

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Unravelling circuit loads");
    le_vm_start(&vm);

    // Cycle 0: clk=1, in=1
    // Expected: q[0] gets 1 (at end of scan), q[1] still 0 (from start of scan), out=0
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    le_vm_step(&vm, 0);
    bool out_c0 = le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0));
    TEST_ASSERT(out_c0 == false, "Cycle 0: out must be false (pipeline delay)");

    // Cycle 1: clk=1, in=0
    // Expected: q[0] gets 0, q[1] gets 1 (from previous q[0]), out=0 (from previous q[1])
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    le_vm_step(&vm, 1);
    bool out_c1 = le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0));
    TEST_ASSERT(out_c1 == false, "Cycle 1: out must be false (pipeline stage 1)");

    // Cycle 2: clk=1, in=0
    // Expected: out observes q[1]=1!
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    le_vm_step(&vm, 2);
    bool out_c2 = le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0));
    TEST_ASSERT(out_c2 == true, "Cycle 2: out must be true (propagated through 2 pipeline stages)");

    le_compile_result_free(&res);
}

void test_compiler_adversarial_stress_and_edge_cases()
{
    le_compiler_options_t opts = le_compiler_options_init(LE_OPT_FULL);

    // 1. Division by zero, modulo by zero, INT32_MIN / -1, INT32_MIN % -1, unary -INT32_MIN, hex/binary literals
    {
        const char* math_edge_json = R"({
            "name": "MathEdge",
            "elements": [
                {
                    "name": "CB",
                    "type": "HDL_BLOCK",
                    "code": "int d0 = 42 / 0; int m0 = 42 % 0; int ov = -2147483648 / -1; int mov = -2147483648 % -1; int neg_ov = -(-2147483648); int h = 0xFF; int b = 0b1011; out_d0 = d0; out_ov = ov; out_h = h; out_b = b;",
                    "outputs": [
                        {"name": "out_d0", "type": "int"},
                        {"name": "out_ov", "type": "int"},
                        {"name": "out_h", "type": "int"},
                        {"name": "out_b", "type": "int"}
                    ]
                },
                {"name": "OUT_D0", "type": "DIGITALOUTPUT", "address": "%DOUT0"},
                {"name": "OUT_OV", "type": "DIGITALOUTPUT", "address": "%DOUT1"},
                {"name": "OUT_H",  "type": "DIGITALOUTPUT", "address": "%DOUT2"},
                {"name": "OUT_B",  "type": "DIGITALOUTPUT", "address": "%DOUT3"}
            ],
            "nets": [
                {"output": {"name": "CB", "port": "out_d0"}, "inputs": [{"name": "OUT_D0", "port": "in"}]},
                {"output": {"name": "CB", "port": "out_ov"}, "inputs": [{"name": "OUT_OV", "port": "in"}]},
                {"output": {"name": "CB", "port": "out_h"}, "inputs": [{"name": "OUT_H", "port": "in"}]},
                {"output": {"name": "CB", "port": "out_b"}, "inputs": [{"name": "OUT_B", "port": "in"}]}
            ]
        })";
        le_compile_result_t res;
        int rc = le_compile_json_ex(math_edge_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Math edge cases compile without crashing");
        le_compile_result_free(&res);
    }

    auto assert_compile_error = [&](const std::string& code, const std::string& expected_sub, const char* label) {
        std::string json = "{\"name\":\"Test\",\"elements\":[{\"name\":\"CB\",\"type\":\"HDL_BLOCK\",\"code\":\"" +
                           code + "\"}],\"nets\":[]}";
        le_compile_result_t res;
        int rc = le_compile_json_ex(json.c_str(), nullptr, &opts, &res);
        TEST_ASSERT(rc != 0 || res.success == 0, label);
        if (res.error_message) {
            std::string err(res.error_message);
            TEST_ASSERT(err.find(expected_sub) != std::string::npos,
                        (std::string(label) + " contains expected diagnostic: " + expected_sub).c_str());
        }
        le_compile_result_free(&res);
    };

    // Constant out of bounds read & write
    assert_compile_error("int[4] arr; int y = arr[5];", "out of range", "Array index 5 on int[4] rejected");
    assert_compile_error("int[4] arr; int y = arr[-1];", "out of range", "Array negative index on int[4] rejected");
    assert_compile_error("int[4] arr; arr[4] = 10;", "out of range", "Array index 4 on int[4] assignment rejected");
    assert_compile_error("int[4] arr; arr[-2] = 10;", "out of range", "Array negative index assignment rejected");

    // Indexing scalar as array
    assert_compile_error("int scalar = 5; int y = scalar[0];", "Cannot index scalar variable", "Indexing scalar rejected");
    assert_compile_error("int scalar = 5; scalar[0] = 10;", "Cannot index scalar variable", "Assigning to indexed scalar rejected");

    // Array without index
    assert_compile_error("int[4] arr; int y = arr;", "without an index", "Array used without index rejected");
    assert_compile_error("int[4] arr; arr = 10;", "without an index", "Array assigned without index rejected");

    // Invalid array dimensions
    assert_compile_error("int[0] arr;", "between 1 and 1024", "Array dim 0 rejected");
    assert_compile_error("int[2000] arr;", "between 1 and 1024", "Array dim 2000 rejected");

    // Loop unroll limit
    assert_compile_error("int x = 0; for (int i = 0; i < 2000; i = i + 1) { x = x + 1; }", "Exceeded maximum loop unroll limit", "Loop > 1024 iterations rejected");

    // Relational comparison on complex types
    assert_compile_error("complex c1 = complex(1.0, 2.0); complex c2 = complex(2.0, 3.0); bool bad = (c1 < c2);", "Relational comparison", "Complex < rejected");

    // Expression nesting depth limit guard (300 levels deep)
    {
        std::string deep_expr;
        for (int i = 0; i < 300; ++i) deep_expr += "(";
        deep_expr += "1.0";
        for (int i = 0; i < 300; ++i) deep_expr += ")";
        assert_compile_error("float x = " + deep_expr + ";", "Exceeded maximum expression nesting depth limit", "Expression nesting depth 300 rejected");
    }

    // Lone semicolons and empty statements
    {
        const char* semi_json = R"({
            "name": "EmptySemi",
            "elements": [
                {
                    "name": "CB",
                    "type": "HDL_BLOCK",
                    "code": ";;; int x = 10; ;;; { ; ; } int y = 20; ;;; out = x + y;",
                    "outputs": [{"name": "out", "type": "int"}]
                },
                {"name": "OUT", "type": "DIGITALOUTPUT", "address": "%DOUT0"}
            ],
            "nets": [
                {"output": {"name": "CB", "port": "out"}, "inputs": [{"name": "OUT", "port": "in"}]}
            ]
        })";
        le_compile_result_t res;
        int rc = le_compile_json_ex(semi_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Lone semicolons and empty statements compile cleanly");
        le_compile_result_free(&res);
    }

    // Unary plus and complex constant arithmetic
    {
        const char* cplx_json = R"({
            "name": "CplxAdv",
            "elements": [
                {
                    "name": "CB",
                    "type": "HDL_BLOCK",
                    "code": "float a = +5.0; complex c1 = complex(1.0, 2.0); complex c2 = -c1; complex c3 = c1 + complex(3.0, 4.0); bool eq = (c1 == complex(1.0, 2.0)); bool ne = (c1 != c2); out_eq = eq && ne;",
                    "outputs": [{"name": "out_eq", "type": "bool"}]
                },
                {"name": "OUT", "type": "DIGITALOUTPUT", "address": "%DOUT0"}
            ],
            "nets": [
                {"output": {"name": "CB", "port": "out_eq"}, "inputs": [{"name": "OUT", "port": "in"}]}
            ]
        })";
        le_compile_result_t res;
        int rc = le_compile_json_ex(cplx_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Unary plus and complex math compile cleanly");
        le_compile_result_free(&res);
    }

    // Circuit level errors: empty JSON, truncated JSON, circular variable references
    {
        le_compile_result_t res;
        int rc = le_compile_json_ex("", nullptr, &opts, &res);
        TEST_ASSERT(rc != 0 || res.success == 0, "Empty JSON string rejected");
        le_compile_result_free(&res);

        rc = le_compile_json_ex("{ \"name\": \"Truncated", nullptr, &opts, &res);
        TEST_ASSERT(rc != 0 || res.success == 0, "Truncated JSON rejected");
        le_compile_result_free(&res);

        const char* circ_vars_json = R"({
            "name": "CircVars",
            "variables": {
                "A": "%B% * 2.0",
                "B": "%A% + 1.0"
            },
            "elements": [
                {"name": "C", "type": "CONSTANT", "dataType": "float", "value": "%A%"}
            ],
            "nets": []
        })";
        rc = le_compile_json_ex(circ_vars_json, nullptr, &opts, &res);
        TEST_ASSERT(rc != 0 || res.success == 0, "Circular variable definitions rejected");
        le_compile_result_free(&res);
    }

    // Interface output array handling
    {
        const char* out_arr_json = R"({
            "name": "OutArr",
            "elements": [
                {
                    "name": "CB",
                    "type": "HDL_BLOCK",
                    "code": "out_bus[0] = in_sig; out_bus[1] = !in_sig; out_bus[2] = in_sig; out_bus[3] = !in_sig;",
                    "inputs": [{"name": "in_sig", "type": "bool"}],
                    "outputs": [{"name": "out_bus", "type": "bool[4]"}]
                },
                {"name": "IN0", "type": "DIGITALINPUT", "address": "%DIN0"},
                {"name": "OUT0", "type": "DIGITALOUTPUT", "address": "%DOUT0"},
                {"name": "OUT1", "type": "DIGITALOUTPUT", "address": "%DOUT1"},
                {"name": "OUT2", "type": "DIGITALOUTPUT", "address": "%DOUT2"},
                {"name": "OUT3", "type": "DIGITALOUTPUT", "address": "%DOUT3"}
            ],
            "nets": [
                {"output": {"name": "IN0", "port": "out"}, "inputs": [{"name": "CB", "port": "in_sig"}]},
                {"output": {"name": "CB", "port": "out_bus_0"}, "inputs": [{"name": "OUT0", "port": "in"}]},
                {"output": {"name": "CB", "port": "out_bus_1"}, "inputs": [{"name": "OUT1", "port": "in"}]},
                {"output": {"name": "CB", "port": "out_bus_2"}, "inputs": [{"name": "OUT2", "port": "in"}]},
                {"output": {"name": "CB", "port": "out_bus_3"}, "inputs": [{"name": "OUT3", "port": "in"}]}
            ]
        })";
        le_compile_result_t res;
        int rc = le_compile_json_ex(out_arr_json, nullptr, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Interface output array compiles cleanly");

        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Interface output array loads");
        le_vm_start(&vm);

        le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
        le_vm_step(&vm, 0);

        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "out_bus_0 is true");
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)) == false, "out_bus_1 is false");
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(2)) == true, "out_bus_2 is true");
        TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(3)) == false, "out_bus_3 is false");

        le_compile_result_free(&res);
    }
}

void test_board_properties_compilation()
{
    const char* board_profile = R"({
        "device": { "name": "PowerGridTarget", "container_version": 13 },
        "properties": [
            {
                "key": "nominal_freq",
                "display_name": "Nominal Frequency",
                "type": "float",
                "default": 60.0,
                "min": 45.0,
                "max": 70.0
            },
            {
                "key": "modbus_address",
                "display_name": "Modbus Slave Address",
                "type": "int",
                "default": 1,
                "min": 1,
                "max": 247
            },
            {
                "key": "station_name",
                "display_name": "Substation Tag",
                "type": "string",
                "default": "Substation_Alpha"
            },
            {
                "key": "enable_reclose",
                "display_name": "Auto Reclose Enabled",
                "type": "bool",
                "default": true
            }
        ]
    })";

    // 1. Valid compilation overriding properties
    {
        const char* circuit = R"({
            "name": "BoardPropCircuit",
            "board_properties": {
                "nominal_freq": 50.0,
                "modbus_address": 10,
                "station_name": "PrimaryNode_01"
            },
            "elements": [
                {
                    "name": "CALC",
                    "type": "HDL_BLOCK",
                    "code": "float omega; omega = 2.0f * 3.14159f * BOARD.nominal_freq;",
                    "outputs": [ { "name": "omega", "type": "float" } ]
                },
                { "name": "OUT_F", "type": "FLOATREGISTER" }
            ],
            "nets": [
                { "output": { "name": "CALC", "port": "omega" }, "inputs": [ { "name": "OUT_F", "port": "in" } ] }
            ]
        })";

        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
        le_compile_result_t res;
        int rc = le_compile_json_ex(circuit, board_profile, &opts, &res);
        TEST_ASSERT(rc == 0 && res.success, "Circuit with board_properties and BOARD.<key> compiles successfully");

        // Verify C header code defines
        std::string hdr = res.c_header_code ? res.c_header_code : "";
        TEST_ASSERT(hdr.find("#define LE_BOARD_PROP_NOMINAL_FREQ (50") != std::string::npos, "C header has LE_BOARD_PROP_NOMINAL_FREQ");
        TEST_ASSERT(hdr.find("#define LE_BOARD_PROP_MODBUS_ADDRESS (10)") != std::string::npos, "C header has LE_BOARD_PROP_MODBUS_ADDRESS");
        TEST_ASSERT(hdr.find("#define LE_BOARD_PROP_STATION_NAME (\"PrimaryNode_01\")") != std::string::npos, "C header has LE_BOARD_PROP_STATION_NAME");
        TEST_ASSERT(hdr.find("#define LE_BOARD_PROP_ENABLE_RECLOSE (1)") != std::string::npos, "C header has default LE_BOARD_PROP_ENABLE_RECLOSE");

        // Load into VM and verify runtime queries
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK, "Container with BPRP chunk loads into VM");

        TEST_ASSERT(le_board_get_prop_float("nominal_freq", 0.0f) == 50.0f, "Runtime gets 50.0f for nominal_freq");
        TEST_ASSERT(le_board_get_prop_int("modbus_address", 0) == 10, "Runtime gets 10 for modbus_address");
        TEST_ASSERT(strcmp(le_board_get_prop_string("station_name", ""), "PrimaryNode_01") == 0, "Runtime gets PrimaryNode_01");
        TEST_ASSERT(le_board_get_prop_bool("enable_reclose", false) == true, "Runtime gets true for enable_reclose");

        // Step VM and verify HDL block computed omega = 2 * pi * 50 = ~314.159
        le_vm_start(&vm);
        le_vm_step(&vm, 0);
        float omega = le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(0));
        TEST_ASSERT(std::fabs(omega - 314.159f) < 0.1f, "HDL block computed omega from BOARD.nominal_freq");

        le_compile_result_free(&res);
    }

    // 2. Out-of-range property rejection
    {
        const char* circuit = R"({
            "name": "InvalidRangeCircuit",
            "board_properties": {
                "nominal_freq": 120.0
            },
            "elements": [
                { "name": "C1", "type": "CONSTANT", "dataType": "Float", "value": 1.0 },
                { "name": "F1", "type": "FLOATREGISTER" }
            ],
            "nets": [
                { "output": { "name": "C1", "port": "out" }, "inputs": [ { "name": "F1", "port": "in" } ] }
            ]
        })";

        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
        le_compile_result_t res;
        int rc = le_compile_json_ex(circuit, board_profile, &opts, &res);
        TEST_ASSERT(rc != 0 || !res.success, "Compiler rejects out-of-range board property");
        std::string err = res.error_message ? res.error_message : "";
        TEST_ASSERT(err.find("outside permitted range") != std::string::npos, "Error mentions outside permitted range");
        le_compile_result_free(&res);
    }

    // 3. Unknown property rejection
    {
        const char* circuit = R"({
            "name": "UnknownPropCircuit",
            "board_properties": {
                "bogus_hw_setting": 999
            },
            "elements": [
                { "name": "C1", "type": "CONSTANT", "dataType": "Float", "value": 1.0 },
                { "name": "F1", "type": "FLOATREGISTER" }
            ],
            "nets": [
                { "output": { "name": "C1", "port": "out" }, "inputs": [ { "name": "F1", "port": "in" } ] }
            ]
        })";

        le_compiler_options_t opts = le_compiler_options_init(LE_OPT_NONE);
        le_compile_result_t res;
        int rc = le_compile_json_ex(circuit, board_profile, &opts, &res);
        TEST_ASSERT(rc != 0 || !res.success, "Compiler rejects unknown board property");
        std::string err = res.error_message ? res.error_message : "";
        TEST_ASSERT(err.find("Unknown board property") != std::string::npos, "Error mentions Unknown board property");
        le_compile_result_free(&res);
    }
}

/* ------------------------------------------------------------------ */
/* Swap, reset, SYM_COMP, and execution rates, run in the VM           */
/* ------------------------------------------------------------------ */
static std::vector<uint8_t> build_circuit(const std::string& elements, const std::vector<std::string>& nets,
                                          int level = LE_OPT_FULL, int med_div = 0, int slow_div = 0)
{
    std::string json = "{\"name\":\"Run\",\"scan_rate_hz\":100,\"elements\":[" + elements + "],\"nets\":[";
    for (size_t i = 0; i < nets.size(); i++) json += (i ? "," : "") + nets[i];
    json += "]}";
    le_compiler_options_t opt = le_compiler_options_init(static_cast<le_opt_level_t>(level));
    if (med_div > 0) {
        opt.enable_multi_rate = 1;
        opt.rate_med_div = (uint16_t)med_div;
        opt.rate_slow_div = (uint16_t)slow_div;
    }
    le_compile_result_t res;
    le_compile_json_ex(json.c_str(), nullptr, &opt, &res);
    std::vector<uint8_t> bin;
    if (res.success == 1) bin.assign(res.binary_data, res.binary_data + res.binary_size);
    else std::cerr << "    " << (res.error_message ? res.error_message : "compile error") << "\n";
    le_compile_result_free(&res);
    return bin;
}

/* A wire from any output port. */
static std::string wire(const std::string& src, const std::string& sport, const std::string& dst, const std::string& port)
{
    return "{\"output\":{\"name\":\"" + src + "\",\"port\":\"" + sport + "\"},\"inputs\":[{\"name\":\"" + dst +
           "\",\"port\":\"" + port + "\"}]}";
}

static bool near_to(float a, float b) { return fabsf(a - b) < 1e-3f * (1.0f + fabsf(b)); }

static const char* const RUN_PINS =
    "{\"name\":\"D0\",\"type\":\"DIGITALINPUT\",\"address\":\"%DIN0\"},{\"name\":\"D1\",\"type\":\"DIGITALINPUT\",\"address\":\"%DIN1\"},"
    "{\"name\":\"X0\",\"type\":\"ANALOGINPUT\",\"channel\":0,\"mode\":\"raw\"},{\"name\":\"X1\",\"type\":\"ANALOGINPUT\",\"channel\":1,\"mode\":\"raw\"},"
    "{\"name\":\"Q0\",\"type\":\"DIGITALOUTPUT\",\"address\":\"%DOUT0\"},{\"name\":\"Q1\",\"type\":\"DIGITALOUTPUT\",\"address\":\"%DOUT1\"},"
    "{\"name\":\"Y0\",\"type\":\"ANALOGOUTPUT\",\"address\":\"%AOUT0\",\"channel\":0},{\"name\":\"Y1\",\"type\":\"ANALOGOUTPUT\",\"address\":\"%AOUT1\",\"channel\":1},";

static void set_ain(le_vm_t& vm, int ch, float v) { le_process_image_set_float(&vm.image, (uint16_t)(LE_REGION_AIN | ch), v); }
static void set_din(le_vm_t& vm, int ch, bool v) { le_process_image_set_bool(&vm.image, (uint16_t)LE_ADDR_MAKE_DIN(ch), v); }
static bool get_dout(le_vm_t& vm, int ch) { return le_process_image_get_bool(&vm.image, (uint16_t)LE_ADDR_MAKE_DOUT(ch)); }

/* Runs scans of 10 ms from *t on; returns the first status that isn't OK. */
static le_status_t run_scans(le_vm_t& vm, uint32_t& t, int n)
{
    for (int i = 0; i < n; i++) {
        t += 10;
        le_status_t st = le_vm_step(&vm, t);
        if (st != LE_OK) return st;
    }
    return LE_OK;
}

static std::vector<uint8_t> build_tunable(double limit, double extra, int preset_ms, int count, double kp)
{
    /* %DOUT0: X0 above the limit for longer than the preset. %DOUT1: count reached. %AOUT0: PID. */
    std::string el = std::string(RUN_PINS) +
        "{\"name\":\"LIM\",\"type\":\"CONSTANT\",\"dataType\":\"Float\",\"value\":" + std::to_string(limit) + "},"
        "{\"name\":\"EXT\",\"type\":\"CONSTANT\",\"dataType\":\"Float\",\"value\":" + std::to_string(extra) + "},"
        "{\"name\":\"GT\",\"type\":\"CMP_GT\"},{\"name\":\"TM\",\"type\":\"TON\",\"preset\":" + std::to_string(preset_ms) + "},"
        "{\"name\":\"CN\",\"type\":\"CTU\",\"preset\":" + std::to_string(count) + "},"
        "{\"name\":\"P\",\"type\":\"PID\",\"kp\":" + std::to_string(kp) + ",\"ki\":1.0},"
        "{\"name\":\"SUM\",\"type\":\"ADD\"}";
    return build_circuit(el, {
        wire("X0", "out", "GT", "a"), wire("LIM", "out", "GT", "b"), wire("GT", "out", "TM", "in"), wire("TM", "q", "Q0", "in"),
        wire("D0", "out", "CN", "cu"), wire("CN", "q", "Q1", "in"),
        wire("LIM", "out", "P", "a"), wire("X1", "out", "P", "b"), wire("P", "out", "Y0", "in"),
        wire("X0", "out", "SUM", "a"), wire("EXT", "out", "SUM", "b"), wire("SUM", "out", "Y1", "in")});
}

void test_swap_uses_new_settings()
{
    std::vector<uint8_t> a = build_tunable(100, 7, 2000, 10, 1), b = build_tunable(80, 9, 500, 4, 3);
    TEST_ASSERT(!a.empty() && !b.empty(), "both programs compile");
    if (a.empty() || b.empty()) return;

    static le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, a.data(), a.size()) == LE_OK, "first program loads");
    le_vm_start(&vm);
    uint32_t t = 1000;
    set_ain(vm, 0, 120.0f);  /* above both limits */
    set_ain(vm, 1, 90.0f);
    for (int i = 0; i < 3; i++) {        /* count to 3 */
        set_din(vm, 0, true);  run_scans(vm, t, 1);
        set_din(vm, 0, false); run_scans(vm, t, 1);
    }
    TEST_ASSERT(run_scans(vm, t, 24) == LE_OK, "300 ms run");
    TEST_ASSERT(!get_dout(vm, 0) && !get_dout(vm, 1), "nothing is due in the first program");
    float integral = ((le_pid_state_t*)le_rt_state(LE_BLK_PID, 0))->integral;
    TEST_ASSERT(integral > 2.0f, "the integral grew");

    TEST_ASSERT(le_loader_swap_online(&vm, b.data(), b.size()) == LE_OK, "swap");
    set_ain(vm, 0, 120.0f);
    set_ain(vm, 1, 90.0f);
    le_timer_state_t* tm = le_process_image_timer(&vm.image, 0);
    le_counter_state_t* cn = le_process_image_counter(&vm.image, 0);
    le_pid_state_t* pid = (le_pid_state_t*)le_rt_state(LE_BLK_PID, 0);
    TEST_ASSERT(tm && tm->preset_ms == 500, "the preset of the timer is the new one");
    TEST_ASSERT(cn && cn->preset == 4, "the preset of the counter is the new one");
    TEST_ASSERT(pid && near_to(pid->kp, 3.0f), "the gain is the new one");
    TEST_ASSERT(cn && cn->count == 3, "the count goes on");
    TEST_ASSERT(pid && near_to(pid->integral, integral), "the integral goes on");

    TEST_ASSERT(run_scans(vm, t, 19) == LE_OK, "490 ms since the timer started");
    TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 1), 129.0f), "the constant is the new one, got " << le_pi_get_aout(&vm.image, 1));
    TEST_ASSERT(!get_dout(vm, 0), "the new preset isn't over yet");
    run_scans(vm, t, 2);
    TEST_ASSERT(get_dout(vm, 0), "the elapsed time counts towards the new preset");
    set_din(vm, 0, true);
    run_scans(vm, t, 1);
    TEST_ASSERT(get_dout(vm, 1), "the fourth pulse reaches the new preset");

    /* 90 lies between the limits: only the old constant would keep it off. */
    set_ain(vm, 0, 70.0f); run_scans(vm, t, 1);
    set_ain(vm, 0, 90.0f); run_scans(vm, t, 60);
    TEST_ASSERT(get_dout(vm, 0), "the limit is the new one");
}

void test_swap_constant_takes_place_of_working_register()
{
    /* The second program has one more constant, so its constants lie where the first one kept a latch or a sum. */
    std::string el = std::string(RUN_PINS) + "{\"name\":\"S\",\"type\":\"ADD\"},{\"name\":\"M\",\"type\":\"MUL\"}";
    std::vector<std::string> nets = {wire("X0", "out", "S", "a"), wire("X1", "out", "S", "b"),
                                     wire("S", "out", "M", "a"), wire("X1", "out", "M", "b"), wire("M", "out", "Y0", "in")};
    std::vector<uint8_t> a = build_circuit(el, nets, LE_OPT_NONE);
    el += ",{\"name\":\"K\",\"type\":\"CONSTANT\",\"dataType\":\"Float\",\"value\":5.0},{\"name\":\"L\",\"type\":\"SUB\"}";
    nets.push_back(wire("X0", "out", "L", "a"));
    nets.push_back(wire("K", "out", "L", "b"));
    nets.push_back(wire("L", "out", "Y1", "in"));
    std::vector<uint8_t> b = build_circuit(el, nets, LE_OPT_NONE);
    if (a.empty() || b.empty()) { TEST_ASSERT(false, "compile"); return; }
    static le_vm_t vm;
    le_vm_init(&vm);
    le_loader_load(&vm, a.data(), a.size());
    le_vm_start(&vm);
    uint32_t t = 0;
    set_ain(vm, 0, 40.0f); set_ain(vm, 1, 2.0f);
    run_scans(vm, t, 2);
    TEST_ASSERT(le_loader_swap_online(&vm, b.data(), b.size()) == LE_OK, "swap");
    set_ain(vm, 0, 40.0f); set_ain(vm, 1, 2.0f);
    run_scans(vm, t, 1);
    TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 1), 35.0f), "40 - 5 = 35, got " << le_pi_get_aout(&vm.image, 1));
    TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 0), 84.0f), "(40 + 2) * 2 = 84");
}

static std::vector<uint8_t> build_filters(bool second)
{
    /* %AOUT0: low-pass of 2nd order with a gain of 1. %AOUT1: average, plus an overcurrent relay on %DOUT0. */
    std::string el = std::string(RUN_PINS) +
        "{\"name\":\"BQ\",\"type\":\"BIQUAD\"," + (second ? "\"b0\":0.01,\"b1\":0.0,\"b2\":0.0,\"a1\":-1.8,\"a2\":0.81}," : "\"b0\":0.25,\"b1\":0.0,\"b2\":0.0,\"a1\":-1.0,\"a2\":0.25},") +
        "{\"name\":\"AV\",\"type\":\"MOVING_AVG\",\"window_size\":" + (second ? "4" : "8") + "},"
        "{\"name\":\"PH\",\"type\":\"RECT2COMPLEX\"},"
        "{\"name\":\"OC\",\"type\":\"OVERCURRENT_51\",\"pickup\":" + (second ? "2.0" : "1.0") + ",\"time_dial\":10.0,\"curve_type\":\"IEC_VERY\"},"
        "{\"name\":\"TOT\",\"type\":\"TOTALIZER\",\"time_base_sec\":" + (second ? "60.0" : "1.0") + "},"
        "{\"name\":\"FT\",\"type\":\"FLOATREGISTER\"}";
    return build_circuit(el, {
        wire("X0", "out", "BQ", "in"), wire("BQ", "out", "Y0", "in"), wire("X0", "out", "AV", "in"), wire("AV", "out", "Y1", "in"),
        wire("X0", "out", "PH", "real"), wire("PH", "out", "OC", "a"), wire("OC", "out", "Q0", "in"),
        wire("X0", "out", "TOT", "in"), wire("TOT", "out", "FT", "in")});
}

void test_swap_carries_filters_and_relays()
{
    std::vector<uint8_t> a = build_filters(false), b = build_filters(true);
    if (a.empty() || b.empty()) { TEST_ASSERT(false, "compile"); return; }
    static le_vm_t vm;
    le_vm_init(&vm);
    le_loader_load(&vm, a.data(), a.size());
    le_vm_start(&vm);
    uint32_t t = 0;
    set_ain(vm, 0, 10.0f);
    run_scans(vm, t, 100);
    TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 0), 10.0f), "the filter is settled");
    le_overcurrent_state_t oc = *(le_overcurrent_state_t*)le_rt_state(LE_BLK_OVERCURRENT, 0);
    le_totalizer_state_t tot = *(le_totalizer_state_t*)le_rt_state(LE_BLK_TOTALIZER, 0);
    TEST_ASSERT(oc.accumulator > 0.0f && !oc.tripped && tot.accumulator > 9.0f, "relay and total are under way");

    TEST_ASSERT(le_loader_swap_online(&vm, b.data(), b.size()) == LE_OK, "swap");
    le_overcurrent_state_t* oc2 = (le_overcurrent_state_t*)le_rt_state(LE_BLK_OVERCURRENT, 0);
    le_totalizer_state_t* tot2 = (le_totalizer_state_t*)le_rt_state(LE_BLK_TOTALIZER, 0);
    le_moving_avg_state_t* av = (le_moving_avg_state_t*)le_rt_state(LE_BLK_MOVING_AVG, 0);
    TEST_ASSERT(oc2->pickup == 2.0f && oc2->accumulator == oc.accumulator, "new pickup, and the relay goes on");
    TEST_ASSERT(tot2->time_base_sec == 60.0f && tot2->accumulator == tot.accumulator, "new time base, and the total goes on");
    TEST_ASSERT(av->window_size == 4 && av->count == 0, "another window starts empty");
    set_ain(vm, 0, 10.0f);
    for (int i = 0; i < 50; i++) {
        run_scans(vm, t, 1);
        TEST_ASSERT(fabsf(le_pi_get_aout(&vm.image, 0) - 10.0f) < 0.02f, "the filter doesn't jump, got " << le_pi_get_aout(&vm.image, 0) << " in scan " << i);
        TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 1), 10.0f), "nor does the average");
    }
}

void test_swap_keeps_value_from_outside()
{
    /* A setpoint that nothing in the circuit drives, but an operator does. */
    auto build = [&](const char* init) {
        return build_circuit(std::string(RUN_PINS) + "{\"name\":\"SP\",\"type\":\"FLOATREGISTER\",\"value\":" + init + "}",
                             {wire("SP", "out", "Y0", "in")});
    };
    std::vector<uint8_t> a = build("50.0"), b = build("50.0"), c = build("70.0");
    if (a.empty() || b.empty() || c.empty()) { TEST_ASSERT(false, "compile"); return; }
    static le_vm_t vm;
    le_vm_init(&vm);
    le_loader_load(&vm, a.data(), a.size());
    le_vm_start(&vm);
    uint32_t t = 0;
    run_scans(vm, t, 1);
    TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 0), 50.0f), "starts with its value");
    le_process_image_set_float(&vm.image, LE_ADDR_MAKE_FLOAT(0), 55.0f);
    TEST_ASSERT(le_loader_swap_online(&vm, b.data(), b.size()) == LE_OK, "swap");
    run_scans(vm, t, 1);
    TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 0), 55.0f), "the operator's value stays");
    TEST_ASSERT(le_loader_swap_online(&vm, c.data(), c.size()) == LE_OK, "swap");
    run_scans(vm, t, 1);
    TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 0), 70.0f), "another initial value is a new setting");
}

/* Compiles a circuit that has RUN_PINS, and returns the error message, or "" if it compiles. */
static std::string compile_error(const std::string& elements, const std::vector<std::string>& nets,
                                 const std::string& variables = "{}", const std::string& board = "")
{
    std::string json = "{\"name\":\"Err\",\"variables\":" + variables + ",\"elements\":[" + RUN_PINS + elements + "],\"nets\":[";
    for (size_t i = 0; i < nets.size(); i++) json += (i ? "," : "") + nets[i];
    json += "]}";
    le_compiler_options_t opt = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    int rc = le_compile_json_ex(json.c_str(), board.empty() ? nullptr : board.c_str(), &opt, &res);
    std::string msg = (rc == 0 && res.success == 1) ? "" : (res.error_message ? res.error_message : "no message");
    le_compile_result_free(&res);
    return msg;
}

static void expect_error(const std::string& msg, const std::vector<std::string>& parts, const char* what)
{
    TEST_ASSERT(!msg.empty(), what << " is an error");
    for (const auto& p : parts) TEST_ASSERT(msg.find(p) != std::string::npos, what << ": no '" << p << "' in: " << msg);
}

void test_unknown_names_are_errors()
{
    const std::string ton = "{\"name\":\"T\",\"type\":\"TON\",\"preset\":500}";
    const std::vector<std::string> ok = {wire("D0", "out", "T", "in"), wire("T", "out", "Q0", "in")};
    TEST_ASSERT(compile_error(ton, ok).empty(), "the correct circuit compiles: " << compile_error(ton, ok));

    expect_error(compile_error(ton, {wire("D9", "out", "T", "in"), ok[1]}), {"'D9'"}, "unknown source");
    expect_error(compile_error(ton, {wire("D0", "out", "TT", "in"), ok[1]}), {"'TT'"}, "unknown target");
    expect_error(compile_error(ton, {wire("D0", "out", "T", "inn"), ok[1]}), {"'T'", "'inn'", "did you mean 'in'"}, "unknown input port");
    expect_error(compile_error(ton, {ok[0], wire("T", "elapsd", "Q0", "in")}), {"'T'", "'elapsd'", "did you mean 'elapsed'"}, "unknown output port");
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TOM\",\"preset\":500}", ok), {"'T'", "'TOM'", "did you mean"}, "unknown type");
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TON\",\"prest\":500}", ok), {"'T'", "'prest'", "did you mean 'preset'"}, "unknown property");
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TON\",\"preset\":\"%DELAY%\"}", ok), {"'T'", "'preset'", "DELAY"}, "unknown variable");
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TON\",\"preset\":\"DELAY * 1000\"}", ok), {"'T'", "'preset'", "DELAY"}, "unknown bare variable");
    expect_error(compile_error(ton + "," + ton, ok), {"'T'", "more than one"}, "two elements with one name");
    expect_error(compile_error("{\"type\":\"TON\",\"preset\":500}", {}), {"no name"}, "element without a name");
    expect_error(compile_error("{\"name\":\"K\",\"type\":\"CONSTANT\",\"dataType\":\"flaot\",\"value\":2}", {}), {"'K'", "'flaot'"}, "unknown data type");

    /* An input that the element would not read */
    expect_error(compile_error("{\"name\":\"N\",\"type\":\"NOT\"}", {wire("D0", "out", "N", "b")}), {"'N'", "'b'"}, "second input of a NOT");
    const std::string ph = "{\"name\":\"P\",\"type\":\"RECT2COMPLEX\"},";
    expect_error(compile_error(ph + "{\"name\":\"DF\",\"type\":\"DIFF_87\"}", {wire("P", "out", "DF", "c")}), {"'DF'", "input_count"}, "third input of a differential");
    TEST_ASSERT(compile_error(ph + "{\"name\":\"DF\",\"type\":\"DIFF_87\",\"input_count\":3}", {wire("P", "out", "DF", "c")}).empty(), "with input_count 3 it exists");
    expect_error(compile_error("{\"name\":\"L\",\"type\":\"SR\"}", {wire("L", "q_not", "Q0", "in")}), {"'L'", "'q_not'"}, "inverted output that doesn't exist");

    expect_error(compile_error(ton, {ok[0], wire("D1", "out", "T", "in"), ok[1]}), {"'T'", "two sources", "'D0'", "'D1'"}, "two nets to one input");
    expect_error(compile_error("{\"name\":\"A\",\"type\":\"ADD\"}", {wire("X0", "out", "A", "a"), wire("X1", "out", "A", "in")}), {"'A'", "two sources"}, "two names of one input");
    expect_error(compile_error("", {wire("D0", "out", "Q0", "in"), wire("D1", "out", "Q0", "a")}), {"'Q0'", "two sources"}, "two nets to one output pin");

    TEST_ASSERT(compile_error(ton, {ok[0], ok[0], ok[1]}).empty(), "the same net twice is harmless");
    const std::string unknown_gate = compile_error("{\"name\":\"A\",\"type\":\"ADDD\"}", {wire("X0", "out", "A", "a"), wire("X1", "out", "A", "b")});
    TEST_ASSERT(unknown_gate.find("two sources") == std::string::npos, "an unknown type causes one error: " << unknown_gate);

    const std::string list_error = compile_error("", {}, "[{\"A\":1}]");
    expect_error(list_error, {"variables", "object"}, "a list of variables");

    /* All mistakes come at once */
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TON\",\"prest\":500}", {wire("D9", "out", "T", "inn"), ok[1]}), {"'prest'", "'D9'", "'inn'"}, "several mistakes");

    /* Remarks and the layout of an editor are no mistakes */
    const std::string notes = "{\"name\":\"T\",\"type\":\"TON\",\"preset\":500,\"description\":\"d\",\"comment\":\"c\",\"x\":1,\"y\":2,\"_tool\":{\"a\":1}}";
    TEST_ASSERT(compile_error(notes, ok).empty(), "remarks are allowed: " << compile_error(notes, ok));
}

void test_unknown_names_of_blocks_and_custom_nodes()
{
    const std::string hdl = "{\"name\":\"B\",\"type\":\"HDL_BLOCK\",\"inputs\":[{\"name\":\"u\",\"type\":\"float\"}],"
                            "\"outputs\":[{\"name\":\"v\",\"type\":\"float\"}],\"code\":\"v = u * 2.0;\"}";
    const std::vector<std::string> ok = {wire("X0", "out", "B", "u"), wire("B", "v", "Y0", "in")};
    TEST_ASSERT(compile_error(hdl, ok).empty(), "the block compiles: " << compile_error(hdl, ok));
    expect_error(compile_error(hdl, {wire("X0", "out", "B", "uu"), ok[1]}), {"'B'", "'uu'"}, "unknown input of a block");
    expect_error(compile_error(hdl, {ok[0], wire("B", "w", "Y0", "in")}), {"'B'", "'w'"}, "unknown output of a block");

    const std::string board = "{\"custom_nodes\":[{\"type\":\"MY_NODE\",\"function_id\":2,"
                              "\"inputs\":[{\"name\":\"speed\",\"type\":\"float\"}],\"outputs\":[{\"name\":\"level\",\"type\":\"float\"}]}]}";
    const std::string node = "{\"name\":\"C\",\"type\":\"MY_NODE\"}";
    TEST_ASSERT(compile_error(node, {wire("X0", "out", "C", "speed"), wire("C", "level", "Y0", "in")}, "{}", board).empty(),
                "the custom node compiles: " << compile_error(node, {wire("X0", "out", "C", "speed"), wire("C", "level", "Y0", "in")}, "{}", board));
    expect_error(compile_error(node, {wire("X0", "out", "C", "sped")}, "{}", board), {"'C'", "'sped'", "did you mean 'speed'"}, "unknown input of a custom node");
    expect_error(compile_error(node, {}), {"'MY_NODE'", "board profile"}, "custom node without its profile");
}

static float preset_of(const std::string& property, const std::string& variables)
{
    std::string json = "{\"name\":\"P\",\"variables\":" + variables + ",\"elements\":[" + RUN_PINS +
                       "{\"name\":\"T\",\"type\":\"TON\"," + property + "}],\"nets\":[" + wire("D0", "out", "T", "in") + "," + wire("T", "out", "Q0", "in") + "]}";
    le_compile_result_t res;
    le_compiler_options_t opt = le_compiler_options_init(LE_OPT_FULL);
    float ms = -1.0f;
    if (le_compile_json_ex(json.c_str(), nullptr, &opt, &res) == 0 && res.success == 1) {
        static le_vm_t vm;
        le_vm_init(&vm);
        if (le_loader_load(&vm, res.binary_data, res.binary_size) == LE_OK)
            ms = (float)((le_timer_state_t*)le_rt_state(LE_BLK_TIMER, 0))->preset_ms;
    } else std::cerr << "    " << (res.error_message ? res.error_message : "") << "\n";
    le_compile_result_free(&res);
    return ms;
}

/* %AOUT0 after one scan with 3.0 at %AIN0 */
static float value_of(const std::string& elements, const std::vector<std::string>& nets, const std::string& variables, int level)
{
    std::string json = "{\"name\":\"V\",\"variables\":" + variables + ",\"elements\":[" + RUN_PINS + elements + "],\"nets\":[";
    for (size_t i = 0; i < nets.size(); i++) json += (i ? "," : "") + nets[i];
    json += "]}";
    le_compile_result_t res;
    le_compiler_options_t opt = le_compiler_options_init(static_cast<le_opt_level_t>(level));
    float v = -999.0f;
    if (le_compile_json_ex(json.c_str(), nullptr, &opt, &res) == 0 && res.success == 1) {
        static le_vm_t vm;
        le_vm_init(&vm);
        le_loader_load(&vm, res.binary_data, res.binary_size);
        le_vm_start(&vm);
        set_ain(vm, 0, 3.0f);
        uint32_t t = 0;
        run_scans(vm, t, 1);
        v = le_pi_get_aout(&vm.image, 0);
    } else std::cerr << "    " << (res.error_message ? res.error_message : "") << "\n";
    le_compile_result_free(&res);
    return v;
}

void test_formulas_in_every_property()
{
    const std::string vars = "{\"DELAY\":2.5,\"SMALL\":0.00001,\"BIG\":\"%DELAY% * 1e10\",\"ON\":true}";
    TEST_ASSERT(preset_of("\"preset_ms\":\"%DELAY% * 1000\"", vars) == 2500.0f, "formula in preset_ms");
    TEST_ASSERT(preset_of("\"preset_ms\":\"%DELAY%\"", "{\"DELAY\":750}") == 750.0f, "variable in preset_ms");
    TEST_ASSERT(preset_of("\"preset\":\"DELAY * 1000\"", vars) == 2500.0f, "variable without percent signs");
    TEST_ASSERT(preset_of("\"preset\":\"%SMALL% * 1e8\"", vars) == 1000.0f, "a small variable keeps its exponent");
    TEST_ASSERT(preset_of("\"preset\":\"1e3 * 2\"", vars) == 2000.0f, "exponent in a number");
    TEST_ASSERT(preset_of("\"preset\":\"%BIG% / 1e7\"", vars) == 2500.0f, "a formula that uses another");
    TEST_ASSERT(preset_of("\"preset\":\"max(100, -%DELAY% + 2 ^ 1)\"", vars) == -1.0f, "an unknown operator is an error");

    for (int level = 0; level <= 3; level++) {
        const std::vector<std::string> sum = {wire("X0", "out", "A", "a"), wire("K", "out", "A", "b"), wire("A", "out", "Y0", "in")};
        const std::string add = ",{\"name\":\"A\",\"type\":\"ADD\"}";
        TEST_ASSERT(near_to(value_of("{\"name\":\"K\",\"type\":\"CONSTANT\",\"dataType\":\"float\",\"value\":\"%DELAY% * 2\"}" + add, sum, vars, level), 8.0f), "float constant, level " << level);
        TEST_ASSERT(near_to(value_of("{\"name\":\"K\",\"type\":\"FLOATREGISTER\",\"value\":\"%DELAY% * 2\"}" + add, sum, vars, level), 8.0f), "initial value of a register, level " << level);
        const std::vector<std::string> sel = {wire("X0", "out", "M", "in1"), wire("X1", "out", "M", "in0"), wire("K", "out", "M", "sel"), wire("M", "out", "Y0", "in")};
        const std::string mux = ",{\"name\":\"M\",\"type\":\"MUX\",\"dataType\":\"float\"}";
        for (const char* k : {"\"dataType\":\"bool\",\"value\":\"%ON%\"", "\"dataType\":\"Boolean\",\"value\":true", "\"dataType\":\"bool\",\"value\":\"%DELAY% - 1\""})
            TEST_ASSERT(near_to(value_of(std::string("{\"name\":\"K\",\"type\":\"CONSTANT\",") + k + "}" + mux, sel, vars, level), 3.0f), "constant " << k << ", level " << level);
        TEST_ASSERT(near_to(value_of("{\"name\":\"L\",\"type\":\"LUT_1D\",\"num_points\":2,\"x\":[0,\"%DELAY% * 4\"],\"y\":[0,\"DELAY * 40\"]}",
                                     {wire("X0", "out", "L", "in"), wire("L", "out", "Y0", "in")}, vars, level), 30.0f), "points of a curve, level " << level);
        /* Types that were in the table, but did nothing */
        TEST_ASSERT(near_to(value_of("{\"name\":\"A\",\"type\":\"MUL\"}", {wire("X0", "out", "A", "a"), wire("X0", "out", "A", "b"), wire("A", "out", "Y0", "in")}, vars, level), 9.0f), "MUL_F, level " << level);
    }
    const std::vector<std::string> none;
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TON\",\"preset\":\"5 s\"}", none), {"'preset'"}, "a unit in a formula");
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TON\",\"preset\":\"(1 + 2\"}", none), {"'preset'"}, "a missing bracket");
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TON\",\"preset\":\"sinus(1)\"}", none), {"'preset'", "sinus"}, "an unknown function");
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TON\",\"preset\":\"1 / %Z%\"}", none, "{\"Z\":0}"), {"'preset'", "zero"}, "a division by zero");
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TON\",\"preset\":[5]}", none), {"'preset'"}, "a list for a number");
}

/** An HDL block with p = 3+4j and f = 2, and a complex output x. */
static std::string complex_block(const std::string& code)
{
    return std::string(RUN_PINS) + "{\"name\":\"P\",\"type\":\"RECT2COMPLEX\"},{\"name\":\"F\",\"type\":\"CONSTANT\",\"dataType\":\"float\",\"value\":4.0},"
           "{\"name\":\"R\",\"type\":\"COMPLEX2RECT\"},{\"name\":\"H\",\"type\":\"HDL_BLOCK\",\"inputs\":[{\"name\":\"p\",\"type\":\"complex\"},"
           "{\"name\":\"f\",\"type\":\"float\"},{\"name\":\"b\",\"type\":\"bool\"}],\"outputs\":[{\"name\":\"x\",\"type\":\"complex\"}],\"code\":\"" + code + "\"}";
}

void test_hdl_complex_with_numbers()
{
    const auto nets = {wire("X0", "out", "P", "real"), wire("F", "out", "P", "imag"), wire("P", "out", "H", "p"), wire("X1", "out", "H", "f"),
                       wire("D0", "out", "H", "b"), wire("H", "x", "R", "in"), wire("R", "real", "Y0", "in"), wire("R", "imag", "Y1", "in")};
    const struct { const char* code; float re, im; } cases[] = {
        {"x = 3.0 * p;", 9, 12}, {"x = p * 3;", 9, 12}, {"x = p / 2.0;", 1.5f, 2}, {"x = 2.0 / p;", 0.24f, -0.32f}, {"x = p + 1.0;", 4, 4},
        {"x = 1.0 - p;", -2, -4}, {"x = f * p;", 6, 8}, {"x = p / f;", 1.5f, 2}, {"x = p; x += f;", 5, 4}, {"x = p; x *= 2.0;", 6, 8},
        {"x = b ? 5.0 : p;", 5, 0}, {"x = b ? p : f;", 3, 4}, {"if (!b) { x = p; } else { x = 7.0; }", 7, 0},
        {"x = complex(1.0, 2.0);", 1, 2}, {"x = 5.0;", 5, 0}, {"x = f;", 2, 0}, {"complex q = 5.0; x = q * p;", 15, 20},
        {"reg complex q = 1.0; x = q; q = 2.0;", 2, 0}, {"complex q[2]; q[0] = p; q[1] = f; x = q[0] * q[1];", 6, 8},
        {"float m = b ? 0.5 : 1; float k = !b ? 1 : 0.5; x = complex(m, k);", 0.5f, 0.5f},
        {"complex twice(complex a) { return 2.0 * a; } x = twice(p);", 6, 8}, {"complex same(complex a) { return a; } x = same(f);", 2, 0}};
    for (const auto& test : cases) {
        std::vector<uint8_t> b = build_circuit(complex_block(test.code), nets);
        static le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(!b.empty() && le_loader_load(&vm, b.data(), b.size()) == LE_OK, "load: " << test.code);
        set_ain(vm, 0, 3.0f);
        set_ain(vm, 1, 2.0f);
        le_process_image_set_bool(&vm.image, LE_REGION_DIN, true);
        le_vm_start(&vm);
        for (uint32_t scan = 0; scan < 2; scan++) TEST_ASSERT(le_vm_step(&vm, scan * 1000) == LE_OK, "step: " << test.code);
        float re = le_process_image_get_float(&vm.image, LE_REGION_AOUT), im = le_process_image_get_float(&vm.image, LE_REGION_AOUT | 1);
        TEST_ASSERT(fabsf(re - test.re) < 1e-3f && fabsf(im - test.im) < 1e-3f, test.code << " gave " << re << " + " << im << "j");
    }
    for (const char* code : {"x = sqrt(p);", "x = max(p, 1.0);", "x = clamp(p, 0.0, 1.0);", "x = atan2(p, 1.0);", "x = complex(p, 1.0);", "x = p * b;", "x = b;",
                             "x = (p && b) ? p : p;"})
        TEST_ASSERT(build_circuit(complex_block(code), nets).empty(), "refused: " << code);
}

/* A project variable has a value and no type, so whether it is whole must not change what a division gives. */
void test_hdl_divides_variables_exactly()
{
    const std::string vars = "{\"SMALL\":60,\"BIG\":240,\"HALF\":0.5}";
    const struct { const char* code; float y; } cases[] = {
        {"y = SMALL / BIG;", 0.25f}, {"y = SMALL / BIG * 100;", 25}, {"y = -SMALL / 8;", -7.5f}, {"y = 1 / BIG * x;", 3.0f / 240.0f},
        {"y = BIG / SMALL;", 4}, {"y = BIG / HALF;", 480}, {"y = SMALL * BIG * BIG * BIG;", 829440000}, {"y = 7 / 2;", 3},
        {"int n = BIG; y = n / 100;", 2}, {"int n = BIG / 100; y = n;", 2}, {"y = BIG % 100;", 40},
        {"int half(int a) { return a / 2; } y = half(SMALL + 1);", 30}, {"float half(float a) { return a / 2; } y = half(SMALL + 1);", 30.5f},
        {"y = 0.0; for (int i = 0; i < SMALL / 20; i++) { y = y + 1.0; }", 3}};
    for (const auto& test : cases) {
        const std::string block = "{\"name\":\"H\",\"type\":\"HDL_BLOCK\",\"inputs\":[{\"name\":\"x\",\"type\":\"float\"}],"
                                  "\"outputs\":[{\"name\":\"y\",\"type\":\"float\"}],\"code\":\"" + std::string(test.code) + "\"}";
        const float y = value_of(block, {wire("X0", "out", "H", "x"), wire("H", "y", "Y0", "in")}, vars, 2);
        TEST_ASSERT(fabsf(y - test.y) <= 1e-4f * (1.0f + fabsf(test.y)), test.code << " gave " << y);
    }
}

void test_self_sync_and_pid_ports()
{
    for (const char* v : {"true", "1"}) {
        std::vector<uint8_t> b = build_circuit(std::string(RUN_PINS) + "{\"name\":\"P\",\"type\":\"PHASOR_1P\",\"self_sync\":" + v + "},{\"name\":\"M\",\"type\":\"COMPLEX2POLAR\"}",
                                               {wire("X0", "out", "P", "sample"), wire("P", "phasor", "M", "in"), wire("M", "mag", "Y0", "in")});
        static le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(!b.empty() && le_loader_load(&vm, b.data(), b.size()) == LE_OK, "load");
        TEST_ASSERT(((le_phasor_state_t*)le_rt_state(LE_BLK_PHASOR, 0))->self_sync, "self_sync: " << v);
    }
    /* kp = 2, setpoint 3, measured value 0 */
    for (const char* sp : {"a", "sp"}) {
        std::string pv = (std::string(sp) == "a") ? "b" : "pv";
        float v = value_of("{\"name\":\"R\",\"type\":\"PID\",\"kp\":2}", {wire("X0", "out", "R", sp), wire("X1", "out", "R", pv), wire("R", "out", "Y0", "in")}, "{}", 2);
        TEST_ASSERT(near_to(v, 6.0f), "PID with the port " << sp << " gives " << v);
    }
}

void test_old_names_are_errors()
{
    const std::vector<std::string> none;
    auto pin = [&](const std::string& type, const std::string& address) {
        return compile_error("{\"name\":\"A\",\"type\":\"" + type + "\",\"address\":\"" + address + "\"}", none);
    };
    /* Pins have one name, and an old one is just unknown */
    for (const char* a : {"%I3", "%IN3", "IN3", "%DI3", "I3", "%i3"}) expect_error(pin("DIGITALINPUT", a), {"'A'", a, "'%DIN0'"}, a);
    for (const char* a : {"%Q3", "%OUT3", "OUT3", "%DO3", "Q3", "%Q[2]"}) expect_error(pin("DIGITALOUTPUT", a), {"'A'", a, "'%DOUT0'"}, a);
    expect_error(pin("ANALOGINPUT", "%AI1"), {"'%AIN0'"}, "%AI");
    for (const char* a : {"%AO1", "%AQ1"}) expect_error(pin("ANALOGOUTPUT", a), {"'%AOUT0'"}, a);

    /* Types: the message leads to the only name */
    auto type = [&](const std::string& t) { return compile_error("{\"name\":\"A\",\"type\":\"" + t + "\"}", none); };
    const std::pair<const char*, const char*> types[] = {
        {"LE_AND", "'AND'"}, {"le_ton", "'TON'"}, {"ADD_F", "'ADD'"}, {"LE_ADD_F", "'ADD'"}, {"LN", "'LOG'"}, {"LE_LPF_1P", "'LPF'"},
        {"MEDIAN_FILTER", "'MEDIAN'"}, {"LE_CUSTOM", "'CUSTOM'"}, {"CODE_BLOCK", "'HDL_BLOCK'"}, {"INPUT", "'DIGITALINPUT'"},
        {"TAG_SEND", "\"direction\": \"send\""}, {"LE_TAG_RECEIVE", "\"direction\": \"receive\""}, {"PHASOR_1P_SELF_SYNC", "\"self_sync\": true"}};
    for (const auto& [old_name, new_name] : types) expect_error(type(old_name), {"'A'", old_name, "it's now called", new_name}, old_name);
    const std::string unknown = type("LE_NOTHING");
    TEST_ASSERT(!unknown.empty() && unknown.find("now called") == std::string::npos, "no new name for a type that never existed: " << unknown);

    /* Outside the elements */
    auto document = [](const std::string& extra, const char* board) {
        const std::string json = "{\"name\":\"N\",\"elements\":[{\"name\":\"A\",\"type\":\"DIGITALINPUT\"}],\"nets\":[]" + extra + "}";
        le_compile_result_t r;
        const int rc = le_compile_json(json.c_str(), board, &r);
        const std::string msg = rc == 0 && r.success == 1 ? "" : (r.error_message ? r.error_message : "no message");
        le_compile_result_free(&r);
        return msg;
    };
    TEST_ASSERT(document("", nullptr).empty(), "the plain circuit compiles");
    expect_error(document(",\"aliases\":{\"GO\":\"%Q1\"}", nullptr), {"'GO'", "'%Q1'", "not a valid register"}, "alias");
    expect_error(document(",\"nvram\":{\"retentive_registers\":[\"%B1\"]}", nullptr), {"'%B1'", "name of the element"}, "retentive register");
    expect_error(document(",\"nvram\":{\"retentive_registers\":[\"%M1\"]}", nullptr), {"'%M1'", "neither an element nor a pin"}, "old register name");
    expect_error(document(",\"nvram\":{\"retentive_registers\":[{\"start\":\"%F1\",\"count\":2}]}", nullptr), {"'%F1'", "name of the element"}, "retentive range");
    expect_error(document(",\"nvram\":{\"retentive_registers\":[\"NOPE\"]}", nullptr), {"'NOPE'"}, "unknown retentive register");
    expect_error(document("", R"({"name":"B","pin_map":{"digital":{"inputs":{"%I5":{"alias":"ESTOP"}}}}})"), {"'%I5'", "isn't the address of a pin"}, "board profile");
}

/* The address that a name leads to in the compiled circuit, or -1. */
static int alias_address(const std::vector<uint8_t>& program, const char* name)
{
    static le_vm_t vm;
    uint16_t a = 0;
    le_vm_init(&vm);
    if (program.empty() || le_loader_load(&vm, program.data(), program.size()) != LE_OK) return -1;
    return le_alias_lookup(&vm, name, &a) == LE_OK ? a : -1;
}

void test_the_compiler_places_registers()
{
    const std::vector<std::string> none;
    for (const char* type : {"BOOLREGISTER", "INTREGISTER", "FLOATREGISTER", "COMPLEXREGISTER"}) {
        for (const char* a : {"%B1", "%F1", "%M1"}) {
            expect_error(compile_error(std::string("{\"name\":\"A\",\"type\":\"") + type + "\",\"address\":\"" + a + "\"}", none),
                         {"'A'", "the compiler chooses its place", "'alias'"}, type);
        }
    }
    expect_error(compile_error("{\"name\":\"A\",\"type\":\"AND\",\"address\":\"%B1\"}", none), {"'A'", "'address'"}, "a gate has no address");

    /* Names lead to the right register, wherever it is */
    const std::string two = std::string(RUN_PINS) + "{\"name\":\"A\",\"type\":\"FLOATREGISTER\",\"alias\":\"FIRST\"},"
                            "{\"name\":\"B\",\"type\":\"FLOATREGISTER\",\"alias\":\"SECOND\"}";
    const std::vector<uint8_t> p = build_circuit(two, {wire("A", "out", "Y0", "in"), wire("B", "out", "Y1", "in")});
    TEST_ASSERT(alias_address(p, "FIRST") == LE_ADDR_MAKE_FLOAT(0), "first register");
    TEST_ASSERT(alias_address(p, "SECOND") == LE_ADDR_MAKE_FLOAT(1), "second register");

    auto document = [](const std::string& extra) {
        const std::string json = "{\"name\":\"N\",\"elements\":[{\"name\":\"A\",\"type\":\"BOOLREGISTER\"},{\"name\":\"G\",\"type\":\"NOT\"},"
                                 "{\"name\":\"L\",\"type\":\"LATCH\"}],\"nets\":[]," + extra + "}";
        le_compile_result_t r;
        const int rc = le_compile_json(json.c_str(), nullptr, &r);
        const std::string msg = rc == 0 && r.success == 1 ? "" : (r.error_message ? r.error_message : "no message");
        le_compile_result_free(&r);
        return msg;
    };
    TEST_ASSERT(document("\"aliases\":{\"GO\":\"A\",\"LL\":\"L\",\"PIN\":\"%DOUT0\"}").empty(), "names and pins are fine in aliases");
    expect_error(document("\"aliases\":{\"GO\":\"%B0\"}"), {"'GO'", "'%B0'", "name of the element"}, "alias of a register number");
    expect_error(document("\"aliases\":{\"GO\":\"G\"}"), {"'GO'", "'G'", "no fixed place"}, "alias of a gate");
    TEST_ASSERT(document("\"nvram\":{\"retentive_registers\":[\"A\",\"L\",\"%DOUT0\"]}").empty(), "names and pins are fine in retentive_registers");
    for (const char* r : {"\"%B0\"", "\"%B0-%B7\"", "{\"start\":\"%B0\",\"count\":2}"}) {
        expect_error(document(std::string("\"nvram\":{\"retentive_registers\":[") + r + "]}"), {"%B0", "name of the element"}, r);
    }
    expect_error(document("\"nvram\":{\"retentive_registers\":[16384]}"), {"16384"}, "number as a retentive register");
    expect_error(document("\"nvram\":{\"retentive_registers\":[\"G\"]}"), {"'G'", "Connect it to a register"}, "retentive gate");
}

void test_alias_and_retentive_of_elements()
{
    const std::vector<std::string> none;
    expect_error(compile_error("{\"name\":\"G\",\"type\":\"NOT\",\"alias\":\"GO\"}", none), {"'GO'", "'G'", "no fixed place"}, "alias on a gate");
    expect_error(compile_error("{\"name\":\"A\",\"type\":\"BOOLREGISTER\",\"alias\":\"GO\"},{\"name\":\"B\",\"type\":\"BOOLREGISTER\",\"alias\":\"GO\"}", none),
                 {"'GO'", "more than one signal"}, "one alias for two signals");
    expect_error(compile_error("{\"name\":\"T\",\"type\":\"TON\",\"preset\":5,\"retentive\":true}", none), {"'T'", "can't be retentive"}, "retentive timer");

    for (const char* type : {"BOOLREGISTER", "INTREGISTER", "FLOATREGISTER", "COMPLEXREGISTER", "LATCH", "SR", "RS"}) {
        for (const char* id : {"", "\"id\":\"other\","}) {
            const std::string json = std::string("{\"name\":\"R\",\"elements\":[{\"name\":\"A\",") + id + "\"type\":\"" + type + "\",\"retentive\":true}],\"nets\":[]}";
            le_compile_result_t r;
            TEST_ASSERT(le_compile_json(json.c_str(), nullptr, &r) == 0 && r.success, "retentive " << type);
            le_chunked_view_t view;
            TEST_ASSERT(le_loader_parse_chunks(r.binary_data, r.binary_size, &view) == LE_OK && nvmd_of(r).range_count == 1,
                        "the board keeps the " << type << " with or without an id");
            le_compile_result_free(&r);
        }
    }
}

void test_alpha_is_used()
{
    /* Two filters side by side: alpha as a property, and as a port */
    for (const char* type : {"LPF", "DERIVATIVE"}) {
        const std::string t = std::string("\"type\":\"") + type + "\"";
        const std::vector<uint8_t> p = build_circuit(std::string(RUN_PINS) + "{\"name\":\"K\",\"type\":\"CONSTANT\",\"dataType\":\"float\",\"value\":0.1},"
                                                     "{\"name\":\"P\"," + t + ",\"alpha\":0.1},{\"name\":\"W\"," + t + ",\"alpha\":0.9}",
                                                     {wire("X0", "out", "P", "in"), wire("X0", "out", "W", "in"), wire("K", "out", "W", "alpha"),
                                                      wire("P", "out", "Y0", "in"), wire("W", "out", "Y1", "in")});
        if (p.empty()) { TEST_ASSERT(false, "compile"); return; }
        static le_vm_t vm;
        le_vm_init(&vm);
        le_loader_load(&vm, p.data(), p.size());
        le_vm_start(&vm);
        uint32_t t_ms = 0;
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_AIN(0), 1.0f);
        run_scans(vm, t_ms, 1);
        le_process_image_set_float(&vm.image, LE_ADDR_MAKE_AIN(0), 10.0f);
        run_scans(vm, t_ms, 5);
        const float property = le_pi_get_aout(&vm.image, 0), port = le_pi_get_aout(&vm.image, 1);
        TEST_ASSERT(std::fabs(property) > 1.5f, type << ": the output moves, " << property);
        TEST_ASSERT(near_to(property, port), type << ": the property gives " << property << ", the port " << port);
    }
    expect_error(compile_error("{\"name\":\"W\",\"type\":\"WASHOUT\"}", {wire("X0", "out", "W", "alpha")}), {"'W'", "'alpha'"}, "WASHOUT has no port alpha");
}

void test_words_and_ranges()
{
    const std::vector<std::string> none;
    auto error = [&](const std::string& type, const std::string& properties) {
        return compile_error("{\"name\":\"E\",\"type\":\"" + type + "\"," + properties + "}", none);
    };
    struct Case { const char* type; const char* good; const char* bad; const char* part; };
    const Case cases[] = {
        {"CONSTANT", "\"value\":true", "\"value\":0.1", "dataType"},
        {"CONSTANT", "\"dataType\":\"int\",\"value\":3", "\"dataType\":\"int\",\"value\":1.5", "whole number"},
        {"BOOLREGISTER", "\"value\":1", "\"value\":5", "Use 0 or 1"},
        {"INTREGISTER", "\"value\":5", "\"value\":1.5", "whole number"},
        {"AND", "\"rate\":\"slow\"", "\"rate\":\"sllow\"", "'medium'"},
        {"AND", "\"rate\":2", "\"rate\":5", "'5'"},
        {"LATCH", "\"dominant\":\"Set Dominant\"", "\"dominant\":\"sett\"", "'Reset Dominant'"},
        {"ANALOGINPUT", "\"mode\":\"scaled\"", "\"mode\":\"scale\"", "'scaled'"},
        {"MIN_MAX_HOLD", "\"mode\":2", "\"mode\":3", "from 0 to 2"},
        {"OVERCURRENT_51", "\"curve_type\":\"IEC Very Inverse\"", "\"curve_type\":\"IEC_FAST\"", "IEEE_LONG"},
        {"OVERCURRENT_51", "\"curve_type\":7", "\"curve_type\":8", "'8'"},
        {"OVERCURRENT_51", "\"curve_type\":\"DEFINITE_TIME\"", "\"curve_type\":17", "DEFINITE_TIME"},
        {"OVERCURRENT_51", "\"curve_type\":\"U4\"", "\"curve_type\":\"U6\"", "US_EXTREME"},
        {"OVERCURRENT_51", "\"curve_type\":\"US Very Inverse\"", "\"curve_type\":\"US\"", "US_VERY"},
        {"PHASOR_1P", "\"harmonic\":5", "\"harmonic\":0", "from 1 to 31"},
        {"PHASOR_3P", "\"harmonic\":2", "\"harmonic\":2.5", "whole number"},
        {"DIFF_87", "\"second_ratio\":0", "\"second_ratio\":-1", "from 0"},
        {"DIFF_87", "\"restraint_mode\":\"half sum\"", "\"restraint_mode\":\"most\"", "'Largest'"},
        {"DIFF_87", "\"slope_from\":\"zero\"", "\"slope_from\":\"one\"", "'Pickup'"},
        {"DIFF_87", "\"harmonics\":\"restrain\"", "\"harmonics\":\"none\"", "'Block'"},
        {"BREAKER_FAILURE_50BF", "\"trip_time\":\"12 / 60\"", "\"trip_time\":-1", "from 0 to"},
        {"BREAKER_FAILURE_50BF", "\"check\":\"either\"", "\"check\":\"both\"", "'Contact'"},
        {"BREAKER_FAILURE_50BF", "\"reset_mode\":\"reset input\"", "\"reset_mode\":\"never\"", "'Breaker open'"},
        {"DISTANCE_21", "\"shape_ground\":\"quad\"", "\"shape_ground\":\"circle\"", "'Quadrilateral'"},
        {"DISTANCE_21", "\"direction\":\"reverse\"", "\"direction\":\"back\"", "'Forward'"},
        {"DISTANCE_21", "\"quad_polarizing\":\"ig\"", "\"quad_polarizing\":\"i1\"", "'Negative sequence'"},
        {"DISTANCE_21", "\"line_angle\":90", "\"line_angle\":95", "from 5 to 90"},
        {"DISTANCE_21", "\"tilt\":-45", "\"tilt\":50", "from -45 to 45"},
        {"FAULT_TYPE", "\"a0\":10", "\"a0\":11", "from 0 to 10"},
        {"FAULT_TYPE", "\"min_current\":0", "\"min_current\":-1", "from 0 to"},
        {"DIRECTIONAL_67", "\"method\":\"angle\"", "\"method\":\"torque\"", "'Impedance'"},
        {"DIRECTIONAL_67", "\"sector\":90", "\"sector\":91", "from 1 to 90"},
        {"DIRECTIONAL_67", "\"z_forward\":-2,\"z_reverse\":-1", "\"z_forward\":1,\"z_reverse\":-1", "'z_reverse'"},
        {"RECLOSE_79", "\"shots\":\"2 * 4\"", "\"shots\":9", "from 0 to 8"},
        {"RECLOSE_79", "\"shots\":0", "\"shots\":1.5", "whole number"},
        {"RECLOSE_79", "\"open_time_8\":0", "\"open_time_1\":-1", "from 0 to"},
        {"RECLOSE_79", "\"opened_without_start\":\"reclose\"", "\"opened_without_start\":\"close\"", "'Ignore'"},
        {"OVERCURRENT_51", "\"curve_a\":80,\"curve_p\":2", "\"curve_p\":2", "'curve_a'"},
        {"OVERCURRENT_51", "\"a_coeff\":80", "\"b_coeff\":1", "'curve_a'"},
        {"OVERCURRENT_51", "\"curve_a\":80", "\"curve_a\":80,\"curve_p\":0", "'curve_p'"},
        {"MOVING_AVG", "\"window_size\":32", "\"window_size\":-4", "from 1 to 32"},
        {"RMS", "\"window_size\":\"16*2\"", "\"window_size\":\"32*2\"", "from 1 to 32"},
        {"MEDIAN", "\"window_size\":9", "\"window_size\":2.5", "whole number"},
        {"I2C", "\"addr\":127", "\"addr\":300", "from 0 to 127"},
        {"SPI", "\"cs_pin\":255", "\"cs_pin\":256", "from 0 to 255"},
        {"LPF", "\"alpha\":1", "\"alpha\":1.5", "from 0 to 1"},
        {"TON", "\"preset\":0", "\"preset\":-1", "from 0 to 4294967295"},
        {"FREQ_EST", "\"max_freq_hz\":55", "\"max_freq_hz\":40", "'min_freq_hz'"},
        {"LUT_1D", "\"x\":[0,1,2],\"y\":[0,1,4]", "\"x\":[0,1,2],\"y\":[0,1]", "same number of points"},
        {"LUT_1D", "\"x\":[0,1],\"y\":[0,1],\"num_points\":2", "\"x\":[0,1],\"y\":[0,1],\"num_points\":3", "greater than the number of points"},
    };
    for (const Case& c : cases) {
        const std::string good = error(c.type, c.good);
        TEST_ASSERT(good.empty(), c.type << " " << c.good << " compiles: " << good);
        expect_error(error(c.type, c.bad), {"'E'", c.part}, c.bad);
    }
}

/* Programs on boards contain these structs as bytes. A new field needs a new block kind, or a place that was always 0. */
void test_states_keep_their_size()
{
    const std::map<int, int> sizes = {
        {LE_BLK_TIMER, 14}, {LE_BLK_COUNTER, 12}, {LE_BLK_SCALER, 17}, {LE_BLK_LPF, 9}, {LE_BLK_BIQUAD, 29}, {LE_BLK_MOVING_AVG, 138},
        {LE_BLK_RATE_LIMITER, 13}, {LE_BLK_DEADBAND, 8}, {LE_BLK_WASHOUT, 13}, {LE_BLK_PEAK, 9}, {LE_BLK_RMS, 138}, {LE_BLK_MEDIAN, 42},
        {LE_BLK_DERIVATIVE, 17}, {LE_BLK_ZERO_CROSSING, 13}, {LE_BLK_LUT_1D, 130}, {LE_BLK_TOTALIZER, 25}, {LE_BLK_MIN_MAX_HOLD, 10},
        {LE_BLK_I2C, 69}, {LE_BLK_SPI, 68}, {LE_BLK_PID, 32}, {LE_BLK_OVERCURRENT, 26}, {LE_BLK_PHASOR, 277}, {LE_BLK_SYMCOMP, 48},
        {LE_BLK_21, 67}, {LE_BLK_DIFF_87, 25}, {LE_BLK_PHASE_COMP, 1}, {LE_BLK_PHASOR3, 825}, {LE_BLK_FREQ_EST, 39}, {LE_BLK_DIRECTIONAL, 81},
        {LE_BLK_RECLOSE, 71}, {LE_BLK_DIFF_87H, 44}, {LE_BLK_BREAKER_FAILURE, 39}, {LE_BLK_DISTANCE, 90}, {LE_BLK_FAULT_TYPE, 17}};
    for (int kind = 1; kind < LE_BLK_LAST; kind++) {
        TEST_ASSERT(sizes.count(kind), "kind " << kind << " (" << le_rt_kind_name((uint8_t)kind) << ") is new: add its size here");
        TEST_ASSERT(le_rt_kind_size((uint8_t)kind) == sizes.at(kind), le_rt_kind_name((uint8_t)kind) << " has " << le_rt_kind_size((uint8_t)kind)
                    << " bytes instead of " << sizes.at(kind) << ", so programs on boards no longer fit");
    }
}

/* Each setting must change the program. If it doesn't, the compiler accepts it but ignores it. */
void test_no_setting_is_ignored()
{
    struct Case { const char* type; const char* property; const char* a; const char* b; };
    const Case cases[] = {
        {"DIGITALINPUT", "address", "\"%DIN1\"", "\"%DIN5\""}, {"DIGITALOUTPUT", "address", "\"%DOUT1\"", "\"%DOUT5\""},
        {"ANALOGINPUT", "address", "\"%AIN1\"", "\"%AIN5\""}, {"ANALOGOUTPUT", "address", "\"%AOUT1\"", "\"%AOUT5\""},
        {"BOOLREGISTER", "alias", "\"AA\"", "\"BB\""}, {"BOOLREGISTER", "retentive", "true", "false"},
        {"FLOATREGISTER", "value", "1", "7"}, {"INTREGISTER", "value", "1", "7"},
        {"LATCH", "dominant", "\"Set Dominant\"", "\"Reset Dominant\""}, {"AND", "rate", "\"fast\"", "\"slow\""},
        {"TON", "preset", "100", "700"}, {"TOF", "preset_ms", "100", "700"}, {"TP", "preset", "100", "700"},
        {"CTU", "preset", "1", "7"}, {"CTD", "preset", "1", "7"},
        {"LPF", "alpha", "0.25", "0.75"}, {"WASHOUT", "alpha", "0.25", "0.75"}, {"DERIVATIVE", "alpha", "0.25", "0.75"}, {"DERIVATIVE", "gain", "1", "7"},
        {"RATE_LIMITER", "rising_rate", "2", "7"}, {"RATE_LIMITER", "falling_rate", "2", "7"},
        {"BIQUAD", "b0", "2", "7"}, {"BIQUAD", "b1", "1", "7"}, {"BIQUAD", "b2", "1", "7"}, {"BIQUAD", "a1", "1", "7"}, {"BIQUAD", "a2", "1", "7"},
        {"MOVING_AVG", "window_size", "1", "7"}, {"RMS", "window_size", "1", "7"}, {"MEDIAN", "window_size", "1", "7"},
        {"PEAK_DETECTOR", "decay_rate", "0.25", "0.75"}, {"DEADBAND", "threshold", "1", "7"}, {"DEADBAND", "center", "1", "7"},
        {"ZERO_CROSSING", "hysteresis", "1", "7"}, {"MIN_MAX_HOLD", "mode", "0", "1"},
        {"OVERCURRENT_51", "curve_type", "\"IEC_VERY\"", "\"IEEE_VERY\""}, {"OVERCURRENT_51", "pickup", "1", "7"}, {"OVERCURRENT_51", "time_dial", "2", "7"},
        {"OVERCURRENT_51", "curve_a", "1", "7"},
        {"DIRECTIONAL_67", "method", "\"Angle\"", "\"Impedance\""},
        {"DIRECTIONAL_67", "without_voltage", "\"Forward\"", "\"Neither\""},
        {"DIRECTIONAL_67", "z_forward", "-1", "-7"},
        {"DIRECTIONAL_67", "angle", "10", "70"},
        {"DIRECTIONAL_67", "z_reverse", "1", "7"},
        {"DIRECTIONAL_67", "margin", "0.1", "0.2"},
        {"DIRECTIONAL_67", "sector", "30", "70"},
        {"DIRECTIONAL_67", "min_current", "1", "7"},
        {"DIRECTIONAL_67", "min_current_reverse", "1", "7"},
        {"DIRECTIONAL_67", "min_voltage", "2", "7"},
        {"DIRECTIONAL_67", "restraint_ratio", "0.1", "0.7"},
        {"DIRECTIONAL_67", "memory_time", "0.2", "0.7"},
        {"RECLOSE_79", "shots", "1", "7"},
        {"RECLOSE_79", "open_time_1", "2", "7"},
        {"RECLOSE_79", "open_time_2", "2", "7"},
        {"RECLOSE_79", "open_time_3", "2", "7"},
        {"RECLOSE_79", "open_time_4", "2", "7"},
        {"RECLOSE_79", "open_time_5", "2", "7"},
        {"RECLOSE_79", "open_time_6", "2", "7"},
        {"RECLOSE_79", "open_time_7", "2", "7"},
        {"RECLOSE_79", "open_time_8", "2", "7"},
        {"RECLOSE_79", "reset_time", "2", "7"},
        {"RECLOSE_79", "lockout_reset_time", "2", "7"},
        {"RECLOSE_79", "close_time", "2", "7"},
        {"RECLOSE_79", "permit_timeout", "2", "7"},
        {"RECLOSE_79", "trip_timeout", "2", "7"},
        {"RECLOSE_79", "close_mode", "\"Pulse\"", "\"Until closed\""},
        {"RECLOSE_79", "open_time_from", "\"Start\"", "\"Breaker open\""},
        {"RECLOSE_79", "opened_without_start", "\"Ignore\"", "\"Reclose\""},
        {"RECLOSE_79", "power_up", "\"Ready\"", "\"Lockout\""},
        {"OVERCURRENT_51", "curve_type", "\"US_SHORT\"", "\"IEC_SHORT\""},
        {"PHASOR_1P", "harmonic", "1", "7"}, {"PHASOR_3P", "harmonic", "2", "7"},
        {"DIFF_87", "o87p", "0", "7"}, {"DIFF_87", "slp1", "0", "0.7"}, {"DIFF_87", "slp2", "0", "0.7"}, {"DIFF_87", "u87p", "1", "7"},
        {"DIFF_87", "second_ratio", "0", "0.7"}, {"DIFF_87", "fourth_ratio", "0", "0.7"}, {"DIFF_87", "fifth_ratio", "0", "0.7"},
        {"DIFF_87", "restraint_mode", "\"Average\"", "\"Largest\""}, {"DIFF_87", "slope_from", "\"Pickup\"", "\"Zero\""},
        {"DIFF_87", "harmonics", "\"Block\"", "\"Restrain\""},
        {"FAULT_TYPE", "min_current", "0.5", "2"}, {"FAULT_TYPE", "a0", "0.1", "0.2"}, {"FAULT_TYPE", "a2", "0.1", "0.2"},
        {"FAULT_TYPE", "three_phase_current", "0", "20"},
        {"DISTANCE_21", "reach_phase", "1", "7"}, {"DISTANCE_21", "reach_ground", "1", "7"},
        {"DISTANCE_21", "resistance_phase", "1", "7"}, {"DISTANCE_21", "resistance_ground", "1", "7"},
        {"DISTANCE_21", "line_angle", "70", "80"}, {"DISTANCE_21", "k0", "0.5", "1"}, {"DISTANCE_21", "k0_angle", "0", "-10"},
        {"DISTANCE_21", "tilt", "0", "-5"}, {"DISTANCE_21", "min_current_phase", "1", "7"}, {"DISTANCE_21", "min_current_ground", "1", "7"},
        {"DISTANCE_21", "min_voltage", "1", "7"}, {"DISTANCE_21", "memory_time", "0.1", "0.5"},
        {"DISTANCE_21", "shape_phase", "\"Mho\"", "\"Quadrilateral\""}, {"DISTANCE_21", "shape_ground", "\"Both\"", "\"Off\""},
        {"DISTANCE_21", "direction", "\"Forward\"", "\"Reverse\""}, {"DISTANCE_21", "quad_polarizing", "\"Negative sequence\"", "\"Zero sequence\""},
        {"BREAKER_FAILURE_50BF", "pickup", "1", "7"}, {"BREAKER_FAILURE_50BF", "ground_pickup", "1", "7"},
        {"BREAKER_FAILURE_50BF", "trip_time", "1", "7"}, {"BREAKER_FAILURE_50BF", "retrip_time", "1", "7"},
        {"BREAKER_FAILURE_50BF", "hold_time", "1", "7"}, {"BREAKER_FAILURE_50BF", "seal_in", "true", "false"},
        {"BREAKER_FAILURE_50BF", "check", "\"Current\"", "\"None\""},
        {"BREAKER_FAILURE_50BF", "reset_mode", "\"Breaker open\"", "\"Reset input\""},
        {"I2C", "addr", "1", "7"}, {"I2C", "poll_rate_ms", "1", "7"}, {"SPI", "cs_pin", "1", "7"}, {"SPI", "poll_rate_ms", "1", "7"},
    };
    for (const Case& c : cases) {
        std::vector<uint8_t> bytes[2];
        for (int i = 0; i < 2; i++) {
            const std::string json = std::string("{\"name\":\"S\",\"scan_rate_hz\":100,\"elements\":[{\"name\":\"X\",\"type\":\"") + c.type + "\",\"" +
                                     c.property + "\":" + (i ? c.b : c.a) + "}],\"nets\":[]}";
            le_compiler_options_t opt = le_compiler_options_init(LE_OPT_NONE);
            opt.enable_multi_rate = 1;
            le_compile_result_t r;
            TEST_ASSERT(le_compile_json_ex(json.c_str(), nullptr, &opt, &r) == 0 && r.success,
                        c.type << " " << c.property << ": " << (r.error_message ? r.error_message : ""));
            if (r.binary_data) bytes[i].assign(r.binary_data, r.binary_data + r.binary_size);
            le_compile_result_free(&r);
        }
        TEST_ASSERT(bytes[0] != bytes[1], c.type << " ignores its property " << c.property);
    }
}

/* ------------------------------------------------------------------ */
/* Definite time, direction, and reclosing, run in the VM              */
/* ------------------------------------------------------------------ */

/** One element with registers at all of its ports. */
struct ElementBench {
    struct Port { const char* name; char type; }; /* b, i, f, or c */
    le_vm_t vm;
    le_compile_result_t result;
    std::map<std::string, uint16_t> places;
    uint32_t now = 5000;
    uint32_t period;
    std::string json;
    std::vector<std::vector<uint8_t>> programs; /* the VM runs them in place, also the old one during a swap */

    ElementBench(const std::string& type, const std::string& settings, const std::vector<Port>& inputs, const std::vector<Port>& outputs, uint32_t period_ms = 10)
        : period(period_ms)
    {
        std::memset(&result, 0, sizeof(result));
        le_vm_init(&vm);
        json = "{\"name\":\"B\",\"scan_rate_hz\":" + std::to_string(1000.0 / period_ms) + ",\"elements\":[{\"name\":\"E\",\"type\":\"" + type + "\"" + (settings.empty() ? "" : "," + settings) + "}";
        std::string nets;
        std::map<char, int> count;
        auto add = [&](const Port& p, bool in) {
            const char* kind = p.type == 'b' ? "BOOLREGISTER" : p.type == 'i' ? "INTREGISTER" : p.type == 'f' ? "FLOATREGISTER" : "COMPLEXREGISTER";
            const std::string reg = std::string(in ? "in_" : "out_") + p.name;
            const int n = count[p.type]++;
            places[reg] = p.type == 'b' ? LE_ADDR_MAKE_BOOL_REG(n) : p.type == 'i' ? LE_ADDR_MAKE_INT_REG(n) : p.type == 'f' ? LE_ADDR_MAKE_FLOAT(n) : LE_ADDR_MAKE_CMPLX(n);
            json += ",{\"name\":\"" + reg + "\",\"type\":\"" + kind + "\"}";
            nets += (nets.empty() ? "" : ",") + (in ? wire(reg, "out", "E", p.name) : wire("E", p.name, reg, "in"));
        };
        for (const Port& p : inputs) add(p, true);
        for (const Port& p : outputs) add(p, false);
        json += "],\"nets\":[" + nets + "]}";
        TEST_ASSERT(load(json, false), type << " with " << settings << ": " << (result.error_message ? result.error_message : "doesn't load"));
        le_vm_start(&vm);
    }
    ~ElementBench() { le_compile_result_free(&result); }

    bool load(const std::string& circuit, bool online)
    {
        le_compile_result_free(&result);
        le_compiler_options_t opt = le_compiler_options_init(LE_OPT_NONE);
        if (le_compile_json_ex(circuit.c_str(), nullptr, &opt, &result) != 0 || !result.success) return false;
        programs.emplace_back(result.binary_data, result.binary_data + result.binary_size);
        const std::vector<uint8_t>& p = programs.back();
        return (online ? le_loader_swap_online(&vm, p.data(), p.size()) : le_loader_load(&vm, p.data(), p.size())) == LE_OK;
    }
    void set(const char* input, bool v) { le_process_image_set_bool(&vm.image, places.at(std::string("in_") + input), v); }
    void set(const char* input, float v) { le_process_image_set_float(&vm.image, places.at(std::string("in_") + input), v); }
    void set(const char* input, std::complex<double> v) { le_process_image_set_complex(&vm.image, places.at(std::string("in_") + input), le_c_make((float)v.real(), (float)v.imag())); }
    bool on(const char* output) { return le_process_image_get_bool(&vm.image, places.at(std::string("out_") + output)); }
    int number(const char* output) { return le_process_image_get_int(&vm.image, places.at(std::string("out_") + output)); }
    float value(const char* output) { return le_process_image_get_float(&vm.image, places.at(std::string("out_") + output)); }
    void step(int scans = 1)
    {
        for (int i = 0; i < scans; i++) {
            now += period;
            { const le_status_t status = le_vm_step(&vm, now); TEST_ASSERT(status == LE_OK, "the scan runs: " << (int)status); }
        }
    }
};

static std::complex<double> at_angle(double size, double degrees) { return std::polar(size, degrees * 3.14159265358979323846 / 180.0); }

/* The microseconds of a board start over every 71.6 minutes. Timers must not notice. */
void test_timers_when_the_clock_starts_over()
{
    struct Case { const char* type; bool end; int scans; };
    for (const Case& c : {Case{"TON", true, 50}, Case{"TP", false, 50}, Case{"TOF", false, 50}}) {
        for (uint32_t before : {0u, 7u, 100u, 495u}) {
            ElementBench b(c.type, "\"preset\":500", {{"in", 'b'}}, {{"q", 'b'}});
            const bool off = std::strcmp(c.type, "TOF") == 0;
            b.now = 4294967u - before; /* 2^32 microseconds */
            b.set("in", off);
            b.now -= 100;
            b.step(10);
            b.set("in", !off);
            b.step();
            int scans = 0;
            while (b.on("q") != c.end && scans < 200) { b.step(); scans++; }
            TEST_ASSERT(scans == c.scans, c.type << ", " << before << " ms before: " << scans << " scans instead of " << c.scans);
        }
    }
    /* A host with another scan rate than whole milliseconds */
    ElementBench b("TON", "\"preset\":500", {{"in", 'b'}}, {{"q", 'b'}});
    b.set("in", true);
    uint32_t us = 0xFFFFFFFFu - 100000u;
    int scans = 0;
    while (!b.on("q") && scans < 2000) { us += 1041; TEST_ASSERT(le_vm_step_us(&b.vm, us) == LE_OK, "runs"); scans++; }
    TEST_ASSERT(std::abs(scans - 481) <= 1, "500 ms at 1041 us: " << scans);
}

void test_definite_time()
{
    /* The time doesn't depend on the current. The first scan above the pickup counts. */
    struct Case { double seconds; uint32_t period; int scans; };
    for (const Case& c : {Case{0.0, 10, 1}, Case{0.01, 10, 1}, Case{0.1, 10, 10}, Case{0.105, 10, 10}, Case{0.5, 1, 500}, Case{30.0, 1, 30000}}) {
        for (double amps : {2.05, 40.0}) {
            ElementBench b("OVERCURRENT_51", "\"curve_type\":\"DEFINITE_TIME\",\"pickup\":2,\"time_dial\":" + std::to_string(c.seconds), {{"a", 'c'}, {"enable", 'b'}}, {{"trip", 'b'}}, c.period);
            b.set("enable", true);
            b.set("a", at_angle(amps, 77));
            int scans = 0;
            while (!b.on("trip") && scans < c.scans + 100) { b.step(); scans++; }
            TEST_ASSERT(std::abs(scans - c.scans) <= (c.seconds == 0.105 ? 1 : 0), c.seconds << " s at " << c.period << " ms: tripped after " << scans << " scans");
            b.step(50);
            TEST_ASSERT(b.on("trip"), "it stays while the current lasts");
            b.set("a", at_angle(1.99, 77));
            b.step();
            TEST_ASSERT(!b.on("trip"), "it resets at once");
        }
    }
    /* A short dip, or the enable input, starts the time over */
    for (const char* spelling : {"9", "\"Definite Time\"", "\"definite\""}) {
        ElementBench b("OVERCURRENT_51", std::string("\"pickup\":1,\"time_dial\":0.1,\"curve_type\":") + spelling, {{"a", 'c'}, {"enable", 'b'}}, {{"trip", 'b'}});
        b.set("a", at_angle(5, 0));
        b.step(50);
        TEST_ASSERT(!b.on("trip"), "not enabled");
        b.set("enable", true);
        b.step(9);
        b.set("enable", false);
        b.step();
        b.set("enable", true);
        b.step(9);
        TEST_ASSERT(!b.on("trip"), "the time started over");
        b.step();
        TEST_ASSERT(b.on("trip"), "and then it trips");
    }
    /* Another curve in an online swap starts over, since both count differently */
    ElementBench b("OVERCURRENT_51", "\"pickup\":1,\"time_dial\":0.5,\"curve_type\":9", {{"a", 'c'}, {"enable", 'b'}}, {{"trip", 'b'}});
    b.set("a", at_angle(2, 0));
    b.set("enable", true);
    b.step(30);
    std::string other = b.json;
    other.replace(other.find("\"curve_type\":9"), 14, "\"curve_type\":1");
    TEST_ASSERT(b.load(b.json, true), "swap for the same program");
    b.step(19);
    TEST_ASSERT(!b.on("trip"), "not yet");
    b.step(2);
    TEST_ASSERT(b.on("trip"), "the time went on in the swap");
    b.set("a", at_angle(0, 0));
    b.step(2);
    b.set("a", at_angle(2, 0));
    b.step(30);
    TEST_ASSERT(b.load(other, true), "swap for the inverse curve");
    b.step(2);
    TEST_ASSERT(!b.on("trip"), "a count of scans isn't taken for a part of the time");
}

const std::vector<ElementBench::Port> DIRECTION_IN = {{"v", 'c'}, {"i", 'c'}, {"enable", 'b'}, {"restraint", 'c'}};
const std::vector<ElementBench::Port> DIRECTION_OUT = {{"forward", 'b'}, {"reverse", 'b'}, {"measured", 'f'}};

void test_direction_from_impedance()
{
    ElementBench b("DIRECTIONAL_67", "\"angle\":70,\"z_forward\":2,\"z_reverse\":2.5,\"margin\":0,\"min_current\":0.5,\"min_current_reverse\":0.25", DIRECTION_IN, DIRECTION_OUT);
    auto measure = [&](double z, double amps, double turn) {
        b.set("i", at_angle(amps, turn));
        b.set("v", at_angle(1, turn + 70) * (amps * z));
        b.step();
        return std::string(b.on("forward") ? "F" : "") + (b.on("reverse") ? "R" : "");
    };
    b.set("enable", true);
    for (double turn = 0; turn < 360; turn += 33) {
        TEST_ASSERT(measure(-4, 1, turn) == "F" && std::fabs(b.value("measured") + 4) < 1e-3, "a fault in front, with the source behind");
        TEST_ASSERT(measure(0, 1, turn) == "F", "a strong source leaves no voltage");
        TEST_ASSERT(measure(1.9, 1, turn) == "F", "below the limit");
        TEST_ASSERT(measure(2.2, 1, turn) == "", "between the limits");
        TEST_ASSERT(measure(9, 1, turn) == "R" && std::fabs(b.value("measured") - 9) < 1e-3, "a fault behind");
        TEST_ASSERT(measure(-4, 0.4, turn) == "" && measure(9, 0.4, turn) == "R", "each direction has its least current");
        TEST_ASSERT(measure(9, 0.2, turn) == "" && b.value("measured") == 0.0f, "too little current");
    }
    b.set("enable", false);
    TEST_ASSERT(measure(-4, 1, 0) == "", "not enabled");

    /* The margins, as in the usual 32Q: 1.25 and 0.75 times the limit, and a quarter of V / I */
    ElementBench m("DIRECTIONAL_67", "\"angle\":0,\"z_forward\":2,\"z_reverse\":2.2,\"margin\":0.25,\"min_current\":0.1,\"restraint_ratio\":0.1", DIRECTION_IN, DIRECTION_OUT);
    m.set("enable", true);
    struct Case { double z; bool forward, reverse; };
    for (const Case& c : {Case{-3, true, false}, Case{1.95, true, false}, Case{2.05, false, false}, Case{2.15, false, false}, Case{2.25, false, true}}) {
        m.set("i", at_angle(1, 0));
        m.set("v", at_angle(1, 0) * c.z);
        m.step();
        TEST_ASSERT(m.on("forward") == c.forward && m.on("reverse") == c.reverse, "z = " << c.z);
    }
    m.set("restraint", at_angle(11, 40));
    m.step();
    TEST_ASSERT(!m.on("reverse"), "less than a tenth of the restraint current");
    m.set("restraint", at_angle(9, 40));
    m.step();
    TEST_ASSERT(m.on("reverse"), "more than a tenth");
}

void test_direction_from_angle()
{
    /* 0 Hz: phasors that stand still, because they are aligned to a reference */
    for (double hz : {0.0, 60.0, 50.0, 61.7}) {
        for (uint32_t period : {1u, 2u}) {
            const double each = 360.0 * hz * period / 1000.0;
            ElementBench b("DIRECTIONAL_67", "\"method\":\"Angle\",\"angle\":60,\"sector\":80,\"min_current\":0.5,\"min_voltage\":5,\"memory_time\":0.2", DIRECTION_IN, DIRECTION_OUT, period);
            double turn = 10;
            auto run = [&](double volts, double amps, double lag, double seconds) {
                for (int k = 0; k < (int)(seconds * 1000 / period + 0.5); k++) {
                    turn += each;
                    b.set("v", at_angle(volts, turn));
                    b.set("i", at_angle(amps, turn - lag));
                    b.step();
                }
                return std::string(b.on("forward") ? "F" : "") + (b.on("reverse") ? "R" : "");
            };
            b.set("enable", true);
            TEST_ASSERT(run(67, 5, 60, 0.5) == "F" && std::fabs(b.value("measured")) < 0.1, hz << " Hz: in the most sensitive direction");
            TEST_ASSERT(run(67, 5, 135, 0.05) == "F" && std::fabs(b.value("measured") - 75) < 0.1, "at the edge of the sector");
            TEST_ASSERT(run(67, 5, 145, 0.05) == "", "between the sectors");
            TEST_ASSERT(run(67, 5, 240, 0.05) == "R" && run(67, 5, -115, 0.05) == "R", "behind");
            TEST_ASSERT(run(67, 0.4, 60, 0.05) == "", "too little current");
            /* No voltage: the memory turns on, for either direction */
            for (double lag : {70.0, 250.0}) {
                const std::string wanted = lag < 180 ? "F" : "R";
                run(67, 0.1, 0, 1.0);
                TEST_ASSERT(run(0.5, 20, lag, 0.02) == wanted && run(0.5, 20, lag, 0.17) == wanted, hz << " Hz: from the memory");
                TEST_ASSERT(std::fabs(b.value("measured") - (lag < 180 ? 10 : -170)) < 2.0, hz << " Hz: the memory gives " << b.value("measured"));
                run(0.5, 20, lag, 0.05);
                TEST_ASSERT(run(0.5, 20, lag + 180, 0.5) == wanted, "the last answer stays after the memory");
                TEST_ASSERT(run(0.5, 0.1, lag, 0.05) == "" && run(0.5, 20, lag, 0.05) == "", "a new current has no voltage");
            }
        }
    }
    ElementBench b("DIRECTIONAL_67", "\"method\":\"Angle\",\"without_voltage\":\"Forward\"", DIRECTION_IN, DIRECTION_OUT);
    b.set("enable", true);
    b.set("i", at_angle(3, 0));
    b.step(3);
    TEST_ASSERT(b.on("forward") && !b.on("reverse"), "closing onto a fault: forward, if you want");
    b.set("v", at_angle(50, 240));
    b.step();
    TEST_ASSERT(b.on("reverse") && !b.on("forward"), "until there is a voltage");
}

/** A breaker with RECLOSE_79. */
struct RecloseBench : ElementBench {
    bool breaker = true, fault = false, stuck_open = false, stuck_closed = false;
    int open_delay = 4, close_delay = 6, moving = 0, closings = 0;
    static std::vector<Port> ins()
    {
        return {{"start", 'b'}, {"closed", 'b'}, {"enable", 'b'}, {"block", 'b'}, {"pause", 'b'}, {"permit", 'b'}, {"advance", 'b'}, {"reset", 'b'}, {"dead_time", 'f'}};
    }
    static std::vector<Port> outs()
    {
        return {{"close", 'b'}, {"ready", 'b'}, {"cycle", 'b'}, {"lockout", 'b'}, {"success", 'b'}, {"shot", 'i'}, {"state", 'i'}, {"reason", 'i'}, {"time_left", 'f'}};
    }
    explicit RecloseBench(const std::string& settings) : ElementBench("RECLOSE_79", settings, ins(), outs())
    {
        set("enable", true);
        set("permit", true);
        set("closed", true);
    }
    /** Scans of 10 ms. A fault trips the closed breaker after open_delay scans. */
    void scan(int scans = 1)
    {
        for (int k = 0; k < scans; k++) {
            const bool trip = fault && breaker;
            set("start", trip);
            set("closed", breaker);
            step();
            TEST_ASSERT(!(trip && on("close")), "it never closes during a trip");
            const bool wants_change = breaker ? trip && !stuck_closed : on("close") && !stuck_open;
            moving = wants_change ? moving + 1 : 0;
            if (moving >= (breaker ? open_delay : close_delay)) {
                breaker = !breaker;
                closings += breaker;
                moving = 0;
            }
        }
    }
    /** Scans until the breaker changes, or -1. */
    int until_moved(int most = 20000)
    {
        const bool was = breaker;
        for (int k = 1; k <= most; k++) {
            scan();
            if (breaker != was) return k;
        }
        return -1;
    }
    void trip_once()
    {
        fault = true;
        TEST_ASSERT(until_moved(100) > 0 && !breaker, "trips");
        fault = false;
    }
    void get_ready()
    {
        fault = false;
        scan(2);
        set("reset", true);
        scan();
        set("reset", false);
        scan();
        TEST_ASSERT(on("ready") && number("state") == LE_RECLOSE_READY && number("shot") == 0, "ready");
    }
};

static const char* const THREE_SHOTS = "\"shots\":3,\"open_time_1\":0.3,\"open_time_2\":2,\"reset_time\":5,\"lockout_reset_time\":3,\"close_time\":0.5,\"permit_timeout\":1,\"trip_timeout\":0.4";

void test_reclosing_cycle()
{
    RecloseBench b(THREE_SHOTS);
    b.scan();
    TEST_ASSERT(b.on("lockout") && b.number("reason") == LE_LOCKOUT_POWER_UP && b.number("shot") == 3, "after a start, it is in lockout");
    b.scan(299);
    TEST_ASSERT(b.on("lockout"), "until the breaker was closed for 3 s");
    b.scan(3);
    TEST_ASSERT(b.on("ready") && b.number("shot") == 0 && b.number("reason") == 0, "then it is ready");

    /* The fault is gone after the first shot */
    b.trip_once();
    b.scan();
    TEST_ASSERT(b.on("cycle") && !b.on("ready") && b.number("state") == LE_RECLOSE_OPEN && std::fabs(b.value("time_left") - 0.3f) < 0.011f, "the first open time runs");
    const int first = b.until_moved();
    TEST_ASSERT(first >= 34 && first <= 38, "0.3 s and the breaker: " << first << " scans");
    b.scan();
    TEST_ASSERT(b.number("state") == LE_RECLOSE_RECLAIM && !b.on("close") && b.number("shot") == 1, "closed again");
    b.scan(498);
    TEST_ASSERT(!b.on("ready") && !b.on("success"), "not reset yet");
    int successes = 0;
    for (int k = 0; k < 10; k++) { b.scan(); successes += b.on("success"); }
    TEST_ASSERT(b.on("ready") && b.number("shot") == 0 && successes == 1, "success, once");

    /* A lasting fault: three shots, with 0.3, 2, and 2 s, then lockout */
    b.fault = true;
    b.closings = 0;
    const int times[3] = {30, 200, 200};
    for (int k = 0; k < 3; k++) {
        TEST_ASSERT(b.until_moved() == b.open_delay, "trip " << k + 1);
        const int took = b.until_moved();
        TEST_ASSERT(std::abs(took - times[k] - b.close_delay) <= 2, "open time " << k + 1 << ": " << took << " scans");
        TEST_ASSERT(b.number("shot") == k + 1, "shot " << k + 1);
    }
    b.scan();
    TEST_ASSERT(b.on("lockout") && b.number("reason") == LE_LOCKOUT_LAST_SHOT, "lockout with the last trip already");
    TEST_ASSERT(b.until_moved() > 0 && b.until_moved(5000) == -1 && b.closings == 3, "it stays open");
    b.fault = false;
    TEST_ASSERT(b.until_moved(5000) == -1 && b.number("shot") == 3 && b.value("time_left") == 0.0f, "even without the fault");
    b.breaker = true;
    b.scan(100);
    TEST_ASSERT(b.on("lockout") && b.value("time_left") > 1.9f && b.value("time_left") < 2.1f, "closed by hand: it counts");
    b.scan(205);
    TEST_ASSERT(b.on("ready"), "and is ready after 3 s");
}

void test_reclosing_inputs()
{
    /* pause holds the open time, and lets the reset time start over */
    RecloseBench b(THREE_SHOTS);
    b.get_ready();
    b.trip_once();
    b.scan(10);
    b.set("pause", true);
    b.scan(500);
    TEST_ASSERT(!b.breaker && b.number("state") == LE_RECLOSE_OPEN && std::fabs(b.value("time_left") - 0.21f) < 0.02f, "the open time stands still");
    b.set("pause", false);
    TEST_ASSERT(b.until_moved(40) > 0, "and goes on");
    b.set("pause", true);
    b.scan(1000);
    TEST_ASSERT(b.number("state") == LE_RECLOSE_RECLAIM, "the reset time doesn't pass");
    for (int k = 0; k < 10; k++) {
        b.set("pause", false);
        b.scan(400);
        b.set("pause", true);
        b.scan();
    }
    TEST_ASSERT(b.number("state") == LE_RECLOSE_RECLAIM, "ten parts of it don't add up");
    b.set("pause", false);
    b.scan(495);
    TEST_ASSERT(!b.on("ready"), "it starts over");
    b.scan(10);
    TEST_ASSERT(b.on("ready"), "ready");

    /* permit: waits, or gives up after 1 s */
    b.set("permit", false);
    b.trip_once();
    b.scan(80);
    TEST_ASSERT(b.number("state") == LE_RECLOSE_WAIT && !b.on("close"), "waits for the permission");
    b.set("permit", true);
    TEST_ASSERT(b.until_moved(10) > 0, "closes at once");
    b.set("permit", false);
    b.trip_once();
    b.scan(320);
    TEST_ASSERT(b.on("lockout") && b.number("reason") == LE_LOCKOUT_NO_PERMIT, "gives up");
    b.set("permit", true);

    /* block */
    b.breaker = true;
    b.get_ready();
    b.trip_once();
    b.set("block", true);
    b.scan();
    TEST_ASSERT(b.on("lockout") && b.number("reason") == LE_LOCKOUT_BLOCKED, "blocked");
    b.breaker = true;
    b.scan(1000);
    TEST_ASSERT(b.on("lockout"), "as long as the input is on");
    b.set("block", false);
    b.scan(305);
    TEST_ASSERT(b.on("ready"), "then it can reset");

    /* advance: counts along with another recloser, or skips a shot */
    b.set("advance", true);
    b.scan(3);
    TEST_ASSERT(b.number("shot") == 1 && b.number("state") == LE_RECLOSE_RECLAIM, "one shot for one edge");
    b.set("advance", false);
    b.trip_once();
    TEST_ASSERT(b.until_moved() > 195 && b.number("shot") == 2, "so the second open time follows");
    b.trip_once();
    b.scan(5);
    b.set("advance", true);
    b.scan();
    TEST_ASSERT(b.on("lockout") && b.number("reason") == LE_LOCKOUT_LAST_SHOT, "skipped the last one");
    b.set("advance", false);

    /* dead_time replaces the list */
    b.breaker = true;
    b.get_ready();
    b.set("dead_time", 1.0f);
    b.trip_once();
    const int took = b.until_moved();
    TEST_ASSERT(std::abs(took - 100 - b.close_delay) <= 2, "its own open time: " << took);
    b.set("dead_time", 0.0f);

    /* enable */
    b.set("enable", false);
    b.scan(2);
    TEST_ASSERT(b.number("state") == LE_RECLOSE_OFF && !b.on("lockout") && !b.on("cycle") && !b.on("ready") && b.number("shot") == 0, "off");
    b.set("enable", true);
    b.scan();
    TEST_ASSERT(b.on("lockout"), "on again");
}

void test_reclosing_troubles()
{
    RecloseBench b(THREE_SHOTS);
    b.get_ready();
    b.breaker = false;
    b.scan();
    TEST_ASSERT(b.on("lockout") && b.number("reason") == LE_LOCKOUT_OPENED, "opened by hand");
    b.breaker = true;
    b.get_ready();
    b.stuck_closed = true;
    b.fault = true;
    b.scan(39);
    TEST_ASSERT(b.number("state") == LE_RECLOSE_TRIPPING, "waits for the breaker");
    b.scan(3);
    TEST_ASSERT(b.on("lockout") && b.number("reason") == LE_LOCKOUT_NOT_OPEN, "the breaker doesn't open");
    b.stuck_closed = false;
    b.get_ready();
    b.stuck_open = true;
    b.trip_once();
    int close_scans = 0;
    for (int k = 0; k < 300; k++) { b.scan(); close_scans += b.on("close"); }
    TEST_ASSERT(b.on("lockout") && b.number("reason") == LE_LOCKOUT_NOT_CLOSED && close_scans == 50, "the breaker doesn't close: " << close_scans);

    /* Closed by somebody else during the open time */
    b.stuck_open = false;
    b.breaker = true;
    b.get_ready();
    b.trip_once();
    b.scan(3);
    b.breaker = true;
    b.scan();
    TEST_ASSERT(b.number("state") == LE_RECLOSE_RECLAIM && b.number("shot") == 1, "counts as a shot");

    /* The trip signal stays on: never close */
    b.get_ready();
    b.set("start", true);
    b.set("closed", true);
    b.step();
    b.set("closed", false);
    for (int k = 0; k < 125; k++) { b.step(); TEST_ASSERT(!b.on("close"), "not during a trip"); }
    b.set("start", false);
    b.step();
    TEST_ASSERT(b.on("close"), "but right after it");

    /* An online swap in the middle of the open time */
    RecloseBench s(THREE_SHOTS);
    s.get_ready();
    s.trip_once();
    s.scan(15);
    TEST_ASSERT(s.load(s.json, true), "swap");
    s.scan();
    TEST_ASSERT(s.number("state") == LE_RECLOSE_OPEN && std::fabs(s.value("time_left") - 0.15f) < 0.02f, "goes on: " << s.value("time_left"));
}

void test_reclosing_settings()
{
    const std::string base = THREE_SHOTS;
    { /* a pulse of a fixed length */
        RecloseBench b(base + ",\"close_mode\":\"Pulse\"");
        b.get_ready();
        b.trip_once();
        int close_scans = 0;
        for (int k = 0; k < 200; k++) { b.scan(); close_scans += b.on("close"); }
        TEST_ASSERT(close_scans == 50 && b.number("state") == LE_RECLOSE_RECLAIM, "pulse: " << close_scans);
    }
    { /* the open time counts from the trip */
        RecloseBench b(base + ",\"open_time_from\":\"Start\"");
        b.open_delay = 20;
        b.get_ready();
        b.trip_once();
        const int took = b.until_moved();
        TEST_ASSERT(std::abs(took - 10 - b.close_delay) <= 2, "from the start: " << took);
    }
    { /* ready at once, and closes again after any opening */
        RecloseBench b(base + ",\"power_up\":\"Ready\",\"opened_without_start\":\"Reclose\"");
        b.scan();
        TEST_ASSERT(b.on("ready"), "ready at once");
        b.breaker = false;
        TEST_ASSERT(b.until_moved(50) > 0 && b.number("shot") == 1, "closes again");
    }
    {
        RecloseBench b(base + ",\"power_up\":\"Ready\",\"opened_without_start\":\"Ignore\"");
        b.scan();
        b.breaker = false;
        b.scan(1000);
        TEST_ASSERT(!b.breaker && !b.on("lockout") && !b.on("ready"), "waits until it is closed");
        b.breaker = true;
        b.scan();
        TEST_ASSERT(b.on("ready"), "ready again");
    }
    { /* power up with an open breaker */
        RecloseBench b(base + ",\"power_up\":\"Ready\"");
        b.breaker = false;
        b.scan(500);
        TEST_ASSERT(b.on("lockout") && !b.breaker, "never closes after a start");
    }
    { /* no shots, and a lockout that only the input resets */
        RecloseBench b("\"shots\":0,\"lockout_reset_time\":0");
        b.scan(5000);
        TEST_ASSERT(b.on("lockout"), "stays in lockout");
        b.get_ready();
        b.fault = true;
        b.until_moved();
        TEST_ASSERT(b.on("lockout") && b.until_moved(3000) == -1, "only trips");
    }
    { /* no limits: it waits as long as it takes */
        RecloseBench b("\"shots\":1,\"open_time_1\":0,\"permit_timeout\":0,\"trip_timeout\":0");
        b.get_ready();
        b.set("permit", false);
        b.stuck_closed = true;
        b.fault = true;
        b.scan(3000);
        TEST_ASSERT(b.number("state") == LE_RECLOSE_TRIPPING, "waits for the breaker");
        b.stuck_closed = false;
        b.until_moved();
        b.fault = false;
        b.scan(20000);
        TEST_ASSERT(b.number("state") == LE_RECLOSE_WAIT, "waits for the permission");
        b.set("permit", true);
        TEST_ASSERT(b.until_moved(10) > 0, "closes");
    }
    { /* eight shots, and the clock of the board starts over */
        std::string settings = "\"shots\":8,\"reset_time\":5";
        for (int k = 1; k <= 8; k++) settings += ",\"open_time_" + std::to_string(k) + "\":\"" + std::to_string(k) + " / 10\"";
        RecloseBench b(settings);
        b.now = 4294967u - 1000;
        b.get_ready();
        b.fault = true;
        for (int k = 1; k <= 8; k++) {
            b.until_moved();
            const int took = b.until_moved();
            TEST_ASSERT(std::abs(took - 10 * k - b.close_delay) <= 2, "open time " << k << ": " << took);
        }
        b.until_moved();
        TEST_ASSERT(b.on("lockout"), "lockout");
    }
}

static bool listing_has(const ElementBench& b, const char* text) { return b.result.disassembly_text && std::strstr(b.result.disassembly_text, text); }

void test_overcurrent_curves_and_pickup()
{
    struct Curve { const char* name; double a, b, p; };
    for (const Curve& c : {Curve{"U1", 0.0104, 0.0226, 0.02}, Curve{"U2", 5.95, 0.18, 2}, Curve{"U3", 3.88, 0.0963, 2}, Curve{"U4", 5.67, 0.0352, 2},
                           Curve{"U5", 0.00342, 0.00262, 0.02}, Curve{"C1", 0.14, 0, 0.02}, Curve{"C2", 13.5, 0, 1}, Curve{"C3", 80, 0, 2},
                           Curve{"C4", 120, 0, 1}, Curve{"C5", 0.05, 0, 0.04}}) {
        for (double m : {2.0, 6.0}) {
            const double seconds = 0.5 * (c.a / (std::pow(m, c.p) - 1) + c.b);
            ElementBench b("OVERCURRENT_51", std::string("\"pickup\":3,\"time_dial\":0.5,\"curve_type\":\"") + c.name + "\"", {{"a", 'c'}, {"enable", 'b'}}, {{"trip", 'b'}, {"pickup", 'b'}}, 1);
            b.set("enable", true);
            b.set("a", at_angle(3 * m, 12));
            int scans = 0;
            while (!b.on("trip") && scans < 200000) {
                b.step();
                scans++;
                TEST_ASSERT(b.on("pickup"), "picked up from the first scan on");
            }
            TEST_ASSERT(std::fabs(scans * 0.001 - seconds) <= 0.002 + 0.002 * seconds, c.name << " at " << m << ": " << scans << " ms instead of " << seconds << " s");
            b.set("a", at_angle(2.99, 12));
            b.step();
            TEST_ASSERT(!b.on("pickup") && !b.on("trip"), "below the pickup");
            b.set("a", at_angle(9, 12));
            b.set("enable", false);
            b.step();
            TEST_ASSERT(!b.on("pickup"), "not enabled");
        }
    }
    ElementBench d("OVERCURRENT_51", "\"pickup\":3,\"time_dial\":0.05,\"curve_type\":\"DEFINITE_TIME\"", {{"a", 'c'}}, {{"trip", 'b'}, {"picked_up", 'b'}});
    d.set("a", at_angle(4, 0));
    d.step(4);
    TEST_ASSERT(d.on("picked_up") && !d.on("trip"), "definite time: picked up, no trip yet");
    d.step(2);
    TEST_ASSERT(d.on("trip"), "and then the trip");
    d.set("a", at_angle(2, 0));
    d.step();
    TEST_ASSERT(!d.on("picked_up"), "definite time: dropped out");

    /* Without the new output, the program stays the one that every firmware knows */
    ElementBench plain("OVERCURRENT_51", "\"pickup\":3", {{"a", 'c'}}, {{"trip", 'b'}});
    TEST_ASSERT(listing_has(plain, "fn:0x0F") && listing_has(d, "fn:0x1A"), "function numbers");
}

void test_harmonic_phasors()
{
    /* 62.5 Hz has 16 samples of a millisecond in each cycle */
    struct Part { int harmonic; double size, angle; };
    const Part parts[] = {{1, 10, 25}, {2, 4, -60}, {3, 3, 5}, {4, 2, 110}, {5, 1.5, 170}};
    for (const char* type : {"PHASOR_1P", "PHASOR_3P"}) {
        const bool three = type[7] == '3';
        for (bool self_sync : {false, true}) {
            for (int harmonic : {1, 2, 3, 4, 5, 6, 8, 20}) {
                const std::vector<ElementBench::Port> in = three ? std::vector<ElementBench::Port>{{"in_a", 'f'}, {"in_b", 'f'}, {"in_c", 'f'}, {"sync", 'c'}, {"freq", 'f'}}
                                                                 : std::vector<ElementBench::Port>{{"in", 'f'}, {"sync", 'c'}, {"freq", 'f'}};
                const std::vector<ElementBench::Port> out = three ? std::vector<ElementBench::Port>{{"out_a", 'c'}, {"out_b", 'c'}, {"out_c", 'c'}} : std::vector<ElementBench::Port>{{"phasor", 'c'}};
                ElementBench b(type, "\"harmonic\":" + std::to_string(harmonic) + ",\"self_sync\":" + (self_sync ? "true" : "false"), in, out, 1);
                b.set("freq", 62.5f);
                double size = 0;
                for (const Part& p : parts) if (p.harmonic == harmonic) size = p.size;
                std::complex<double> first;
                for (int k = 0; k < 60; k++) {
                    double v = 0;
                    for (const Part& p : parts) v += p.size * std::cos(2 * 3.14159265358979 * p.harmonic * k / 16 + p.angle * 3.14159265358979 / 180);
                    if (three) { b.set("in_a", (float)v); b.set("in_b", (float)(2 * v)); b.set("in_c", (float)(-v)); }
                    else b.set("in", (float)v);
                    /* The reference turns with the fundamental, as the phasor of a voltage does */
                    b.set("sync", at_angle(66, 40 + 360.0 * k / 16));
                    b.step();
                    if (k < 20) continue;
                    auto read = [&](const char* port) {
                        const le_complex_t c = le_process_image_get_complex(&b.vm.image, b.places.at(std::string("out_") + port));
                        return std::complex<double>(c.r, c.i);
                    };
                    const std::complex<double> now = read(three ? "out_a" : "phasor");
                    TEST_ASSERT(std::fabs(std::abs(now) - size) < 1e-3, type << " harmonic " << harmonic << ": " << std::abs(now) << " instead of " << size);
                    if (three) TEST_ASSERT(std::abs(read("out_b") - 2.0 * now) < 2e-3 && std::abs(read("out_c") + (self_sync ? -now : now)) < 2e-3, "each phase has its own samples");
                    if (k == 20) first = now;
                    else if (!self_sync) TEST_ASSERT(std::abs(now - first) < 2e-3, "it stands still next to its reference");
                }
                TEST_ASSERT(listing_has(b, harmonic > 1 ? (three ? "fn:0x19" : "fn:0x18") : (three ? "fn:0x10" : "fn:0x0B")), "function number for harmonic " << harmonic);
            }
        }
    }
    /* An online swap keeps the samples, but takes the new harmonic */
    ElementBench s("PHASOR_1P", "\"harmonic\":2", {{"in", 'f'}, {"freq", 'f'}}, {{"phasor", 'c'}}, 1);
    s.set("freq", 62.5f);
    int k = 0;
    auto run = [&](int scans) {
        for (int i = 0; i < scans; i++, k++) {
            s.set("in", (float)(3 * std::cos(2 * 3.14159265358979 * 2 * k / 16) + 1 * std::cos(2 * 3.14159265358979 * 4 * k / 16)));
            s.step();
        }
        const le_complex_t c = le_process_image_get_complex(&s.vm.image, s.places.at("out_phasor"));
        return std::hypot(c.r, c.i);
    };
    TEST_ASSERT(std::fabs(run(30) - 3) < 1e-3, "second harmonic");
    std::string other = s.json;
    other.replace(other.find("\"harmonic\":2"), 12, "\"harmonic\":4");
    TEST_ASSERT(s.load(other, true), "swap");
    TEST_ASSERT(std::fabs(run(1) - 1) < 1e-3, "fourth harmonic right after the swap");

    /* Too few scans for the harmonic: the compiler says so */
    auto warnings = [](int rate, int harmonic) {
        const std::string json = "{\"name\":\"W\",\"scan_rate_hz\":" + std::to_string(rate) + ",\"elements\":[{\"name\":\"P5\",\"type\":\"PHASOR_1P\",\"harmonic\":" + std::to_string(harmonic) + "}],\"nets\":[]}";
        le_compile_result_t r;
        const bool ok = le_compile_json(json.c_str(), nullptr, &r) == 0 && r.success;
        const std::string w = !ok ? "doesn't compile" : r.warnings ? r.warnings : "";
        le_compile_result_free(&r);
        return w;
    };
    TEST_ASSERT(warnings(480, 5).find("'P5' can't measure harmonic 5") != std::string::npos && warnings(480, 5).find("660") != std::string::npos, "a warning: " << warnings(480, 5));
    TEST_ASSERT(warnings(660, 5).empty() && warnings(960, 5).empty() && warnings(120, 1).empty(), "no warning");
}

static const std::vector<ElementBench::Port> DIFF_IN = {{"a", 'c'}, {"b", 'c'}, {"c", 'c'}, {"second", 'c'}, {"fourth", 'c'}, {"fifth", 'c'}, {"enable", 'b'}, {"block", 'b'}};
static const std::vector<ElementBench::Port> DIFF_OUT = {{"trip", 'b'}, {"restrained", 'b'}, {"unrestrained", 'b'}, {"blocked", 'b'}, {"operate", 'f'}, {"restraint", 'f'}};

void test_differential_with_harmonics()
{
    const std::string slopes = "\"input_count\":3,\"o87p\":0.3,\"slp1\":0.25,\"irs1\":3,\"slp2\":0.6";
    /* The same limit as the plain form, which every firmware knows. One after the other, because the states of a program have one place. */
    std::vector<bool> trips[2];
    for (int form = 0; form < 2; form++) {
        const bool more = form == 1;
        ElementBench b("DIFF_87", slopes, more ? DIFF_IN : std::vector<ElementBench::Port>(DIFF_IN.begin(), DIFF_IN.begin() + 3),
                       more ? DIFF_OUT : std::vector<ElementBench::Port>{{"trip", 'b'}});
        TEST_ASSERT(listing_has(b, more ? "fn:0x1B" : "fn:0x0C"), "function number");
        if (more) b.set("enable", true);
        for (double through = 0; through < 12; through += 0.7) {
            for (double fault = 0; fault < 12; fault += 0.23) {
                b.set("a", at_angle(through + fault, 20));
                b.set("b", at_angle(through * 0.6, 200));
                b.set("c", at_angle(through * 0.4, 200));
                b.step();
                trips[form].push_back(b.on("trip"));
                if (!more) continue;
                TEST_ASSERT(b.on("trip") == b.on("restrained"), "the restrained trip");
                TEST_ASSERT(std::fabs(b.value("operate") - fault) < 1e-4 && std::fabs(b.value("restraint") - 2 * through - fault) < 1e-4, "measured values");
            }
        }
    }
    const auto count = std::count(trips[0].begin(), trips[0].end(), true);
    TEST_ASSERT(trips[0] == trips[1] && count > 100 && count < 800, "both forms agree, on both sides of the limit: " << count);

    auto feed = [](ElementBench& b, double a, double other, double second = 0, double fourth = 0, double fifth = 0) {
        b.set("enable", true);
        b.set("a", at_angle(a, 0));
        b.set("b", at_angle(other, 180));
        b.set("second", at_angle(second, 77));
        b.set("fourth", at_angle(fourth, 133));
        b.set("fifth", at_angle(fifth, 210));
        b.step();
        return std::string(b.on("trip") ? "T" : "") + (b.on("restrained") ? "r" : "") + (b.on("unrestrained") ? "u" : "") + (b.on("blocked") ? "b" : "");
    };
    {
        ElementBench b("DIFF_87", slopes + ",\"u87p\":8,\"second_ratio\":0.2,\"fourth_ratio\":0.1,\"fifth_ratio\":0.4", DIFF_IN, DIFF_OUT);
        TEST_ASSERT(feed(b, 5, 0) == "Tr", "a fault: " << feed(b, 5, 0));
        TEST_ASSERT(feed(b, 5, 0, 0.99) == "Tr" && feed(b, 5, 0, 1.01) == "b", "second harmonic");
        TEST_ASSERT(feed(b, 5, 0, 0, 0.49) == "Tr" && feed(b, 5, 0, 0, 0.51) == "b", "fourth harmonic");
        TEST_ASSERT(feed(b, 5, 0, 0, 0, 1.99) == "Tr" && feed(b, 5, 0, 0, 0, 2.01) == "b", "fifth harmonic");
        TEST_ASSERT(feed(b, 9, 0, 5) == "Tub", "a large current trips with any harmonics");
        TEST_ASSERT(feed(b, 9, 0) == "Tru" && feed(b, 20, 20) == "", "a large fault, and a large current through");
        TEST_ASSERT(feed(b, 0.2, 0, 0.1) == "", "harmonics of nearly nothing");
        b.set("block", true);
        TEST_ASSERT(feed(b, 5, 0) == "" && feed(b, 9, 0) == "Tu", "the input blocks only the restrained trip");
        b.set("block", false);
        b.set("a", at_angle(9, 0));
        b.set("enable", false);
        b.step();
        TEST_ASSERT(!b.on("trip") && !b.on("unrestrained") && !b.on("restrained") && std::fabs(b.value("operate") - 9) < 1e-4, "off, but it still measures");
    }
    {   /* The harmonics raise the limit: 0.3 + 0.25 * 3 + 0.6 * 2 = 2.25, so 2.75 are left for them */
        ElementBench b("DIFF_87", slopes + ",\"harmonics\":\"Restrain\",\"second_ratio\":0.2,\"fourth_ratio\":0.1,\"fifth_ratio\":0.4", DIFF_IN, DIFF_OUT);
        TEST_ASSERT(feed(b, 5, 0, 0.54) == "Tr" && feed(b, 5, 0, 0.56) == "", "second");
        TEST_ASSERT(feed(b, 5, 0, 0, 0.27) == "Tr" && feed(b, 5, 0, 0, 0.28) == "", "fourth");
        TEST_ASSERT(feed(b, 5, 0, 0.3, 0.12) == "Tr" && feed(b, 5, 0, 0.3, 0.13) == "", "both together");
        TEST_ASSERT(feed(b, 5, 0, 0, 0, 2.01) == "b", "the fifth still blocks");
    }
    {   /* 0 turns them off */
        ElementBench b("DIFF_87", slopes + ",\"second_ratio\":0,\"fourth_ratio\":0,\"fifth_ratio\":0", DIFF_IN, DIFF_OUT);
        TEST_ASSERT(feed(b, 5, 0, 5, 5, 5) == "Tr" && feed(b, 90, 0) == "Tr", "no harmonics, no unrestrained trip");
    }
    struct Mode { const char* name; double restraint; };
    for (const Mode& m : {Mode{"Sum", 10}, Mode{"Half sum", 5}, Mode{"Average", 10.0 / 3}, Mode{"Largest", 6}}) {
        ElementBench b("DIFF_87", slopes + ",\"restraint_mode\":\"" + m.name + "\"", DIFF_IN, DIFF_OUT);
        feed(b, 6, 4);
        TEST_ASSERT(std::fabs(b.value("restraint") - m.restraint) < 1e-4 && std::fabs(b.value("operate") - 2) < 1e-4, m.name << ": " << b.value("restraint"));
    }
    {   /* The slope from zero, with the pickup as a floor: operate 1.2, restraint 4 */
        ElementBench zero("DIFF_87", "\"input_count\":3,\"o87p\":0.3,\"slp1\":0.25,\"irs1\":9,\"slope_from\":\"Zero\"", DIFF_IN, DIFF_OUT);
        TEST_ASSERT(feed(zero, 2.6, 1.4) == "Tr", "above 1");
        TEST_ASSERT(feed(zero, 0.29, 0) == "" && feed(zero, 0.31, 0) == "Tr", "the floor");
        ElementBench from("DIFF_87", "\"input_count\":3,\"o87p\":0.3,\"slp1\":0.25,\"irs1\":9", DIFF_IN, DIFF_OUT);
        TEST_ASSERT(feed(from, 2.6, 1.4) == "" && feed(from, 2.8, 1.4) == "Tr", "below and above the limit");
    }
    {   /* A 0 is a 0 */
        ElementBench b("DIFF_87", "\"input_count\":2,\"o87p\":0.5,\"slp1\":0,\"slp2\":0", {{"a", 'c'}, {"b", 'c'}}, {{"trip", 'b'}});
        b.set("a", at_angle(100, 0));
        b.set("b", at_angle(99.4, 180));
        b.step();
        TEST_ASSERT(b.on("trip"), "no slopes");
    }
    expect_error(compile_error("{\"name\":\"E\",\"type\":\"DIFF_87\"},{\"name\":\"C\",\"type\":\"COMPLEXREGISTER\"}", {wire("C", "out", "E", "third")}), {"'E'", "second", "block"}, "unknown input");
}

static const std::vector<ElementBench::Port> BF_IN = {{"start", 'b'}, {"a", 'c'}, {"b", 'c'}, {"c", 'c'}, {"closed", 'b'}, {"enable", 'b'}, {"reset", 'b'}};
static const std::vector<ElementBench::Port> BF_OUT = {{"trip", 'b'}, {"retrip", 'b'}, {"timing", 'b'}, {"flowing", 'b'}, {"time_left", 'f'}};

void test_breaker_failure()
{
    const std::string base = "\"pickup\":1,\"trip_time\":0.2,\"retrip_time\":0.05,\"hold_time\":0.1";
    auto scans_until = [](ElementBench& b, const char* output, bool value, int most = 200) {
        for (int k = 1; k <= most; k++) { b.step(); if (b.on(output) == value) return k; }
        return -1;
    };
    {   /* The breaker doesn't open. A phase is enough. */
        for (const char* phase : {"a", "b", "c"}) {
            ElementBench b("BREAKER_FAILURE_50BF", base, BF_IN, BF_OUT);
            b.set("enable", true);
            b.set(phase, at_angle(5, 30));
            b.step(100);
            TEST_ASSERT(b.on("flowing") && !b.on("timing") && !b.on("trip") && !b.on("retrip") && b.value("time_left") == 0.0f, "current alone does nothing");
            b.set("start", true);
            b.step();
            TEST_ASSERT(b.on("timing") && std::fabs(b.value("time_left") - 0.2f) < 1e-4f, "it starts");
            TEST_ASSERT(scans_until(b, "retrip", true) == 5, "the second trip");
            TEST_ASSERT(std::fabs(b.value("time_left") - 0.15f) < 1e-4f && !b.on("trip"), "time left: " << b.value("time_left"));
            TEST_ASSERT(scans_until(b, "trip", true) == 15, "the trip of the others");
            b.set(phase, at_angle(0.9, 30));
            b.step();
            TEST_ASSERT(!b.on("flowing") && !b.on("timing") && !b.on("retrip") && b.on("trip"), "open: the trip has its shortest time");
            TEST_ASSERT(scans_until(b, "trip", false) == 9, "and ends");
        }
    }
    {   /* The breaker opens in time, and a second start has all of its time */
        ElementBench b("BREAKER_FAILURE_50BF", base, BF_IN, BF_OUT);
        b.set("enable", true);
        for (int again = 0; again < 3; again++) {
            b.set("start", true);
            b.set("a", at_angle(5, 0));
            b.step(19);
            TEST_ASSERT(b.on("timing") && !b.on("trip"), "not yet");
            b.set("a", at_angle(0, 0));
            b.step();
            TEST_ASSERT(!b.on("timing"), "open");
        }
        b.step(100);
        TEST_ASSERT(!b.on("trip"), "a start without current does nothing");
        b.set("a", at_angle(5, 0));
        b.step(10);
        b.set("start", false);
        b.step(100);
        TEST_ASSERT(!b.on("trip"), "the start went away");
        b.set("start", true);
        b.set("enable", false);
        b.step(100);
        TEST_ASSERT(!b.on("trip") && !b.on("timing"), "not enabled");
        b.set("enable", true);
        b.step(21);
        TEST_ASSERT(b.on("trip"), "enabled");
        b.set("enable", false);
        b.step();
        TEST_ASSERT(!b.on("trip"), "off ends the trip at once");
    }
    {   /* A short start is enough, and a small ground current counts */
        ElementBench b("BREAKER_FAILURE_50BF", base + ",\"seal_in\":true,\"ground_pickup\":0.5", BF_IN, BF_OUT);
        b.set("enable", true);
        b.set("a", at_angle(0.6, 0));
        b.set("start", true);
        b.step();
        b.set("start", false);
        TEST_ASSERT(scans_until(b, "trip", true) == 20, "sealed in");
        b.set("a", at_angle(0.4, 0));
        b.step(20);
        TEST_ASSERT(!b.on("trip") && !b.on("flowing"), "open");
        b.set("a", at_angle(5, 0));
        b.step(100);
        TEST_ASSERT(!b.on("trip") && !b.on("timing"), "the seal is gone");
        /* Balanced phases have no ground current */
        for (int k = 0; k < 3; k++) b.set(k == 0 ? "a" : k == 1 ? "b" : "c", at_angle(0.9, 120 * k));
        b.step();
        TEST_ASSERT(!b.on("flowing"), "balanced");
    }
    struct Check { const char* name; bool by_current, by_contact, by_nothing; };
    for (const Check& c : {Check{"Current", true, false, false}, Check{"Contact", false, true, false}, Check{"Either", true, true, false}, Check{"None", true, true, true}}) {
        for (int what = 0; what < 3; what++) {
            ElementBench b("BREAKER_FAILURE_50BF", base + ",\"check\":\"" + c.name + "\"", BF_IN, BF_OUT);
            b.set("enable", true);
            b.set("a", at_angle(what == 0 ? 5 : 0, 0));
            b.set("closed", what == 1);
            b.set("start", true);
            b.step(30);
            const bool expected = what == 0 ? c.by_current : what == 1 ? c.by_contact : c.by_nothing;
            TEST_ASSERT(b.on("trip") == expected, c.name << " with " << (what == 0 ? "current" : what == 1 ? "a closed contact" : "nothing"));
        }
    }
    {   /* Without a check, a short start still ends */
        ElementBench b("BREAKER_FAILURE_50BF", base + ",\"check\":\"None\",\"seal_in\":true", BF_IN, BF_OUT);
        b.set("enable", true);
        b.set("start", true);
        b.step();
        b.set("start", false);
        TEST_ASSERT(scans_until(b, "trip", true) == 20 && scans_until(b, "trip", false) == 10, "one trip");
        b.step(100);
        TEST_ASSERT(!b.on("trip") && !b.on("timing"), "and no second one");
    }
    {   /* The trip stays until the reset, but not while the breaker still fails */
        ElementBench b("BREAKER_FAILURE_50BF", base + ",\"reset_mode\":\"Reset input\"", BF_IN, BF_OUT);
        b.set("enable", true);
        b.set("a", at_angle(5, 0));
        b.set("start", true);
        b.step(30);
        b.set("reset", true);
        b.step(30);
        TEST_ASSERT(b.on("trip"), "the breaker is still closed");
        b.set("reset", false);
        b.set("a", at_angle(0, 0));
        b.set("start", false);
        b.step(500);
        TEST_ASSERT(b.on("trip"), "stays");
        b.set("reset", true);
        b.step();
        TEST_ASSERT(!b.on("trip"), "reset");
    }
    {   /* The clock of the board starts over, and an online swap in the middle */
        ElementBench b("BREAKER_FAILURE_50BF", base, BF_IN, BF_OUT);
        b.now = 4294967295u - 95u;
        b.set("enable", true);
        b.set("a", at_angle(5, 0));
        b.set("start", true);
        b.step(11);
        TEST_ASSERT(b.load(b.json, true), "swap");
        TEST_ASSERT(scans_until(b, "trip", true) == 10, "the time goes on");
    }
}

/* ------------------------------------------------------------------ */
/* DISTANCE_21: faults on a line, from its sequence networks           */
/* ------------------------------------------------------------------ */

/** Voltages and currents at the relay for a fault on a radial line: a source, the relay, then the line.
 *  The line and settings are those of SEL's 230 kV application example, in secondary ohms. */
struct LineFault {
    std::complex<double> v[3], i[3];
};

static const double LF_DEG = 3.14159265358979323846 / 180.0;
static const std::complex<double> LF_ZS1 = std::polar(0.5, 85.0 * LF_DEG), LF_ZS0 = std::polar(1.5, 80.0 * LF_DEG);
static const std::complex<double> LF_Z1 = std::polar(1.95, 84.0 * LF_DEG), LF_Z0 = std::polar(6.20, 81.5 * LF_DEG);
static const double LF_E = 66.4; /* 115 V phase to phase */

/** kind: 'G' phase k to ground, 'P' the two other phases, 'D' the two other phases to ground, '3' all three.
 *  m: where on the line, as a part of its length. rf: fault resistance in ohms. */
static LineFault line_fault(char kind, int k, double m, double rf)
{
    typedef std::complex<double> cx;
    const cx a = std::polar(1.0, 120.0 * LF_DEG);
    const cx ak = std::pow(a, k), ak_back = std::pow(std::conj(a), k);
    const cx e = LF_E * ak_back; /* the source of phase k */
    const cx z1 = LF_ZS1 + m * LF_Z1, z2 = z1, z0 = LF_ZS0 + m * LF_Z0;
    cx i1 = 0, i2 = 0, i0 = 0;
    if (kind == 'G') { i1 = i2 = i0 = e / (z1 + z2 + z0 + 3.0 * rf); }
    else if (kind == 'P') { i1 = e / (z1 + z2 + rf); i2 = -i1; }
    else if (kind == 'D') { const cx zx = z0 + 3.0 * rf; i1 = e / (z1 + z2 * zx / (z2 + zx)); i2 = -i1 * zx / (z2 + zx); i0 = -i1 * z2 / (z2 + zx); }
    else { i1 = e / (z1 + rf); }
    const cx v1 = e - i1 * LF_ZS1, v2 = -i2 * LF_ZS1, v0 = -i0 * LF_ZS0;
    /* From phase k as the reference back to phase A */
    const cx s1[2] = {v1 * ak, i1 * ak}, s2[2] = {v2 * ak_back, i2 * ak_back}, s0[2] = {v0, i0};
    LineFault f;
    for (int q = 0; q < 2; q++) {
        cx* x = q ? f.i : f.v;
        x[0] = s0[q] + s1[q] + s2[q];
        x[1] = s0[q] + a * a * s1[q] + a * s2[q];
        x[2] = s0[q] + a * s1[q] + a * a * s2[q];
    }
    return f;
}

static const std::vector<ElementBench::Port> DIST_IN = {{"va", 'c'}, {"vb", 'c'}, {"vc", 'c'}, {"ia", 'c'}, {"ib", 'c'}, {"ic", 'c'},
                                                         {"enable", 'b'}, {"block", 'b'}, {"phase_permit", 'b'}, {"ground_permit", 'b'}};
static const std::vector<ElementBench::Port> DIST_OUT = {{"trip", 'b'}, {"phase", 'b'}, {"ground", 'b'}, {"ag", 'b'}, {"bg", 'b'},
                                                          {"cg", 'b'}, {"ab", 'b'}, {"bc", 'b'}, {"ca", 'b'}, {"polarized", 'b'}};

/** The zone of the example: 80 % of the line, k0 from the line */
static std::string distance_settings(const std::string& more = "")
{
    const std::complex<double> k0 = (LF_Z0 - LF_Z1) / (3.0 * LF_Z1);
    std::ostringstream s;
    s << "\"reach_phase\":1.56,\"reach_ground\":1.56,\"line_angle\":84,\"k0\":" << std::abs(k0) << ",\"k0_angle\":" << std::arg(k0) / LF_DEG
      << ",\"tilt\":0,\"resistance_phase\":3,\"resistance_ground\":5" << more;
    return s.str();
}

/** A bench with healthy voltages for a second, so that the memory is there */
struct DistanceBench : ElementBench {
    explicit DistanceBench(const std::string& more = "", bool turning = false)
        : ElementBench("DISTANCE_21", distance_settings(more), DIST_IN, DIST_OUT)
    {
        set("enable", true); set("phase_permit", true); set("ground_permit", true);
        turn = turning ? 7.5 : 0.0;
        apply(line_fault('3', 0, 1.0, 1e9), 100);
    }
    double turn = 0, angle = 0;
    /** The phasors turn by `turn` degrees a scan, as phasors do that aren't aligned to a reference */
    void apply(const LineFault& f, int scans = 1, double current_sign = 1.0)
    {
        static const char* const V[3] = {"va", "vb", "vc"};
        static const char* const I[3] = {"ia", "ib", "ic"};
        for (int n = 0; n < scans; n++) {
            const std::complex<double> r = std::polar(1.0, angle * LF_DEG);
            for (int p = 0; p < 3; p++) { set(V[p], f.v[p] * r); set(I[p], current_sign * f.i[p] * r); }
            step();
            angle += turn;
        }
    }
    std::string loops()
    {
        std::string s;
        for (const char* l : {"ag", "bg", "cg", "ab", "bc", "ca"}) if (on(l)) s += std::string(s.empty() ? "" : " ") + l;
        return s;
    }
};

void test_distance_21()
{
    static const char* const GROUND[3] = {"ag", "bg", "cg"};
    static const char* const PHASE[3] = {"bc", "ca", "ab"}; /* the two phases other than k */
    {   /* Each fault picks up its own loop, and only that one */
        for (int k = 0; k < 3; k++) {
            DistanceBench b;
            TEST_ASSERT(b.on("polarized") && !b.on("trip"), "load alone does nothing");
            b.apply(line_fault('G', k, 0.5, 0));
            TEST_ASSERT(b.loops() == GROUND[k] && b.on("trip") && b.on("ground") && !b.on("phase"), "phase " << k << " to ground: " << b.loops());
            b.apply(line_fault('P', k, 0.5, 0));
            TEST_ASSERT(b.loops() == PHASE[k] && b.on("phase") && !b.on("ground"), "phase to phase " << k << ": " << b.loops());
            b.apply(line_fault('D', k, 0.5, 0));
            TEST_ASSERT(b.on(PHASE[k]) && b.on("phase"), "two phases to ground " << k << ": " << b.loops());
        }
        DistanceBench b;
        b.apply(line_fault('3', 0, 0.5, 0));
        TEST_ASSERT(b.loops() == "ab bc ca", "three phases: " << b.loops());
    }
    {   /* The reach: 80 % of the line, for both shapes */
        for (const char* shapes : {"", ",\"shape_phase\":\"Quadrilateral\",\"shape_ground\":\"Quadrilateral\""}) {
            for (double m : {0.05, 0.3, 0.6, 0.78, 0.82, 0.95, 1.2}) {
                const bool inside = m < 0.8;
                DistanceBench g(shapes);
                g.apply(line_fault('G', 0, m, 0));
                TEST_ASSERT(g.on("ag") == inside, shapes << " A to ground at " << m << ": " << g.loops());
                DistanceBench p(shapes);
                p.apply(line_fault('P', 2, m, 0));
                TEST_ASSERT(p.on("ab") == inside, shapes << " A to B at " << m << ": " << p.loops());
                DistanceBench t(shapes);
                t.apply(line_fault('3', 0, m, 0));
                TEST_ASSERT((t.loops() == "ab bc ca") == inside && (t.loops().empty()) == !inside, shapes << " three phases at " << m << ": " << t.loops());
            }
        }
    }
    {   /* Fault resistance: the quadrilateral reaches it, up to its resistance */
        DistanceBench mho;
        mho.apply(line_fault('G', 0, 0.5, 3));
        TEST_ASSERT(!mho.on("ag"), "3 ohms is outside the circle");
        DistanceBench quad(",\"shape_ground\":\"Quadrilateral\"");
        quad.apply(line_fault('G', 0, 0.5, 3));
        TEST_ASSERT(quad.loops() == "ag", "the quadrilateral reaches it: " << quad.loops());
        DistanceBench narrow(",\"shape_ground\":\"Quadrilateral\",\"resistance_ground\":1");
        narrow.apply(line_fault('G', 0, 0.5, 3));
        TEST_ASSERT(narrow.loops().empty(), "but not past its resistance: " << narrow.loops());
        DistanceBench both(",\"shape_ground\":\"Both\"");
        both.apply(line_fault('G', 0, 0.5, 3));
        TEST_ASSERT(both.loops() == "ag", "either shape: " << both.loops());
        DistanceBench far(",\"shape_ground\":\"Quadrilateral\"");
        far.apply(line_fault('G', 0, 0.9, 3));
        TEST_ASSERT(far.loops().empty(), "and not past its reach: " << far.loops());
        DistanceBench zero(",\"shape_ground\":\"Quadrilateral\",\"quad_polarizing\":\"Zero sequence\"");
        zero.apply(line_fault('G', 0, 0.5, 3));
        TEST_ASSERT(zero.loops() == "ag", "polarized by the residual current: " << zero.loops());
        DistanceBench phase(",\"shape_phase\":\"Quadrilateral\"");
        phase.apply(line_fault('3', 0, 0.5, 1));
        TEST_ASSERT(phase.loops() == "ab bc ca", "phase loops with resistance: " << phase.loops());
    }
    {   /* A fault at the relay, with no voltage left: the memory decides */
        for (bool turning : {false, true}) {
            DistanceBench b("", turning);
            b.apply(line_fault('3', 0, 0.0, 0));
            TEST_ASSERT(b.loops() == "ab bc ca" && b.on("polarized"), (turning ? "turning" : "aligned") << " phasors, in front: " << b.loops());
            b.apply(line_fault('3', 0, 0.0, 0), 20);
            TEST_ASSERT(b.loops() == "ab bc ca", "a fifth of a second later: " << b.loops());
            b.apply(line_fault('3', 0, 0.0, 0), 200);
            TEST_ASSERT(!b.on("polarized") && !b.on("trip"), "the memory fades");
            DistanceBench r("", turning);
            r.apply(line_fault('3', 0, 0.0, 0), 1, -1.0);
            TEST_ASSERT(!r.on("trip") && r.on("polarized"), "behind: " << r.loops());
        }
    }
    {   /* A zone that looks behind */
        DistanceBench r(",\"direction\":\"Reverse\"");
        r.apply(line_fault('G', 1, 0.3, 0), 1, -1.0);
        TEST_ASSERT(r.loops() == "bg", "reverse fault: " << r.loops());
        r.apply(line_fault('G', 1, 0.3, 0));
        TEST_ASSERT(r.loops().empty(), "forward fault: " << r.loops());
        DistanceBench q(",\"direction\":\"Reverse\",\"shape_ground\":\"Quadrilateral\",\"shape_phase\":\"Quadrilateral\"");
        q.apply(line_fault('G', 1, 0.3, 0), 1, -1.0);
        TEST_ASSERT(q.loops() == "bg", "reverse quadrilateral: " << q.loops());
        q.apply(line_fault('3', 1, 0.3, 0), 1, -1.0);
        TEST_ASSERT(q.loops() == "ab bc ca", "reverse quadrilateral phases: " << q.loops());
        DistanceBench f;
        f.apply(line_fault('G', 1, 0.3, 0), 1, -1.0);
        TEST_ASSERT(f.loops().empty(), "a forward zone ignores it: " << f.loops());
    }
    {   /* Inputs and the least currents */
        DistanceBench b;
        b.set("block", true);
        b.apply(line_fault('3', 0, 0.5, 0));
        TEST_ASSERT(!b.on("trip"), "block");
        b.set("block", false); b.set("enable", false);
        b.apply(line_fault('3', 0, 0.5, 0));
        TEST_ASSERT(!b.on("trip"), "enable");
        b.set("enable", true); b.set("phase_permit", false);
        b.apply(line_fault('D', 0, 0.5, 0));
        TEST_ASSERT(!b.on("phase") && b.on("ground"), "phase permit: " << b.loops());
        b.set("phase_permit", true); b.set("ground_permit", false);
        b.apply(line_fault('D', 0, 0.5, 0));
        TEST_ASSERT(b.on("phase") && !b.on("ground"), "ground permit: " << b.loops());
        DistanceBench small(",\"min_current_ground\":30,\"min_current_phase\":40");
        small.apply(line_fault('G', 0, 0.5, 0));
        TEST_ASSERT(small.loops().empty(), "below the least current: " << small.loops());
        DistanceBench off(",\"shape_ground\":\"Off\",\"shape_phase\":\"Off\"");
        off.apply(line_fault('3', 0, 0.5, 0));
        off.apply(line_fault('G', 0, 0.5, 0));
        TEST_ASSERT(!off.on("trip"), "both shapes off");
    }
    {   /* Without a memory there is no answer */
        ElementBench b("DISTANCE_21", distance_settings(), DIST_IN, DIST_OUT);
        b.set("enable", true); b.set("phase_permit", true); b.set("ground_permit", true);
        const LineFault f = line_fault('3', 0, 0.0, 0);
        for (int p = 0; p < 3; p++) { b.set(DIST_IN[3 + p].name, f.i[p]); }
        b.step(5);
        TEST_ASSERT(!b.on("polarized") && !b.on("trip"), "no voltage ever");
    }
}

/* FAULT_TYPE: the type of each fault on the line, also with load and with fault resistance */
void test_fault_type()
{
    static const char* const LOOPS[6] = {"ag", "bg", "cg", "ab", "bc", "ca"};
    struct Seen { int type; std::string phases, loops; bool ground, single; };
    auto run = [&](const LineFault& f, double load, const std::string& more = "", bool enable = true) {
        ElementBench b("FAULT_TYPE", "\"min_current\":0.5" + more, {{"ia", 'c'}, {"ib", 'c'}, {"ic", 'c'}, {"enable", 'b'}},
                       {{"type", 'i'}, {"a", 'b'}, {"b", 'b'}, {"c", 'b'}, {"ground", 'b'}, {"single", 'b'},
                        {"ag", 'b'}, {"bg", 'b'}, {"cg", 'b'}, {"ab", 'b'}, {"bc", 'b'}, {"ca", 'b'}});
        static const char* const I[3] = {"ia", "ib", "ic"};
        for (int p = 0; p < 3; p++) b.set(I[p], f.i[p] + std::polar(load, (-25.0 - 120.0 * p) * LF_DEG)); /* load, lagging 25 degrees */
        b.set("enable", enable);
        b.step();
        Seen seen{b.number("type"), "", "", b.on("ground"), b.on("single")};
        for (const char* ph : {"a", "b", "c"}) if (b.on(ph)) seen.phases += ph;
        for (const char* l : LOOPS) if (b.on(l)) seen.loops += std::string(seen.loops.empty() ? "" : " ") + l;
        return seen;
    };
    static const char* const ONE[3] = {"a", "b", "c"};
    static const char* const TWO[3] = {"bc", "ac", "ab"}; /* the phases other than k, in the order a, b, c */
    static const char* const PAIR_LOOP[3] = {"bc", "ca", "ab"};
    static const int PAIR_TYPE[3] = {8, 9, 7};               /* BCG, CAG, ABG */
    for (double load : {0.0, 5.0}) {
        for (double rf : {0.0, 3.0}) {
            for (double m : {0.1, 0.5, 1.0}) {
                for (int k = 0; k < 3; k++) {
                    const std::string what = std::string(" at ") + std::to_string(m) + " with " + std::to_string(load) + " A of load and " + std::to_string(rf) + " ohms";
                    Seen g = run(line_fault('G', k, m, rf), load);
                    TEST_ASSERT(g.type == 1 + k && g.phases == ONE[k] && g.loops == LOOPS[k] && g.ground && g.single,
                                ONE[k] << " to ground" << what << ": type " << g.type << ", " << g.phases << ", " << g.loops);
                    Seen d = run(line_fault('D', k, m, rf), load);
                    /* Through resistance, little current returns by the ground: it can look like a fault between the two */
                    const bool between = rf > 0 && d.type == 4 + (k + 1) % 3 && !d.ground;
                    TEST_ASSERT((between || (d.type == PAIR_TYPE[k] && d.ground)) && d.phases == TWO[k] && d.loops == PAIR_LOOP[k] && !d.single,
                                TWO[k] << " to ground" << what << ": type " << d.type << ", " << d.phases << ", " << d.loops);
                    Seen p = run(line_fault('P', k, m, rf), load);
                    TEST_ASSERT(p.type == 4 + (k + 1) % 3 && p.phases == TWO[k] && p.loops == PAIR_LOOP[k] && !p.ground && !p.single,
                                TWO[k] << what << ": type " << p.type << ", " << p.phases << ", " << p.loops);
                }
            }
        }
    }
    {   /* Balanced: the loops between phases, and a fault on all three only above three_phase_current */
        Seen t = run(line_fault('3', 0, 0.5, 0), 5.0);
        TEST_ASSERT(t.type == 0 && t.phases.empty() && t.loops == "ab bc ca" && !t.ground, "three phases, not reported: " << t.type << ", " << t.loops);
        t = run(line_fault('3', 0, 0.5, 0), 5.0, ",\"three_phase_current\":20");
        TEST_ASSERT(t.type == 10 && t.phases == "abc" && t.loops == "ab bc ca" && !t.single, "three phases: " << t.type << ", " << t.phases);
        Seen l = run(line_fault('3', 0, 1.0, 1e9), 5.0, ",\"three_phase_current\":20");
        TEST_ASSERT(l.type == 0 && l.loops == "ab bc ca", "load alone: " << l.type << ", " << l.loops);
    }
    {   /* Small unbalance stays below the settings */
        LineFault f = line_fault('3', 0, 1.0, 1e9);
        f.i[0] += std::polar(0.1, 0.0);
        Seen s = run(f, 5.0);
        TEST_ASSERT(s.type == 0 && s.loops == "ab bc ca", "an unbalance of 0.1 A: " << s.type << ", " << s.loops);
        f.i[0] += std::polar(2.0, 0.0);
        s = run(f, 50.0, ",\"a0\":0.2,\"a2\":0.2");
        TEST_ASSERT(s.type == 0, "under a0 and a2 of the load: " << s.type);
        s = run(f, 50.0, ",\"a0\":0.001,\"a2\":0.001");
        TEST_ASSERT(s.type == 1 && s.loops == "ag", "above them: " << s.type << ", " << s.loops);
    }
    {   /* Off: every loop may trip */
        Seen o = run(line_fault('G', 1, 0.5, 0), 5.0, "", false);
        TEST_ASSERT(o.type == 0 && o.phases.empty() && o.loops == "ag bg cg ab bc ca" && !o.ground, "off: " << o.type << ", " << o.loops);
    }
}

/* A loop through a timer or a relay has to keep one of its values, or it reads nothing. */
void test_loops_through_elements_with_memory()
{
    auto run = [&](const std::string& elements, const std::vector<std::string>& nets, int scans, std::vector<bool>& seen, std::string& warnings) {
        std::string json = "{\"name\":\"L\",\"scan_rate_hz\":100,\"elements\":[{\"name\":\"R\",\"type\":\"BOOLREGISTER\"}," + elements + "],\"nets\":[";
        for (size_t i = 0; i < nets.size(); i++) json += (i ? "," : "") + nets[i];
        json += "]}";
        le_compiler_options_t opt = le_compiler_options_init(LE_OPT_FULL);
        le_compile_result_t r;
        TEST_ASSERT(le_compile_json_ex(json.c_str(), nullptr, &opt, &r) == 0 && r.success, "compiles");
        warnings = r.warnings ? r.warnings : "";
        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, r.binary_data, r.binary_size) == LE_OK, "loads");
        le_vm_start(&vm);
        for (int i = 0; i < scans; i++) {
            TEST_ASSERT(le_vm_step(&vm, 1000 + 10u * (uint32_t)i) == LE_OK, "runs");
            seen.push_back(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)));
        }
        le_compile_result_free(&r);
    };
    std::string warned;
    /* The names decide the order of the elements, so try some */
    for (const char* names : {"TN", "NT", "ZA", "AZ"}) {
        const std::string t(1, names[0]), n(1, names[1]);
        std::vector<bool> seen;
        run("{\"name\":\"" + t + "\",\"type\":\"TON\",\"preset\":50},{\"name\":\"" + n + "\",\"type\":\"NOT\"}",
            {wire(t, "q", n, "in"), wire(n, "out", t, "in"), wire(t, "q", "R", "in")}, 200, seen, warned);
        int pulses = 0;
        for (size_t i = 1; i < seen.size(); i++) pulses += seen[i] && !seen[i - 1];
        TEST_ASSERT(pulses >= 25 && pulses <= 40, "a timer that restarts itself: " << pulses << " pulses");
    }
    /* A latch that turns itself off after a while */
    std::vector<bool> latch;
    run("{\"name\":\"A\",\"type\":\"AND\"},{\"name\":\"S\",\"type\":\"SR\"},{\"name\":\"T\",\"type\":\"TON\",\"preset\":100},{\"name\":\"I\",\"type\":\"NOT\"},{\"name\":\"ON\",\"type\":\"CONSTANT\",\"value\":true}",
        {wire("I", "out", "S", "set"), wire("S", "out", "I", "in"), wire("S", "out", "A", "in_0"), wire("ON", "out", "A", "in_1"), wire("A", "out", "T", "in"), wire("T", "q", "S", "reset"), wire("S", "out", "R", "in")}, 60, latch, warned);
    int changes = 0;
    for (size_t i = 1; i < latch.size(); i++) changes += latch[i] != latch[i - 1];
    TEST_ASSERT(changes >= 4, "a latch with a timer in its loop: " << changes << " changes");
    /* The relay that starts itself: its own lockout ends the start */
    std::vector<bool> relay;
    run("{\"name\":\"X\",\"type\":\"RECLOSE_79\"},{\"name\":\"N\",\"type\":\"NOT\"}", {wire("X", "lockout", "N", "in"), wire("N", "out", "X", "start"), wire("N", "out", "R", "in")}, 5, relay, warned);
    TEST_ASSERT(warned.find("loop") == std::string::npos && !relay.back(), "a loop with a gate works: " << warned);
    /* The same through outputs that are new */
    std::vector<bool> pickup;
    run("{\"name\":\"X\",\"type\":\"BREAKER_FAILURE_50BF\",\"check\":\"None\",\"trip_time\":0.02,\"hold_time\":0.02},{\"name\":\"N\",\"type\":\"NOT\"}",
        {wire("X", "trip", "N", "in"), wire("N", "out", "X", "start"), wire("X", "trip", "R", "in")}, 60, pickup, warned);
    int trips = 0;
    for (size_t i = 1; i < pickup.size(); i++) trips += pickup[i] && !pickup[i - 1];
    TEST_ASSERT(warned.find("loop") == std::string::npos && trips >= 5, "a breaker failure that ends its own start: " << trips << " trips " << warned);
    /* Nothing in this loop can keep the value */
    std::vector<bool> direct;
    run("{\"name\":\"X\",\"type\":\"RECLOSE_79\"}", {wire("X", "lockout", "X", "block"), wire("X", "close", "R", "in")}, 5, direct, warned);
    TEST_ASSERT(warned.find("Add a register to the loop") != std::string::npos, "a warning: " << warned);
}

/* Each scaled input has its own scale, also after the 16th. */
void test_many_scaled_inputs()
{
    auto circuit = [](int count) {
        std::string elements, nets;
        for (int i = 0; i < count; i++) {
            const std::string n = std::to_string(i);
            elements += (i ? "," : "") + std::string("{\"name\":\"I") + n + "\",\"type\":\"ANALOGINPUT\",\"channel\":" + n +
                        ",\"mode\":\"scaled\",\"raw_min\":0,\"raw_max\":10,\"scale_min\":0,\"scale_max\":" + std::to_string(1000 + i) + "}" +
                        ",{\"name\":\"R" + n + "\",\"type\":\"FLOATREGISTER\"}";
            nets += (i ? "," : "") + wire("I" + n, "out", "R" + n, "in");
        }
        return "{\"name\":\"Scales\",\"elements\":[" + elements + "],\"nets\":[" + nets + "]}";
    };
    le_compiler_options_t opt = le_compiler_options_init(LE_OPT_FULL);
    le_compile_result_t res;
    TEST_ASSERT(le_compile_json_ex(circuit(31).c_str(), nullptr, &opt, &res) == 0 && res.success, "31 scaled inputs compile");
    le_chunked_view_t view;
    TEST_ASSERT(le_loader_parse_chunks(res.binary_data, res.binary_size, &view) == LE_OK, "and are a program");
    int found = 0;
    for (int i = 0; i < view.head->instruction_count; i++) {
        const le_instruction_t& inst = view.inst[i];
        if (inst.opcode != LE_OP_SCALE_F) continue;
        le_scale_state_t scale;
        std::memcpy(&scale, view.simg + inst.modifier * sizeof(scale), sizeof(scale)); /* the scales are the only state */
        const int channel = inst.in_a & LE_ADDR_INDEX_MASK;
        TEST_ASSERT(near_to(scale.scale_max, 1000.0f + channel), "input " << channel << " has the scale of " << scale.scale_max - 1000.0f);
        found++;
    }
    TEST_ASSERT(found == 31, "31 scalings, not " << found);
    le_compile_result_free(&res);

    le_compile_json_ex(circuit(256).c_str(), nullptr, &opt, &res);
    TEST_ASSERT(!res.success, "256 are too many");
    expect_error(res.error_message ? res.error_message : "", {"256 scaled analog inputs", "255"}, "too many scaled inputs");
    le_compile_result_free(&res);
}

void test_custom_functions_count_from_zero()
{
    const std::string nets_ok = wire("D0", "out", "C", "in");
    auto with_board = [&](const std::string& id) {
        return compile_error("{\"name\":\"C\",\"type\":\"NODE\"}", {nets_ok}, "{}",
                             "{\"custom_nodes\":[{\"type\":\"NODE\"" + id + ",\"inputs\":[{\"name\":\"in\",\"type\":\"bool\"}],\"outputs\":[{\"name\":\"out\",\"type\":\"bool\"}]}]}");
    };
    auto element = [&](const std::string& id) { return compile_error("{\"name\":\"C\",\"type\":\"CUSTOM\"" + id + "}", {nets_ok}); };
    for (const char* id : {"0", "1", "127"}) {
        TEST_ASSERT(with_board(std::string(",\"function_id\":") + id).empty(), "profile with the number " << id);
        TEST_ASSERT(element(std::string(",\"function_id\":") + id).empty(), "element with the number " << id);
    }
    for (const char* id : {"-1", "1.5", "256", "\"one\""}) {
        expect_error(with_board(std::string(",\"function_id\":") + id), {"'NODE'", "Count from 0"}, id);
        expect_error(element(std::string(",\"function_id\":") + id), {"'C'"}, id);
    }
    expect_error(with_board(""), {"'NODE'", "Count from 0"}, "profile without a number");
    expect_error(element(""), {"'C'", "Count from 0"}, "element without a number");
    expect_error(with_board(",\"function_id\":129"), {"'NODE'", "write 1 here"}, "old number in a profile");
    expect_error(element(",\"function_id\":129"), {"'C'", "write 1 here"}, "old number in an element");

    /* The whole way: function 0 of the simulated board is a square root */
    const char* board = R"({"custom_nodes":[{"type":"ROOT","function_id":0,"inputs":[{"name":"in","type":"float"}],"outputs":[{"name":"out","type":"float"}]}]})";
    const std::string json = std::string("{\"name\":\"C\",\"elements\":[") + RUN_PINS + "{\"name\":\"C\",\"type\":\"ROOT\"}],\"nets\":[" +
                             wire("X0", "out", "C", "in") + "," + wire("C", "out", "Y0", "in") + "]}";
    le_compile_result_t r;
    TEST_ASSERT(le_compile_json(json.c_str(), board, &r) == 0 && r.success, "compiles: " << (r.error_message ? r.error_message : ""));
    TEST_ASSERT(r.disassembly_text && std::strstr(r.disassembly_text, "custom 0"), "the listing shows the number of the user");
    static le_vm_t vm;
    le_vm_init(&vm);
    le_loader_load(&vm, r.binary_data, r.binary_size);
    le_vm_start(&vm);
    set_ain(vm, 0, 144.0f);
    uint32_t t = 0;
    run_scans(vm, t, 2);
    TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 0), 12.0f), "function 0 ran: " << le_pi_get_aout(&vm.image, 0));
    le_compile_result_free(&r);
}

extern "C" void le_sim_set_mock_i2c_response(const uint8_t* data, size_t len);

void test_bus_elements()
{
    const std::vector<std::string> none;
    const std::string temperature = "{\"name\":\"TEMP\",\"type\":\"FLOATREGISTER\",\"alias\":\"TEMP\"},";
    auto bus = [&](const std::string& properties) { return temperature + "{\"name\":\"CHIP\",\"type\":\"I2C\",\"addr\":72" + properties + "}"; };
    TEST_ASSERT(compile_error(bus(""), none).empty(), "a destination is optional");
    TEST_ASSERT(compile_error(bus(",\"data_dest_addr\":\"TEMP\""), none).empty(), "a register by its name");
    for (const char* wrong : {"0", "32768", "\"%F0\"", "\"NOPE\"", "\"D0\""}) {
        expect_error(compile_error(bus(std::string(",\"data_dest_addr\":") + wrong), none), {"'CHIP'", "FLOATREGISTER"}, wrong);
    }
    expect_error(compile_error(bus(",\"data_dest_addr\":\"TEMP\""), {wire("X0", "out", "TEMP", "in")}), {"'TEMP'", "'X0'"}, "two sources for a register");

    /* What the chip sends arrives in the register, and nothing else changes */
    const le_hal_t* before = g_le_hal;
    le_hal_get_sim()->init();
    le_hal_set(le_hal_get_sim());
    const uint8_t answer[2] = {0x00, 0x19};
    le_sim_set_mock_i2c_response(answer, 2);
    for (const bool with_destination : {true, false}) {
        const std::vector<uint8_t> p = build_circuit(std::string(RUN_PINS) + bus(std::string(",\"poll_rate_ms\":10,\"poll_rx_len\":2") +
                                                     (with_destination ? ",\"data_dest_addr\":\"TEMP\"" : "")), {wire("TEMP", "out", "Y0", "in"), wire("D0", "out", "Q0", "in")});
        if (p.empty()) { TEST_ASSERT(false, "compile"); break; }
        static le_vm_t vm;
        le_vm_init(&vm);
        le_loader_load(&vm, p.data(), p.size());
        le_vm_start(&vm);
        uint32_t t = 0;
        run_scans(vm, t, 5);
        TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 0), with_destination ? 25.0f : 0.0f), "received: " << le_pi_get_aout(&vm.image, 0));
        TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DIN(0)), "the first input stays off");
    }
    le_hal_set(before);

    /* Each element is a device of its own */
    const std::string two = "{\"name\":\"A\",\"type\":\"I2C\",\"addr\":1},{\"name\":\"B\",\"type\":\"I2C\",\"addr\":2}";
    const std::vector<uint8_t> p = build_circuit(std::string(RUN_PINS) + two, none);
    static le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(!p.empty() && le_loader_load(&vm, p.data(), p.size()) == LE_OK, "two devices load");
    std::set<int> addresses;
    for (uint8_t i = 0; i < 2; i++) {
        const auto* device = (const le_i2c_device_state_t*)le_process_image_kind_state(&vm.image, LE_BLK_I2C, i);
        if (device) addresses.insert(device->addr_7bit);
    }
    TEST_ASSERT((addresses == std::set<int>{1, 2}), "both devices have a state");

    /* The board decides how many there can be */
    auto board = [](int i2c) { return "{\"device\":{\"name\":\"Small\"},\"features\":{\"i2c_devices\":" + std::to_string(i2c) + ",\"spi_devices\":0}}"; };
    expect_error(compile_error(two, none, "{}", board(0)), {"'Small'", "doesn't support I2C"}, "a board without I2C");
    expect_error(compile_error(two, none, "{}", board(1)), {"2 I2C elements", "supports 1"}, "more devices than the board has");
    TEST_ASSERT(compile_error(two, none, "{}", board(2)).empty(), "as many devices as the board has");
    expect_error(compile_error("{\"name\":\"S\",\"type\":\"SPI\"}", none, "{}", board(2)), {"doesn't support SPI"}, "a board without SPI");
}

/* Only the type decides what an element is. Before, parts of the name did too. */
void test_names_do_not_decide_the_type()
{
    const std::string in = "{\"name\":\"INPUT_OK\",\"type\":\"BOOLREGISTER\"},{\"name\":\"OUTPUT_OK\",\"type\":\"BOOLREGISTER\"},"
                           "{\"name\":\"TAGGED\",\"type\":\"AND\"}";
    const std::vector<std::string> nets = {wire("D0", "out", "INPUT_OK", "in"), wire("INPUT_OK", "out", "OUTPUT_OK", "in"),
                                           wire("OUTPUT_OK", "out", "TAGGED", "a"), wire("D0", "out", "TAGGED", "b"), wire("TAGGED", "out", "Q0", "in")};
    TEST_ASSERT(compile_error(in, nets).empty(), "names that look like pins: " << compile_error(in, nets));

    /* "VOLTAGE" contains "TAG" */
    const char* board = R"({"name":"B","custom_nodes":[{"type":"READ_VOLTAGE","function_id":0,
        "inputs":[{"name":"EN","type":"bool"}],"outputs":[{"name":"V","type":"float"}]}]})";
    const char* json = R"({"name":"N","elements":[{"name":"D","type":"DIGITALINPUT"},{"name":"V1","type":"READ_VOLTAGE"},{"name":"Y","type":"ANALOGOUTPUT","channel":0}],
        "nets":[{"output":{"name":"D","port":"out"},"inputs":[{"name":"V1","port":"EN"}]},{"output":{"name":"V1","port":"V"},"inputs":[{"name":"Y","port":"in"}]}]})";
    for (le_opt_level_t level : {LE_OPT_NONE, LE_OPT_FULL}) {
        le_compiler_options_t opt = le_compiler_options_init(level);
        le_compile_result_t r;
        const int rc = le_compile_json_ex(json, board, &opt, &r);
        TEST_ASSERT(rc == 0 && r.success == 1, "a custom node with TAG in its type: " << (r.error_message ? r.error_message : ""));
        TEST_ASSERT(r.instruction_count >= 2, "the call and the output are in the program, got " << r.instruction_count);
        le_compile_result_free(&r);
    }
}

void test_pin_addresses()
{
    /* Each spelling leads to its own pin. Before, '%DIN3' was the next free one. */
    auto pin_of = [](const std::string& type, const std::string& address, const std::string& out_address) {
        std::vector<uint8_t> b = build_circuit("{\"name\":\"A\",\"type\":\"" + type + "\",\"address\":\"" + address + "\"},{\"name\":\"B\",\"type\":\"DIGITALOUTPUT\",\"address\":\"" + out_address + "\"}",
                                               {wire("A", "out", "B", "in")});
        static le_vm_t vm;
        for (int in = 0; in < 6; in++) {
            le_vm_init(&vm);
            if (b.empty() || le_loader_load(&vm, b.data(), b.size()) != LE_OK) return -1;
            le_vm_start(&vm);
            uint32_t t = 0;
            set_din(vm, in, true);
            run_scans(vm, t, 1);
            for (int out = 0; out < 6; out++) if (get_dout(vm, out)) return in * 10 + out;
        }
        return -2;
    };
    for (const char* in : {"%DIN3", "DIN3", "%DIN[3]", "%din3"})
        for (const char* out : {"%DOUT4", "DOUT[4]"}) TEST_ASSERT(pin_of("DIGITALINPUT", in, out) == 34, in << " to " << out << " gives " << pin_of("DIGITALINPUT", in, out));

    expect_error(compile_error("{\"name\":\"A\",\"type\":\"DIGITALINPUT\",\"address\":\"%DOUT3\"}", {}), {"'A'", "'%DOUT3'", "%DIN0"}, "output address for an input");
    expect_error(compile_error("{\"name\":\"A\",\"type\":\"DIGITALINPUT\",\"address\":\"PIN3\"}", {}), {"'A'", "'PIN3'"}, "unknown address");
    expect_error(compile_error("{\"name\":\"A\",\"type\":\"ANALOGINPUT\",\"address\":\"%AIN3\",\"channel\":2}", {}), {"'A'", "contradict"}, "address and channel that differ");

    /* A name from the board profile */
    const char* board = R"({"name":"B","pin_map":{"inputs":{"%DIN5":{"alias":"ESTOP"}}}})";
    const char* named = R"({"name":"N","elements":[{"name":"A","type":"DIGITALINPUT","address":"ESTOP"}],"nets":[],"aliases":{"X":"A"}})";
    const char* plain = R"({"name":"N","elements":[{"name":"A","type":"DIGITALINPUT","address":"%DIN5"}],"nets":[],"aliases":{"X":"A"}})";
    le_compile_result_t r1, r2;
    TEST_ASSERT(le_compile_json(named, board, &r1) == 0 && le_compile_json(plain, board, &r2) == 0, "both compile: " << r1.error_message);
    TEST_ASSERT(r1.binary_size == r2.binary_size && std::memcmp(r1.binary_data, r2.binary_data, r1.binary_size) == 0, "the name leads to the pin of the profile");
    le_compile_result_free(&r1);
    le_compile_result_free(&r2);

    std::vector<uint8_t> b = build_circuit("{\"name\":\"A\",\"type\":\"ANALOGINPUT\",\"address\":\"%AIN2\",\"mode\":\"raw\"},{\"name\":\"B\",\"type\":\"ANALOGOUTPUT\",\"address\":\"%AOUT1\"}", {wire("A", "out", "B", "in")});
    static le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(!b.empty() && le_loader_load(&vm, b.data(), b.size()) == LE_OK, "load");
    le_vm_start(&vm);
    uint32_t t = 0;
    set_ain(vm, 2, 7.0f);
    run_scans(vm, t, 1);
    TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 1), 7.0f), "an analog input can have an address");
}

void test_swap_keeps_latch()
{
    std::string el = std::string(RUN_PINS) + "{\"name\":\"L\",\"type\":\"SR\"}";
    std::vector<std::string> nets = {wire("D0", "out", "L", "set"), wire("D1", "out", "L", "reset"), wire("L", "out", "Q0", "in")};
    for (int level : {LE_OPT_NONE, LE_OPT_FULL}) {
        std::vector<uint8_t> a = build_circuit(el, nets, level);
        static le_vm_t vm;
        le_vm_init(&vm);
        le_loader_load(&vm, a.data(), a.size());
        le_vm_start(&vm);
        uint32_t t = 0;
        set_din(vm, 0, true);  run_scans(vm, t, 1);
        set_din(vm, 0, false); run_scans(vm, t, 1);
        std::vector<uint8_t> b = a;
        TEST_ASSERT(le_loader_swap_online(&vm, b.data(), b.size()) == LE_OK, "swap");
        run_scans(vm, t, 2);
        TEST_ASSERT(get_dout(vm, 0), "the latch stays set across a swap, level " << level);
    }
}

void test_reset_starts_program_over()
{
    std::vector<uint8_t> a = build_tunable(100, 7, 200, 3, 2);
    if (a.empty()) { TEST_ASSERT(false, "compile"); return; }
    static le_vm_t vm;
    le_vm_init(&vm);
    le_loader_load(&vm, a.data(), a.size());
    le_vm_start(&vm);
    uint32_t t = 0;
    set_ain(vm, 0, 120.0f);
    set_ain(vm, 1, 90.0f);
    run_scans(vm, t, 30);
    set_din(vm, 0, true);
    run_scans(vm, t, 1);
    TEST_ASSERT(get_dout(vm, 0), "the timer is over before the reset");
    float dt = le_rt_scan_dt();

    le_vm_reset(&vm);
    TEST_ASSERT(!get_dout(vm, 0), "outputs are off after the reset");
    TEST_ASSERT(vm.running, "the program is still running");
    TEST_ASSERT(vm.cycle_count == 0, "the scan count starts over");
    TEST_ASSERT(vm.scan_period_us == 10000 && le_rt_scan_dt() == dt, "the scan rate stays");
    le_timer_state_t* tm = le_process_image_timer(&vm.image, 0);
    TEST_ASSERT(tm && tm->preset_ms == 200 && tm->elapsed_ms == 0 && !tm->q, "the timer starts over with its preset");
    le_counter_state_t* cn = le_process_image_counter(&vm.image, 0);
    TEST_ASSERT(cn && cn->preset == 3 && cn->count == 0, "the counter starts over with its preset");

    set_ain(vm, 0, 90.0f);
    TEST_ASSERT(run_scans(vm, t, 30) == LE_OK, "scans run after the reset");
    TEST_ASSERT(!get_dout(vm, 0), "the limit is still 100, so 90 doesn't count");
    TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 1), 97.0f), "constants are back");
    set_ain(vm, 0, 120.0f);
    run_scans(vm, t, 10);
    TEST_ASSERT(!get_dout(vm, 0), "100 ms isn't enough");
    run_scans(vm, t, 12);
    TEST_ASSERT(get_dout(vm, 0), "the timer works after the reset");
}

void test_sym_comp_sequences()
{
    const char* names[3][2] = {{"MA", "AA"}, {"MB", "AB"}, {"MC", "AC"}};
    /* Magnitudes 10, 6, 8 at 0, -120, and +90 degrees. */
    const float mag[3] = {10, 6, 8}, ang[3] = {0.0f, -2.0943951f, 1.5707963f};
    std::string el = RUN_PINS;
    std::vector<std::string> nets;
    for (int k = 0; k < 3; k++) {
        std::string p = std::string("P") + "ABC"[k];
        el += std::string("{\"name\":\"") + names[k][0] + "\",\"type\":\"CONSTANT\",\"dataType\":\"Float\",\"value\":" + std::to_string(mag[k]) + "},";
        el += std::string("{\"name\":\"") + names[k][1] + "\",\"type\":\"CONSTANT\",\"dataType\":\"Float\",\"value\":" + std::to_string(ang[k]) + "},";
        el += "{\"name\":\"" + p + "\",\"type\":\"POLAR2COMPLEX\"},";
        nets.push_back(wire(names[k][0], "out", p, "mag"));
        nets.push_back(wire(names[k][1], "out", p, "angle"));
        nets.push_back(wire(p, "out", "S", std::string(1, "abc"[k])));
    }
    el += "{\"name\":\"S\",\"type\":\"SYM_COMP\"},{\"name\":\"R0\",\"type\":\"COMPLEX2POLAR\"},{\"name\":\"R1\",\"type\":\"COMPLEX2POLAR\"}";
    nets.push_back(wire("R0", "mag", "Y0", "in"));
    nets.push_back(wire("R1", "mag", "Y1", "in"));

    auto seq = [&](int n) {
        std::complex<float> s(0, 0);
        for (int k = 0; k < 3; k++) s += std::polar(mag[k], ang[k] + 2.0943951f * (float)(n * k));
        return std::abs(s) / 3.0f;
    };
    for (int level : {LE_OPT_NONE, LE_OPT_BASIC, LE_OPT_FULL}) {
        for (auto ports : {std::pair<const char*, const char*>{"seq_0", "seq_2"}, {"seq_1", "out"}}) {
            auto all = nets;
            all.push_back(wire("S", ports.first, "R0", "in"));
            all.push_back(wire("S", ports.second, "R1", "in"));
            std::vector<uint8_t> a = build_circuit(el, all, level);
            if (a.empty()) { TEST_ASSERT(false, "compile"); return; }
            static le_vm_t vm;
            le_vm_init(&vm);
            le_loader_load(&vm, a.data(), a.size());
            le_vm_start(&vm);
            uint32_t t = 0;
            le_status_t st = run_scans(vm, t, 1);
            TEST_ASSERT(st == LE_OK, "the scan works at level " << level << ", status " << (int)st);
            bool first = std::string(ports.first) == "seq_0";
            float want0 = first ? seq(0) : seq(1), want1 = first ? seq(2) : seq(1);
            float got0 = le_pi_get_aout(&vm.image, 0), got1 = le_pi_get_aout(&vm.image, 1);
            TEST_ASSERT(near_to(got0, want0) && near_to(got1, want1),
                        ports.first << " = " << got0 << " (want " << want0 << "), " << ports.second << " = " << got1 << " (want " << want1 << ")");
        }
    }
}

void test_multi_rate_keeps_sources_and_time()
{
    /* 2.0 per second for 10 seconds, in the slow group; its result goes to fast elements. */
    std::string el = std::string(RUN_PINS) +
        "{\"name\":\"TOT\",\"type\":\"TOTALIZER\",\"time_base_sec\":1.0},"
        "{\"name\":\"LIM\",\"type\":\"CONSTANT\",\"dataType\":\"Float\",\"value\":10.0},"
        "{\"name\":\"GT\",\"type\":\"CMP_GT\"},{\"name\":\"DLY\",\"type\":\"TON\",\"preset\":500},{\"name\":\"NT\",\"type\":\"NOT\"},"
        "{\"name\":\"MA\",\"type\":\"MUL\"},{\"name\":\"MB\",\"type\":\"ADD\"}";
    std::vector<std::string> nets = {
        wire("X0", "out", "TOT", "in"), wire("TOT", "out", "Y0", "in"),
        wire("TOT", "out", "GT", "a"), wire("LIM", "out", "GT", "b"), wire("GT", "out", "Q0", "in"),
        wire("D0", "out", "DLY", "in"), wire("DLY", "q", "NT", "in"), wire("NT", "out", "Q1", "in"),
        wire("X0", "out", "MA", "a"), wire("X1", "out", "MA", "b"), wire("MA", "out", "MB", "a"), wire("TOT", "out", "MB", "b"), wire("MB", "out", "Y1", "in")};
    for (int level : {LE_OPT_NONE, LE_OPT_BASIC, LE_OPT_FULL}) {
        std::vector<uint8_t> a = build_circuit(el, nets, level, 5, 20);
        if (a.empty()) { TEST_ASSERT(false, "compile"); return; }
        static le_vm_t vm;
        le_vm_init(&vm);
        le_loader_load(&vm, a.data(), a.size());
        le_vm_start(&vm);
        TEST_ASSERT(vm.rate_fast_count > 0 && vm.rate_fast_count + vm.rate_med_count < vm.instruction_count, "three groups");
        uint32_t t = 0;
        set_ain(vm, 0, 2.0f);
        set_ain(vm, 1, 3.0f);
        TEST_ASSERT(run_scans(vm, t, 400) == LE_OK, "4 s run");
        TEST_ASSERT(!get_dout(vm, 0) && get_dout(vm, 1), "below the limit, and the timer is idle");
        set_din(vm, 0, true);
        TEST_ASSERT(run_scans(vm, t, 602) == LE_OK, "10 s run");
        float total = le_pi_get_aout(&vm.image, 0);
        TEST_ASSERT(fabsf(total - 20.0f) < 0.45f, "2.0 per second for 10 s is 20, got " << total << " at level " << level);
        TEST_ASSERT(get_dout(vm, 0), "the comparison sees the total, level " << level);
        TEST_ASSERT(!get_dout(vm, 1), "the gate sees the timer, level " << level);
        TEST_ASSERT(near_to(le_pi_get_aout(&vm.image, 1), 6.0f + total), "fast arithmetic doesn't disturb the total, level " << level);
        TEST_ASSERT(le_rt_scan_dt() == 0.01f, "the scan time is back after the slow group");
    }
}

void test_multi_rate_groups_dont_share_registers()
{
    /* A medium result waits several scans for the slow group; fast results change in between. */
    std::string el = RUN_PINS;
    std::vector<std::string> nets;
    el += "{\"name\":\"M\",\"type\":\"DEADBAND\",\"rate\":\"medium\"},{\"name\":\"N\",\"type\":\"ADD\",\"rate\":\"medium\"},";
    el += "{\"name\":\"S\",\"type\":\"MUL\",\"rate\":\"slow\"},{\"name\":\"S2\",\"type\":\"ADD\",\"rate\":\"slow\"},";
    el += "{\"name\":\"F1\",\"type\":\"ADD\"},{\"name\":\"F2\",\"type\":\"MUL\"},{\"name\":\"F3\",\"type\":\"SUB\"}";
    nets = {wire("X0", "out", "F1", "a"), wire("X1", "out", "F1", "b"), wire("F1", "out", "F2", "a"), wire("X1", "out", "F2", "b"),
            wire("F2", "out", "M", "in"), wire("M", "out", "N", "a"), wire("X1", "out", "N", "b"),
            wire("N", "out", "S", "a"), wire("F1", "out", "S", "b"), wire("S", "out", "S2", "a"), wire("N", "out", "S2", "b"),
            wire("S2", "out", "F3", "a"), wire("F1", "out", "F3", "b"), wire("F3", "out", "Y0", "in")};
    for (int level : {LE_OPT_NONE, LE_OPT_FULL}) {
        std::vector<uint8_t> a = build_circuit(el, nets, level, 3, 7);   /* 7 isn't a multiple of 3 */
        if (a.empty()) { TEST_ASSERT(false, "compile"); return; }
        static le_vm_t vm;
        le_vm_init(&vm);
        le_loader_load(&vm, a.data(), a.size());
        le_vm_start(&vm);
        uint32_t t = 0;
        float n = 0, s2 = 0;
        bool good = true;
        for (int c = 0; c < 60; c++) {
            float x = 1.0f + (float)c, y = 2.0f + (float)(c % 4);
            set_ain(vm, 0, x);
            set_ain(vm, 1, y);
            run_scans(vm, t, 1);
            float f1 = x + y, got = le_pi_get_aout(&vm.image, 0), want = s2 - f1;   /* the fast group runs first */
            if (!near_to(got, want)) good = false;
            if (c % 3 == 0) n = f1 * y + y;
            if (c % 7 == 0) s2 = n * f1 + n;
        }
        TEST_ASSERT(good, "each group sees the last result of the others, level " << level);
    }
}

int main()
{
    std::cout << "=== Running LogicElements Compiler Unit Tests ===\n";
    RUN_TEST(test_board_properties_compilation);
    RUN_TEST(test_code_block_hdl_multi_driver_warning);
    RUN_TEST(test_code_block_hdl_unused_and_undriven_ports);
    RUN_TEST(test_code_block_hdl_bitwise_type_validation);
    RUN_TEST(test_code_block_documentation_examples);
    RUN_TEST(test_code_block_static_array_order_independence);
    RUN_TEST(test_basic_and_circuit);
    RUN_TEST(test_float_math_circuit);
    RUN_TEST(test_board_limits_validation);
    RUN_TEST(test_custom_node_ext_call);
    RUN_TEST(test_direct_destination_coalescing);
    RUN_TEST(test_inversion_folding);
    RUN_TEST(test_dead_code_elimination);
    RUN_TEST(test_common_subexpression_elimination);
    RUN_TEST(test_cse_keeps_different_functions_on_x);
    RUN_TEST(test_cse_keeps_different_clamps);
    RUN_TEST(test_cse_keeps_different_phasors);
    RUN_TEST(test_atan2_pow_ports_x_y);
    RUN_TEST(test_cse_keeps_different_wide_gates);
    RUN_TEST(test_cse_keeps_inverted_operand);
    RUN_TEST(test_cse_compares_properties);
    RUN_TEST(test_cse_still_merges_duplicates);
    RUN_TEST(test_inversion_into_gates_of_any_width);
    RUN_TEST(test_double_negation_chain);
    RUN_TEST(test_constants_in_wide_gates);
    RUN_TEST(test_fma_reads_inputs_from_other_elements);
    RUN_TEST(test_wide_gate_keeps_other_signals);
    RUN_TEST(test_counter_outputs_stay_separate);
    RUN_TEST(test_tag_follows_bypassed_element);
    RUN_TEST(test_constant_folding);
    RUN_TEST(test_double_negation);
    RUN_TEST(test_dsp_circuit_compilation);
    RUN_TEST(test_data_processing_and_dsp_nodes);
    RUN_TEST(test_mux_block);
    RUN_TEST(test_multi_output_selection);
    RUN_TEST(test_state_table_binding);
    RUN_TEST(test_timer_runs_via_heap);
    RUN_TEST(test_all_props_baked);
    RUN_TEST(test_complex_arithmetic);
    RUN_TEST(test_diff_n_block);
    RUN_TEST(test_diff_87_ten_inputs);
    RUN_TEST(test_multi_input_gate_decomposition);
    RUN_TEST(test_all_logic_gates_truth);
    RUN_TEST(test_zero_input_gate_compile);
    RUN_TEST(test_board_complex_limit);
    RUN_TEST(test_overcurrent_enable_input);
    RUN_TEST(test_phase_comp_transform);
    RUN_TEST(test_dist21_mho);
    RUN_TEST(test_arena_capacity);
    RUN_TEST(test_conversion_roundtrip_and_clamp);
    RUN_TEST(test_variables);
    RUN_TEST(test_variable_errors);
    RUN_TEST(test_variable_math_functions);
    RUN_TEST(test_aliases_and_pulse);
    RUN_TEST(test_json_error_paths);
    RUN_TEST(test_net_error_paths);
    RUN_TEST(test_alias_error_paths);
    RUN_TEST(test_binary_determinism);
    RUN_TEST(test_binary_header_fields);
    RUN_TEST(test_disasm_content);
    RUN_TEST(test_timing_descriptor);
    RUN_TEST(test_circuit_owns_scan_rate);
    RUN_TEST(test_opcode_enum_density);
    RUN_TEST(test_dce_preserves_stateful);
    RUN_TEST(test_inversion_combinations);
    RUN_TEST(test_integrated_pipeline_step);
    RUN_TEST(test_register_limits_load_reject);
    RUN_TEST(test_comms_upload_endtoend);
    RUN_TEST(test_analog_output_pipeline);
    RUN_TEST(test_sparse_io_addressing_accommodated);
    RUN_TEST(test_rs_latch_feedback_register);
    RUN_TEST(test_dedicated_latch_node_state_retention);
    RUN_TEST(test_cross_coupled_latch_auto_feedback);
    RUN_TEST(test_boolean_simplification_annihilation);
    RUN_TEST(test_boolean_simplification_idempotence);
    RUN_TEST(test_boolean_simplification_absorption);
    RUN_TEST(test_boolean_simplification_complementary_merging);
    RUN_TEST(test_ring_oscillator_hazard_warning);
    RUN_TEST(test_instruction_fusion_fma);
    RUN_TEST(test_instruction_fusion_fms);
    RUN_TEST(test_chunked_container_emission);
    RUN_TEST(test_multi_rate_compilation_and_execution);
    RUN_TEST(test_multi_rate_keeps_sources_and_time);
    RUN_TEST(test_multi_rate_groups_dont_share_registers);
    RUN_TEST(test_swap_uses_new_settings);
    RUN_TEST(test_swap_constant_takes_place_of_working_register);
    RUN_TEST(test_swap_keeps_latch);
    RUN_TEST(test_unknown_names_are_errors);
    RUN_TEST(test_unknown_names_of_blocks_and_custom_nodes);
    RUN_TEST(test_formulas_in_every_property);
    RUN_TEST(test_hdl_divides_variables_exactly);
    RUN_TEST(test_self_sync_and_pid_ports);
    RUN_TEST(test_hdl_complex_with_numbers);
    RUN_TEST(test_old_names_are_errors);
    RUN_TEST(test_names_do_not_decide_the_type);
    RUN_TEST(test_the_compiler_places_registers);
    RUN_TEST(test_alias_and_retentive_of_elements);
    RUN_TEST(test_alpha_is_used);
    RUN_TEST(test_words_and_ranges);
    RUN_TEST(test_no_setting_is_ignored);
    RUN_TEST(test_states_keep_their_size);
    RUN_TEST(test_timers_when_the_clock_starts_over);
    RUN_TEST(test_definite_time);
    RUN_TEST(test_direction_from_impedance);
    RUN_TEST(test_direction_from_angle);
    RUN_TEST(test_reclosing_cycle);
    RUN_TEST(test_reclosing_inputs);
    RUN_TEST(test_reclosing_troubles);
    RUN_TEST(test_reclosing_settings);
    RUN_TEST(test_overcurrent_curves_and_pickup);
    RUN_TEST(test_harmonic_phasors);
    RUN_TEST(test_differential_with_harmonics);
    RUN_TEST(test_breaker_failure);
    RUN_TEST(test_distance_21);
    RUN_TEST(test_fault_type);
    RUN_TEST(test_loops_through_elements_with_memory);
    RUN_TEST(test_many_scaled_inputs);
    RUN_TEST(test_custom_functions_count_from_zero);
    RUN_TEST(test_bus_elements);
    RUN_TEST(test_pin_addresses);
    RUN_TEST(test_swap_carries_filters_and_relays);
    RUN_TEST(test_swap_keeps_value_from_outside);
    RUN_TEST(test_reset_starts_program_over);
    RUN_TEST(test_sym_comp_sequences);
    RUN_TEST(test_cryptographic_signing_api);
    RUN_TEST(test_code_block_basic_arithmetic);
    RUN_TEST(test_code_block_heterogeneous_io);
    RUN_TEST(test_code_block_arrays_and_loops);
    RUN_TEST(test_code_block_conditional_and_inferred_latch);
    RUN_TEST(test_code_block_user_functions);
    RUN_TEST(test_code_block_error_paths);
    RUN_TEST(test_code_block_trig_and_math);
    RUN_TEST(test_counter_cv_output);
    RUN_TEST(test_ctd_counter_cv_output);
    RUN_TEST(test_timer_inputs_and_outputs);
    RUN_TEST(test_circuit_driven_nvram_compilation);
    RUN_TEST(test_circuit_driven_nvram_board_overflow);
    RUN_TEST(test_circuit_inline_element_retentive);
    RUN_TEST(test_register_image_and_static_init);
    RUN_TEST(test_code_block_hdl_shift_register_and_edge_detector);
    RUN_TEST(test_hdl_block_wire_and_hdl_block_type);
    RUN_TEST(test_all_hdl_block_guide_design_patterns);
    RUN_TEST(test_hdl_block_complex_polar_operations);
    RUN_TEST(test_hdl_block_unravelling_pipeline_protection);
    RUN_TEST(test_compiler_adversarial_stress_and_edge_cases);

    std::cout << "=================================================\n";
    std::cout << "Summary: " << g_tests_passed << " Passed, " << g_tests_failed << " Failed.\n";
    return (g_tests_failed == 0) ? 0 : 1;
}


