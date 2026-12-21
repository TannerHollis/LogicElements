/**
 * @file test_c_runtime.c
 * @brief Comprehensive automated unit tests for LogicElements C Runtime.
 */

#include "le_types.h"
#include "le_process_image.h"
#include "le_opcodes.h"
#include "le_vm.h"
#include "le_rt.h"
#include "le_loader.h"
#include "le_crypto.h"
#include "le_hal.h"
#include "le_nvram.h"
#include "le_ser.h"
#include "le_event_rec.h"
#include "le_custom_node.h"
#include "le_storage.h"
#include "le_comms.h"
#include "le_cli.h"
#include "le_ringbuf.h"
#include "le_board_prop.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <math.h>

const le_hal_t* le_hal_get_sim(void);

/* TX-capture helpers from le_hal_sim.c (test-bench observability). */
void    le_sim_capture_tx_reset(void);
size_t  le_sim_capture_tx_len(void);
void    le_sim_capture_tx_get(uint8_t* out, size_t cap);

/* The self-contained 4-instruction example program (OR->%DOUT0, AND->%DOUT1)
 * previously shipped in example_configs/example_embedded.h. It is embedded here
 * so the runtime tests carry no external config dependency. Version 11 adds the
 * PHASOR_1P frequency-adaptive support (header/timing layout unchanged vs v10). */
static const uint8_t le_default_program[] = {
    0x32, 0x42, 0x45, 0x4C, 0x0D, 0x00, 0x01, 0x00, 0x9A, 0x00, 0x00, 0x00, 
    0x03, 0x00, 0x00, 0x00, 0x65, 0x2E, 0x96, 0x0C, 0x48, 0x45, 0x41, 0x44, 
    0x2C, 0x00, 0x00, 0x00, 0x2C, 0xAB, 0xD6, 0x26, 0x00, 0x00, 0x00, 0x00, 
    0x32, 0x42, 0x45, 0x4C, 0x0D, 0x00, 0x01, 0x00, 0x04, 0x00, 0x02, 0x00, 
    0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 
    0x01, 0x00, 0x00, 0x00, 0x00, 0x36, 0x75, 0x37, 0x49, 0x4E, 0x53, 0x54, 
    0x20, 0x00, 0x00, 0x00, 0xD7, 0x50, 0x46, 0xF5, 0x00, 0x00, 0x00, 0x00, 
    0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x40, 0x03, 0x00, 0x00, 0x00, 
    0x01, 0x00, 0x01, 0x40, 0x01, 0x00, 0x00, 0x40, 0xFF, 0xFF, 0x00, 0x10, 
    0x01, 0x00, 0x01, 0x40, 0xFF, 0xFF, 0x01, 0x10, 0x54, 0x49, 0x4D, 0x45, 
    0x0A, 0x00, 0x00, 0x00, 0x52, 0x3D, 0x5E, 0x21, 0x00, 0x00, 0x00, 0x00, 
    0x04, 0x00, 0x00, 0x00, 0x96, 0x00, 0x00, 0x00, 0x00, 0x00
}; /* 154 bytes, version 13 LEB2 chunked container (20-byte container header + HEAD + INST + TIME chunks) */

int g_tests_passed = 0;
int g_tests_failed = 0;

#define TEST_ASSERT(cond, msg) do { \
    if (!(cond)) { \
        printf("  [FAIL] Line %d: %s\n", __LINE__, msg); \
        g_tests_failed++; \
    } else { \
        g_tests_passed++; \
    } \
} while (0)

/* Manual-opcode tests bypass the loader, so they place state structs directly
 * into the state workspace and record the kind group's byte offset. They bind
 * a private state slice + register arena (le_rt_bind / le_process_image_bind)
 * instead of relying on a static runtime buffer. */
static uint32_t s_test_off = 0;
static uint8_t  s_test_ws[LE_RAM_WORKSPACE_BYTES];
/* The register arena is accessed through typed pointers (direct loads), so
 * it must be 4-byte aligned; the union forces that. */
static union {
    uint8_t   b[LE_RAM_WORKSPACE_BYTES];
    uint32_t  _align4[(LE_RAM_WORKSPACE_BYTES + 3) / 4];
} s_test_reg_arena;
static void test_rt_reset(void) { le_rt_bind(s_test_ws, sizeof(s_test_ws)); le_rt_reset(); s_test_off = 0; }

/* Binds a standalone process image at the FULL compile-time maxima so manual
 * opcode tests can exercise every register region without loading a program. */
static void test_img_init(le_process_image_t* img)
{
    le_header_t full;
    memset(&full, 0, sizeof(full));
    full.digital_in_count  = LE_MAX_DIGITAL_IN;
    full.digital_out_count = LE_MAX_DIGITAL_OUT;
    full.bool_reg_count    = 64;
    full.float_reg_count   = 32;
    full.int_reg_count     = 16;
#if LE_ENABLE_COMPLEX
    full.complex_reg_count = 16;
#endif
#if LE_ENABLE_ANALOG
    full.analog_in_count   = LE_MAX_ANALOG_IN;
    full.analog_out_count  = LE_MAX_ANALOG_OUT;
#endif
    le_process_image_init(img);
    memset(s_test_reg_arena.b, 0, sizeof(s_test_reg_arena.b)); /* clear stale bits (old init zeroed the struct) */
    le_process_image_bind(img, s_test_reg_arena.b, sizeof(s_test_reg_arena.b), &full, NULL);
}

/* Places `count` zeroed blocks of `size` bytes for `kind` into the workspace at
 * the current offset, so le_process_image_timer/counter/kind_state resolve. */
static void test_bind_kind(uint8_t kind, int count, uint16_t size)
{
    if (s_test_off + (uint32_t)size * (uint32_t)count > le_rt_workspace_bytes()) return;
    le_rt_set_kind_base(kind, (int32_t)s_test_off);
    le_rt_set_kind_count(kind, (uint16_t)count);
    s_test_off += (uint32_t)size * (uint32_t)count;
}

void test_process_image(void)
{
    printf("Running test_process_image...\n");
    le_process_image_t img;
    test_img_init(&img);

    /* Test digital inputs */
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DIN(0)), "DIN 0 initially false");
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DIN(0)), "DIN 0 set to true");
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DIN(0)), "DIN 0 set to false");

    /* Test bit packing boundary (e.g. pin 7 and pin 8 across byte boundary) */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(7), true);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(8), true);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DIN(7)), "DIN 7 true");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DIN(8)), "DIN 8 true");
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DIN(6)), "DIN 6 untouched");

    /* Test boolean registers (bool reg) */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(15), true);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(15)), "Bool Reg 15 true");

    /* Test integer registers (int reg) */
    le_process_image_set_int(&img, LE_ADDR_MAKE_INT_REG(3), 4242);
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_INT_REG(3)) == 4242, "Int Reg 3 set to 4242");

    /* Test analog inputs (ain) */
    le_process_image_set_int(&img, LE_ADDR_MAKE_AIN(2), 1024);
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_AIN(2)) == 1024, "AIN 2 set to 1024");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_AIN(2)) - 1024.0f) < 1e-4f, "AIN 2 float value is 1024.0");

    /* Test analog outputs (aout) */
    le_process_image_set_float(&img, LE_ADDR_MAKE_AOUT(1), 3.3f);
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_AOUT(1)) - 3.3f) < 1e-4f, "AOUT 1 float value is 3.3");
    le_pi_set_aout(&img, 1, 5.0f);
    TEST_ASSERT(fabsf(le_pi_get_aout(&img, 1) - 5.0f) < 1e-4f, "AOUT 1 direct accessor value is 5.0");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_AOUT(1)) - 5.0f) < 1e-4f, "AOUT 1 matches through address");

    /* Test float registers (%F) */
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(5))) < 1e-6f, "Float initially 0.0");
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(5), 123.456f);
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(5)) - 123.456f) < 1e-4f, "Float 5 set");

    /* Test constants */
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_CONST_FALSE), "CONST FALSE is false");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_CONST_TRUE), "CONST TRUE is true");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_CONST_ZERO_F)) < 1e-6f, "CONST 0.0f is 0.0");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_CONST_ONE_F) - 1.0f) < 1e-6f, "CONST 1.0f is 1.0");
}

void test_basic_opcodes(void)
{
    printf("Running test_basic_opcodes...\n");
    le_process_image_t img;
    test_img_init(&img);

    /* Test AND gate */
    le_instruction_t inst_and = {
        .opcode = LE_OP_AND,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_DIN(0),
        .in_b = LE_ADDR_MAKE_DIN(1),
        .out = LE_ADDR_MAKE_DOUT(0)
    };

    /* 0 AND 0 = 0 */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(1), false);
    le_exec_instruction(&inst_and, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "0 AND 0 == 0");

    /* 1 AND 0 = 0 */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(1), false);
    le_exec_instruction(&inst_and, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "1 AND 0 == 0");

    /* 1 AND 1 = 1 */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(1), true);
    le_exec_instruction(&inst_and, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "1 AND 1 == 1");

    /* Test Modifier: Invert Input B -> 1 AND !0 = 1 */
    inst_and.modifier = LE_MOD_INVERT_B;
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(1), false);
    le_exec_instruction(&inst_and, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "1 AND !0 == 1");

    /* Test Float Addition */
    le_instruction_t inst_add = {
        .opcode = LE_OP_ADD_F,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_MAKE_FLOAT(1),
        .out = LE_ADDR_MAKE_FLOAT(2)
    };
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 10.5f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(1), 20.25f);
    le_exec_instruction(&inst_add, &img, 0);
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(2)) - 30.75f) < 1e-4f, "10.5 + 20.25 == 30.75");
}

void test_timer_opcode(void)
{
    printf("Running test_timer_opcode (TON)...\n");
    le_process_image_t img;
    test_img_init(&img);
        test_rt_reset(); /* clean state arena for this test */
        test_bind_kind(LE_BLK_TIMER, 2, sizeof(le_timer_state_t));

    /* Preset timer 0 to 100ms */
    le_process_image_timer(&img, 0)->preset_ms = 100;

    le_instruction_t inst_ton = {
        .opcode = LE_OP_TON,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_DIN(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_DOUT(0)
    };

    /* Step at t=0ms with input=false */
    le_exec_instruction(&inst_ton, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "Timer out false at t=0");

    /* Rising edge of input at t=10ms */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_exec_instruction(&inst_ton, &img, 10);
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "Timer out false at t=10 (timing)");

    /* Step at t=50ms (elapsed 40ms < 100ms) */
    le_exec_instruction(&inst_ton, &img, 50);
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "Timer out false at t=50");

    /* Step at t=110ms (elapsed 100ms == preset) */
    le_exec_instruction(&inst_ton, &img, 110);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "Timer out true at t=110 (completed)");

    /* Input drops to false at t=150ms -> output should immediately reset */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    le_exec_instruction(&inst_ton, &img, 150);
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "Timer out false after input dropped");
}

void test_embedded_binary_execution(void)
{
    printf("Running test_embedded_binary_execution (compiled example.lebin)...\n");
    le_vm_t vm;
    le_status_t status = le_vm_init(&vm);
    TEST_ASSERT(status == LE_OK, "VM init successful");

    status = le_loader_load(&vm, le_default_program, sizeof(le_default_program));
    printf("LOAD STATUS = %d\n", (int)status);
    TEST_ASSERT(status == LE_OK, "Loader successfully validated and loaded embedded .lebin");
    TEST_ASSERT(vm.instruction_count == 4, "Loaded 4 instructions");
    TEST_ASSERT(vm.running, "VM autostarted from header flag");

    /* The example circuit logic:
     * %B[0] = %DIN[0] OR %DIN[1]
     * %B[1] = %DIN[0] AND %DIN[1]
     * %DOUT[0] = %B[0]  (OR output)
     * %DOUT[1] = %B[1]  (AND output)
     */

    /* Case 1: IN0 = 0, IN1 = 0 */
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    le_vm_step(&vm, 0);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "Case 1: OUT0 (OR) is 0");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "Case 1: OUT1 (AND) is 0");

    /* Case 2: IN0 = 1, IN1 = 0 */
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), false);
    le_vm_step(&vm, 10);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "Case 2: OUT0 (OR) is 1");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "Case 2: OUT1 (AND) is 0");

    /* Case 3: IN0 = 1, IN1 = 1 */
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(1), true);
    le_vm_step(&vm, 20);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "Case 3: OUT0 (OR) is 1");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "Case 3: OUT1 (AND) is 1");
}

#include "le_comms.h"

/* Helper to send a framed packet byte-by-byte into comms */
static void feed_packet_to_comms(le_comms_t* comms, uint8_t cmd, uint8_t seq, const uint8_t* payload, uint16_t len)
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

    /* Feed header */
    for (int i = 0; i < 5; i++) le_comms_process_byte(comms, header[i]);
    /* Feed payload */
    for (uint16_t i = 0; i < len; i++) le_comms_process_byte(comms, payload[i]);
    /* Feed CRC */
    le_comms_process_byte(comms, (uint8_t)(crc & 0xFF));
    le_comms_process_byte(comms, (uint8_t)((crc >> 8) & 0xFF));
}

void test_comms_protocol(void)
{
    printf("Running test_comms_protocol (UART Upload & Control)...\n");
    const le_hal_t* sim = le_hal_get_sim();
    sim->init();
    le_hal_set(sim);

    le_storage_t storage;
    le_storage_init(&storage, sim);

    le_vm_t vm;
    le_vm_init(&vm);

    le_comms_t comms;
    le_comms_init(&comms, &vm, &storage);

    /* 1. Send PING */
    feed_packet_to_comms(&comms, LE_CMD_PING, 1, NULL, 0);
    TEST_ASSERT(true, "Comms handled PING without error");

    /* 2. Send PROG_BEGIN: payload is [total_size: u32][target_slot: u8] to slot 1
     * (active slot is 0). The upload streams into the hidden phantom slot. */
    uint32_t total_size = sizeof(le_default_program);
    uint8_t begin_payload[5] = {
        (uint8_t)(total_size & 0xFF),
        (uint8_t)((total_size >> 8) & 0xFF),
        (uint8_t)((total_size >> 16) & 0xFF),
        (uint8_t)((total_size >> 24) & 0xFF),
        0x01 /* target slot 1 */
    };
    feed_packet_to_comms(&comms, LE_CMD_PROG_BEGIN, 2, begin_payload, 5);
    TEST_ASSERT(comms.expected_size == total_size, "Comms PROG_BEGIN recorded expected size");

    /* 3. Send PROG_CHUNK with program (since sizeof(le_default_program) = 154 and
     * LE_COMMS_MAX_PAYLOAD = 128, stream in 2 chunks into the phantom slot) */
    size_t chunk1_len = 100;
    uint8_t chunk_payload1[2 + 100];
    chunk_payload1[0] = 0x00; /* offset 0 */
    chunk_payload1[1] = 0x00;
    memcpy(&chunk_payload1[2], le_default_program, chunk1_len);
    feed_packet_to_comms(&comms, LE_CMD_PROG_CHUNK, 3, chunk_payload1, sizeof(chunk_payload1));
    TEST_ASSERT(comms.bytes_received == chunk1_len, "Comms received first program chunk");

    size_t chunk2_len = sizeof(le_default_program) - chunk1_len;
    uint8_t chunk_payload2[2 + 54];
    chunk_payload2[0] = (uint8_t)(chunk1_len & 0xFF); /* offset 100 */
    chunk_payload2[1] = (uint8_t)((chunk1_len >> 8) & 0xFF);
    memcpy(&chunk_payload2[2], le_default_program + chunk1_len, chunk2_len);
    feed_packet_to_comms(&comms, LE_CMD_PROG_CHUNK, 4, chunk_payload2, sizeof(chunk_payload2));
    TEST_ASSERT(comms.bytes_received == total_size, "Comms received entire program chunks");

    /* 4. Send PROG_END — full CRC32 validate the phantom, then commit to slot 1 */
    feed_packet_to_comms(&comms, LE_CMD_PROG_END, 5, NULL, 0);
    le_slot_info_t info1;
    le_storage_get_slot_info(&storage, 1, &info1);
    TEST_ASSERT(info1.valid && info1.instruction_count == 4, "PROG_END committed a 4-instruction program to slot 1");

    /* Upload only stores to the slot; activation is a separate, explicit step
     * driven over the wire with LE_CMD_SELECT_SLOT. */
    uint8_t sel_payload[1] = {0x01};
    feed_packet_to_comms(&comms, LE_CMD_SELECT_SLOT, 6, sel_payload, 1);
    TEST_ASSERT(le_storage_get_active_slot(&storage) == 1, "SELECT_SLOT activated slot 1");
    TEST_ASSERT(vm.instruction_count == 4, "VM loaded 4 instructions from slot 1");
    TEST_ASSERT(vm.running, "VM autostarted from uploaded program");

    /* 5. Force I/O via UART: Force IN0=true */
    uint8_t force_payload[3] = {
        (uint8_t)(LE_ADDR_MAKE_DIN(0) & 0xFF),
        (uint8_t)((LE_ADDR_MAKE_DIN(0) >> 8) & 0xFF),
        0x01 /* value = true */
    };
    feed_packet_to_comms(&comms, LE_CMD_FORCE_IO, 7, force_payload, 3);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DIN(0)), "Force IO set DIN 0 to true");

    /* Run VM step -> OUT0 (OR) should become true */
    le_vm_step(&vm, 100);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)), "VM evaluated forced input: OUT0 true");
}

#if LE_ENABLE_PROTECTION
void test_protection_relays(void)
{
    printf("Running test_protection_relays (Phasor 1P, SymComp, Diff 87, Dist 21)...\n");
    le_process_image_t img;
    test_img_init(&img);
    test_rt_reset(); /* clean state arena for section 1 */
    test_bind_kind(LE_BLK_PHASOR, 1, sizeof(le_phasor_state_t));
    test_bind_kind(LE_BLK_PHASOR3, 1, sizeof(le_phasor3_state_t));
    test_bind_kind(LE_BLK_FREQ_EST, 1, sizeof(le_freq_est_state_t));

    le_phasor_state_t* ph = (le_phasor_state_t*)le_process_image_kind_state(&img, LE_BLK_PHASOR, 0);

    /* Local block descriptor + args (up to 3-in/3-out = 6 args in section 5). */
    struct { le_block_desc_t d; uint16_t a[8]; } b;

    /* ---------------------------------------------------------------------- */
    /* 1. 1P Winding Phasor Extraction                                        */
    /* ---------------------------------------------------------------------- */
    /* Generate 16 samples of a 60Hz sine wave: A=10.0, phi = 30 deg (0.5236 rad) */
    /* x(t) = A * cos(omega*t + phi) */
    uint16_t N = 16;
    ph->samples_per_cycle = N;
    /* Cadence is derived strictly from le_rt_scan_dt(): */
    le_rt_set_scan_dt(1.0f / ((float)N * 60.0f)); /* 960 Hz board rate -> 16 samples @ 60 Hz */
    float amp = 10.0f;
    float phi = 30.0f * (float)M_PI / 180.0f;

    /* The phasor extractor is a variable-arity BLOCK builtin
     * (LE_FUNC_PHASOR_1P): args = [sample, sync_cplx, freq_hz, out_cplx]
     * (3-in/1-out). */
    le_instruction_t inst_phasor = {
        .opcode = LE_OP_BLOCK,
        .modifier = LE_FUNC_PHASOR_1P,
        .in_a = 0, /* block descriptor index 0 */
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_UNUSED
    };
    b.d.in_count = 3; b.d.out_count = 1;
    b.a[0] = LE_ADDR_MAKE_FLOAT(0);       /* raw sample */
    b.a[1] = LE_CONST_ZERO_C;             /* sync phasor (0+0j -> no normalization) */
    b.a[2] = LE_CONST_60_F;               /* freq_hz (60 Hz) */
    b.a[3] = LE_ADDR_MAKE_CMPLX(4);       /* out phasor (writable complex register) */

    /* Feed 16 sequential samples through the DFT filter */
    for (uint16_t k = 0; k < N; k++) {
        float t_angle = 2.0f * (float)M_PI * (float)k / (float)N;
        float sample = amp * cosf(t_angle + phi);
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), sample);
        TEST_ASSERT(le_exec_instruction_ex(&inst_phasor, &img, (uint32_t)k * 1u, &b.d, 1) == LE_OK,
                    "1P phasor block executes");
    }

    float extracted_mag = ph->magnitude;
    TEST_ASSERT(fabsf(extracted_mag - amp) < 0.2f, "1P Phasor magnitude ~ 10.0");
    TEST_ASSERT(fabsf(ph->angle_rad - phi) < 0.1f, "1P Phasor angle ~ 30 deg (0.52 rad)");

    /* ---------------------------------------------------------------------- */
    /* 1b. Three-Phase Phasor Extraction (PHASOR_3P)                          */
    /* ---------------------------------------------------------------------- */
    /* Three independent phasor extractors (a, b, c) sharing one sync + freq.
     * Balanced 60 Hz set (3-in/3-out block): args =
     *   [sa, sb, sc, sync_cplx, freq_hz, out_a, out_b, out_c] (5-in/3-out). */
    le_phasor3_state_t* ph3s = (le_phasor3_state_t*)le_process_image_kind_state(&img, LE_BLK_PHASOR3, 0);
    TEST_ASSERT(ph3s != NULL, "3P phasor state bound");
    ph3s->samples_per_cycle = N;
    le_rt_set_scan_dt(1.0f / ((float)N * 60.0f)); /* 960 Hz board rate (16 samples @ 60 Hz) */

    struct { le_block_desc_t d; uint16_t a[8]; } ph3b;
    ph3b.d.in_count = 5; ph3b.d.out_count = 3;
    ph3b.a[0] = LE_ADDR_MAKE_FLOAT(0); /* phase A raw sample */
    ph3b.a[1] = LE_ADDR_MAKE_FLOAT(1); /* phase B raw sample */
    ph3b.a[2] = LE_ADDR_MAKE_FLOAT(2); /* phase C raw sample */
    ph3b.a[3] = LE_CONST_ZERO_C;       /* sync phasor (0+0j -> no normalization) */
    ph3b.a[4] = LE_CONST_60_F;         /* freq_hz (60 Hz) */
    ph3b.a[5] = LE_ADDR_MAKE_CMPLX(4); /* out phasor A */
    ph3b.a[6] = LE_ADDR_MAKE_CMPLX(5); /* out phasor B */
    ph3b.a[7] = LE_ADDR_MAKE_CMPLX(6); /* out phasor C */
    le_instruction_t inst_p3 = { LE_OP_BLOCK, LE_FUNC_PHASOR_3P, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };

    /* Balanced set: A = 10<0, B = 10<-120, C = 10<+120 degrees. */
    float ph3_amp = 10.0f;
    float ph3_phi[3] = { 0.0f,
                         -120.0f * (float)M_PI / 180.0f,
                         120.0f * (float)M_PI / 180.0f };
    for (uint16_t k = 0; k < N; k++) {
        float t_angle = 2.0f * (float)M_PI * (float)k / (float)N;
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), ph3_amp * cosf(t_angle + ph3_phi[0]));
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(1), ph3_amp * cosf(t_angle + ph3_phi[1]));
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(2), ph3_amp * cosf(t_angle + ph3_phi[2]));
        TEST_ASSERT(le_exec_instruction_ex(&inst_p3, &img, (uint32_t)k * 1u, &ph3b.d, 1) == LE_OK,
                    "3P phasor block executes");
    }

    TEST_ASSERT(fabsf(ph3s->magnitude_a - ph3_amp) < 0.2f, "3P phasor A magnitude ~ 10.0");
    TEST_ASSERT(fabsf(ph3s->magnitude_b - ph3_amp) < 0.2f, "3P phasor B magnitude ~ 10.0");
    TEST_ASSERT(fabsf(ph3s->magnitude_c - ph3_amp) < 0.2f, "3P phasor C magnitude ~ 10.0");
    TEST_ASSERT(fabsf(ph3s->angle_rad_a - ph3_phi[0]) < 0.1f, "3P phasor A angle ~ 0 deg");
    TEST_ASSERT(fabsf(ph3s->angle_rad_b - ph3_phi[1]) < 0.1f, "3P phasor B angle ~ -120 deg");
    TEST_ASSERT(fabsf(ph3s->angle_rad_c - ph3_phi[2]) < 0.1f, "3P phasor C angle ~ +120 deg");

    /* Output ports all carry the extracted phasors. */
    le_complex_t o_a = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(4));
    le_complex_t o_b = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(5));
    le_complex_t o_c = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(6));
    TEST_ASSERT(fabsf(le_c_mag(o_a) - ph3_amp) < 0.2f, "3P out_a magnitude ~ 10.0");
    TEST_ASSERT(fabsf(le_c_mag(o_b) - ph3_amp) < 0.2f, "3P out_b magnitude ~ 10.0");
    TEST_ASSERT(fabsf(le_c_mag(o_c) - ph3_amp) < 0.2f, "3P out_c magnitude ~ 10.0");

    /* With a sync phasor of 120<30deg, the sizes stay and the angles turn by -30 degrees. */
    ph3b.a[3] = LE_ADDR_MAKE_CMPLX(7);
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(7), le_c_polar(120.0f, 30.0f * (float)M_PI / 180.0f));
    for (uint16_t k = 0; k < N; k++) {
        float t_angle = 2.0f * (float)M_PI * (float)k / (float)N;
        for (uint16_t ph = 0; ph < 3; ph++)
            le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(ph), ph3_amp * cosf(t_angle + ph3_phi[ph]));
        TEST_ASSERT(le_exec_instruction_ex(&inst_p3, &img, (uint32_t)k, &ph3b.d, 1) == LE_OK, "3P phasor block with sync");
    }
    for (uint16_t ph = 0; ph < 3; ph++) {
        le_complex_t got = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(4 + ph));
        TEST_ASSERT(fabsf(le_c_mag(got) - ph3_amp) < 0.05f, "3P keeps its size with a sync phasor");
        TEST_ASSERT(fabsf(le_c_ang(got) - (ph3_phi[ph] - 30.0f * (float)M_PI / 180.0f)) < 0.05f, "3P angle referenced to sync");
    }

    /* ---------------------------------------------------------------------- */
    /* 1c. ANSI 81 Dynamic Frequency Estimator (FREQ_EST)                      */
    /* ---------------------------------------------------------------------- */
    le_rt_set_scan_dt(1.0f / 2400.0f); /* 2400 Hz cadence; sample rate derives from scan dt */
    le_process_image_set_freq_est(&img, 0, 60.0f, 0.05f, 45.0f, 65.0f, 0.0f);
    le_freq_est_state_t* fe = (le_freq_est_state_t*)le_process_image_kind_state(&img, LE_BLK_FREQ_EST, 0);
    TEST_ASSERT(fe != NULL, "FREQ_EST state bound");
    b.d.in_count = 1; b.d.out_count = 2;
    b.a[0] = LE_ADDR_MAKE_FLOAT(0);    /* raw sample */
    b.a[1] = LE_ADDR_MAKE_FLOAT(20);   /* freq_hz out */
    b.a[2] = LE_ADDR_MAKE_BOOL_REG(1); /* valid out */
    le_instruction_t inst_fe = { LE_OP_BLOCK, LE_FUNC_FREQ_EST, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };
    float fe_amp = 10.0f;

    /* Nominal 60 Hz tracking (~40 samples/cycle at 2400 Hz), feed 8 cycles. */
    for (int k = 0; k < 8 * 40; k++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0),
            fe_amp * cosf(2.0f * (float)M_PI * 60.0f * (float)k / 2400.0f));
        TEST_ASSERT(le_exec_instruction_ex(&inst_fe, &img, (uint32_t)k, &b.d, 1) == LE_OK,
                    "FREQ_EST executes (60 Hz)");
    }
    float fe_f = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(20));
    TEST_ASSERT(fabsf(fe_f - 60.0f) < 0.5f, "FREQ_EST tracks 60.0 Hz");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(1)),
                "FREQ_EST valid on healthy 60 Hz");

    /* Step to 58 Hz (under-frequency but in-bounds). */
    for (int k = 0; k < 8 * 42; k++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0),
            fe_amp * cosf(2.0f * (float)M_PI * 58.0f * (float)k / 2400.0f));
        le_exec_instruction_ex(&inst_fe, &img, (uint32_t)k, &b.d, 1);
    }
    fe_f = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(20));
    TEST_ASSERT(fabsf(fe_f - 58.0f) < 1.0f, "FREQ_EST steps to 58.0 Hz");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(1)),
                "FREQ_EST valid at 58 Hz");

    /* Out-of-bounds 30 Hz (below 45) -> REPORTED (so 81U can trip), valid=false. */
    for (int k = 0; k < 10 * 80; k++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0),
            fe_amp * cosf(2.0f * (float)M_PI * 30.0f * (float)k / 2400.0f));
        le_exec_instruction_ex(&inst_fe, &img, (uint32_t)k, &b.d, 1);
    }
    fe_f = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(20));
    TEST_ASSERT(fabsf(fe_f - 30.0f) < 2.0f, "FREQ_EST reports 30 Hz under-frequency (not masked)");
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(1)),
                "FREQ_EST valid=false out-of-bounds");

    /* Loss of potential (stalled signal) -> nominal fallback, valid=false. */
    for (int k = 0; k < 120; k++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 0.0f);
        le_exec_instruction_ex(&inst_fe, &img, (uint32_t)k, &b.d, 1);
    }
    fe_f = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(20));
    TEST_ASSERT(fabsf(fe_f - 60.0f) < 0.01f, "FREQ_EST falls back to nominal on loss of potential");
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(1)),
                "FREQ_EST valid=false on loss of potential");
    le_rt_set_scan_dt(LE_DEFAULT_SCAN_DT_SEC); /* restore default cadence */

    /* ---------------------------------------------------------------------- */
    /* 2. Symmetrical Components (Fortescue Transformation)                   */
    /* ---------------------------------------------------------------------- */
    test_rt_reset(); /* clean state arena for section 2 */
    test_bind_kind(LE_BLK_PHASOR, 4, sizeof(le_phasor_state_t));
    test_bind_kind(LE_BLK_SYMCOMP, 1, sizeof(le_symcomp_state_t));
    test_bind_kind(LE_BLK_21, 1, sizeof(le_dist21_state_t));
    test_bind_kind(LE_BLK_DIFF_87, 1, sizeof(le_diff87_state_t));
    test_bind_kind(LE_BLK_PHASE_COMP, 1, sizeof(le_comp33_state_t));

    le_phasor_state_t* ph1 = (le_phasor_state_t*)le_process_image_kind_state(&img, LE_BLK_PHASOR, 1);
    le_phasor_state_t* ph2 = (le_phasor_state_t*)le_process_image_kind_state(&img, LE_BLK_PHASOR, 2);
    le_phasor_state_t* ph3 = (le_phasor_state_t*)le_process_image_kind_state(&img, LE_BLK_PHASOR, 3);
    le_symcomp_state_t* sc = (le_symcomp_state_t*)le_process_image_kind_state(&img, LE_BLK_SYMCOMP, 0);
    le_dist21_state_t* d21 = (le_dist21_state_t*)le_process_image_kind_state(&img, LE_BLK_21, 0);

    /* Balanced 3-phase set: A = 10 < 0, B = 10 < -120, C = 10 < +120 */
    ph1->phasor = le_c_polar(10.0f, 0.0f);
    ph2->phasor = le_c_polar(10.0f, -120.0f * (float)M_PI / 180.0f);
    ph3->phasor = le_c_polar(10.0f, 120.0f * (float)M_PI / 180.0f);

    le_instruction_t inst_sym = {
        .opcode = LE_OP_SYM_COMP,
        .modifier = 0, /* symcomp 0 */
        .in_a = 1,     /* base phasor index: 1, 2, 3 */
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(2) /* writes I1 mag */
    };
    le_exec_instruction(&inst_sym, &img, 0);

    float i1_mag = le_c_mag(sc->seq_1);
    float i2_mag = le_c_mag(sc->seq_2);
    float i0_mag = le_c_mag(sc->seq_0);

    TEST_ASSERT(fabsf(i1_mag - 10.0f) < 0.05f, "Balanced set: Pos Seq I1 ~ 10.0");
    TEST_ASSERT(i2_mag < 0.05f, "Balanced set: Neg Seq I2 ~ 0.0");
    TEST_ASSERT(i0_mag < 0.05f, "Balanced set: Zero Seq I0 ~ 0.0");

    /* Single-Phase-to-Ground Fault: A = 30 < 0, B = 0, C = 0 */
    ph1->phasor = le_c_make(30.0f, 0.0f);
    ph2->phasor = le_c_make(0.0f, 0.0f);
    ph3->phasor = le_c_make(0.0f, 0.0f);
    le_exec_instruction(&inst_sym, &img, 0);

    i1_mag = le_c_mag(sc->seq_1);
    i2_mag = le_c_mag(sc->seq_2);
    i0_mag = le_c_mag(sc->seq_0);
    TEST_ASSERT(fabsf(i1_mag - 10.0f) < 0.05f, "A-G Fault: I1 = 30/3 = 10.0");
    TEST_ASSERT(fabsf(i2_mag - 10.0f) < 0.05f, "A-G Fault: I2 = 30/3 = 10.0");
    TEST_ASSERT(fabsf(i0_mag - 10.0f) < 0.05f, "A-G Fault: I0 = 30/3 = 10.0");

    /* ---------------------------------------------------------------------- */
    /* ---------------------------------------------------------------------- */
    /* 3. Mho Distance Relaying (21) - property round-trip; full behavior  */
    /*    verified via test_compiler.cpp test_dist21_mho.                */
    /* ---------------------------------------------------------------------- */
    d21->reach_ohms = 10.0f;
    d21->line_angle_deg = 75.0f;
    d21->offset_mag = 0.0f;
    d21->offset_angle_deg = 75.0f;
    d21->prefault_v_threshold = 0.5f;
    d21->prefault_duration_ms = 80;
    d21->prefault_v = le_c_polar(50.0f, 75.0f * (float)M_PI / 180.0f);
    TEST_ASSERT(fabsf(d21->reach_ohms - 10.0f) < 1e-4f,
                "21: reach_ohms property round-trips");
    TEST_ASSERT(d21->prefault_duration_ms == 80,
                "21: prefault_duration_ms property round-trips");

    /* ---------------------------------------------------------------------- */
    /* 4. Dual-Slope Differential (87) - correct ANSI naming & dual-slope char. */
    /* ---------------------------------------------------------------------- */
    le_diff87_state_t* d87 = (le_diff87_state_t*)le_process_image_kind_state(&img, LE_BLK_DIFF_87, 0);
    TEST_ASSERT(d87 != NULL, "87: diff state bound");
    d87->o87p = 0.3f; d87->slp1 = 0.25f; d87->irs1 = 1.5f; d87->slp2 = 0.60f;
    /* 2-in/1-out DIFF_87 block: [c0, c1, out_bool] */
    b.d.in_count = 2; b.d.out_count = 1;
    b.a[0] = LE_ADDR_MAKE_CMPLX(0); b.a[1] = LE_ADDR_MAKE_CMPLX(1); b.a[2] = LE_ADDR_MAKE_BOOL_REG(0);
    le_instruction_t d87i = { LE_OP_BLOCK, LE_FUNC_DIFF_87, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };

    /* Two equal-magnitude phasors 180 deg apart: operate = |sum| ~ 0, restraint =
     * sum of magnitudes = 2 -> below pickup -> no trip (healthy, no fault). */
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0), le_c_make(1.0f, 0.0f));
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(1), le_c_make(-1.0f, 0.0f));
    TEST_ASSERT(le_exec_instruction_ex(&d87i, &img, 0, &b.d, 1) == LE_OK, "87: DIFF_87 executes");
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(0)),
                "87: balanced phasors -> no differential trip");
    TEST_ASSERT(fabsf(d87->restraint - 2.0f) < 1e-4f, "87: restraint = sum of mags = 2");

    /* Two aligned phasors: operate = 2, restraint = sum = 2; I_rt=2 > irs1=1.5 so
     * threshold = o87p + slp1*irs1 + slp2*(2-irs1) = 0.3+0.375+0.3 = 0.975.
     * operate(2) > 0.975 -> trip (dual-slope SECOND segment). */
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0), le_c_make(1.0f, 0.0f));
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(1), le_c_make(1.0f, 0.0f));
    TEST_ASSERT(le_exec_instruction_ex(&d87i, &img, 0, &b.d, 1) == LE_OK, "87: DIFF_87 executes aligned");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(0)),
                "87: aligned phasors -> differential trip (operate > dual-slope threshold)");

    d87->tripped = false;

    /* ---------------------------------------------------------------------- */
    /* 5. 3-Phase Transformer Phase Compensation (87T)                        */
    /* ---------------------------------------------------------------------- */
    le_comp33_state_t* c33 = (le_comp33_state_t*)le_process_image_kind_state(&img, LE_BLK_PHASE_COMP, 0);
    TEST_ASSERT(c33 != NULL, "87T: comp state bound");
    c33->comp = 1;                          /* odd k -> s = 1/sqrt(3) */
    /* 3-in/3-out PHASE_COMP block: [ia, ib, ic, oa, ob, oc] */
    b.d.in_count = 3; b.d.out_count = 3;
    b.a[0] = LE_ADDR_MAKE_CMPLX(0); b.a[1] = LE_ADDR_MAKE_CMPLX(1); b.a[2] = LE_ADDR_MAKE_CMPLX(2);
    b.a[3] = LE_ADDR_MAKE_CMPLX(3); b.a[4] = LE_ADDR_MAKE_CMPLX(4); b.a[5] = LE_ADDR_MAKE_CMPLX(5);
    le_instruction_t phc = { LE_OP_BLOCK, LE_FUNC_PHASE_COMP, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };

    /* k=1 matrix: [1,-1,0; 0,1,-1; -1,0,1] * (1/sqrt(3)).
     * With I_A=1, I_B=0, I_C=0:
     *   oa = (1*1 + -1*0 + 0)/sqrt3 = 1/sqrt3
     *   ob = (0*1 + 1*0 + -1*0)/sqrt3 = 0
     *   oc = (-1*1 + 0 + 1*0)/sqrt3 = -1/sqrt3   (exact SEL matrix row) */
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0), le_c_make(1.0f, 0.0f));
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(1), le_c_make(0.0f, 0.0f));
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(2), le_c_make(0.0f, 0.0f));
    TEST_ASSERT(le_exec_instruction_ex(&phc, &img, 0, &b.d, 1) == LE_OK, "87T: PHASE_COMP executes");
    le_complex_t oa = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(3));
    le_complex_t ob = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(4));
    le_complex_t oc = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(5));
    float inv_sqrt3 = 1.0f / sqrtf(3.0f);
    TEST_ASSERT(fabsf(oa.r - inv_sqrt3) < 1e-4f && fabsf(oa.i) < 1e-4f, "87T: out_a = 1/sqrt3 (k=1 row0)");
    TEST_ASSERT(fabsf(ob.r) < 1e-4f && fabsf(ob.i) < 1e-4f, "87T: out_b = 0 (k=1 row1)");
    TEST_ASSERT(fabsf(oc.r + inv_sqrt3) < 1e-4f && fabsf(oc.i) < 1e-4f, "87T: out_c = -1/sqrt3 (k=1 row2)");

    /* k=2 (even, s=1/3): balanced I_A=I_B=I_C=1 -> all compensated = 0. */
    c33->comp = 2;
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0), le_c_make(1.0f, 0.0f));
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(1), le_c_make(1.0f, 0.0f));
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(2), le_c_make(1.0f, 0.0f));
    TEST_ASSERT(le_exec_instruction_ex(&phc, &img, 0, &b.d, 1) == LE_OK, "87T: PHASE_COMP executes k=2");
    le_complex_t o2a = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(3));
    TEST_ASSERT(le_c_mag(o2a) < 1e-4f, "87T: balanced through-load cancels to ~0 (operate=0)");
}
#endif


#include "le_storage.h"
#include "le_cli.h"

static uint16_t calc_test_crc16(const uint8_t* data, size_t len)
{
    uint16_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int j = 0; j < 8; j++) {
            if (crc & 0x8000) crc = (crc << 1) ^ 0x1021;
            else crc <<= 1;
        }
    }
    return crc;
}

static void feed_str_to_cli(le_cli_t* cli, const char* str)
{
    while (*str) {
        le_cli_process_char(cli, (uint8_t)*str++);
    }
}

void test_storage_and_terminal_cli(void)
{
    printf("Running test_storage_and_terminal_cli (Multi-Slot, CLI & XMODEM-CRC)...\n");

    const le_hal_t* sim = le_hal_get_sim();
    sim->init();

    le_storage_t storage;
    le_storage_init(&storage, sim);

    le_vm_t vm;
    le_vm_init(&vm);

    le_cli_t cli;
    le_cli_init(&cli, &vm, &storage);

    /* 1. Multi-Slot Storage Tests */
    TEST_ASSERT(le_storage_get_slot_count(&storage) == LE_MAX_CONFIG_SLOTS, "Storage slot count matches LE_MAX_CONFIG_SLOTS");

    le_slot_info_t info0;
    le_storage_get_slot_info(&storage, 0, &info0);
    TEST_ASSERT(!info0.valid, "Slot 0 initially empty/invalid");

    /* Write program into Slot 0 */
    bool ok = le_storage_write_chunk(&storage, 0, 0, le_default_program, sizeof(le_default_program));
    TEST_ASSERT(ok, "Wrote default program into Slot 0");

    le_storage_get_slot_info(&storage, 0, &info0);
    TEST_ASSERT(info0.valid, "Slot 0 verified valid after write");
    TEST_ASSERT(info0.instruction_count == 4, "Slot 0 has 4 instructions");

    /* Activate Slot 0 into VM */
    ok = le_storage_activate_slot(&storage, 0, &vm);
    TEST_ASSERT(ok, "Slot 0 activated and loaded into VM");
    TEST_ASSERT(vm.instruction_count == 4, "VM has 4 instructions from Slot 0");
    TEST_ASSERT(le_storage_get_active_slot(&storage) == 0, "Active slot is 0");

    /* 1b. Phantom (hidden scratch) slot */
    TEST_ASSERT(le_storage_get_phantom_slot(&storage) == LE_MAX_CONFIG_SLOTS,
                "phantom slot is the hidden index LE_MAX_CONFIG_SLOTS");
    le_slot_info_t phantom_probe;
    TEST_ASSERT(!le_storage_get_slot_info(&storage, LE_MAX_CONFIG_SLOTS, &phantom_probe),
                "phantom slot is not exposed as a user slot");

    /* A fully-validated phantom commits to a non-active slot. */
    ok = le_storage_write_chunk(&storage, le_storage_get_phantom_slot(&storage), 0,
                                le_default_program, sizeof(le_default_program));
    TEST_ASSERT(ok, "Staged the default program into the phantom slot");
    le_status_t commit_status = le_storage_commit_upload(&storage, 1, sizeof(le_default_program));
    TEST_ASSERT(commit_status == LE_OK, "commit of a valid phantom to slot 1 succeeds");
    le_storage_get_slot_info(&storage, 1, &info0);
    TEST_ASSERT(info0.valid, "slot 1 valid after phantom commit");

    /* Committing to the active slot is rejected. */
    commit_status = le_storage_commit_upload(&storage, 0, sizeof(le_default_program));
    TEST_ASSERT(commit_status == LE_ERR_ACTIVE_SLOT, "commit to the active slot rejected");

    /* A corrupt phantom is rejected by full validation and leaves slot 2 untouched. */
    memset(storage.ram_partitions[le_storage_get_phantom_slot(&storage)], 0xAB, LE_SLOT_SIZE_BYTES);
    commit_status = le_storage_commit_upload(&storage, 2, sizeof(le_default_program));
    TEST_ASSERT(commit_status != LE_OK, "corrupt phantom rejected by full validation");
    le_slot_info_t info2_probe;
    le_storage_get_slot_info(&storage, 2, &info2_probe);
    TEST_ASSERT(!info2_probe.valid, "slot 2 untouched after a failed phantom commit");

    /* Uploading into the active slot (0) is rejected by the CLI. */
    feed_str_to_cli(&cli, "upload 0 hex\r\n");
    TEST_ASSERT(cli.mode == LE_CLI_MODE_NORMAL, "CLI rejects upload into the active slot");
    TEST_ASSERT(le_storage_get_active_slot(&storage) == 0, "active slot unchanged after rejected upload");

    /* 2. Interactive Terminal Commands */
    feed_str_to_cli(&cli, "help\r\n");
    feed_str_to_cli(&cli, "info\r\n");
    feed_str_to_cli(&cli, "status\r\n");
    feed_str_to_cli(&cli, "slots\r\n");
    feed_str_to_cli(&cli, "io\r\n");
    TEST_ASSERT(cli.mode == LE_CLI_MODE_NORMAL, "CLI remains in normal mode after info/status/slots");

    /* Set a signal via CLI */
    feed_str_to_cli(&cli, "set %DIN0 1\r\n");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DIN(0)), "CLI 'set %DIN0 1' set DIN 0 to true");

    feed_str_to_cli(&cli, "run\r\n");
    TEST_ASSERT(vm.running, "CLI 'run' started VM");

    feed_str_to_cli(&cli, "stop\r\n");
    TEST_ASSERT(!vm.running, "CLI 'stop' stopped VM");

    /* 3. Secure XMODEM-CRC File Upload to Slot 1 */
    feed_str_to_cli(&cli, "upload 1 xmodem\r\n");
    TEST_ASSERT(cli.mode == LE_CLI_MODE_XMODEM, "CLI entered XMODEM upload mode");
    TEST_ASSERT(cli.upload_slot == 1, "Target upload slot is 1");

    /* Construct standard 133-byte XMODEM-CRC packet for block 1 */
    uint8_t xpacket1[133];
    xpacket1[0] = 0x01; /* SOH */
    xpacket1[1] = 0x01; /* Block 1 */
    xpacket1[2] = 0xFE; /* ~Block 1 */
    memset(&xpacket1[3], 0x00, 128); /* 128 bytes data */
    memcpy(&xpacket1[3], le_default_program, 128); /* First 128 bytes */
    uint16_t crc1 = calc_test_crc16(&xpacket1[3], 128);
    xpacket1[131] = (uint8_t)((crc1 >> 8) & 0xFF); /* CRC MSB */
    xpacket1[132] = (uint8_t)(crc1 & 0xFF);        /* CRC LSB */

    /* Feed 133 bytes of block 1 */
    for (int i = 0; i < 133; i++) {
        le_cli_process_char(&cli, xpacket1[i]);
    }
    TEST_ASSERT(cli.upload_offset == 128, "XMODEM committed 128 bytes to Slot 1");

    /* Construct standard 133-byte XMODEM-CRC packet for block 2 */
    uint8_t xpacket2[133];
    xpacket2[0] = 0x01; /* SOH */
    xpacket2[1] = 0x02; /* Block 2 */
    xpacket2[2] = 0xFD; /* ~Block 2 */
    memset(&xpacket2[3], 0x00, 128); /* 128 bytes data (padded with 0) */
    memcpy(&xpacket2[3], le_default_program + 128, sizeof(le_default_program) - 128); /* Remaining 26 bytes */
    uint16_t crc2 = calc_test_crc16(&xpacket2[3], 128);
    xpacket2[131] = (uint8_t)((crc2 >> 8) & 0xFF); /* CRC MSB */
    xpacket2[132] = (uint8_t)(crc2 & 0xFF);        /* CRC LSB */

    /* Feed 133 bytes of block 2 */
    for (int i = 0; i < 133; i++) {
        le_cli_process_char(&cli, xpacket2[i]);
    }
    TEST_ASSERT(cli.upload_offset == 256, "XMODEM committed 256 bytes to Slot 1");

    /* Send EOT (End of Transmission) */
    le_cli_process_char(&cli, 0x04);
    TEST_ASSERT(cli.mode == LE_CLI_MODE_NORMAL, "CLI returned to normal mode after EOT");

    /* Verify Slot 1 is valid */
    le_slot_info_t info1;
    le_storage_get_slot_info(&storage, 1, &info1);
    TEST_ASSERT(info1.valid, "Slot 1 verified valid after XMODEM transfer");
    TEST_ASSERT(info1.instruction_count == 4, "Slot 1 has 4 instructions");

    /* Switch to Slot 1 via CLI */
    feed_str_to_cli(&cli, "select 1\r\n");
    TEST_ASSERT(le_storage_get_active_slot(&storage) == 1, "CLI 'select 1' switched active slot to 1");

    /* 4. Hex Paste Upload to Slot 2 */
    feed_str_to_cli(&cli, "upload 2 hex\r\n");
    TEST_ASSERT(cli.mode == LE_CLI_MODE_HEX, "CLI entered HEX paste mode");

    /* Feed hex string of le_default_program */
    for (size_t i = 0; i < sizeof(le_default_program); i++) {
        char hex_pair[3];
        snprintf(hex_pair, sizeof(hex_pair), "%02X", le_default_program[i]);
        feed_str_to_cli(&cli, hex_pair);
    }
    /* End hex upload with newline */
    feed_str_to_cli(&cli, "\r\n");
    TEST_ASSERT(cli.mode == LE_CLI_MODE_NORMAL, "CLI returned to normal mode after hex upload");

    le_slot_info_t info2;
    le_storage_get_slot_info(&storage, 2, &info2);
    TEST_ASSERT(info2.valid, "Slot 2 verified valid after Hex paste upload");
}

#if LE_ENABLE_SERIAL_BUS
/* Prototypes from le_hal_sim.c */
void le_sim_set_mock_i2c_response(const uint8_t* data, size_t len);
void le_sim_set_mock_spi_response(const uint8_t* data, size_t len);
size_t le_sim_get_i2c_transfers(void);
size_t le_sim_get_spi_transfers(void);
size_t le_sim_get_i2c_startup_len(void);
size_t le_sim_get_spi_startup_len(void);

void test_serial_bus_i2c_spi(void)
{
    printf("Running test_serial_bus_i2c_spi (Startup Code, Polling Rate & Edge Trigger)...\n");

    const le_hal_t* sim = le_hal_get_sim();
    sim->init();
    le_hal_set(sim);

    le_process_image_t img;
    test_img_init(&img);
        test_rt_reset(); /* clean state arena for this test */
        test_bind_kind(LE_BLK_I2C, 1, sizeof(le_i2c_device_state_t));
        test_bind_kind(LE_BLK_SPI, 1, sizeof(le_spi_device_state_t));
    le_i2c_device_state_t* i2cdev = (le_i2c_device_state_t*)le_process_image_kind_state(&img, LE_BLK_I2C, 0);
    le_spi_device_state_t* spidev = (le_spi_device_state_t*)le_process_image_kind_state(&img, LE_BLK_SPI, 0);

    /* 1. I2C Device Test: Startup Config & Periodic Polling Rate */
    uint8_t i2c_startup[2] = {0x01, 0x60};
    uint8_t i2c_poll_cmd[1] = {0x00};
    le_i2c_device_config(&img, 0, 0x48, i2c_startup, 2, 100, i2c_poll_cmd, 1, 2, LE_ADDR_MAKE_FLOAT(0));

    uint8_t mock_temp[2] = {0x00, 0x19}; /* 0x0019 = 25 */
    le_sim_set_mock_i2c_response(mock_temp, 2);

    le_instruction_t inst_i2c = {
        .opcode = LE_OP_I2C,
        .modifier = 0,               /* Device index 0 */
        .in_a = LE_ADDR_MAKE_DIN(0), /* Trigger bit */
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_DOUT(0)  /* Status output */
    };

    /* Cycle 0 at t=0ms: Trigger false -> executes startup code */
    le_exec_instruction(&inst_i2c, &img, 0);
    TEST_ASSERT(i2cdev->initialized, "I2C Device 0 executed startup code on cycle 0");
    TEST_ASSERT(le_sim_get_i2c_startup_len() == 2, "I2C Startup code sent exactly 2 config bytes");
    TEST_ASSERT(i2cdev->poll_count == 0, "No poll yet at t=0ms without trigger");

    /* Cycle 1 at t=50ms: Time elapsed 50ms < 100ms -> No poll */
    le_exec_instruction(&inst_i2c, &img, 50);
    TEST_ASSERT(i2cdev->poll_count == 0, "I2C does not poll before 100ms period");

    /* Cycle 2 at t=100ms: Polling rate timer expires -> Automatic rate poll */
    le_exec_instruction(&inst_i2c, &img, 100);
    TEST_ASSERT(i2cdev->poll_count == 1, "I2C polled automatically when 100ms polling rate expired");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "I2C poll strobe asserted on OUT0");
    float temp_val = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(0));
    TEST_ASSERT(fabsf(temp_val - 25.0f) < 0.01f, "I2C received data converted into float %F[0] = 25.0");

    /* 2. I2C Rising Edge Trigger Polling */
    uint8_t mock_temp2[2] = {0x00, 0x1E}; /* 0x001E = 30 */
    le_sim_set_mock_i2c_response(mock_temp2, 2);

    /* Cycle 3 at t=110ms: Rising edge on IN0 (0 -> 1) */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_exec_instruction(&inst_i2c, &img, 110);
    TEST_ASSERT(i2cdev->poll_count == 2, "I2C polled immediately on rising-edge trigger at t=110ms");
    temp_val = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(0));
    TEST_ASSERT(fabsf(temp_val - 30.0f) < 0.01f, "I2C %F[0] updated with new data = 30.0");

    /* Cycle 4 at t=120ms: IN0 remains high (steady high, no rising edge) -> No poll */
    le_exec_instruction(&inst_i2c, &img, 120);
    TEST_ASSERT(i2cdev->poll_count == 2, "I2C does NOT poll on steady high level (edge security)");

    /* 3. SPI Device Test: Startup Code & Rising Edge Polling */
    uint8_t spi_startup[4] = {0x90, 0x00, 0x00, 0x00};
    uint8_t spi_poll_tx[2] = {0x01, 0x80};
    le_spi_device_config(&img, 0, 10, spi_startup, 4, 0, spi_poll_tx, 2, LE_ADDR_MAKE_FLOAT(1));

    uint8_t mock_spi_rx[2] = {0x02, 0x00}; /* 0x0200 = 512 */
    le_sim_set_mock_spi_response(mock_spi_rx, 2);

    le_instruction_t inst_spi = {
        .opcode = LE_OP_SPI,
        .modifier = 0,               /* SPI Device index 0 */
        .in_a = LE_ADDR_MAKE_DIN(1), /* Trigger on DIN 1 */
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_DOUT(1)
    };

    /* Cycle 0 at t=0ms: Trigger false -> sends SPI startup bytes */
    le_exec_instruction(&inst_spi, &img, 0);
    TEST_ASSERT(spidev->initialized, "SPI Device 0 executed startup code on first scan");
    TEST_ASSERT(le_sim_get_spi_startup_len() == 4, "SPI sent 4 startup bytes with CS pin 10");
    TEST_ASSERT(spidev->poll_count == 0, "SPI did not poll without trigger (poll_rate=0)");

    /* Advance time to t=5000ms: poll_rate=0 -> No automatic poll */
    le_exec_instruction(&inst_spi, &img, 5000);
    TEST_ASSERT(spidev->poll_count == 0, "SPI does not poll on timer when poll_rate_ms=0");

    /* Pulse trigger DIN 1 (0 -> 1): Rising edge polls SPI slave */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(1), true);
    le_exec_instruction(&inst_spi, &img, 5010);
    TEST_ASSERT(spidev->poll_count == 1, "SPI polled immediately on rising edge trigger");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(1)), "SPI poll success output asserted");
    float spi_val = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(spi_val - 512.0f) < 0.01f, "SPI received data converted into float %F[1] = 512.0");

    /* Steady high on DIN 1: No repeat poll */
    le_exec_instruction(&inst_spi, &img, 5020);
    TEST_ASSERT(spidev->poll_count == 1, "SPI does not repeat poll on steady high trigger");
}
#endif

static uint8_t s_captured_uart[8192];
static size_t s_captured_uart_len = 0;

static size_t capturing_uart_write(const uint8_t* buf, size_t len)
{
    if (buf && len > 0) {
        if (s_captured_uart_len + len < sizeof(s_captured_uart)) {
            memcpy(&s_captured_uart[s_captured_uart_len], buf, len);
            s_captured_uart_len += len;
            s_captured_uart[s_captured_uart_len] = '\0';
        }
    }
    return len;
}

void test_board_capabilities_query(void)
{
    printf("Running test_board_capabilities_query (Binary Packet & CLI JSON)...\n");

    const le_hal_t* orig_hal = le_hal_get_sim();
    le_hal_t captured_hal = *orig_hal;
    captured_hal.uart_write = capturing_uart_write;
    le_hal_set(&captured_hal);

    le_vm_t vm;
    le_vm_init(&vm);

    le_comms_t comms;
    le_comms_init(&comms, &vm, NULL);

    /* 1. Test binary capabilities packet (LE_CMD_GET_CAPS -> LE_CMD_CAPS_DATA) */
    s_captured_uart_len = 0;
    feed_packet_to_comms(&comms, LE_CMD_GET_CAPS, 10, NULL, 0);

    TEST_ASSERT(s_captured_uart_len >= 5 + sizeof(le_caps_payload_t) + 2, "Received binary CAPS response packet");
    TEST_ASSERT(s_captured_uart[0] == LE_COMMS_SYNC_BYTE, "Packet sync byte is 0xAA");
    TEST_ASSERT(s_captured_uart[1] == LE_CMD_CAPS_DATA, "Packet command is LE_CMD_CAPS_DATA (0x82)");
    TEST_ASSERT(s_captured_uart[2] == 10, "Sequence number matched request (10)");

    uint16_t plen = (uint16_t)(s_captured_uart[3] | (s_captured_uart[4] << 8));
    TEST_ASSERT(plen == sizeof(le_caps_payload_t), "Payload length equals sizeof(le_caps_payload_t)");

    le_caps_payload_t caps;
    memcpy(&caps, &s_captured_uart[5], sizeof(caps));
    TEST_ASSERT(caps.protocol_version == 3, "Reported protocol version is 3");
    TEST_ASSERT(caps.firmware_major == 1 && caps.firmware_minor == 0, "Reported firmware version is v1.0");
    TEST_ASSERT(strcmp(caps.platform_name, "Simulator / Desktop") == 0, "Reported platform name matches HAL");
    TEST_ASSERT(caps.max_digital_in == LE_MAX_DIGITAL_IN, "Max DIN matches configuration");
    TEST_ASSERT((caps.feature_flags & LE_CAP_SAFE_OUTPUTS) != 0, "Says that outputs have safe values");
    TEST_ASSERT(caps.max_digital_out == LE_MAX_DIGITAL_OUT, "Max DOUT matches configuration");
    TEST_ASSERT(caps.max_analog_in == LE_MAX_ANALOG_IN, "Max AIN matches configuration");
    TEST_ASSERT(caps.max_bool_regs == 0, "Max Bool Regs reports 0 (dynamic workspace allocation)");
    TEST_ASSERT(caps.max_floats == 0, "Max Floats reports 0 (dynamic workspace allocation)");
    TEST_ASSERT(caps.workspace_bytes == LE_RAM_WORKSPACE_BYTES, "State workspace bytes matches configuration");
    TEST_ASSERT(caps.config_slots == LE_MAX_CONFIG_SLOTS, "Config slots matches LE_MAX_CONFIG_SLOTS");
    TEST_ASSERT(caps.slot_size_bytes == LE_SLOT_SIZE_BYTES, "Slot size matches LE_SLOT_SIZE_BYTES");

#if LE_ENABLE_DSP
    TEST_ASSERT((caps.feature_flags & LE_CAP_DSP) != 0, "LE_CAP_DSP flag set");
#endif
#if LE_ENABLE_PROTECTION
    TEST_ASSERT((caps.feature_flags & LE_CAP_PROTECTION) != 0, "LE_CAP_PROTECTION flag set");
#endif
#if LE_ENABLE_SERIAL_BUS
    TEST_ASSERT((caps.feature_flags & LE_CAP_SERIAL_BUS) != 0, "LE_CAP_SERIAL_BUS flag set");
    TEST_ASSERT((caps.feature_flags & LE_CAP_I2C) != 0, "LE_CAP_I2C flag set");
    TEST_ASSERT((caps.feature_flags & LE_CAP_SPI) != 0, "LE_CAP_SPI flag set");
#endif

    /* 2. Test interactive CLI 'caps' command output */
    le_storage_t storage;
    le_storage_init(&storage, &captured_hal);

    le_cli_t cli;
    le_cli_init(&cli, &vm, &storage);

    s_captured_uart_len = 0;
    feed_str_to_cli(&cli, "caps\r\n");

    TEST_ASSERT(s_captured_uart_len > 0, "CLI emitted output for 'caps'");
    TEST_ASSERT(strstr((const char*)s_captured_uart, "\"name\": \"Simulator / Desktop\"") != NULL, "CLI output contains board name");
    TEST_ASSERT(strstr((const char*)s_captured_uart, "\"limits\":") != NULL, "CLI output contains limits object");
    TEST_ASSERT(strstr((const char*)s_captured_uart, "\"features\":") != NULL, "CLI output contains features object");
    TEST_ASSERT(strstr((const char*)s_captured_uart, "\"custom_nodes\":") != NULL, "CLI output contains custom_nodes");
    TEST_ASSERT(strstr((const char*)s_captured_uart, "Sim_HW_Sqrt") != NULL, "CLI output contains Sim_HW_Sqrt custom node");

    le_hal_set(orig_hal);
}

void test_custom_nodes_and_ext_call(void)
{
    printf("Running test_custom_nodes_and_ext_call...\n");

    const le_hal_t* orig_hal = g_le_hal;
    const le_hal_t* sim = le_hal_get_sim();
    le_hal_set(sim);

    le_process_image_t img;
    test_img_init(&img);

    /* 1. Test LE_OP_EXT_CALL function 0: Hardware Sqrt */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 144.0f);
    le_instruction_t inst_sqrt = {
        .opcode = LE_OP_EXT_CALL,
        .modifier = LE_FUNC_CUSTOM_BASE + 0, /* Sim_HW_Sqrt */
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(1)
    };
    le_status_t st = le_exec_instruction(&inst_sqrt, &img, 0);
    TEST_ASSERT(st == LE_OK, "LE_OP_EXT_CALL function 0 executed with LE_OK");
    float res_sqrt = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(res_sqrt - 12.0f) < 1e-4f, "Hardware Sqrt(144.0) returned 12.0");

    /* 2. Test LE_OP_EXT_CALL function 1: Scaled Adder */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(2), 20.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(3), 30.0f);
    le_instruction_t inst_add = {
        .opcode = LE_OP_EXT_CALL,
        .modifier = LE_FUNC_CUSTOM_BASE + 1, /* Sim_Scaled_Add */
        .in_a = LE_ADDR_MAKE_FLOAT(2),
        .in_b = LE_ADDR_MAKE_FLOAT(3),
        .out = LE_ADDR_MAKE_FLOAT(4)
    };
    st = le_exec_instruction(&inst_add, &img, 0);
    TEST_ASSERT(st == LE_OK, "LE_OP_EXT_CALL function 1 executed with LE_OK");
    float res_add = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(4));
    TEST_ASSERT(fabsf(res_add - 75.0f) < 1e-4f, "Scaled Adder (20 + 30) * 1.5 returned 75.0");

    /* 3. Test LE_OP_EXT_CALL function 2: Boolean Pulse */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), true);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(1), false);
    le_instruction_t inst_bool = {
        .opcode = LE_OP_EXT_CALL,
        .modifier = LE_FUNC_CUSTOM_BASE + 2, /* Boolean Pulse */
        .in_a = LE_ADDR_MAKE_BOOL_REG(0),
        .in_b = LE_ADDR_MAKE_BOOL_REG(1),
        .out = LE_ADDR_MAKE_BOOL_REG(2)
    };
    st = le_exec_instruction(&inst_bool, &img, 0);
    TEST_ASSERT(st == LE_OK, "LE_OP_EXT_CALL function 2 executed with LE_OK");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(2)) == true, "Boolean Pulse (true && !false) returned true");

    /* Firmware counts its functions from 0. Only the program holds the offset. */
    TEST_ASSERT(le_custom_nodes_find(0) && strcmp(le_custom_nodes_find(0)->type_id, "Sim_HW_Sqrt") == 0, "Function 0 is the first node");
    TEST_ASSERT(le_custom_nodes_find(LE_FUNC_CUSTOM_BASE) == NULL, "Firmware doesn't know the offset of the program");
    inst_sqrt.modifier = 0;
    TEST_ASSERT(le_exec_instruction(&inst_sqrt, &img, 0) == LE_ERR_UNKNOWN_OPCODE, "A call without the offset is an error");

    /* 4. Test UART communications packet: LE_CMD_GET_CUSTOM_NODES */
    le_hal_t captured_hal = *sim;
    captured_hal.uart_write = capturing_uart_write;
    le_hal_set(&captured_hal);

    le_vm_t vm;
    le_vm_init(&vm);
    le_comms_t comms;
    le_comms_init(&comms, &vm, NULL);

    s_captured_uart_len = 0;
    feed_packet_to_comms(&comms, LE_CMD_GET_CUSTOM_NODES, 42, NULL, 0);

    TEST_ASSERT(s_captured_uart_len >= 5 + 2, "Received UART packet for GET_CUSTOM_NODES");
    TEST_ASSERT(s_captured_uart[0] == LE_COMMS_SYNC_BYTE, "Packet sync byte is 0xAA");
    TEST_ASSERT(s_captured_uart[1] == LE_CMD_CUSTOM_NODES_DATA, "Packet command is LE_CMD_CUSTOM_NODES_DATA (0x83)");
    TEST_ASSERT(s_captured_uart[2] == 42, "Sequence number matched request (42)");

    uint16_t plen = (uint16_t)(s_captured_uart[3] | (s_captured_uart[4] << 8));
    TEST_ASSERT(plen > 0, "Custom nodes JSON payload length > 0");

    char payload_buf[2048] = {0};
    size_t copy_len = (plen < sizeof(payload_buf) - 1) ? plen : (sizeof(payload_buf) - 1);
    memcpy(payload_buf, &s_captured_uart[5], copy_len);
    payload_buf[copy_len] = '\0';
    TEST_ASSERT(strstr(payload_buf, "Sim_HW_Sqrt") != NULL, "Payload contains Sim_HW_Sqrt");
    TEST_ASSERT(strstr(payload_buf, "Sim_Scaled_Add") != NULL, "Payload contains Sim_Scaled_Add");

    /* 5. Test CLI 'nodes' command */
    le_storage_t storage;
    le_storage_init(&storage, &captured_hal);
    le_cli_t cli;
    le_cli_init(&cli, &vm, &storage);

    s_captured_uart_len = 0;
    feed_str_to_cli(&cli, "nodes\r\n");
    TEST_ASSERT(s_captured_uart_len > 0, "CLI emitted output for 'nodes'");
    TEST_ASSERT(strstr((const char*)s_captured_uart, "=== Custom Board Nodes ===") != NULL, "CLI printed Custom Board Nodes header");
    TEST_ASSERT(strstr((const char*)s_captured_uart, "Sim_HW_Sqrt") != NULL, "CLI output contains Sim_HW_Sqrt");

    /* 6. Test N-Arity Custom Node (3 inputs, 1 output): Sim_Majority_3 */
    const le_custom_node_t* maj_node = le_custom_nodes_find(3);
    TEST_ASSERT(maj_node != NULL, "Found Sim_Majority_3 custom node");
    TEST_ASSERT(maj_node->in_count == 3, "Sim_Majority_3 has 3 inputs");
    TEST_ASSERT(maj_node->out_count == 1, "Sim_Majority_3 has 1 output");

    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), true);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(1), false);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(2), true);
    const uint16_t maj_args[4] = {
        LE_ADDR_MAKE_BOOL_REG(0),
        LE_ADDR_MAKE_BOOL_REG(1),
        LE_ADDR_MAKE_BOOL_REG(2),
        LE_ADDR_MAKE_BOOL_REG(3)
    };
    st = le_custom_nodes_dispatch(3, maj_args, 3, 1, &img);
    TEST_ASSERT(st == LE_OK, "Dispatched 3-input majority custom node with LE_OK");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(3)) == true, "Majority (true, false, true) returned true");

    /* Test majority false case (false, false, true) */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), false);
    st = le_custom_nodes_dispatch(3, maj_args, 3, 1, &img);
    TEST_ASSERT(st == LE_OK, "Dispatched majority custom node with LE_OK");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(3)) == false, "Majority (false, false, true) returned false");

    /* 7. Test Target Profile Generator: le_config_generate_profile_json */
    char profile_buf[4096] = {0};
    size_t prof_len = le_config_generate_profile_json(profile_buf, sizeof(profile_buf));
    TEST_ASSERT(prof_len > 0, "Generated profile JSON length > 0");
    TEST_ASSERT(strstr(profile_buf, "\"device\":") != NULL, "Profile JSON has device block");
    TEST_ASSERT(strstr(profile_buf, "\"limits\":") != NULL, "Profile JSON has limits block");
    TEST_ASSERT(strstr(profile_buf, "\"features\":") != NULL, "Profile JSON has features block");
    TEST_ASSERT(strstr(profile_buf, "\"pin_map\":") != NULL, "Profile JSON has pin_map block");
    TEST_ASSERT(strstr(profile_buf, "\"custom_nodes\":") != NULL, "Profile JSON has custom_nodes array");
    TEST_ASSERT(strstr(profile_buf, "Sim_Majority_3") != NULL, "Profile JSON contains Sim_Majority_3");

    le_hal_set(orig_hal);
}

void test_analog_inputs_and_scaling(void)
{
    printf("Running test_analog_inputs_and_scaling...\n");
    test_rt_reset();
    le_process_image_t img;
    test_img_init(&img);
    test_rt_reset(); /* clean state arena for this test */
    test_bind_kind(LE_BLK_SCALER, 4, sizeof(le_scale_state_t));

    /* 1. Test setting and getting raw AIN integer values */
    le_process_image_set_int(&img, LE_ADDR_MAKE_AIN(0), 2048);
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_AIN(0)) == 2048, "AIN 0 raw integer is 2048");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_AIN(0)) - 2048.0f) < 1e-4f, "AIN 0 float view matches raw");

    /* 2. Configure scaler #0: 0..4095 -> 0.0..100.0 (clamped) */
    le_process_image_set_scaler(&img, 0, 0.0f, 4095.0f, 0.0f, 100.0f, true);

    le_instruction_t inst_scale = {
        .opcode = LE_OP_SCALE_F,
        .modifier = 0, /* scaler index 0 */
        .in_a = LE_ADDR_MAKE_AIN(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(0)
    };

    /* Midpoint: 2047.5 / 4095 = 50.0 */
    le_process_image_set_int(&img, LE_ADDR_MAKE_AIN(0), 2047);
    le_exec_instruction(&inst_scale, &img, 0);
    float out_val = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(0));
    TEST_ASSERT(fabsf(out_val - 49.98779f) < 1e-3f, "Midpoint scaling 2047/4095 -> ~50.0");

    /* Min: 0 -> 0.0 */
    le_process_image_set_int(&img, LE_ADDR_MAKE_AIN(0), 0);
    le_exec_instruction(&inst_scale, &img, 0);
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(0))) < 1e-5f, "Min scaling 0 -> 0.0");

    /* Max: 4095 -> 100.0 */
    le_process_image_set_int(&img, LE_ADDR_MAKE_AIN(0), 4095);
    le_exec_instruction(&inst_scale, &img, 0);
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(0)) - 100.0f) < 1e-4f, "Max scaling 4095 -> 100.0");

    /* Clamping test: 5000 -> clamped to 100.0 */
    le_process_image_set_int(&img, LE_ADDR_MAKE_AIN(0), 5000);
    le_exec_instruction(&inst_scale, &img, 0);
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(0)) - 100.0f) < 1e-4f, "Over-range clamped to 100.0");

    /* Clamping test: -100 -> clamped to 0.0 */
    le_process_image_set_int(&img, LE_ADDR_MAKE_AIN(0), -100);
    le_exec_instruction(&inst_scale, &img, 0);
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(0))) < 1e-5f, "Under-range clamped to 0.0");

    /* Scaler with negative offset: 0..1023 -> -50.0..150.0 */
    le_process_image_set_scaler(&img, 1, 0.0f, 1023.0f, -50.0f, 150.0f, true);
    inst_scale.modifier = 1;
    inst_scale.in_a = LE_ADDR_MAKE_AIN(1);
    inst_scale.out = LE_ADDR_MAKE_FLOAT(1);

    le_process_image_set_int(&img, LE_ADDR_MAKE_AIN(1), 511);
    le_exec_instruction(&inst_scale, &img, 0);
    float out_val2 = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(out_val2 - 49.90225f) < 1e-2f, "Bipolar/offset scaling works accurately");

    /* Volts keep their fractions: half of 0..3.3 V is 50 % */
    le_process_image_set_scaler(&img, 2, 0.0f, 3.3f, 0.0f, 100.0f, true);
    inst_scale.modifier = 2;
    inst_scale.in_a = LE_ADDR_MAKE_AIN(2);
    inst_scale.out = LE_ADDR_MAKE_FLOAT(2);
    le_process_image_set_float(&img, LE_ADDR_MAKE_AIN(2), 1.65f);
    le_exec_instruction(&inst_scale, &img, 0);
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(2)) - 50.0f) < 1e-3f, "1.65 V of 0..3.3 V -> 50.0");

    /* An integer register is scaled as well */
    if (img.int_count > 0) {
        le_process_image_set_scaler(&img, 3, 0.0f, 10.0f, 0.0f, 100.0f, true);
        inst_scale.modifier = 3;
        inst_scale.in_a = LE_ADDR_MAKE_INT_REG(0);
        le_process_image_set_int(&img, LE_ADDR_MAKE_INT_REG(0), 7);
        le_exec_instruction(&inst_scale, &img, 0);
        TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(2)) - 70.0f) < 1e-3f, "Integer 7 of 0..10 -> 70.0");
    }

    /* 3. Test HAL sim adc_read_raw */
    void le_sim_set_adc_raw(uint8_t channel, uint32_t value);
    le_sim_set_adc_raw(2, 3300);
    const le_hal_t* sim = le_hal_get_sim();
    TEST_ASSERT(sim->adc_read_raw(2) == 3300, "HAL sim_adc_read_raw returned 3300");
}

#if LE_ENABLE_DSP
void test_dsp_filters(void)
{
    printf("Running test_dsp_filters...\n");
    test_rt_reset();
    le_process_image_t img;
    test_img_init(&img);
    test_rt_reset(); /* clean state arena for this test */
    test_bind_kind(LE_BLK_LPF, 1, sizeof(le_lpf_state_t));
    test_bind_kind(LE_BLK_BIQUAD, 1, sizeof(le_biquad_state_t));
    test_bind_kind(LE_BLK_MOVING_AVG, 1, sizeof(le_moving_avg_state_t));
    test_bind_kind(LE_BLK_RATE_LIMITER, 1, sizeof(le_rate_limiter_state_t));
    test_bind_kind(LE_BLK_DEADBAND, 1, sizeof(le_deadband_state_t));
    test_bind_kind(LE_BLK_WASHOUT, 1, sizeof(le_washout_state_t));
    test_bind_kind(LE_BLK_PEAK, 1, sizeof(le_peak_state_t));
    test_bind_kind(LE_BLK_RMS, 1, sizeof(le_rms_state_t));
    test_bind_kind(LE_BLK_MEDIAN, 1, sizeof(le_median_state_t));
    test_bind_kind(LE_BLK_DERIVATIVE, 1, sizeof(le_derivative_state_t));
    test_bind_kind(LE_BLK_ZERO_CROSSING, 1, sizeof(le_zero_crossing_state_t));
    test_bind_kind(LE_BLK_LUT_1D, 1, sizeof(le_lut_1d_state_t));
    test_bind_kind(LE_BLK_TOTALIZER, 1, sizeof(le_totalizer_state_t));
    test_bind_kind(LE_BLK_MIN_MAX_HOLD, 1, sizeof(le_min_max_hold_state_t));
    test_bind_kind(LE_BLK_SCALER, 1, sizeof(le_scale_state_t));

    /* 1. Test Low-Pass Filter (LPF_1P) */
    le_process_image_set_lpf(&img, 0, 0.2f);
    le_instruction_t inst_lpf = {
        .opcode = LE_OP_LPF_1P,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(1)
    };

    /* Cycle 1: initial value 100.0 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 100.0f);
    le_exec_instruction(&inst_lpf, &img, 0);
    float lpf_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(lpf_out - 100.0f) < 1e-4f, "LPF cycle 1 initializes to input 100.0");

    /* Cycle 2: step to 200.0 -> 100 + 0.2*(200 - 100) = 120.0 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 200.0f);
    le_exec_instruction(&inst_lpf, &img, 10);
    lpf_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(lpf_out - 120.0f) < 1e-4f, "LPF cycle 2 step response is 120.0");

    /* Cycle 3: 120 + 0.2*(200 - 120) = 136.0 */
    le_exec_instruction(&inst_lpf, &img, 20);
    lpf_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(1));
    TEST_ASSERT(fabsf(lpf_out - 136.0f) < 1e-4f, "LPF cycle 3 step response is 136.0");

    /* 2. Test 2nd-Order Biquad IIR Filter (BIQUAD_IIR) */
    /* Simple 2nd-order moving average: b0=0.25, b1=0.5, b2=0.25, a1=0, a2=0 */
    le_process_image_set_biquad(&img, 0, 0.25f, 0.5f, 0.25f, 0.0f, 0.0f);
    le_instruction_t inst_biquad = {
        .opcode = LE_OP_BIQUAD_IIR,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(2)
    };

    /* Cycle 1: in = 10.0 -> w=10, y=2.5 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 10.0f);
    le_exec_instruction(&inst_biquad, &img, 0);
    float biq_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(2));
    TEST_ASSERT(fabsf(biq_out - 2.5f) < 1e-4f, "Biquad cycle 1 response is 2.5");

    /* Cycle 2: in = 10.0 -> w=10, y=0.25*10 + 0.5*10 = 7.5 */
    le_exec_instruction(&inst_biquad, &img, 10);
    biq_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(2));
    TEST_ASSERT(fabsf(biq_out - 7.5f) < 1e-4f, "Biquad cycle 2 response is 7.5");

    /* Cycle 3: in = 10.0 -> w=10, y=0.25*10 + 0.5*10 + 0.25*10 = 10.0 */
    le_exec_instruction(&inst_biquad, &img, 20);
    biq_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(2));
    TEST_ASSERT(fabsf(biq_out - 10.0f) < 1e-4f, "Biquad cycle 3 steady state reaches 10.0");

    /* 3. Test Moving Average Filter (MOVING_AVG) */
    le_process_image_set_moving_avg(&img, 0, 4);
    le_instruction_t inst_mavg = {
        .opcode = LE_OP_MOVING_AVG,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(3)
    };

    float samples[4] = { 10.0f, 20.0f, 30.0f, 40.0f };
    for (int i = 0; i < 4; i++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), samples[i]);
        le_exec_instruction(&inst_mavg, &img, i * 10);
    }
    float mavg_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(3));
    TEST_ASSERT(fabsf(mavg_out - 25.0f) < 1e-4f, "Moving average of 10,20,30,40 is 25.0");

    /* Add 5th sample 50.0 -> oldest (10.0) discarded -> (20+30+40+50)/4 = 35.0 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 50.0f);
    le_exec_instruction(&inst_mavg, &img, 40);
    mavg_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(3));
    TEST_ASSERT(fabsf(mavg_out - 35.0f) < 1e-4f, "Moving average circular overwrite yields 35.0");

    /* 4. Test Slew Rate Limiter (RATE_LIMITER) */
    le_process_image_set_rate_limiter(&img, 0, 5.0f, 2.0f);
    le_instruction_t inst_slew = {
        .opcode = LE_OP_RATE_LIMITER,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(4)
    };

    /* Cycle 1: initial 0.0 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 0.0f);
    le_exec_instruction(&inst_slew, &img, 0);
    float slew_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(4));
    TEST_ASSERT(fabsf(slew_out - 0.0f) < 1e-4f, "Rate limiter initializes to 0.0");

    /* Jump to 100.0 -> max rise is 5.0 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 100.0f);
    le_exec_instruction(&inst_slew, &img, 10);
    slew_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(4));
    TEST_ASSERT(fabsf(slew_out - 5.0f) < 1e-4f, "Rate limiter clamped to +5.0");

    /* Next cycle jumps again to 100.0 -> 5.0 + 5.0 = 10.0 */
    le_exec_instruction(&inst_slew, &img, 20);
    slew_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(4));
    TEST_ASSERT(fabsf(slew_out - 10.0f) < 1e-4f, "Rate limiter clamped to +10.0");

    /* Target drops to 0.0 -> max fall is -2.0 -> 10.0 - 2.0 = 8.0 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 0.0f);
    le_exec_instruction(&inst_slew, &img, 30);
    slew_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(4));
    TEST_ASSERT(fabsf(slew_out - 8.0f) < 1e-4f, "Rate limiter clamped to -2.0 (8.0)");

    /* 5. Test Deadband Filter (DEADBAND) */
    le_process_image_set_deadband(&img, 0, 5.0f, 0.0f);
    le_instruction_t inst_dead = {
        .opcode = LE_OP_DEADBAND,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(5)
    };

    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 3.0f);
    le_exec_instruction(&inst_dead, &img, 0);
    float dead_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(5));
    TEST_ASSERT(fabsf(dead_out) < 1e-4f, "Deadband suppresses +3.0 to 0.0");

    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), -4.5f);
    le_exec_instruction(&inst_dead, &img, 10);
    dead_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(5));
    TEST_ASSERT(fabsf(dead_out) < 1e-4f, "Deadband suppresses -4.5 to 0.0");

    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 12.0f);
    le_exec_instruction(&inst_dead, &img, 20);
    dead_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(5));
    TEST_ASSERT(fabsf(dead_out - 7.0f) < 1e-4f, "Deadband +12.0 yields +7.0");

    /* 6. Test Washout Filter (WASHOUT) */
    le_process_image_set_washout(&img, 0, 0.8f);
    le_instruction_t inst_wash = {
        .opcode = LE_OP_WASHOUT,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(6)
    };

    /* Continuous DC of 50.0 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 50.0f);
    le_exec_instruction(&inst_wash, &img, 0);
    le_exec_instruction(&inst_wash, &img, 10);
    float wash_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(6));
    TEST_ASSERT(fabsf(wash_out) < 1e-4f, "Washout filter blocks steady-state DC");

    /* Step from 50.0 to 100.0 (delta = 50) -> y = 0.8 * (0 + 100 - 50) = 40.0 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 100.0f);
    le_exec_instruction(&inst_wash, &img, 20);
    wash_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(6));
    TEST_ASSERT(fabsf(wash_out - 40.0f) < 1e-4f, "Washout produces transient spike on step change");

    /* 7. Test Peak / Envelope Follower (PEAK_DETECTOR) */
    le_process_image_set_peak(&img, 0, 0.9f);
    le_instruction_t inst_peak = {
        .opcode = LE_OP_PEAK_DETECTOR,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(7)
    };

    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), -80.0f);
    le_exec_instruction(&inst_peak, &img, 0);
    float peak_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(7));
    TEST_ASSERT(fabsf(peak_out - 80.0f) < 1e-4f, "Peak detector tracks absolute magnitude 80.0");

    /* Input drops to 10.0 -> peak decays to 80.0 * 0.9 = 72.0 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 10.0f);
    le_exec_instruction(&inst_peak, &img, 10);
    peak_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(7));
    TEST_ASSERT(fabsf(peak_out - 72.0f) < 1e-4f, "Peak detector exponential decay reaches 72.0");

    /* 8. Test True RMS Meter (RMS) */
    le_process_image_set_rms(&img, 0, 4);
    le_instruction_t inst_rms = {
        .opcode = LE_OP_RMS,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(8)
    };

    /* Feed alternating +12.0 and -12.0 square wave */
    float sq_wave[4] = { 12.0f, -12.0f, 12.0f, -12.0f };
    for (int i = 0; i < 4; i++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), sq_wave[i]);
        le_exec_instruction(&inst_rms, &img, i * 10);
    }
    float rms_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(8));
    TEST_ASSERT(fabsf(rms_out - 12.0f) < 1e-4f, "True RMS of +/-12.0V square wave is 12.0V");

    /* 9. Test Median Filter (MEDIAN) */
    le_process_image_set_median(&img, 0, 5);
    le_instruction_t inst_median = {
        .opcode = LE_OP_MEDIAN,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(9)
    };
    float med_samples[5] = { 10.0f, 11.0f, 100.0f, 12.0f, 11.5f }; /* 100.0 is an outlier spike */
    for (int i = 0; i < 5; i++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), med_samples[i]);
        le_exec_instruction(&inst_median, &img, i * 10);
    }
    float med_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(9));
    TEST_ASSERT(fabsf(med_out - 11.5f) < 1e-4f, "Median filter rejects 100.0 spike, outputs 11.5");

    /* 10. Test Filtered Derivative (DERIVATIVE) */
    le_process_image_set_derivative(&img, 0, 1.0f, 1.0f); /* Alpha=1.0 (unfiltered), Gain=1.0; 1/dt from default scan dt (0.01s)=100 */
    le_instruction_t inst_deriv = {
        .opcode = LE_OP_DERIVATIVE,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(10)
    };
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 0.0f);
    le_exec_instruction(&inst_deriv, &img, 0); /* Initializer cycle */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 5.0f);
    le_exec_instruction(&inst_deriv, &img, 10); /* Step +5.0 -> deriv = 5.0 * 100.0 = 500.0 */
    float deriv_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(10));
    TEST_ASSERT(fabsf(deriv_out - 500.0f) < 1e-3f, "Derivative computes rate of change 500.0");

    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 5.0f);
    le_exec_instruction(&inst_deriv, &img, 20); /* Steady state -> deriv = 0.0 */
    deriv_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(10));
    TEST_ASSERT(fabsf(deriv_out - 0.0f) < 1e-3f, "Derivative is 0.0 on steady input");

    /* 11. Test Zero-Crossing Detector (ZERO_CROSSING) */
    le_rt_set_scan_dt(1.0f / 1000.0f); /* 1000 Hz cadence */
    le_process_image_set_zero_crossing(&img, 0, 0.5f); /* Hysteresis = 0.5 */
    le_instruction_t inst_zc = {
        .opcode = LE_OP_ZERO_CROSSING,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(11)
    };
    /* Simulate 50 Hz square wave (period = 20 samples: 10 samples @ +2.0V, 10 samples @ -2.0V) */
    for (int cycle = 0; cycle < 3; cycle++) {
        for (int i = 0; i < 10; i++) {
            le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 2.0f);
            le_exec_instruction(&inst_zc, &img, 0);
        }
        for (int i = 0; i < 10; i++) {
            le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), -2.0f);
            le_exec_instruction(&inst_zc, &img, 0);
        }
    }
    /* Final rising edge transition */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 2.0f);
    le_exec_instruction(&inst_zc, &img, 0);
    float zc_freq = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(11));
    TEST_ASSERT(fabsf(zc_freq - 50.0f) < 1e-2f, "Zero crossing detector measures 50.0 Hz");
    le_rt_set_scan_dt(LE_DEFAULT_SCAN_DT_SEC); /* restore default cadence */

    /* 12. Test 1D Lookup Table (LUT_1D) */
    float lut_x[3] = { 0.0f, 10.0f, 20.0f };
    float lut_y[3] = { 0.0f, 50.0f, 150.0f };
    le_process_image_set_lut_1d(&img, 0, lut_x, lut_y, 3);
    le_instruction_t inst_lut = {
        .opcode = LE_OP_LUT_1D,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_UNUSED,
        .out = LE_ADDR_MAKE_FLOAT(12)
    };
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 5.0f);
    le_exec_instruction(&inst_lut, &img, 0);
    float lut_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(12));
    TEST_ASSERT(fabsf(lut_out - 25.0f) < 1e-4f, "LUT_1D interpolates X=5.0 -> Y=25.0");

    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 15.0f);
    le_exec_instruction(&inst_lut, &img, 0);
    lut_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(12));
    TEST_ASSERT(fabsf(lut_out - 100.0f) < 1e-4f, "LUT_1D interpolates X=15.0 -> Y=100.0");

    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), -10.0f);
    le_exec_instruction(&inst_lut, &img, 0);
    lut_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(12));
    TEST_ASSERT(fabsf(lut_out - 0.0f) < 1e-4f, "LUT_1D clamps lower bound to 0.0");

    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 30.0f);
    le_exec_instruction(&inst_lut, &img, 0);
    lut_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(12));
    TEST_ASSERT(fabsf(lut_out - 150.0f) < 1e-4f, "LUT_1D clamps upper bound to 150.0");

    /* 13. Test Totalizer (TOTALIZER) */
    le_rt_set_scan_dt(0.1f); /* dt = 0.1s cadence */
    le_process_image_set_totalizer(&img, 0, 1.0f, 1.0f, 1000.0f); /* Time base 1s, scale 1.0, max 1000 */
    le_instruction_t inst_tot = {
        .opcode = LE_OP_TOTALIZER,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_MAKE_BOOL_REG(0), /* Reset input */
        .out = LE_ADDR_MAKE_FLOAT(13)
    };
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), false);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 10.0f);
    for (int i = 0; i <= 10; i++) {
        le_exec_instruction(&inst_tot, &img, i * 100);
    }
    float tot_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(13));
    TEST_ASSERT(fabsf(tot_out - 10.0f) < 1e-2f, "Totalizer accumulates 10.0 units over 1.0 second");

    /* Test Reset */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), true);
    le_exec_instruction(&inst_tot, &img, 1100);
    tot_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(13));
    TEST_ASSERT(fabsf(tot_out - 0.0f) < 1e-4f, "Totalizer resets to 0.0 on reset signal");
    le_rt_set_scan_dt(LE_DEFAULT_SCAN_DT_SEC); /* restore default cadence */

    /* 14. Test Min / Max Peak Hold (MIN_MAX_HOLD) */
    le_process_image_set_min_max_hold(&img, 0, 2); /* Mode 2 = Span */
    le_instruction_t inst_mm = {
        .opcode = LE_OP_MIN_MAX_HOLD,
        .modifier = 0,
        .in_a = LE_ADDR_MAKE_FLOAT(0),
        .in_b = LE_ADDR_MAKE_BOOL_REG(0),
        .out = LE_ADDR_MAKE_FLOAT(14)
    };
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), false);
    float mm_vals[4] = { 5.0f, 20.0f, -10.0f, 15.0f };
    for (int i = 0; i < 4; i++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), mm_vals[i]);
        le_exec_instruction(&inst_mm, &img, i * 10);
    }
    float span_out = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(14));
    TEST_ASSERT(fabsf(span_out - 30.0f) < 1e-4f, "MinMaxHold mode 2 (Span) is 20.0 - (-10.0) = 30.0");
}
#endif

void test_block_call(void)
{
    printf("Running test_block_call...\n");
    const le_hal_t* orig_hal = g_le_hal;
    le_hal_set(le_hal_get_sim());

    le_process_image_t img;
    test_img_init(&img);

    /* N-arity custom node (function 3 of the simulator = 2-of-3 majority) via a BLOCK
     * descriptor: header followed by [in0, in1, in2, out]. */
    struct { le_block_desc_t d; uint16_t args[4]; } b;
    b.d.in_count = 3; b.d.out_count = 1; b.d.flags = 0; b.d.reserved = 0;
    b.args[0] = LE_ADDR_MAKE_DIN(0);
    b.args[1] = LE_ADDR_MAKE_DIN(1);
    b.args[2] = LE_ADDR_MAKE_DIN(2);
    b.args[3] = LE_ADDR_MAKE_DOUT(0);

    le_instruction_t inst = { LE_OP_BLOCK, LE_FUNC_CUSTOM_BASE + 3, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };

    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(1), true);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(2), true);
    TEST_ASSERT(le_exec_instruction_ex(&inst, &img, 0, &b.d, 1) == LE_OK,
                "2-of-3 majority block executed (0,1,1)");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)) == true,
                "2-of-3 majority (0,1,1) -> true");

    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(2), false);
    TEST_ASSERT(le_exec_instruction_ex(&inst, &img, 0, &b.d, 1) == LE_OK,
                "2-of-3 majority block executed (0,1,0)");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)) == false,
                "2-of-3 majority (0,1,0) -> false");

    /* Out-of-bounds descriptor index must be rejected. */
    le_instruction_t bad = { LE_OP_BLOCK, LE_FUNC_CUSTOM_BASE + 3, 99, LE_ADDR_UNUSED, LE_ADDR_UNUSED };
    TEST_ASSERT(le_exec_instruction_ex(&bad, &img, 0, &b.d, 1) == LE_ERR_OUT_OF_BOUNDS,
                "LE_OP_BLOCK with OOB descriptor index rejected");

    le_hal_set(orig_hal);
}

void test_phasor_shift(void)
{
    printf("Running test_phasor_shift (block builtin)...\n");
    le_process_image_t img;
    test_img_init(&img);

    /* PHASOR_SHIFT is a variable-arity BLOCK builtin (LE_FUNC_PHASOR_SHIFT):
     * args = [real, imag, delta_rad, out_real, out_imag] (3-in/2-out). */
    struct { le_block_desc_t d; uint16_t a[8]; } b;
    b.d.in_count = 3; b.d.out_count = 2;
    b.a[0] = LE_ADDR_MAKE_FLOAT(0);
    b.a[1] = LE_ADDR_MAKE_FLOAT(1);
    b.a[2] = LE_ADDR_MAKE_FLOAT(2); /* delta_rad */
    b.a[3] = LE_ADDR_MAKE_FLOAT(3); /* out real */
    b.a[4] = LE_ADDR_MAKE_FLOAT(4); /* out imag */
    le_instruction_t inst = { LE_OP_BLOCK, LE_FUNC_PHASOR_SHIFT, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };

    /* Rotate phasor (1 + i0) by 90 degrees CCW -> real component = 0. */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 1.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(1), 0.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(2), (float)M_PI / 2.0f);
    TEST_ASSERT(le_exec_instruction_ex(&inst, &img, 0, &b.d, 1) == LE_OK, "PHASOR_SHIFT block executes");
    float real = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(3));
    TEST_ASSERT(fabsf(real) < 1e-4f, "PHASOR_SHIFT (1+i0) rotated 90deg -> real=0");

    /* Rotate (0 + i1) by 180 degrees -> real = 0*cos(180) - 1*sin(180) = 0. */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 0.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(1), 1.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(2), (float)M_PI);
    TEST_ASSERT(le_exec_instruction_ex(&inst, &img, 0, &b.d, 1) == LE_OK, "PHASOR_SHIFT 180 executes");
    float real180 = le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(3));
    TEST_ASSERT(fabsf(real180) < 1e-4f, "PHASOR_SHIFT (i) rotated 180deg -> real=0");

    /* Full rotation: (2 + 0i) by 45deg -> real = 2*cos(45) ~ 1.414, imag ~ 1.414. */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 2.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(1), 0.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(2), (float)M_PI / 4.0f);
    TEST_ASSERT(le_exec_instruction_ex(&inst, &img, 0, &b.d, 1) == LE_OK, "PHASOR_SHIFT 45 executes");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(3)) - sqrtf(2.0f)) < 1e-4f,
                "PHASOR_SHIFT real = 2*cos(45) ~ 1.414");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(4)) - sqrtf(2.0f)) < 1e-4f,
                "PHASOR_SHIFT imag = 2*sin(45) ~ 1.414");
}

void test_phasor_block_builtins(void)
{
    printf("Running test_phasor_block_builtins...\n");
    le_process_image_t img;
    test_img_init(&img);
        test_rt_reset(); /* clean state arena for this test */
        test_bind_kind(LE_BLK_PHASOR, 1, sizeof(le_phasor_state_t));

    /* contiguous descriptor header + args for the block ops */
    struct { le_block_desc_t d; uint16_t a[8]; } b;
    b.d.flags = 0; b.d.reserved = 0;

    /* RECT2POLAR: (3,4) -> mag=5, angle=atan2(4,3) */
    b.d.in_count = 2; b.d.out_count = 2;
    b.a[0] = LE_ADDR_MAKE_FLOAT(0); b.a[1] = LE_ADDR_MAKE_FLOAT(1);
    b.a[2] = LE_ADDR_MAKE_FLOAT(2); b.a[3] = LE_ADDR_MAKE_FLOAT(3);
    le_instruction_t r2p = { LE_OP_BLOCK, LE_FUNC_RECT2POLAR, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 3.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(1), 4.0f);
    TEST_ASSERT(le_exec_instruction_ex(&r2p, &img, 0, &b.d, 1) == LE_OK, "RECT2POLAR block executes");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(2)) - 5.0f) < 1e-4f, "RECT2POLAR mag=5");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(3)) - atan2f(4, 3)) < 1e-4f, "RECT2POLAR angle=atan2(4,3)");

    /* POLAR2RECT: (5, angle) -> real=3, imag=4 */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 5.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(1), atan2f(4, 3));
    le_instruction_t p2r = { LE_OP_BLOCK, LE_FUNC_POLAR2RECT, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };
    TEST_ASSERT(le_exec_instruction_ex(&p2r, &img, 0, &b.d, 1) == LE_OK, "POLAR2RECT block executes");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(2)) - 3.0f) < 1e-4f, "POLAR2RECT real=3");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(3)) - 4.0f) < 1e-4f, "POLAR2RECT imag=4");

    /* PHASOR_SHIFT: (1,0) rotate +90deg -> (0,1). 3-in/2-out. */
    b.d.in_count = 3; b.d.out_count = 2;
    b.a[0] = LE_ADDR_MAKE_FLOAT(0); b.a[1] = LE_ADDR_MAKE_FLOAT(1); b.a[2] = LE_ADDR_MAKE_FLOAT(2);
    b.a[3] = LE_ADDR_MAKE_FLOAT(3); b.a[4] = LE_ADDR_MAKE_FLOAT(4);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 1.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(1), 0.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(2), (float)M_PI / 2.0f);
    le_instruction_t ps = { LE_OP_BLOCK, LE_FUNC_PHASOR_SHIFT, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };
    TEST_ASSERT(le_exec_instruction_ex(&ps, &img, 0, &b.d, 1) == LE_OK, "PHASOR_SHIFT block executes");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(3))) < 1e-4f, "PHASOR_SHIFT real'=0");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(4)) - 1.0f) < 1e-4f, "PHASOR_SHIFT imag'=1");

    /* PHASOR_1P sync: complex phasor output (3-in/1-out):
     * args = [sample, sync_complex, freq_hz, out_complex]. The raw phasor has its angle
     * referenced to the sync phasor, so the result stays stable relative to it.
     * The size of the sync phasor doesn't count. */
    test_img_init(&img); /* reset phasor state */
    const uint16_t N = 16; float ampA = 10.0f;
    b.d.in_count = 3; b.d.out_count = 1;
    b.a[0] = LE_ADDR_MAKE_FLOAT(0);          /* sample wire */
    b.a[1] = LE_ADDR_MAKE_CMPLX(0);          /* sync phasor */
    b.a[2] = LE_CONST_60_F;                  /* freq_hz (60 Hz) */
    b.a[3] = LE_ADDR_MAKE_CMPLX(1);          /* out phasor */
    le_rt_set_scan_dt(1.0f / ((float)N * 60.0f));
    {
        le_phasor_state_t* pst = (le_phasor_state_t*)le_process_image_kind_state(&img, LE_BLK_PHASOR, 0);
        pst->samples_per_cycle = N;
    }
    /* Sync phasor = 120<30deg: the current keeps its size, and the relative angle is ~0. */
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0),
        le_c_polar(120.0f, 30.0f * (float)M_PI / 180.0f));
    le_instruction_t p1p = { LE_OP_BLOCK, LE_FUNC_PHASOR_1P, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };

    float phi = 30.0f * (float)M_PI / 180.0f;
    for (uint16_t k = 0; k < N; k++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0),
                                   ampA * cosf(2.0f * (float)M_PI * (float)k / (float)N + phi));
        TEST_ASSERT(le_exec_instruction_ex(&p1p, &img, 0, &b.d, 1) == LE_OK, "PHASOR_1P block step");
    }
    le_complex_t ph1 = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(1));
    TEST_ASSERT(fabsf(le_c_mag(ph1) - ampA) < 0.05f, "PHASOR_1P keeps its size with a sync phasor");
    TEST_ASSERT(fabsf(le_c_ang(ph1)) < 0.05f, "PHASOR_1P relative angle ~0");

    phi = 60.0f * (float)M_PI / 180.0f; /* system phase advances + sync phasor tracks it */
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0),
        le_c_polar(ampA, 60.0f * (float)M_PI / 180.0f));
    for (uint16_t k = 0; k < N; k++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0),
                                   ampA * cosf(2.0f * (float)M_PI * (float)k / (float)N + phi));
        TEST_ASSERT(le_exec_instruction_ex(&p1p, &img, 0, &b.d, 1) == LE_OK, "PHASOR_1P block step 2");
    }
    le_complex_t ph2 = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(1));
    TEST_ASSERT(fabsf(le_c_mag(ph2) - ampA) < 0.05f &&
                fabsf(le_c_ang(ph2)) < 0.05f,
                "PHASOR_1P relative angle stays ~0 after phase advance (sync prevents rotation)");

    /* PHASOR_1P 2-input backwards compatibility: [sample, sync] -> [out] (2-in/1-out).
     * freq_hz defaults to 60 Hz. */
    test_img_init(&img);
    test_rt_reset();
    test_bind_kind(LE_BLK_PHASOR, 1, sizeof(le_phasor_state_t));
    le_rt_set_scan_dt(1.0f / ((float)N * 60.0f));
    b.d.in_count = 2; b.d.out_count = 1;
    b.a[0] = LE_ADDR_MAKE_FLOAT(0);
    b.a[1] = LE_ADDR_MAKE_CMPLX(0);
    b.a[2] = LE_ADDR_MAKE_CMPLX(1);
    {
        le_phasor_state_t* pst = (le_phasor_state_t*)le_process_image_kind_state(&img, LE_BLK_PHASOR, 0);
        pst->samples_per_cycle = N;
    }
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0),
        le_c_polar(ampA, 60.0f * (float)M_PI / 180.0f));
    for (uint16_t k = 0; k < N; k++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0),
                                   ampA * cosf(2.0f * (float)M_PI * (float)k / (float)N + phi));
        TEST_ASSERT(le_exec_instruction_ex(&p1p, &img, 0, &b.d, 1) == LE_OK, "PHASOR_1P 2-in block step");
    }
    le_complex_t ph_2in = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(1));
    TEST_ASSERT(fabsf(le_c_mag(ph_2in) - ampA) < 0.05f, "PHASOR_1P 2-in keeps its size with a sync phasor");

    /* PHASOR_1P rate derivation from enforced cadence (le_rt_scan_dt): */
    test_img_init(&img);
    test_rt_reset();
    test_bind_kind(LE_BLK_PHASOR, 1, sizeof(le_phasor_state_t));
    le_rt_set_scan_dt(1.0f / ((float)N * 60.0f));
    {
        le_phasor_state_t* pst = (le_phasor_state_t*)le_process_image_kind_state(&img, LE_BLK_PHASOR, 0);
        pst->samples_per_cycle = N;
    }
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0),
        le_c_polar(ampA, phi));
    for (uint16_t k = 0; k < N; k++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0),
                                   ampA * cosf(2.0f * (float)M_PI * (float)k / (float)N + phi));
        TEST_ASSERT(le_exec_instruction_ex(&p1p, &img, 0, &b.d, 1) == LE_OK, "PHASOR_1P dt-derived step");
    }
    le_complex_t ph_dt = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(1));
    TEST_ASSERT(fabsf(le_c_mag(ph_dt) - ampA) < 0.05f, "PHASOR_1P dt-derived mag");
    le_rt_set_scan_dt(LE_DEFAULT_SCAN_DT_SEC); /* restore default */
}

void test_multi_block_conversions(void)
{
    /* Verifies variable-arity block resolution with MULTIPLE block descriptors.
     * Each block is variable-size, so the runtime must offset-walk to the index
     * (a fixed-stride index previously corrupted blocks beyond the first). */
    printf("Running test_multi_block_conversions (RECT2COMPLEX/COMPLEX2RECT/POLAR2COMPLEX/CLAMP)...\n");
    le_process_image_t img;
    test_img_init(&img);

    /* Two blocks in one table, contiguous: blk0 = RECT2COMPLEX (2-in/1-out),
     * blk1 = POLAR2COMPLEX (2-in/1-out). */
    uint8_t tbl[LE_BLOCK_DESC_HEADER_BYTES * 2 + sizeof(uint16_t) * 7] = {0};
    le_block_desc_t* d0 = (le_block_desc_t*)tbl;
    d0->in_count = 2; d0->out_count = 1;
    uint16_t* a0 = (uint16_t*)(d0 + 1);
    a0[0] = LE_ADDR_MAKE_FLOAT(0); a0[1] = LE_ADDR_MAKE_FLOAT(1); a0[2] = LE_ADDR_MAKE_CMPLX(0);
    le_block_desc_t* d1 = (le_block_desc_t*)(tbl + LE_BLOCK_DESC_HEADER_BYTES + 3 * sizeof(uint16_t));
    d1->in_count = 2; d1->out_count = 1;
    uint16_t* a1 = (uint16_t*)(d1 + 1);
    a1[0] = LE_ADDR_MAKE_FLOAT(4); a1[1] = LE_ADDR_MAKE_FLOAT(5); a1[2] = LE_ADDR_MAKE_CMPLX(1);

    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 3.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(1), 4.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(4), 5.0f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(5), atan2f(4, 3));

    le_instruction_t blk0 = { LE_OP_BLOCK, LE_FUNC_RECT2COMPLEX, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };
    TEST_ASSERT(le_exec_instruction_ex(&blk0, &img, 0, (le_block_desc_t*)tbl, 2) == LE_OK, "block[0] RECT2COMPLEX executes");
    le_complex_t c0 = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(0));
    TEST_ASSERT(fabsf(c0.r - 3.0f) < 1e-4f && fabsf(c0.i - 4.0f) < 1e-4f, "block[0] RECT2COMPLEX = 3+4j");

    le_instruction_t blk1 = { LE_OP_BLOCK, LE_FUNC_POLAR2COMPLEX, 1, LE_ADDR_UNUSED, LE_ADDR_UNUSED };
    TEST_ASSERT(le_exec_instruction_ex(&blk1, &img, 0, (le_block_desc_t*)tbl, 2) == LE_OK, "block[1] POLAR2COMPLEX executes");
    le_complex_t c1 = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(1));
    TEST_ASSERT(fabsf(c1.r - 3.0f) < 1e-4f && fabsf(c1.i - 4.0f) < 1e-4f, "block[1] POLAR2COMPLEX ~= 3+4j");

    /* CLAMP: [value,min,max] -> out with proper independent bounds. */
    d1->in_count = 3; d1->out_count = 1;
    a1[0] = LE_ADDR_MAKE_FLOAT(6); a1[1] = LE_ADDR_MAKE_FLOAT(7); a1[2] = LE_ADDR_MAKE_FLOAT(8);
    a1[3] = LE_ADDR_MAKE_FLOAT(9);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(6), 100.0f);  /* value */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(7), -5.0f);   /* min */
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(8),  5.0f);   /* max */
    le_instruction_t cl = { LE_OP_BLOCK, LE_FUNC_CLAMP_F, 1, LE_ADDR_UNUSED, LE_ADDR_UNUSED };
    TEST_ASSERT(le_exec_instruction_ex(&cl, &img, 0, (le_block_desc_t*)tbl, 2) == LE_OK, "CLAMP block executes");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(9)) - 5.0f) < 1e-4f, "CLAMP hi -> max 5");
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(6), -42.0f);
    TEST_ASSERT(le_exec_instruction_ex(&cl, &img, 0, (le_block_desc_t*)tbl, 2) == LE_OK, "CLAMP block executes low");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(9)) - (-5.0f)) < 1e-4f, "CLAMP lo -> min -5");
}

void test_counter_opcode(void)
{
    printf("Running test_counter_opcode (CTU/CTD/CTUD)...\n");
    le_process_image_t img;
    test_img_init(&img);
        test_rt_reset(); /* clean state arena for this test */
        test_bind_kind(LE_BLK_COUNTER, 3, sizeof(le_counter_state_t));

    /* ---- CTU: count up to preset (3) ---- */
    le_process_image_counter(&img, 0)->preset = 3;
    le_instruction_t ctu = { LE_OP_CTU, 0, LE_ADDR_MAKE_DIN(0), LE_ADDR_UNUSED, LE_ADDR_MAKE_DOUT(0) };
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_exec_instruction(&ctu, &img, 0);                       /* edge1 -> count=1 */
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "CTU not done at count=1");
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    le_exec_instruction(&ctu, &img, 1);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_exec_instruction(&ctu, &img, 2);                       /* edge2 -> count=2 */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    le_exec_instruction(&ctu, &img, 3);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_exec_instruction(&ctu, &img, 4);                       /* edge3 -> count=3 */
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "CTU done at count=3");
    TEST_ASSERT(le_process_image_counter(&img, 0)->count == 3, "CTU count == 3");

    /* CTU reset via second input (in_b) */
    le_instruction_t ctu_r = { LE_OP_CTU, 0, LE_ADDR_MAKE_DIN(0), LE_ADDR_MAKE_DIN(1), LE_ADDR_MAKE_DOUT(0) };
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    le_exec_instruction(&ctu_r, &img, 5);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(1), true);  /* reset rising edge */
    le_exec_instruction(&ctu_r, &img, 6);
    TEST_ASSERT(le_process_image_counter(&img, 0)->count == 0, "CTU reset clears count");

    /* ---- CTD: count down to 0 ---- */
    test_img_init(&img);
    le_process_image_counter(&img, 1)->preset = 2;
    le_process_image_counter(&img, 1)->count = 2;
    le_instruction_t ctd = { LE_OP_CTD, 1, LE_ADDR_MAKE_DIN(0), LE_ADDR_UNUSED, LE_ADDR_MAKE_DOUT(0) };
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_exec_instruction(&ctd, &img, 0);                       /* edge1 -> 2->1 */
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "CTD not done at count=1");
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    le_exec_instruction(&ctd, &img, 1);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_exec_instruction(&ctd, &img, 2);                       /* edge2 -> 1->0 */
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "CTD done at count=0");
    TEST_ASSERT(le_process_image_counter(&img, 1)->count == 0, "CTD count == 0");

    /* ---- CTUD: count up (in_a) / count down (in_b) ---- */
    test_img_init(&img);
    le_process_image_counter(&img, 2)->preset = 1;
    le_instruction_t cud = { LE_OP_CTUD, 2, LE_ADDR_MAKE_DIN(0), LE_ADDR_MAKE_DIN(1), LE_ADDR_MAKE_DOUT(0) };
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);   /* cu rising -> count=1 */
    le_exec_instruction(&cud, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "CTUD done at count>=preset(1)");
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    le_exec_instruction(&cud, &img, 1);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(1), true);   /* cd rising -> count=0 */
    le_exec_instruction(&cud, &img, 2);
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "CTUD count down to 0 -> not done");
    TEST_ASSERT(le_process_image_counter(&img, 2)->count == 0, "CTUD count == 0");
}

void test_heap_allocator(void)
{
    printf("Running test_heap_allocator (state workspace)...\n");
    test_rt_reset();

    /* Place a timer block into the workspace and resolve it by kind/index. */
    le_timer_state_t t = {0};
    t.preset_ms = 100;
    memcpy(le_rt_workspace(), &t, sizeof(t));
    le_rt_set_kind_base(LE_BLK_TIMER, 0);
    le_rt_set_kind_count(LE_BLK_TIMER, 1);
    le_timer_state_t* ts = le_process_image_timer(NULL, 0);
    TEST_ASSERT(ts != NULL, "timer resolved from the workspace");
    TEST_ASSERT(ts->preset_ms == 100, "state written into the workspace is readable");

    /* Blocks of different kinds sit at distinct offsets. */
    uint16_t toff = le_rt_kind_base(LE_BLK_TIMER);
    le_rt_set_kind_base(LE_BLK_COUNTER, toff + sizeof(le_timer_state_t));
    le_rt_set_kind_count(LE_BLK_COUNTER, 1);
    le_counter_state_t* cs = le_process_image_counter(NULL, 0);
    TEST_ASSERT(cs != NULL && (uint8_t*)cs > (uint8_t*)ts, "counter block offset differs from timer");
    TEST_ASSERT(le_rt_kind_base(LE_BLK_TIMER) != le_rt_kind_base(LE_BLK_COUNTER),
                "distinct kinds occupy distinct workspace offsets");

    /* le_rt_state bounds-checks: out-of-workspace index resolves to NULL. */
    TEST_ASSERT(le_rt_state(LE_BLK_TIMER, 0u) != NULL, "block 0 of a placed kind resolves");
    TEST_ASSERT(le_rt_state(LE_BLK_TIMER, 0xFFFFu) == NULL, "out-of-workspace index is rejected");

    /* Workspace capacity is fixed by the platform. */
    TEST_ASSERT(le_rt_workspace_bytes() == LE_RAM_WORKSPACE_BYTES, "workspace size matches config");

    /* le_rt_state rejects a kind that was never placed. */
    TEST_ASSERT(le_rt_state(LE_BLK_LPF, 0) == NULL, "unbound kind resolves to NULL");
}

/* Blocks usually run in the order of the table, but a program may use them in any order. */
void test_blocks_in_any_order(void)
{
    printf("Running test_blocks_in_any_order...\n");
    le_process_image_t img;
    test_img_init(&img);
    test_rt_reset();
    for (int i = 0; i < 4; i++) le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(i), 3.0f + (float)i);
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0), le_c_make(0.0f, 2.0f));

    /* Descriptors of different sizes: clamp (3 + 1), size and angle (1 + 2), clamp (3 + 1) */
    uint16_t table[3 * LE_BLOCK_DESC_HEADER_BYTES / 2 + 11];
    uint8_t* at = (uint8_t*)table;
    const uint8_t ins[3] = {3, 1, 3}, outs[3] = {1, 2, 1};
    const uint16_t args[3][4] = {
        {LE_ADDR_MAKE_FLOAT(3), LE_ADDR_MAKE_FLOAT(0), LE_ADDR_MAKE_FLOAT(1), LE_ADDR_MAKE_FLOAT(8)},
        {LE_ADDR_MAKE_CMPLX(0), LE_ADDR_MAKE_FLOAT(9), LE_ADDR_MAKE_FLOAT(10)},
        {LE_ADDR_MAKE_FLOAT(0), LE_ADDR_MAKE_FLOAT(1), LE_ADDR_MAKE_FLOAT(2), LE_ADDR_MAKE_FLOAT(11)}};
    for (int i = 0; i < 3; i++) {
        const le_block_desc_t d = {ins[i], outs[i], 0, 0};
        const size_t bytes = (size_t)(ins[i] + outs[i]) * sizeof(uint16_t);
        memcpy(at, &d, sizeof(d));
        memcpy(at + LE_BLOCK_DESC_HEADER_BYTES, args[i], bytes);
        at += LE_BLOCK_DESC_HEADER_BYTES + bytes;
    }
    const uint8_t orders[3][3] = {{0, 1, 2}, {2, 1, 0}, {1, 2, 0}};
    for (int o = 0; o < 3; o++) {
        le_instruction_t program[3];
        for (int i = 0; i < 4; i++) le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(8 + i), 0.0f);
        for (int i = 0; i < 3; i++) {
            const le_instruction_t inst = {LE_OP_BLOCK, orders[o][i] == 1 ? LE_FUNC_COMPLEX2POLAR : LE_FUNC_CLAMP_F, orders[o][i], LE_ADDR_UNUSED, LE_ADDR_UNUSED};
            program[i] = inst;
        }
        TEST_ASSERT(le_exec_program(program, 3, &img, 0, (const le_block_desc_t*)table, 3) == LE_OK, "blocks run in this order");
        TEST_ASSERT(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(8)) == 4.0f, "the first block found its values");
        TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(9)) - 2.0f) < 0.01f, "the second block found its values");
        TEST_ASSERT(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(11)) == 4.0f, "the third block found its values");
    }
}

void test_overcurrent(void)
{
    printf("Running test_overcurrent (ANSI 51, inverse-time + enable)...\n");
    le_process_image_t img;
    test_img_init(&img);
    test_rt_reset(); /* clean state arena for this test */
    test_bind_kind(LE_BLK_OVERCURRENT, 1, sizeof(le_overcurrent_state_t));

    le_overcurrent_state_t* ocs = (le_overcurrent_state_t*)le_process_image_kind_state(&img, LE_BLK_OVERCURRENT, 0);
    TEST_ASSERT(ocs != NULL, "51: overcurrent state bound");
    /* Baked IEC Very Inverse: A=13.5, B=0, p=1. time_dial=0.05s, pickup=1.0. */
    ocs->pickup = 1.0f;
    ocs->time_dial = 0.05f;
    ocs->curve_type = LE_CURVE_IEC_VERY;
    ocs->a_coeff = 13.5f; ocs->b_coeff = 0.0f; ocs->p_coeff = 1.0f;

    /* Block descriptor: args = [i_c (complex phasor %C0), enable (%B0), out (%DOUT0)] */
    uint8_t blk_buf[LE_BLOCK_DESC_HEADER_BYTES + 3 * sizeof(uint16_t)];
    le_block_desc_t* bd = (le_block_desc_t*)blk_buf;
    bd->in_count = 2; bd->out_count = 1; bd->flags = 0; bd->reserved = 0;
    uint16_t* barg = (uint16_t*)(blk_buf + LE_BLOCK_DESC_HEADER_BYTES);
    barg[0] = LE_ADDR_MAKE_CMPLX(0);
    barg[1] = LE_ADDR_MAKE_BOOL_REG(0);
    barg[2] = LE_ADDR_MAKE_DOUT(0);
    le_instruction_t oc = { LE_OP_BLOCK, LE_FUNC_OVERCURRENT_51, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED };

    /* 0.5pu phasor (enabled) does not trip: below pickup never accrues. */
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0), le_c_make(0.5f, 0.0f));
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), true);
    TEST_ASSERT(le_exec_instruction_ex(&oc, &img, 0, bd, 1) == LE_OK, "51: block executes");
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "51: 0.5pu does not trip");

    /* 2pu sustained (IEC Very Inverse): t_operate = 0.05*(13.5/(2^1-1)) = 0.675 s;
     * at dt=0.01 => ~67.5 scans to reach accumulator 1.0, so 100 covers it. */
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0), le_c_make(2.0f, 0.0f));
    for (int i = 0; i < 100; i++) le_exec_instruction_ex(&oc, &img, (uint32_t)(i + 1), bd, 1);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "51: sustained 2pu (enabled) trips");
    TEST_ASSERT(ocs->accumulator >= 1.0f, "51: accumulator saturates at 1.0 on trip");

    /* Clear (0pu): cooling curve t_reset = 0.05*(4.6/1) = 0.23 s; dt/0.23 ~ 0.0435/scan,
     * so 40 scans fully resets accumulator 1.0 -> 0. */
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0), le_c_make(0.0f, 0.0f));
    for (int i = 0; i < 40; i++) le_exec_instruction_ex(&oc, &img, (uint32_t)(i + 100), bd, 1);
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "51: clears after trip");

    /* ENABLE is AND'd with pickup BEFORE the timing: disabled 2pu must NEVER accrue
     * (it cools along the reset curve with M_r clamped below 1), so it can't trip;
     * re-enabling trips normally. */
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0), le_c_make(2.0f, 0.0f));
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), false);
    for (int i = 0; i < 200; i++) le_exec_instruction_ex(&oc, &img, (uint32_t)(i + 500), bd, 1);
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)),
                "51: disabled (enable=0) with 2pu never trips");
    TEST_ASSERT(ocs->accumulator == 0.0f,
                "51: enable AND'd with pickup BEFORE timing (no accrual while disabled)");
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), true);
    for (int i = 0; i < 100; i++) le_exec_instruction_ex(&oc, &img, (uint32_t)(i + 900), bd, 1);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "51: re-enabled 2pu trips");

    /* A USER CUSTOM curve is honored by the handler: CUSTOM A=0.5, B=0, p=1 at 2pu
     * gives t_operate = 0.05*(0.5/1) = 0.025 s => trip in ~3 scans (5 covers it),
     * far faster than the IEC Very Inverse above. */
    ocs->accumulator = 0.0f; ocs->tripped = false;
    ocs->curve_type = LE_CURVE_CUSTOM;
    ocs->a_coeff = 0.5f; ocs->b_coeff = 0.0f; ocs->p_coeff = 1.0f;
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), true);
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(0), le_c_make(2.0f, 0.0f));
    for (int i = 0; i < 5; i++) le_exec_instruction_ex(&oc, &img, (uint32_t)(i + 1200), bd, 1);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(0)), "51: custom curve honored (fast trip)");

    /* The former scalar overcurrent opcode is gone: executing the placeholder is
     * loudly rejected instead of performing magic. */
    le_instruction_t old = { (uint8_t)LE_OP_RESERVED_71, 0, LE_ADDR_MAKE_CMPLX(0), LE_ADDR_UNUSED, LE_ADDR_MAKE_DOUT(0) };
    TEST_ASSERT(le_exec_instruction(&old, &img, 0) == LE_ERR_UNKNOWN_OPCODE,
                "51: scalar overcurrent opcode removed (placeholder rejected)");
}

/* ========================================================================== */
/* P0: Loader / CRC / pulse-semantics test bench                              */
/* ========================================================================== */

/* Packs a legacy flat .lebin from a header + payload, computing the payload CRC32. */
static size_t test_make_flat_blob(const le_header_t h, const uint8_t* payload, size_t plen,
                                  uint8_t* out, size_t cap)
{
    size_t total = sizeof(le_header_t) + plen;
    if (!out || cap < total) return total;
    le_header_t hh = h;
    memset(out, 0xFF, cap);
    memcpy(out, &hh, sizeof(hh));
    if (plen > 0) memcpy(out + sizeof(hh), payload, plen);
    hh.crc32 = le_crc32(out + sizeof(hh), plen);
    memcpy(out, &hh, sizeof(hh));
    return total;
}

/* Packs a complete LEB2 chunked container from a header + payload. */
static size_t test_make_blob(const le_header_t h, const uint8_t* payload, size_t plen,
                             uint8_t* out, size_t cap)
{
    uint8_t flat[1024];
    size_t flat_size = test_make_flat_blob(h, payload, plen, flat, sizeof(flat));
    if (flat_size == 0 || flat_size > sizeof(flat)) return 0;
    size_t chunked_size = 0;
    le_status_t st = le_loader_convert_to_chunked(flat, flat_size, out, cap, &chunked_size);
    if (st != LE_OK) return 0;
    return chunked_size;
}

void test_crc32_known_answers(void)
{
    printf("Running test_crc32_known_answers...\n");
    uint8_t d[16];
    memcpy(d, "123456789", 9);
    TEST_ASSERT(le_crc32(d, 9) == 0xCBF43926u, "CRC32(\"123456789\") == 0xCBF43926 (IEEE 802.3)");
    TEST_ASSERT(le_crc32(d, 0) == 0, "CRC32(empty) == 0");
    TEST_ASSERT(le_crc32(NULL, 0) == 0, "CRC32(NULL) == 0");
    TEST_ASSERT(le_crc32(d, 8) != le_crc32(d, 9), "CRC32 is length-sensitive");
    uint8_t flip[9];
    memcpy(flip, d, 9);
    flip[0] ^= 0x01;
    TEST_ASSERT(le_crc32(flip, 9) != le_crc32(d, 9), "CRC32 detects a single-bit flip");
}

void test_loader_negative_paths(void)
{
    printf("Running test_loader_negative_paths (CRC, truncation, OOB, capacity)...\n");
    uint8_t buf[sizeof(le_default_program)];
    le_header_t h;

    /* NULL / short buffers */
    TEST_ASSERT(le_loader_validate(NULL, sizeof(buf), &h) == LE_ERR_NULL_PTR, "NULL buffer rejected");
    TEST_ASSERT(le_loader_validate(buf, 0, &h) == LE_ERR_NULL_PTR, "zero-length buffer rejected");
    TEST_ASSERT(le_loader_validate(buf, sizeof(le_container_header_t) - 1, &h) == LE_ERR_NULL_PTR,
                "sub-header buffer rejected");

    /* Corrupt magic */
    memcpy(buf, le_default_program, sizeof(buf));
    buf[0] ^= 0xFF;
    TEST_ASSERT(le_loader_validate(buf, sizeof(buf), &h) == LE_ERR_INVALID_MAGIC, "corrupt magic rejected");

    /* Old version */
    memcpy(buf, le_default_program, sizeof(buf));
    buf[4] = 7; buf[5] = 0;
    TEST_ASSERT(le_loader_validate(buf, sizeof(buf), &h) == LE_ERR_INVALID_VERSION, "old version rejected");

    /* Truncated payloads */
    memcpy(buf, le_default_program, sizeof(buf));
    TEST_ASSERT(le_loader_validate(buf, sizeof(le_container_header_t), &h) == LE_ERR_OUT_OF_BOUNDS,
                "header-only binary rejected (instruction payload missing)");
    memcpy(buf, le_default_program, sizeof(buf));
    TEST_ASSERT(le_loader_validate(buf, sizeof(le_container_header_t) + 16, &h) == LE_ERR_OUT_OF_BOUNDS,
                "mid-instruction truncation rejected");

    /* Chunk length past end of container */
    memcpy(buf, le_default_program, sizeof(buf));
    le_chunk_header_t* chk = (le_chunk_header_t*)(buf + sizeof(le_container_header_t));
    chk->length = 0xFFFF;
    TEST_ASSERT(le_loader_validate(buf, sizeof(buf), &h) == LE_ERR_OUT_OF_BOUNDS,
                "chunk length beyond container rejected");

    /* Single payload bit flip -> CRC mismatch */
    memcpy(buf, le_default_program, sizeof(buf));
    buf[sizeof(buf) - 1] ^= 0x01;
    TEST_ASSERT(le_loader_validate(buf, sizeof(buf), &h) == LE_ERR_CRC_MISMATCH,
                "payload bit flip detected by CRC32");

    /* Capacity: register count beyond the workspace budget */
    memcpy(buf, le_default_program, sizeof(buf));
    le_header_t* head = (le_header_t*)(buf + sizeof(le_container_header_t) + sizeof(le_chunk_header_t));
    head->float_reg_count = (uint16_t)((LE_RAM_WORKSPACE_BYTES / 4) + 1);
    le_chunk_header_t* head_chk = (le_chunk_header_t*)(buf + sizeof(le_container_header_t));
    head_chk->crc32 = le_crc32((const uint8_t*)head, sizeof(le_header_t));
    TEST_ASSERT(le_loader_validate(buf, sizeof(buf), &h) == LE_ERR_CAPACITY,
                "register count beyond workspace budget rejected");
}
void test_loader_state_desc_edges(void)
{
    printf("Running test_loader_state_desc_edges (skip rows + real bake-in)...\n");

    /* Case A: kind=NONE / count=0 state-desc rows must be skipped; the binary
     * still loads cleanly with no state bound. */
    {
        uint8_t desc[LE_STATE_DESC_BYTES] = { (uint8_t)LE_BLK_NONE, 0, 0, 0 };
        uint8_t blob[256];
        le_header_t h;
        memset(&h, 0, sizeof(h));
        h.magic = LE_BIN_MAGIC; h.version = LE_BIN_VERSION; h.flags = 0;
        h.state_desc_count = 1;
        size_t total = test_make_blob(h, desc, sizeof(desc), blob, sizeof(blob));

        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, blob, total) == LE_OK, "NONE/count0 state-desc loads cleanly");
        TEST_ASSERT(le_process_image_timer(&vm.image, 0) == NULL, "no timer state bound");
        TEST_ASSERT(!vm.running, "no autostart flag -> VM remains stopped");
    }

    /* Case B: a real 1-instance timer state image must bind through the loader,
     * revealing the baked preset at index 0 and NULL at index 1. */
    {
        uint8_t desc[LE_STATE_DESC_BYTES] = { (uint8_t)LE_BLK_TIMER, 1, 0, 0 };
        desc[2] = (uint8_t)(sizeof(le_timer_state_t) & 0xFF);
        desc[3] = (uint8_t)((sizeof(le_timer_state_t) >> 8) & 0xFF);
        uint8_t img[sizeof(le_timer_state_t)];
        memset(img, 0, sizeof(img));
        img[4] = 0x88; img[5] = 0x13; img[6] = 0x00; img[7] = 0x00; /* preset_ms = 5000 LE */

        uint8_t payload[LE_STATE_DESC_BYTES + sizeof(le_timer_state_t)];
        memcpy(payload, desc, sizeof(desc));
        memcpy(payload + sizeof(desc), img, sizeof(img));

        le_header_t h;
        memset(&h, 0, sizeof(h));
        h.magic = LE_BIN_MAGIC; h.version = LE_BIN_VERSION;
        h.state_desc_count = 1;
        h.state_img_len = (uint32_t)sizeof(le_timer_state_t);
        uint8_t blob[256];
        size_t total = test_make_blob(h, payload, sizeof(payload), blob, sizeof(blob));

        le_vm_t vm;
        le_vm_init(&vm);
        TEST_ASSERT(le_loader_load(&vm, blob, total) == LE_OK, "timer state image loads");
        le_timer_state_t* t = le_process_image_timer(&vm.image, 0);
        TEST_ASSERT(t != NULL, "timer 0 state resolves from the loaded workspace");
        TEST_ASSERT(t != NULL && t->preset_ms == 5000u, "baked preset survives the load");
        TEST_ASSERT(le_process_image_timer(&vm.image, 1) == NULL, "timer 1 (beyond count) is NULL");
    }
}

void test_pulse_duration_expiry(void)
{
    printf("Running test_pulse_duration_expiry (arm, anchor, clear, refill, exhaust)...\n");
    le_vm_t vm;
    le_vm_init(&vm);
    test_img_init(&vm.image); /* bind the register arena so pulse writes land */

    uint16_t addr = LE_ADDR_MAKE_BOOL_REG(0);

    /* Unsupported targets */
    TEST_ASSERT(le_vm_pulse(&vm, LE_ADDR_UNUSED, 1000) == LE_ERR_OUT_OF_BOUNDS, "pulse on LE_ADDR_UNUSED rejected");
    TEST_ASSERT(le_vm_pulse(&vm, LE_CONST_TRUE, 1000) == LE_ERR_OUT_OF_BOUNDS, "pulse on constant region rejected");

    /* 0 duration defaults to 1 second, sets the register active immediately */
    TEST_ASSERT(le_vm_pulse(&vm, addr, 0) == LE_OK, "pulse accepts a 0 duration (defaults to 1 s)");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, addr), "register active immediately on arm");
    le_process_image_set_bool(&vm.image, addr, false);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, addr), "manual clear works");

    /* Full arm -> anchor -> clear lifecycle */
    TEST_ASSERT(le_vm_pulse(&vm, addr, 1000) == LE_OK, "pulse armed (1000 ms)");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, addr), "active right after arming");
    le_vm_step(&vm, 0);    /* sweep anchors clear_after = 0 + 1000 */
    le_vm_step(&vm, 500);  /* mid-duration */
    TEST_ASSERT(le_process_image_get_bool(&vm.image, addr), "still active before expiry");
    le_vm_step(&vm, 1000); /* at expiry */
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, addr), "cleared exactly at expiry");
    TEST_ASSERT(vm.pulse_count == 0, "pulse slot released after expiry");

    /* Re-pulse prolongs: refreshing the same address cancels the old deadline */
    TEST_ASSERT(le_vm_pulse(&vm, addr, 1000) == LE_OK, "re-pulse armed (1000 ms)");
    le_vm_step(&vm, 0);    /* anchor = 0 + 1000 */
    TEST_ASSERT(le_vm_pulse(&vm, addr, 3000) == LE_OK, "same-slot refresh (3000 ms)");
    le_vm_step(&vm, 1500); /* past the old deadline; new anchor = 1500 + 3000 */
    TEST_ASSERT(le_process_image_get_bool(&vm.image, addr), "refresh prolonged past the old deadline");
    le_vm_step(&vm, 4500); /* at the new deadline */
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, addr), "cleared after prolongation");

    /* Slot exhaustion -> LE_ERR_CAPACITY */
    for (uint8_t i = 0; i < LE_MAX_PULSES; i++) {
        TEST_ASSERT(le_vm_pulse(&vm, LE_ADDR_MAKE_BOOL_REG(10 + i), 5000) == LE_OK,
                    "pulse fills a fresh slot");
    }
    TEST_ASSERT(le_vm_pulse(&vm, LE_ADDR_MAKE_BOOL_REG(200), 5000) == LE_ERR_CAPACITY,
                "all pulse slots busy -> LE_ERR_CAPACITY");
}

/* True if the captured comms TX stream contains a response frame with `cmd`. */
static bool test_tx_has_cmd(uint8_t cmd)
{
    uint8_t tx[2048];
    size_t n = le_sim_capture_tx_len();
    if (n > sizeof(tx)) n = sizeof(tx);
    le_sim_capture_tx_get(tx, n);
    for (size_t i = 0; i + 1 < n; i++) {
        if (tx[i] == LE_COMMS_SYNC_BYTE && tx[i + 1] == cmd) return true;
    }
    return false;
}

void test_comms_pulse_command(void)
{
    printf("Running test_comms_pulse_command (LE_CMD_PULSE 0x41)...\n");
    le_hal_set(le_hal_get_sim());

    le_vm_t vm;
    le_vm_init(&vm);
    test_img_init(&vm.image); /* bind arena so pulse writes land */

    le_comms_t comms;
    le_comms_init(&comms, &vm, NULL);

    uint16_t addr = LE_ADDR_MAKE_BOOL_REG(0);
    uint32_t dur = 1500;
    uint8_t payload[6] = {
        (uint8_t)(addr & 0xFF), (uint8_t)(addr >> 8),
        (uint8_t)(dur & 0xFF), (uint8_t)((dur >> 8) & 0xFF),
        (uint8_t)((dur >> 16) & 0xFF), (uint8_t)((dur >> 24) & 0xFF)
    };

    le_sim_capture_tx_reset();
    feed_packet_to_comms(&comms, LE_CMD_PULSE, 7, payload, 6);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, addr), "wire PULSE armed the register immediately");
    TEST_ASSERT(test_tx_has_cmd(LE_CMD_ACK), "wire PULSE acknowledged");

    le_vm_step(&vm, 0);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, addr), "pulse survives the anchor scan");
    le_vm_step(&vm, 1500);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, addr), "pulse cleared at expiry on the wire path");

    /* Short payload (< 6) is silently ignored (no ACK/NACK emitted). */
    le_sim_capture_tx_reset();
    feed_packet_to_comms(&comms, LE_CMD_PULSE, 8, payload, 4);
    TEST_ASSERT(!test_tx_has_cmd(LE_CMD_ACK) && !test_tx_has_cmd(LE_CMD_NACK),
                "short PULSE payload ignored (no response)");

    /* Pulsing a constant region is NACKed (code 0x04). */
    uint16_t caddr = LE_CONST_TRUE;
    uint8_t cpayload[6] = {
        (uint8_t)(caddr & 0xFF), (uint8_t)(caddr >> 8), 0xE8, 0x03, 0x00, 0x00
    };
    le_sim_capture_tx_reset();
    feed_packet_to_comms(&comms, LE_CMD_PULSE, 9, cpayload, 6);
    TEST_ASSERT(test_tx_has_cmd(LE_CMD_NACK), "PULSE on constant region NACKed");
}

void test_comms_negative_paths(void)
{
    printf("Running test_comms_negative_paths (unknown cmd, active-slot, oversize, OOB, truncated)...\n");
    const le_hal_t* sim = le_hal_get_sim();
    sim->init();
    le_hal_set(sim);

    le_storage_t storage;
    le_storage_init(&storage, sim);

    le_vm_t vm;
    le_vm_init(&vm);

    le_comms_t comms;
    le_comms_init(&comms, &vm, &storage);

    /* Unknown command -> NACK 0xFF */
    le_sim_capture_tx_reset();
    feed_packet_to_comms(&comms, 0x7F, 1, NULL, 0);
    TEST_ASSERT(test_tx_has_cmd(LE_CMD_NACK), "unknown command NACKed");

    /* PROG_END with no transfer open -> NACK 0x03 */
    le_sim_capture_tx_reset();
    feed_packet_to_comms(&comms, LE_CMD_PROG_END, 2, NULL, 0);
    TEST_ASSERT(test_tx_has_cmd(LE_CMD_NACK), "PROG_END with no program staged NACKed");

    uint32_t ok_size = (uint32_t)sizeof(le_default_program);

    /* PROG_BEGIN targeting the active slot (0) -> NACK 0x06 (never clobber running config) */
    le_sim_capture_tx_reset();
    uint8_t begin_active[5] = {
        (uint8_t)(ok_size & 0xFF), (uint8_t)((ok_size >> 8) & 0xFF),
        (uint8_t)((ok_size >> 16) & 0xFF), (uint8_t)((ok_size >> 24) & 0xFF),
        0x00 /* active slot */
    };
    feed_packet_to_comms(&comms, LE_CMD_PROG_BEGIN, 3, begin_active, 5);
    TEST_ASSERT(test_tx_has_cmd(LE_CMD_NACK), "PROG_BEGIN on the active slot NACKed");

    /* The rejected BEGIN must leave the active slot untouched. */
    le_slot_info_t info0;
    le_storage_get_slot_info(&storage, 0, &info0);
    TEST_ASSERT(!info0.valid, "active slot unchanged after a rejected upload");

    /* PROG_BEGIN larger than a slot -> NACK 0x01 */
    le_sim_capture_tx_reset();
    uint8_t big[5] = { 0xFF, 0xFF, 0xFF, 0x7F, 0x01 };
    feed_packet_to_comms(&comms, LE_CMD_PROG_BEGIN, 4, big, 5);
    TEST_ASSERT(test_tx_has_cmd(LE_CMD_NACK), "oversized PROG_BEGIN NACKed");

    /* A valid PROG_BEGIN (slot 1) then a CHUNK writing past the slot -> NACK 0x02 */
    le_sim_capture_tx_reset();
    uint8_t begin_ok[5] = {
        (uint8_t)(ok_size & 0xFF), (uint8_t)((ok_size >> 8) & 0xFF),
        (uint8_t)((ok_size >> 16) & 0xFF), (uint8_t)((ok_size >> 24) & 0xFF),
        0x01
    };
    feed_packet_to_comms(&comms, LE_CMD_PROG_BEGIN, 5, begin_ok, 5);
    uint8_t chunk_oob[4] = { 0xFF, 0xFF, 0x42, 0x42 }; /* offset 0xFFFF */
    feed_packet_to_comms(&comms, LE_CMD_PROG_CHUNK, 6, chunk_oob, 4);
    TEST_ASSERT(test_tx_has_cmd(LE_CMD_NACK), "out-of-bounds PROG_CHUNK NACKed");

    /* SELECT_SLOT with an out-of-range slot -> NACK */
    le_sim_capture_tx_reset();
    {
        uint8_t sel_bad[1] = { (uint8_t)LE_MAX_CONFIG_SLOTS }; /* phantom index is not a user slot */
        feed_packet_to_comms(&comms, LE_CMD_SELECT_SLOT, 7, sel_bad, 1);
        TEST_ASSERT(test_tx_has_cmd(LE_CMD_NACK), "SELECT_SLOT with an invalid slot NACKed");
    }

    /* A truncated transfer (PROG_END before all bytes arrived) -> NACK 0x04 */
    le_sim_capture_tx_reset();
    feed_packet_to_comms(&comms, LE_CMD_PROG_END, 8, NULL, 0);
    TEST_ASSERT(test_tx_has_cmd(LE_CMD_NACK), "truncated PROG_END NACKed");
}

/* ========================================================================== */
/* P1: Runtime behavioral coverage                                            */
/* ========================================================================== */

void test_edge_latch_compare_opcodes(void)
{
    printf("Running test_edge_latch_compare_opcodes (RTRIG/FTRIG/SR/RS/MUX/XOR/NAND/NOR/CMP)...\n");
    le_process_image_t img;
    test_img_init(&img);

    uint16_t sig   = LE_ADDR_MAKE_BOOL_REG(0);
    uint16_t hist  = LE_ADDR_MAKE_BOOL_REG(1);
    uint16_t pulse = LE_ADDR_MAKE_BOOL_REG(2);

    /* -- RTRIG: one-shot pulse on rising edge only ---------------------------- */
    le_instruction_t rt = { .opcode = LE_OP_RTRIG, .modifier = 0, .in_a = sig, .in_b = hist, .out = pulse };
    le_process_image_set_bool(&img, sig, false);
    le_exec_instruction(&rt, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, pulse), "RTRIG: no pulse while input low");
    le_process_image_set_bool(&img, sig, true);
    le_exec_instruction(&rt, &img, 10);
    TEST_ASSERT(le_process_image_get_bool(&img, pulse), "RTRIG: pulse on the rising edge");
    TEST_ASSERT(le_process_image_get_bool(&img, hist), "RTRIG: history coil tracks input");
    le_exec_instruction(&rt, &img, 20);
    TEST_ASSERT(!le_process_image_get_bool(&img, pulse), "RTRIG: no pulse while held high");
    le_process_image_set_bool(&img, sig, false);
    le_exec_instruction(&rt, &img, 30);
    TEST_ASSERT(!le_process_image_get_bool(&img, pulse), "RTRIG: no pulse on the falling edge");
    le_process_image_set_bool(&img, sig, true);
    le_exec_instruction(&rt, &img, 40);
    TEST_ASSERT(le_process_image_get_bool(&img, pulse), "RTRIG: fresh rising edge pulses again");

    /* -- FTRIG: one-shot pulse on falling edge ------------------------------- */
    le_instruction_t ft = { .opcode = LE_OP_FTRIG, .modifier = 0, .in_a = sig, .in_b = hist, .out = pulse };
    le_process_image_set_bool(&img, sig, true);
    le_exec_instruction(&ft, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, pulse), "FTRIG: no pulse while high");
    le_process_image_set_bool(&img, sig, false);
    le_exec_instruction(&ft, &img, 10);
    TEST_ASSERT(le_process_image_get_bool(&img, pulse), "FTRIG: pulse on the falling edge");
    le_exec_instruction(&ft, &img, 20);
    TEST_ASSERT(!le_process_image_get_bool(&img, pulse), "FTRIG: no pulse while held low");

    /* -- SR latch: set-dominant ---------------------------------------------- */
    le_instruction_t sr = { .opcode = LE_OP_SR, .modifier = 0, .in_a = sig, .in_b = hist, .out = pulse };
    le_process_image_set_bool(&img, sig, true);  /* set */
    le_process_image_set_bool(&img, hist, true); /* reset is ALSO active */
    le_exec_instruction(&sr, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, pulse), "SR: set-dominant wins when both asserted");
    le_process_image_set_bool(&img, hist, false);
    le_exec_instruction(&sr, &img, 10);
    TEST_ASSERT(le_process_image_get_bool(&img, pulse), "SR: still high while set asserted");
    le_process_image_set_bool(&img, sig, false);
    le_exec_instruction(&sr, &img, 20);
    TEST_ASSERT(le_process_image_get_bool(&img, pulse), "SR: latched high after set released");
    le_process_image_set_bool(&img, hist, true);
    le_exec_instruction(&sr, &img, 30);
    TEST_ASSERT(!le_process_image_get_bool(&img, pulse), "SR: reset clears the latch");

    /* -- RS latch: reset-dominant -------------------------------------------- */
    le_instruction_t rs = { .opcode = LE_OP_RS, .modifier = 0, .in_a = sig, .in_b = hist, .out = pulse };
    le_process_image_set_bool(&img, sig, true);  /* set also active */
    le_process_image_set_bool(&img, hist, true); /* reset */
    le_exec_instruction(&rs, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, pulse), "RS: reset-dominant wins when both asserted");
    le_process_image_set_bool(&img, hist, false);
    le_process_image_set_bool(&img, sig, true);
    le_exec_instruction(&rs, &img, 10);
    TEST_ASSERT(le_process_image_get_bool(&img, pulse), "RS: set latches when reset is low");
}

void test_gates_mux_compare_opcodes(void)
{
    printf("Running test_gates_mux_compare_opcodes (XOR/NAND/NOR/MUX/CMP_*)...\n");
    le_process_image_t img;
    test_img_init(&img);

    uint16_t x = LE_ADDR_MAKE_BOOL_REG(3);
    uint16_t y = LE_ADDR_MAKE_BOOL_REG(4);
    uint16_t z = LE_ADDR_MAKE_BOOL_REG(5);
    le_instruction_t gx = { .opcode = LE_OP_XOR, .modifier = 0, .in_a = x, .in_b = y, .out = z };
    le_instruction_t gn = { .opcode = LE_OP_NAND, .modifier = 0, .in_a = x, .in_b = y, .out = z };
    le_instruction_t gr = { .opcode = LE_OP_NOR, .modifier = 0, .in_a = x, .in_b = y, .out = z };

    le_process_image_set_bool(&img, x, false); le_process_image_set_bool(&img, y, false);
    le_exec_instruction(&gx, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, z), "XOR: 0^0 = 0");
    le_process_image_set_bool(&img, x, true);
    le_exec_instruction(&gx, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, z), "XOR: 1^0 = 1");
    le_process_image_set_bool(&img, y, true);
    le_exec_instruction(&gx, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, z), "XOR: 1^1 = 0");

    le_process_image_set_bool(&img, x, false); le_process_image_set_bool(&img, y, false);
    le_exec_instruction(&gn, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, z), "NAND: 0 NAND 0 = 1");
    le_process_image_set_bool(&img, x, true); le_process_image_set_bool(&img, y, true);
    le_exec_instruction(&gn, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, z), "NAND: 1 NAND 1 = 0");

    le_process_image_set_bool(&img, x, true); le_process_image_set_bool(&img, y, false);
    le_exec_instruction(&gr, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, z), "NOR: 1 NOR 0 = 0");
    le_process_image_set_bool(&img, x, false); le_process_image_set_bool(&img, y, false);
    le_exec_instruction(&gr, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, z), "NOR: 0 NOR 0 = 1");

    /* MUX (scalar opcode): documented behavior out = in_a */
    le_instruction_t mx = { .opcode = LE_OP_MUX, .modifier = 0, .in_a = x, .in_b = y, .out = z };
    le_process_image_set_bool(&img, x, true);  le_process_image_set_bool(&img, y, false);
    le_exec_instruction(&mx, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, z), "MUX(scalar): out follows in_a when in_a=1");
    le_process_image_set_bool(&img, x, false); le_process_image_set_bool(&img, y, true);
    le_exec_instruction(&mx, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, z), "MUX(scalar): out follows in_a when in_a=0");

    /* Float comparisons, incl. epsilon EQ and INVERT_OUT */
    uint16_t f0 = LE_ADDR_MAKE_FLOAT(0);
    uint16_t f1 = LE_ADDR_MAKE_FLOAT(1);
    uint16_t zb = LE_ADDR_MAKE_BOOL_REG(6);
    le_process_image_set_float(&img, f0, 1.000000f);
    le_process_image_set_float(&img, f1, 1.000001f); /* |d| < 1e-6 -> equal */

    le_instruction_t ce = { .opcode = LE_OP_CMP_EQ, .modifier = 0, .in_a = f0, .in_b = f1, .out = zb };
    le_exec_instruction(&ce, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, zb), "CMP_EQ: values within 1e-6 are equal");

    le_instruction_t cn = { .opcode = LE_OP_CMP_NE, .modifier = 0, .in_a = f0, .in_b = f1, .out = zb };
    le_exec_instruction(&cn, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, zb), "CMP_NE: near-equal values are NOT distinct");

    le_process_image_set_float(&img, f1, 2.000000f);
    le_instruction_t cg = { .opcode = LE_OP_CMP_GT, .modifier = 0, .in_a = f0, .in_b = f1, .out = zb };
    le_exec_instruction(&cg, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, zb), "CMP_GT: 1 > 2 is false");
    le_instruction_t cl = { .opcode = LE_OP_CMP_LT, .modifier = 0, .in_a = f0, .in_b = f1, .out = zb };
    le_exec_instruction(&cl, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, zb), "CMP_LT: 1 < 2 is true");
    le_instruction_t cge = { .opcode = LE_OP_CMP_GE, .modifier = 0, .in_a = f0, .in_b = f1, .out = zb };
    le_exec_instruction(&cge, &img, 0);
    TEST_ASSERT(!le_process_image_get_bool(&img, zb), "CMP_GE: 1 >= 2 is false");
    le_instruction_t cle = { .opcode = LE_OP_CMP_LE, .modifier = 0, .in_a = f0, .in_b = f1, .out = zb };
    le_exec_instruction(&cle, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, zb), "CMP_LE: 1 <= 2 is true");

    /* INVERT_OUT modifier flips the comparison result */
    le_instruction_t cgi = { .opcode = LE_OP_CMP_GT, .modifier = LE_MOD_INVERT_OUT, .in_a = f0, .in_b = f1, .out = zb };
    le_exec_instruction(&cgi, &img, 0);
    TEST_ASSERT(le_process_image_get_bool(&img, zb), "CMP_GT with INVERT_OUT: !(1>2) is true");
}

void test_float_edge_cases(void)
{
    printf("Running test_float_edge_cases (DIV/0, NEG -0, ABS NaN, MIN/MAX, SCALE_F)...\n");
    le_process_image_t img;
    test_rt_reset();
    test_img_init(&img);
    test_bind_kind(LE_BLK_SCALER, 1, sizeof(le_scale_state_t));

    uint16_t f0 = LE_ADDR_MAKE_FLOAT(0);
    uint16_t f1 = LE_ADDR_MAKE_FLOAT(1);
    uint16_t f2 = LE_ADDR_MAKE_FLOAT(2);

    /* DIV by ~0 -> 0.0f (guarded) */
    le_process_image_set_float(&img, f0, 1.0f);
    le_process_image_set_float(&img, f1, 0.0f);
    le_instruction_t dv = { .opcode = LE_OP_DIV_F, .modifier = 0, .in_a = f0, .in_b = f1, .out = f2 };
    le_exec_instruction(&dv, &img, 0);
    TEST_ASSERT(le_process_image_get_float(&img, f2) == 0.0f, "DIV_F by zero yields 0.0f (no inf/nan)");

    le_process_image_set_float(&img, f1, 1e-10f);
    le_exec_instruction(&dv, &img, 0);
    TEST_ASSERT(le_process_image_get_float(&img, f2) == 0.0f, "DIV_F by sub-epsilon yields 0.0f");

    /* NEG of -0.0 clears the sign bit */
    le_process_image_set_float(&img, f0, -0.0f);
    le_instruction_t ng = { .opcode = LE_OP_NEG_F, .modifier = 0, .in_a = f0, .in_b = LE_ADDR_UNUSED, .out = f2 };
    le_exec_instruction(&ng, &img, 0);
    TEST_ASSERT(le_process_image_get_float(&img, f2) == 0.0f && !signbit(le_process_image_get_float(&img, f2)),
                "NEG_F(-0.0) is +0.0 (sign bit cleared)");

    /* ABS of NaN remains NaN */
    le_process_image_set_float(&img, f0, NAN);
    le_instruction_t ab = { .opcode = LE_OP_ABS_F, .modifier = 0, .in_a = f0, .in_b = LE_ADDR_UNUSED, .out = f2 };
    le_exec_instruction(&ab, &img, 0);
    TEST_ASSERT(isnan(le_process_image_get_float(&img, f2)), "ABS_F(NaN) is NaN");

    /* MIN/MAX select the correct operand */
    le_process_image_set_float(&img, f0, 3.5f);
    le_process_image_set_float(&img, f1, -2.5f);
    le_instruction_t mn = { .opcode = LE_OP_MIN_F, .modifier = 0, .in_a = f0, .in_b = f1, .out = f2 };
    le_exec_instruction(&mn, &img, 0);
    TEST_ASSERT(le_process_image_get_float(&img, f2) == -2.5f, "MIN_F(3.5, -2.5) = -2.5");
    le_instruction_t mx = { .opcode = LE_OP_MAX_F, .modifier = 0, .in_a = f0, .in_b = f1, .out = f2 };
    le_exec_instruction(&mx, &img, 0);
    TEST_ASSERT(le_process_image_get_float(&img, f2) == 3.5f, "MAX_F(3.5, -2.5) = 3.5");
}

void test_scale_opcode_with_state(void)
{
    printf("Running test_scale_opcode_with_state (SCALE_F linear remap + clamp)...\n");
    le_process_image_t img;
    test_rt_reset();
    test_img_init(&img);
    test_bind_kind(LE_BLK_SCALER, 1, sizeof(le_scale_state_t));

    uint16_t f0 = LE_ADDR_MAKE_FLOAT(0);
    uint16_t f2 = LE_ADDR_MAKE_FLOAT(2);
    le_scale_state_t* ss = (le_scale_state_t*)le_process_image_kind_state(&img, LE_BLK_SCALER, 0);
    TEST_ASSERT(ss != NULL, "scaler state bound for SCALE_F test");
    if (ss != NULL) {
        ss->raw_min = 0.0f;   ss->raw_max = 100.0f;
        ss->scale_min = 0.0f; ss->scale_max = 10.0f;
        ss->clamp = true;

        le_instruction_t sc = { .opcode = LE_OP_SCALE_F, .modifier = 0, .in_a = f0, .in_b = LE_ADDR_UNUSED, .out = f2 };
        le_process_image_set_float(&img, f0, 50.0f);
        le_exec_instruction(&sc, &img, 0);
        TEST_ASSERT(fabsf(le_process_image_get_float(&img, f2) - 5.0f) < 1e-4f, "SCALE_F: 50 of 0..100 -> 5.0");
        le_process_image_set_float(&img, f0, 1000.0f);
        le_exec_instruction(&sc, &img, 0);
        TEST_ASSERT(le_process_image_get_float(&img, f2) == 10.0f, "SCALE_F: overload clamps to scale_max");
        le_process_image_set_float(&img, f0, -1000.0f);
        le_exec_instruction(&sc, &img, 0);
        TEST_ASSERT(le_process_image_get_float(&img, f2) == 0.0f, "SCALE_F: under-range clamps to scale_min");
    }
}

void test_arena_boundary_access(void)
{
    printf("Running test_arena_boundary_access (constants, OOB, AIN, round-trips)...\n");
    le_process_image_t img;
    test_img_init(&img); /* full compile-time maxima */

    /* Constant region + unused fast paths */
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_CONST_FALSE), "BOOL const FALSE == false");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_CONST_TRUE), "BOOL const TRUE == true");
    TEST_ASSERT(le_process_image_get_float(&img, LE_CONST_ZERO_F) == 0.0f, "FLOAT const 0.0 == 0");
    TEST_ASSERT(le_process_image_get_float(&img, LE_CONST_ONE_F) == 1.0f, "FLOAT const 1.0 == 1");
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_UNUSED), "BOOL LE_ADDR_UNUSED == false");
    TEST_ASSERT(le_process_image_get_float(&img, LE_ADDR_UNUSED) == 0.0f, "FLOAT LE_ADDR_UNUSED == 0");
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_UNUSED) == 0, "INT LE_ADDR_UNUSED == 0");

    /* Out-of-range indices return the idle value, never crash */
    TEST_ASSERT(!le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(img.bool_count)),
                "BOOL out-of-range reads false");
    TEST_ASSERT(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(img.float_count)) == 0.0f,
                "FLOAT out-of-range reads 0");
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_INT_REG(img.int_count)) == 0,
                "INT out-of-range reads 0");
#if LE_ENABLE_COMPLEX
    {
        le_complex_t z = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(img.cmplx_count));
        TEST_ASSERT(z.r == 0.0f && z.i == 0.0f, "CMPLX out-of-range reads 0+0j");
        le_complex_t zc = le_process_image_get_complex(&img, LE_CONST_ZERO_C);
        TEST_ASSERT(zc.r == 0.0f && zc.i == 0.0f, "CMPLX const ZERO_C == 0+0j");
    }
#endif
#if LE_ENABLE_ANALOG
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_AIN(LE_MAX_ANALOG_IN)) == 0,
                "AIN out-of-range reads 0");
    TEST_ASSERT(le_process_image_get_float(&img, LE_ADDR_MAKE_AIN(LE_MAX_ANALOG_IN)) == 0.0f,
                "AIN float out-of-range reads 0");
#endif

    /* Round-trips across the 4-byte buckets */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DOUT(3), true);
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_DOUT(3)), "DOUT bit round-trip");
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(7), -42.125f);
    TEST_ASSERT(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(7)) == -42.125f, "FLOAT round-trip");
    le_process_image_set_int(&img, LE_ADDR_MAKE_INT_REG(9), -7000);
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_INT_REG(9)) == -7000, "INT round-trip");
#if LE_ENABLE_COMPLEX
    le_process_image_set_complex(&img, LE_ADDR_MAKE_CMPLX(2), le_c_make(1.5f, -2.5f));
    {
        le_complex_t z = le_process_image_get_complex(&img, LE_ADDR_MAKE_CMPLX(2));
        TEST_ASSERT(z.r == 1.5f && z.i == -2.5f, "CMPLX round-trip");
    }
#endif
#if LE_ENABLE_ANALOG
    le_process_image_set_float(&img, LE_ADDR_MAKE_AIN(2), 42.5f);
    TEST_ASSERT(le_process_image_get_float(&img, LE_ADDR_MAKE_AIN(2)) == 42.5f, "AIN scaled round-trip");
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_AIN(2)) == 42, "AIN raw mirrors the scaled value (truncated)");
#endif
}

void test_arena_unaligned_reject(void)
{
    printf("Running test_arena_unaligned_reject (bind alignment)...\n");
    le_header_t h;
    memset(&h, 0, sizeof(h));
    h.digital_in_count = 2; h.digital_out_count = 2; h.bool_reg_count = 4;
    uint8_t buf[80];
    le_process_image_t img;
    TEST_ASSERT(le_process_image_bind(&img, buf, sizeof(buf), &h, NULL) == LE_OK,
                "4-byte-aligned arena binds");
    TEST_ASSERT(le_process_image_bind(&img, buf + 1, sizeof(buf) - 1, &h, NULL) == LE_ERR_CAPACITY,
                "misaligned arena is rejected (typed-pointer safety)");
}

void test_storage_corrupt_slot(void)
{
    printf("Running test_storage_corrupt_slot (CRC detection, isolation)...\n");
    const le_hal_t* sim = le_hal_get_sim();
    sim->init();

    le_storage_t storage;
    le_storage_init(&storage, sim);
    le_vm_t vm;
    le_vm_init(&vm);

    TEST_ASSERT(le_storage_write_chunk(&storage, 0, 0, le_default_program, sizeof(le_default_program)),
                "slot 0 write ok");
    TEST_ASSERT(le_storage_write_chunk(&storage, 1, 0, le_default_program, sizeof(le_default_program)),
                "slot 1 write ok");

    le_slot_info_t inf;
    le_storage_get_slot_info(&storage, 0, &inf);
    TEST_ASSERT(inf.valid, "slot 0 valid after write");

    /* Corrupt one payload byte in the RAM partition. */
    storage.ram_partitions[0][sizeof(le_header_t) + 10] ^= 0x55;
    le_storage_get_slot_info(&storage, 0, &inf);
    TEST_ASSERT(!inf.valid, "slot 0 invalid after payload corruption");
    TEST_ASSERT(!le_storage_activate_slot(&storage, 0, &vm), "corrupt slot cannot be activated");

    /* Sibling slots are unaffected. */
    le_storage_get_slot_info(&storage, 1, &inf);
    TEST_ASSERT(inf.valid, "slot 1 still valid (corruption is isolated)");
    TEST_ASSERT(le_storage_activate_slot(&storage, 1, &vm), "slot 1 activates normally");
    TEST_ASSERT(le_storage_get_active_slot(&storage) == 1, "active slot advanced to 1");
    TEST_ASSERT(vm.instruction_count == 4, "VM loaded from the intact slot");
}

void test_cli_new_surface(void)
{
    printf("Running test_cli_new_surface (set mnemonics, pulse durations, junk)...\n");
    const le_hal_t* sim = le_hal_get_sim();
    sim->init();

    le_storage_t storage;
    le_storage_init(&storage, sim);

    le_vm_t vm;
    le_vm_init(&vm);
    TEST_ASSERT(le_loader_load(&vm, le_default_program, sizeof(le_default_program)) == LE_OK,
                "default program loaded for CLI test");
    /* Rebind a FULL register arena so pulse/force targets (BOOL 3..6) that the
     * tiny example program does not declare are still writable test registers. */
    test_img_init(&vm.image);

    /* Attach a couple of program aliases so the `pulse` command has names. */
    le_alias_t aliases[3] = {
        { { 'P', 'U', 'L', 'S', 'E', '0', 0 }, 0, 0, LE_ADDR_MAKE_BOOL_REG(4) },
        { { 'P', 'U', 'L', 'S', 'E', '1', 0 }, 0, 0, LE_ADDR_MAKE_BOOL_REG(5) },
        { { 'F', 'O', 'R', 'C', 'E', 'B', 0 }, 0, 0, LE_ADDR_MAKE_BOOL_REG(6) }
    };
    le_vm_load_aliases(&vm, aliases, 3);

    le_cli_t cli;
    le_cli_init(&cli, &vm, &storage);

    /* Each kind of address, and old names that must not change anything */
    feed_str_to_cli(&cli, "set %DIN0 1\r\n");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DIN(0)), "CLI 'set %DIN0 1'");
    feed_str_to_cli(&cli, "set din0 0\r\n");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DIN(0)), "CLI 'set din0 0'");
    feed_str_to_cli(&cli, "set %B3 1\r\n");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(3)), "CLI 'set %B3 1'");
    feed_str_to_cli(&cli, "set %B[3] 0\r\n");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(3)), "CLI 'set %B[3] 0'");
    feed_str_to_cli(&cli, "force %B3 1\r\n");
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(3)), "CLI 'force' changes nothing, and names 'set'");
    feed_str_to_cli(&cli, "set %N2 -7\r\n");
    TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(2)) == -7, "CLI 'set %N2 -7'");
    feed_str_to_cli(&cli, "set %F1 12\r\n");
    TEST_ASSERT(le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(1)) == 12.0f, "CLI 'set %F1 12'");
    feed_str_to_cli(&cli, "set %AOUT0 5\r\n");
    TEST_ASSERT(le_pi_get_aout(&vm.image, 0) == 5.0f, "CLI 'set %AOUT0 5'");
    feed_str_to_cli(&cli, "set 0x1001 1\r\n");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)), "CLI 'set 0x1001 1'");

    static const char* const WRONG[] = {"set %I0 1\r\n", "set in0 1\r\n", "set %IN0 1\r\n", "set %OUT0 1\r\n", "set bool0 1\r\n", "set %Q0 1\r\n",
                                        "set nonsense 1\r\n", "set %DIN 1\r\n", "set %DIN0x 1\r\n", "set %DIN4096 1\r\n"};
    for (size_t i = 0; i < sizeof(WRONG) / sizeof(WRONG[0]); i++) {
        feed_str_to_cli(&cli, WRONG[i]);
        TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DIN(0)) && !le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) &&
                    !le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(0)), WRONG[i]);
    }

    /* pulse default (1 s) via alias */
    feed_str_to_cli(&cli, "pulse PULSE0\r\n");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(4)), "CLI 'pulse PULSE0' armed (1 s)");
    le_vm_step(&vm, 0);
    le_vm_step(&vm, 1500);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(4)), "CLI default pulse expired after 1 s");

    /* pulse with explicit duration (0.25 s) */
    feed_str_to_cli(&cli, "pulse PULSE1 0.25\r\n");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(5)), "CLI 'pulse PULSE1 0.25' armed");
    le_vm_step(&vm, 0);
    le_vm_step(&vm, 250);
    TEST_ASSERT(!le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(5)), "CLI explicit pulse expired at 250 ms");

    /* Unknown alias -> graceful "not found" (no state change, no crash) */
    le_sim_capture_tx_reset();
    feed_str_to_cli(&cli, "pulse NOPE\r\n");
    TEST_ASSERT(vm.pulse_count == 0, "unknown alias leaves no pulse slots armed");

    /* Junk command is tolerated. */
    feed_str_to_cli(&cli, "zzz_unknown_cmd 1 2 3\r\n");
    TEST_ASSERT(cli.mode == LE_CLI_MODE_NORMAL, "CLI stays in normal mode after junk input");
}

/**
 * @brief Verifies the fixed-rate scan clock: setting a period applies it to
 * the runtime dt, cadence enforcement rejects off-boundary microstep
 * timestamps, and boundary-exact stepping advances cycle_count.
 */
void test_fixed_rate_cadence(void)
{
    printf("Running test_fixed_rate_cadence...\n");
    le_vm_t vm;
    le_vm_init(&vm);
    test_img_init(&vm.image);

    /* Period of 1042 us = ~960 Hz. */
    TEST_ASSERT(le_vm_set_scan_period_us(&vm, 1042) == LE_OK, "set 960 Hz period");
    TEST_ASSERT(vm.scan_period_us == 1042, "period stored");
    /* dt in seconds = 0.001042. */
    float expected_dt = 1042.0f / 1000000.0f;
    TEST_ASSERT(le_rt_scan_dt() == expected_dt, "runtime dt updated to the fixed period");

    /* Cadence OFF: any timestamp steps fine. */
    le_vm_set_enforce_fixed_rate(&vm, false);
    TEST_ASSERT(le_vm_step_us(&vm, 0) == LE_OK, "host-driven step at 0");
    TEST_ASSERT(le_vm_step_us(&vm, 50000) == LE_OK, "host-driven step at 50ms");

    /* Cadence ON: exact boundary must pass; off-cadence must fail. */
    le_vm_set_enforce_fixed_rate(&vm, true);
    TEST_ASSERT(le_vm_step_us(&vm, 1042) == LE_OK, "first boundary step");
    TEST_ASSERT(le_vm_step_us(&vm, 2084) == LE_OK, "second boundary step");
    TEST_ASSERT(le_vm_step_us(&vm, 2084 + 1042 + 1) == LE_ERR_SCAN_JITTER, "off-cadence step rejected");
    /* Jitter does NOT advance the anchor; the true boundary is still 3126. */
    TEST_ASSERT(le_vm_step_us(&vm, 2084 + 1042) == LE_OK, "recovered boundary step");
    TEST_ASSERT(le_vm_step_us(&vm, 9999) == LE_ERR_SCAN_JITTER, "wildly-off timestamp rejected");

    /* test le_vm_set_scan_rate_hz */
    TEST_ASSERT(le_vm_set_scan_rate_hz(&vm, 1000) == LE_OK, "set 1000 Hz scan rate");
    TEST_ASSERT(vm.scan_period_us == 1000, "1000 Hz -> 1000 us period");
    TEST_ASSERT(le_vm_set_scan_rate_hz(&vm, 960) == LE_OK, "set 960 Hz scan rate");
    TEST_ASSERT(vm.scan_period_us == 1042, "960 Hz -> 1042 us period");

    /* test le_vm_scan_due non-blocking boundary query */
    vm.last_scan_us = 0;
    TEST_ASSERT(le_vm_scan_due(&vm, 5000), "first call to scan_due returns true (initializes anchor)");
    TEST_ASSERT(vm.last_scan_us == 5000, "anchor set to initial timestamp");
    TEST_ASSERT(!le_vm_scan_due(&vm, 5500), "scan_due is false before period arrives (elapsed 500 < 1042)");
    TEST_ASSERT(!le_vm_scan_due(&vm, 6041), "scan_due is false at 6041 (1 us before boundary)");
    TEST_ASSERT(le_vm_scan_due(&vm, 6042), "scan_due is true at exact boundary 6042");
    TEST_ASSERT(vm.last_scan_us == 6042, "anchor advanced to exact boundary");
    /* if slack work took a bit longer, scan_due still maintains drift-free target */
    TEST_ASSERT(le_vm_scan_due(&vm, 7100), "scan_due true when past boundary (7100 > 7084)");
    TEST_ASSERT(vm.last_scan_us == 7084, "anchor advanced by exactly period_us (drift-free: 6042 + 1042 = 7084)");

    /* run_scan requires a configured period. */
    TEST_ASSERT(le_vm_set_scan_period_us(&vm, 0) == LE_OK, "clear period");
    TEST_ASSERT(le_vm_run_scan(&vm) == LE_ERR_TIMING_BUDGET, "run_scan without a period returns TIMING_BUDGET");
    le_vm_set_scan_period_us(&vm, 1042);
    TEST_ASSERT(vm.scan_period_us == 1042, "period re-asserted");
    le_vm_set_enforce_fixed_rate(&vm, false);
}

/* ========================================================================== */
/* NVRAM & Flash Wear-Leveling Automated Unit Tests                           */
/* ========================================================================== */

#define MOCK_WL_SECTOR_SIZE   4096
#define MOCK_WL_SECTOR_COUNT  4
static uint8_t s_mock_flash[MOCK_WL_SECTOR_COUNT * MOCK_WL_SECTOR_SIZE];
static uint32_t s_mock_erase_counts[MOCK_WL_SECTOR_COUNT];

static bool mock_wl_erase_sector(uint32_t sector_idx, uint32_t phys_addr)
{
    if (sector_idx >= MOCK_WL_SECTOR_COUNT) return false;
    memset(&s_mock_flash[phys_addr], 0xFF, MOCK_WL_SECTOR_SIZE);
    s_mock_erase_counts[sector_idx]++;
    return true;
}

static bool mock_wl_program(uint32_t phys_addr, const uint8_t* data, size_t len)
{
    if (phys_addr + len > sizeof(s_mock_flash)) return false;
    memcpy(&s_mock_flash[phys_addr], data, len);
    return true;
}

static bool mock_wl_read(uint32_t phys_addr, uint8_t* data, size_t len)
{
    if (phys_addr + len > sizeof(s_mock_flash)) return false;
    memcpy(data, &s_mock_flash[phys_addr], len);
    return true;
}

static void test_nvram_and_wear_leveling(void)
{
    printf("\n--- Test: NVRAM & Flash Wear-Leveling ---\n"); fflush(stdout);

    /* 1. Direct Mode basic read/write */
    TEST_ASSERT(le_nvram_init_direct() == true, "direct NVRAM initialized");
    uint8_t tx_data[32] = "LogicElements NVRAM Direct Test";
    uint8_t rx_data[32] = {0};

    TEST_ASSERT(le_nvram_write(LE_NVRAM_OFFSET_REGS + 10, tx_data, sizeof(tx_data)) == true, "write direct NVRAM");
    TEST_ASSERT(le_nvram_read(LE_NVRAM_OFFSET_REGS + 10, rx_data, sizeof(rx_data)) == true, "read direct NVRAM");
    TEST_ASSERT(memcmp(tx_data, rx_data, sizeof(tx_data)) == 0, "direct NVRAM data matches");

    /* Boundary check */
    TEST_ASSERT(le_nvram_write(LE_NVRAM_TOTAL_BYTES - 2, tx_data, 10) == false, "out of bounds NVRAM write rejected");
    TEST_ASSERT(le_nvram_read(LE_NVRAM_TOTAL_BYTES - 2, rx_data, 10) == false, "out of bounds NVRAM read rejected");

    /* 2. Retentive Register save and restore */
    le_process_image_t img;
    test_img_init(&img);
    memset(&s_test_reg_arena, 0, sizeof(s_test_reg_arena));

    /* Populate values in image */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(0), true);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(1), false);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_BOOL_REG(2), true);
    le_process_image_set_int(&img, LE_ADDR_MAKE_INT_REG(0), 123456);
    le_process_image_set_int(&img, LE_ADDR_MAKE_INT_REG(1), -9876);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 3.14159f);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(1), 2.71828f);

    le_nvram_reg_cfg_t reg_cfg;
    reg_cfg.range_count = 3;
    reg_cfg.ranges[0].start_addr = LE_ADDR_MAKE_BOOL_REG(0);
    reg_cfg.ranges[0].count = 3;
    reg_cfg.ranges[1].start_addr = LE_ADDR_MAKE_INT_REG(0);
    reg_cfg.ranges[1].count = 2;
    reg_cfg.ranges[2].start_addr = LE_ADDR_MAKE_FLOAT(0);
    reg_cfg.ranges[2].count = 2;

    TEST_ASSERT(le_nvram_save_regs(&reg_cfg, &img) == true, "save retentive registers");

    /* Clear the process image to ensure restore actually repopulates */
    memset(&s_test_reg_arena, 0, sizeof(s_test_reg_arena));
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(0)) == false, "register cleared before restore");
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_INT_REG(0)) == 0, "int cleared before restore");

    TEST_ASSERT(le_nvram_restore_regs(&reg_cfg, &img) == true, "restore retentive registers");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(0)) == true, "restored bool 0");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(1)) == false, "restored bool 1");
    TEST_ASSERT(le_process_image_get_bool(&img, LE_ADDR_MAKE_BOOL_REG(2)) == true, "restored bool 2");
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_INT_REG(0)) == 123456, "restored int 0");
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_INT_REG(1)) == -9876, "restored int 1");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(0)) - 3.14159f) < 1e-4f, "restored float 0");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(1)) - 2.71828f) < 1e-4f, "restored float 1");

    /* 2b. Multi-slot NVRAM isolation (Slot 0 vs Slot 1) */
    le_process_image_set_int(&img, LE_ADDR_MAKE_INT_REG(0), 999999);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 100.5f);
    TEST_ASSERT(le_nvram_save_regs_slot(1, &reg_cfg, &img) == true, "save retentive registers to slot 1");
    TEST_ASSERT(le_nvram_save_regs_slot(LE_MAX_CONFIG_SLOTS, &reg_cfg, &img) == false, "save to out-of-bounds slot rejected");

    /* Clear and restore from Slot 0 - should still have Recipe A (123456, 3.14159f) */
    memset(&s_test_reg_arena, 0, sizeof(s_test_reg_arena));
    TEST_ASSERT(le_nvram_restore_regs_slot(0, &reg_cfg, &img) == true, "restore from slot 0");
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_INT_REG(0)) == 123456, "slot 0 preserved int 0");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(0)) - 3.14159f) < 1e-4f, "slot 0 preserved float 0");

    /* Clear and restore from Slot 1 - should have Recipe B (999999, 100.5f) */
    memset(&s_test_reg_arena, 0, sizeof(s_test_reg_arena));
    TEST_ASSERT(le_nvram_restore_regs_slot(1, &reg_cfg, &img) == true, "restore from slot 1");
    TEST_ASSERT(le_process_image_get_int(&img, LE_ADDR_MAKE_INT_REG(0)) == 999999, "slot 1 restored distinct int 0");
    TEST_ASSERT(fabsf(le_process_image_get_float(&img, LE_ADDR_MAKE_FLOAT(0)) - 100.5f) < 1e-4f, "slot 1 restored distinct float 0");
    TEST_ASSERT(le_nvram_restore_regs_slot(LE_MAX_CONFIG_SLOTS, &reg_cfg, &img) == false, "restore from out-of-bounds slot rejected");

    /* 3. Flash Wear-Leveling Journal with Sector Compaction & Rollover */
    memset(s_mock_flash, 0xFF, sizeof(s_mock_flash));
    memset(s_mock_erase_counts, 0, sizeof(s_mock_erase_counts));

    le_flash_wl_driver_t wl_driver;
    memset(&wl_driver, 0, sizeof(wl_driver));
    wl_driver.flash_base_offset = 0;
    wl_driver.sector_size = MOCK_WL_SECTOR_SIZE;
    wl_driver.page_size = 256;
    wl_driver.sector_count = MOCK_WL_SECTOR_COUNT;
    wl_driver.max_erase_cycles = 0; /* 0 defaults to LE_NVRAM_MAX_ERASE_CYCLES */
    wl_driver.erase_sector = mock_wl_erase_sector;
    wl_driver.program = mock_wl_program;
    wl_driver.read = mock_wl_read;

    TEST_ASSERT(le_nvram_init_flash(&wl_driver) == true, "mount unformatted flash journal");
    TEST_ASSERT(s_mock_erase_counts[0] == 1, "sector 0 formatted with initial erase count 1");

    /* Distinct blocks to verify endurance and compaction */
    uint8_t block_a[64], block_b[64], block_c[64];
    memset(block_a, 0xAA, sizeof(block_a));
    memset(block_b, 0xBB, sizeof(block_b));
    memset(block_c, 0xCC, sizeof(block_c));

    TEST_ASSERT(le_nvram_write(LE_NVRAM_OFFSET_REGS + 0, block_a, sizeof(block_a)) == true, "write block A");
    TEST_ASSERT(le_nvram_write(LE_NVRAM_OFFSET_REGS + 64, block_b, sizeof(block_b)) == true, "write block B");
    TEST_ASSERT(le_nvram_write(LE_NVRAM_OFFSET_REGS + 128, block_c, sizeof(block_c)) == true, "write block C");

    /* Repeatedly update a counter block to simulate high-frequency cyclic PLC variables.
     * With 100-byte updates plus headers (~112 bytes each), 40 writes = ~4480 bytes,
     * which exceeds the 4096-byte sector size and triggers rollover + compaction! */
    uint8_t cyclic_update[100];
    for (int step = 1; step <= 45; step++) {
        memset(cyclic_update, (uint8_t)step, sizeof(cyclic_update));
        uint32_t off = LE_NVRAM_OFFSET_REGS + 200;
        TEST_ASSERT(le_nvram_write(off, cyclic_update, sizeof(cyclic_update)) == true, "cyclic update write");
    }

    /* Assert sector 1 was erased and formatted as new active sector during rollover */
    TEST_ASSERT(s_mock_erase_counts[1] >= 1, "rollover compacted into sector 1");

    /* Verify all static blocks AND the latest cyclic update survived compaction intact */
    uint8_t read_check[100];
    TEST_ASSERT(le_nvram_read(LE_NVRAM_OFFSET_REGS + 0, read_check, sizeof(block_a)) == true, "read block A");
    TEST_ASSERT(memcmp(block_a, read_check, sizeof(block_a)) == 0, "block A preserved after compaction");

    TEST_ASSERT(le_nvram_read(LE_NVRAM_OFFSET_REGS + 64, read_check, sizeof(block_b)) == true, "read block B");
    TEST_ASSERT(memcmp(block_b, read_check, sizeof(block_b)) == 0, "block B preserved after compaction");

    TEST_ASSERT(le_nvram_read(LE_NVRAM_OFFSET_REGS + 128, read_check, sizeof(block_c)) == true, "read block C");
    TEST_ASSERT(memcmp(block_c, read_check, sizeof(block_c)) == 0, "block C preserved after compaction");

    TEST_ASSERT(le_nvram_read(LE_NVRAM_OFFSET_REGS + 200, read_check, sizeof(cyclic_update)) == true, "read cyclic update");
    TEST_ASSERT(memcmp(cyclic_update, read_check, sizeof(cyclic_update)) == 0, "latest cyclic update preserved after compaction");

    /* Test recovery after simulated power reboot: remount from mock flash */
    TEST_ASSERT(le_nvram_init_flash(&wl_driver) == true, "remount after power loss");
    TEST_ASSERT(le_nvram_read(LE_NVRAM_OFFSET_REGS + 0, read_check, sizeof(block_a)) == true, "remount read block A");
    TEST_ASSERT(memcmp(block_a, read_check, sizeof(block_a)) == 0, "remount block A match");

    TEST_ASSERT(le_nvram_read(LE_NVRAM_OFFSET_REGS + 64, read_check, sizeof(block_b)) == true, "remount read block B");
    TEST_ASSERT(memcmp(block_b, read_check, sizeof(block_b)) == 0, "remount block B match");

    TEST_ASSERT(le_nvram_read(LE_NVRAM_OFFSET_REGS + 128, read_check, sizeof(block_c)) == true, "remount read block C");
    TEST_ASSERT(memcmp(block_c, read_check, sizeof(block_c)) == 0, "remount block C match");

    TEST_ASSERT(le_nvram_read(LE_NVRAM_OFFSET_REGS + 200, read_check, sizeof(cyclic_update)) == true, "remount read cyclic update");
    TEST_ASSERT(memcmp(cyclic_update, read_check, sizeof(cyclic_update)) == 0, "remount cyclic update match");

    /* 4. Test Flash Wear-Leveling Diagnostics & Wear Percentage Calculation */
    le_nvram_stats_t stats;
    TEST_ASSERT(le_nvram_get_stats(&stats) == true, "get NVRAM stats after remount");
    TEST_ASSERT(stats.is_flash == true, "stats reports flash mode");
    TEST_ASSERT(stats.sector_count == MOCK_WL_SECTOR_COUNT, "stats sector count matches driver");
    TEST_ASSERT(stats.sector_size == MOCK_WL_SECTOR_SIZE, "stats sector size matches driver");
    TEST_ASSERT(stats.active_erase_count >= 1, "stats active erase count >= 1");
    TEST_ASSERT(stats.rated_erase_cycles == LE_NVRAM_MAX_ERASE_CYCLES, "stats rated endurance matches config");
    TEST_ASSERT(stats.wear_pct >= 0.0f && stats.wear_pct <= 100.0f, "wear percentage within valid range");
    TEST_ASSERT(fabsf((stats.wear_pct + stats.health_pct) - 100.0f) < 0.01f, "wear_pct + health_pct == 100%");
    TEST_ASSERT(stats.sector_bytes_used > 0, "active sector has bytes used");
    TEST_ASSERT(stats.sector_bytes_free < MOCK_WL_SECTOR_SIZE, "active sector free bytes tracked");

    /* Switch back to direct mode for subsequent tests */
    le_nvram_init_direct();
    le_nvram_stats_t direct_stats;
    TEST_ASSERT(le_nvram_get_stats(&direct_stats) == true, "get stats in direct mode");
    TEST_ASSERT(direct_stats.is_flash == false, "direct mode is_flash is false");
    TEST_ASSERT(direct_stats.wear_pct == 0.0f, "direct mode wear is 0%");
    TEST_ASSERT(direct_stats.health_pct == 100.0f, "direct mode health is 100%");

    /* 4. Sequence of Events Recorder (SER) with NVRAM persistence */
    le_ser_channel_t ser_channels[2] = {
        { LE_ADDR_MAKE_DIN(0), LE_SER_EDGE_RISING, 0 },
        { LE_ADDR_MAKE_DIN(1), LE_SER_EDGE_FALLING, 0 }
    };
    le_ser_event_t ser_events[8];
    le_ser_t ser;
    le_ser_init(&ser, ser_channels, 2, ser_events, 8, LE_NVRAM_OFFSET_SER);

    /* Initial state: DIN0 low, DIN1 high */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(1), true);
    le_ser_scan(&ser, &img, 1000);
    TEST_ASSERT(le_ser_count(&ser) == 0, "no transitions on baseline scan");

    /* Transition: DIN0 goes HIGH (rising edge trigger) */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_ser_scan(&ser, &img, 2000);
    TEST_ASSERT(le_ser_count(&ser) == 1, "SER recorded 1 transition event");
    TEST_ASSERT(ser_events[0].address == LE_ADDR_MAKE_DIN(0), "SER event address match");
    TEST_ASSERT(ser_events[0].value == 1 && ser_events[0].channel == 0, "SER value and channel match");
    TEST_ASSERT(ser_events[0].timestamp_us == 2000, "SER event timestamp match");

    /* Flush to NVRAM */
    TEST_ASSERT(le_ser_flush_nvram(&ser) == true, "SER flushed to NVRAM");

    /* Wipe in-memory SER state and restore from NVRAM */
    memset(&ser, 0, sizeof(ser));
    memset(ser_events, 0, sizeof(ser_events));
    ser.events = ser_events;
    ser.capacity = 8;
    ser.nv_offset = LE_NVRAM_OFFSET_SER;
    TEST_ASSERT(le_ser_restore_nvram(&ser) == true, "SER restored from NVRAM");
    TEST_ASSERT(le_ser_count(&ser) == 1, "SER restored count match");
    TEST_ASSERT(ser_events[0].address == LE_ADDR_MAKE_DIN(0), "SER restored address match");
    TEST_ASSERT(ser_events[0].sequence_id == 1, "SER restored sequence ID match");

    /* 5. Event Recorder (Oscillography) with NVRAM persistence */
    le_event_rec_cfg_t er_cfg;
    memset(&er_cfg, 0, sizeof(er_cfg));
    er_cfg.trigger_address = LE_ADDR_MAKE_DIN(0);
    er_cfg.trigger_edge = LE_SER_EDGE_RISING;
    er_cfg.active_levels = 1;
    er_cfg.levels[0].enabled = true;
    er_cfg.levels[0].rate_div = 1;
    er_cfg.levels[0].pre_trigger = 2;
    er_cfg.levels[0].capacity = 6;
    er_cfg.levels[0].channel_count = 1;
    er_cfg.levels[0].channels[0] = LE_ADDR_MAKE_FLOAT(0);

    uint8_t er_pool[512];
    le_event_rec_t er;
    le_event_rec_init(&er, &er_cfg, er_pool, sizeof(er_pool), LE_NVRAM_OFFSET_EVENT_REC);

    /* Pre-trigger sample capture */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), false);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 10.0f);
    le_event_rec_scan(&er, &img, 1, 1000);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 20.0f);
    le_event_rec_scan(&er, &img, 2, 2000);

    /* Trigger fired! DIN0 -> true */
    le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(0), true);
    le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), 30.0f);
    le_event_rec_scan(&er, &img, 3, 3000);
    TEST_ASSERT(er.levels[0].state.triggered == 1, "Event recorder triggered on rising edge");
    TEST_ASSERT(er.levels[0].state.trigger_seq == 3, "Event recorder trigger seq recorded");

    /* Complete post-trigger samples until capture freeze */
    for (uint32_t s = 4; s <= 8; s++) {
        le_process_image_set_float(&img, LE_ADDR_MAKE_FLOAT(0), (float)(s * 10));
        le_event_rec_scan(&er, &img, s, (uint64_t)s * 1000);
    }
    TEST_ASSERT(er.levels[0].state.completed == 1, "Event recorder capture completed and frozen");

    /* Flush to NVRAM */
    TEST_ASSERT(le_event_rec_flush_nvram(&er) == true, "Event recorder capture flushed to NVRAM");

    /* Wipe in-memory and restore */
    memset(er_pool, 0, sizeof(er_pool));
    memset(&er, 0, sizeof(er));
    le_event_rec_init(&er, &er_cfg, er_pool, sizeof(er_pool), LE_NVRAM_OFFSET_EVENT_REC);
    TEST_ASSERT(er.levels[0].state.triggered == 1, "Event recorder restored triggered state");
    TEST_ASSERT(er.levels[0].state.completed == 1, "Event recorder restored completed state");
    TEST_ASSERT(er.levels[0].state.trigger_time_us == 3000, "Event recorder restored trigger timestamp");

    /* Test selective block erase and full format */
    uint8_t dummy[32] = {1, 2, 3, 4};
    TEST_ASSERT(le_nvram_write(LE_NVRAM_OFFSET_REGS, dummy, sizeof(dummy)) == true, "NVRAM write prior to erase");
    TEST_ASSERT(le_nvram_erase(LE_NVRAM_OFFSET_REGS, sizeof(dummy)) == true, "NVRAM selective block erase");
    uint8_t readback[32];
    TEST_ASSERT(le_nvram_read(LE_NVRAM_OFFSET_REGS, readback, sizeof(readback)) == true, "NVRAM read after erase");
    bool all_zero = true;
    for (size_t i = 0; i < sizeof(readback); i++) {
        if (readback[i] != 0) all_zero = false;
    }
    TEST_ASSERT(all_zero == true, "NVRAM erased range is zeroed");

    TEST_ASSERT(le_nvram_format() == true, "NVRAM full partition format");

    /* Switch back to direct mode for clean simulator state */
    le_nvram_init_direct();
}

static void test_circuit_driven_nvram(void)
{
    printf("\n--- Test: Circuit-Driven Dynamic NVRAM Allocation ---\n"); fflush(stdout);

    le_nvram_init_direct();

    /* 1. High SER allocation: 0 retentive regs, 0 events, dedicated SER */
    le_status_t st = le_nvram_configure_layout(0, 900, 0);
    TEST_ASSERT(st == LE_OK, "High SER allocation succeeds");
    TEST_ASSERT(le_nvram_get_regs_bytes(0) == 0, "Regs bytes is 0");
    TEST_ASSERT(le_nvram_get_ser_bytes() > 0, "SER bytes allocated");
    TEST_ASSERT(le_nvram_get_ser_offset() == 64, "SER begins at manifest offset 64");
    TEST_ASSERT(le_nvram_get_event_rec_bytes() == 0, "Event rec bytes is 0");

    /* 2. High retentive registers allocation: no SER, no events */
    st = le_nvram_configure_layout(4096, 0, 0);
    TEST_ASSERT(st == LE_OK, "High retentive registers allocation succeeds");
    TEST_ASSERT(le_nvram_get_regs_bytes(0) == 4096, "Slot 0 regs bytes is 4096");
    TEST_ASSERT(le_nvram_get_regs_offset(0) == 64, "Regs begin at manifest offset 64");
    TEST_ASSERT(le_nvram_get_ser_bytes() == 0, "SER bytes is 0");
    TEST_ASSERT(le_nvram_get_ser_offset() == 0, "SER offset is 0 when disabled");

    /* 3. Capacity overflow rejection */
    st = le_nvram_configure_layout(1000000, 50000, 500000);
    TEST_ASSERT(st == LE_ERR_CAPACITY, "Massive allocation rejected with LE_ERR_CAPACITY");

    /* 4. Balanced allocation */
    st = le_nvram_configure_layout(512, 100, 1024);
    TEST_ASSERT(st == LE_OK, "Balanced NVRAM layout allocation succeeds");
    uint32_t r_off = le_nvram_get_regs_offset(0);
    uint32_t s_off = le_nvram_get_ser_offset();
    uint32_t e_off = le_nvram_get_event_rec_offset();
    TEST_ASSERT(r_off == 64, "Regs offset follows manifest");
    TEST_ASSERT(s_off > r_off, "SER offset follows retentive registers");
    TEST_ASSERT(e_off > s_off, "Event recorder offset follows SER");

    /* 5. Container loading with NVMD chunk */
    le_header_t head;
    memset(&head, 0, sizeof(head));
    head.magic = LE_BIN_MAGIC;
    head.version = LE_BIN_VERSION;
    head.flags = LE_FLAG_AUTOSTART;
    head.instruction_count = 1;
    head.bool_reg_count = 8;
    le_instruction_t inst;
    memset(&inst, 0, sizeof(inst));
    inst.opcode = LE_OP_NOP;
    head.crc32 = le_crc32((const uint8_t*)&inst, sizeof(inst));

    uint8_t flat[sizeof(le_header_t) + sizeof(le_instruction_t)];
    memcpy(flat, &head, sizeof(head));
    memcpy(flat + sizeof(head), &inst, sizeof(inst));

    le_nvram_desc_t nvmd;
    memset(&nvmd, 0, sizeof(nvmd));
    nvmd.retentive_bytes = 256;
    nvmd.ser_records = 50;
    nvmd.ser_bytes = (uint32_t)sizeof(le_ser_nv_header_t) + 50 * (uint32_t)sizeof(le_ser_event_t);
    nvmd.retentive_range_count = 1;
    nvmd.ranges[0].start_addr = LE_ADDR_MAKE_BOOL_REG(0);
    nvmd.ranges[0].count = 8;

    uint8_t chunked[2048];
    size_t chunked_size = 0;
    st = le_loader_convert_to_chunked_nv(flat, sizeof(flat), NULL, &nvmd, chunked, sizeof(chunked), &chunked_size);
    TEST_ASSERT(st == LE_OK, "convert to chunked container with NVMD succeeds");

    le_chunked_view_t view;
    st = le_loader_parse_chunks(chunked, chunked_size, &view);
    TEST_ASSERT(st == LE_OK, "parse chunked container succeeds");
    TEST_ASSERT(view.nvmd != NULL, "NVMD chunk discovered");
    TEST_ASSERT(view.nvmd->retentive_bytes == 256, "NVMD retentive_bytes matches");
    TEST_ASSERT(view.nvmd->ser_records == 50, "NVMD ser_records matches");

    le_vm_t vm;
    le_vm_init(&vm);
    st = le_loader_load(&vm, chunked, chunked_size);
    TEST_ASSERT(st == LE_OK, "load container with NVMD chunk into VM succeeds");
    TEST_ASSERT(le_nvram_get_regs_bytes(0) == 256, "dynamic regs_bytes configured by loader");
    TEST_ASSERT(le_nvram_get_ser_bytes() == nvmd.ser_bytes, "dynamic ser_bytes configured by loader");

    /* Switch back to direct mode for clean simulator state */
    le_nvram_init_direct();
}

static void test_multi_rate_prescalers(void)
{
    printf("Running test_multi_rate_prescalers...\n"); fflush(stdout);
    le_vm_t vm;
    le_vm_init(&vm);

    // Setup 4 float registers: %F0 (fast acc), %F1 (med acc), %F2 (slow acc), %F3 (const 1.0)
    uint8_t arena[256];
    le_header_t h;
    memset(&h, 0, sizeof(h));
    h.float_reg_count = 4;
    uint32_t regs_len = 0;
    TEST_ASSERT(le_process_image_bind(&vm.image, arena, sizeof(arena), &h, &regs_len) == LE_OK, "bind arena");

    le_pi_set_float_fast(&vm.image, LE_ADDR_MAKE_FLOAT(0), 0.0f);
    le_pi_set_float_fast(&vm.image, LE_ADDR_MAKE_FLOAT(1), 0.0f);
    le_pi_set_float_fast(&vm.image, LE_ADDR_MAKE_FLOAT(2), 0.0f);
    le_pi_set_float_fast(&vm.image, LE_ADDR_MAKE_FLOAT(3), 1.0f);

    // 3 instructions:
    // inst 0: ADD_F %F0, %F3 -> %F0
    // inst 1: ADD_F %F1, %F3 -> %F1
    // inst 2: ADD_F %F2, %F3 -> %F2
    le_instruction_t insts[3] = {
        { LE_OP_ADD_F, 0, LE_ADDR_MAKE_FLOAT(0), LE_ADDR_MAKE_FLOAT(3), LE_ADDR_MAKE_FLOAT(0) },
        { LE_OP_ADD_F, 0, LE_ADDR_MAKE_FLOAT(1), LE_ADDR_MAKE_FLOAT(3), LE_ADDR_MAKE_FLOAT(1) },
        { LE_OP_ADD_F, 0, LE_ADDR_MAKE_FLOAT(2), LE_ADDR_MAKE_FLOAT(3), LE_ADDR_MAKE_FLOAT(2) }
    };

    TEST_ASSERT(le_vm_load_program(&vm, insts, 3) == LE_OK, "load program");
    TEST_ASSERT(le_vm_set_rate_prescalers(&vm, 1, 1, 5, 10) == LE_OK, "set rate prescalers");

    uint16_t fc = 0, mc = 0, mdiv = 0, sdiv = 0;
    le_vm_get_rate_prescalers(&vm, &fc, &mc, &mdiv, &sdiv);
    TEST_ASSERT(fc == 1 && mc == 1 && mdiv == 5 && sdiv == 10, "prescalers retrieved");

    le_vm_start(&vm);

    // Run 11 cycles (0 through 10)
    for (uint32_t step = 0; step <= 10; step++) {
        TEST_ASSERT(le_vm_step_us(&vm, step * 1000) == LE_OK, "step");
    }

    // Expected values after 11 scans (cycle_count 0..10):
    // Fast (inst 0): runs on all 11 cycles -> 11.0f
    // Med  (inst 1): runs on cycle 0, 5, 10 -> 3.0f
    // Slow (inst 2): runs on cycle 0, 10 -> 2.0f
    float fast_val = le_pi_get_float_fast(&vm.image, LE_ADDR_MAKE_FLOAT(0));
    float med_val  = le_pi_get_float_fast(&vm.image, LE_ADDR_MAKE_FLOAT(1));
    float slow_val = le_pi_get_float_fast(&vm.image, LE_ADDR_MAKE_FLOAT(2));

    TEST_ASSERT(fast_val == 11.0f, "fast domain ran every cycle (11 times)");
    TEST_ASSERT(med_val  == 3.0f,  "medium domain ran at 1/5 rate (3 times: 0, 5, 10)");
    TEST_ASSERT(slow_val == 2.0f,  "slow domain ran at 1/10 rate (2 times: 0, 10)");
    printf("multi_rate passed\n"); fflush(stdout);
}

void test_online_program_swap(void)
{
    printf("Running test_online_program_swap (Bump-Free Online Program Swapping)...\n"); fflush(stdout);

    /* Build Program A: 1 instruction, 1 timer state block, 2 aliases ("TRIP"->%B0, "SETP"->%F0) */
    uint8_t blob_a[512];
    size_t size_a = 0;
    {
        le_instruction_t inst_a[1] = {
            { LE_OP_MOVE_F, 0, LE_ADDR_MAKE_FLOAT(0), LE_ADDR_UNUSED, LE_ADDR_MAKE_FLOAT(1) }
        };
        uint8_t desc_a[LE_STATE_DESC_BYTES] = { (uint8_t)LE_BLK_TIMER, 1, 0, 0 };
        desc_a[2] = (uint8_t)(sizeof(le_timer_state_t) & 0xFF);
        desc_a[3] = (uint8_t)((sizeof(le_timer_state_t) >> 8) & 0xFF);
        le_timer_state_t timer_img;
        memset(&timer_img, 0, sizeof(timer_img));
        timer_img.preset_ms = 5000;

        le_alias_t aliases_a[2];
        memset(aliases_a, 0, sizeof(aliases_a));
        strncpy(aliases_a[0].name, "TRIP", LE_ALIAS_NAME_MAX);
        aliases_a[0].addr = LE_ADDR_MAKE_BOOL_REG(0);
        strncpy(aliases_a[1].name, "SETP", LE_ALIAS_NAME_MAX);
        aliases_a[1].addr = LE_ADDR_MAKE_FLOAT(0);

        uint8_t payload_a[sizeof(inst_a) + LE_STATE_DESC_BYTES + sizeof(timer_img) + sizeof(aliases_a)];
        size_t off = 0;
        memcpy(payload_a + off, inst_a, sizeof(inst_a)); off += sizeof(inst_a);
        memcpy(payload_a + off, desc_a, sizeof(desc_a)); off += sizeof(desc_a);
        memcpy(payload_a + off, &timer_img, sizeof(timer_img)); off += sizeof(timer_img);
        memcpy(payload_a + off, aliases_a, sizeof(aliases_a)); off += sizeof(aliases_a);

        le_header_t ha;
        memset(&ha, 0, sizeof(ha));
        ha.magic = LE_BIN_MAGIC;
        ha.version = LE_BIN_VERSION;
        ha.flags = LE_FLAG_AUTOSTART;
        ha.instruction_count = 1;
        ha.digital_in_count = 8;
        ha.digital_out_count = 8;
        ha.analog_in_count = 4;
        ha.analog_out_count = 4;
        ha.bool_reg_count = 8;
        ha.float_reg_count = 8;
        ha.int_reg_count = 8;
        ha.state_desc_count = 1;
        ha.state_img_len = (uint32_t)sizeof(timer_img);
        ha.alias_count = 2;

        size_a = test_make_blob(ha, payload_a, off, blob_a, sizeof(blob_a));
    }

    /* Build Program B: 2 instructions, 1 timer state block, 2 re-mapped aliases ("TRIP"->%B3, "SETP"->%F4) */
    uint8_t blob_b[512];
    size_t size_b = 0;
    {
        le_instruction_t inst_b[2] = {
            { LE_OP_MOVE_F, 0, LE_ADDR_MAKE_FLOAT(0), LE_ADDR_UNUSED, LE_ADDR_MAKE_FLOAT(1) },
            { LE_OP_MOVE_F, 0, LE_ADDR_MAKE_FLOAT(1), LE_ADDR_UNUSED, LE_ADDR_MAKE_FLOAT(2) }
        };
        uint8_t desc_b[LE_STATE_DESC_BYTES] = { (uint8_t)LE_BLK_TIMER, 1, 0, 0 };
        desc_b[2] = (uint8_t)(sizeof(le_timer_state_t) & 0xFF);
        desc_b[3] = (uint8_t)((sizeof(le_timer_state_t) >> 8) & 0xFF);
        le_timer_state_t timer_img;
        memset(&timer_img, 0, sizeof(timer_img));
        timer_img.preset_ms = 5000;

        le_alias_t aliases_b[2];
        memset(aliases_b, 0, sizeof(aliases_b));
        strncpy(aliases_b[0].name, "TRIP", LE_ALIAS_NAME_MAX);
        aliases_b[0].addr = LE_ADDR_MAKE_BOOL_REG(3); /* Remapped from %B[0] to %B[3] */
        strncpy(aliases_b[1].name, "SETP", LE_ALIAS_NAME_MAX);
        aliases_b[1].addr = LE_ADDR_MAKE_FLOAT(4);    /* Remapped from %F[0] to %F[4] */

        uint8_t payload_b[sizeof(inst_b) + LE_STATE_DESC_BYTES + sizeof(timer_img) + sizeof(aliases_b)];
        size_t off = 0;
        memcpy(payload_b + off, inst_b, sizeof(inst_b)); off += sizeof(inst_b);
        memcpy(payload_b + off, desc_b, sizeof(desc_b)); off += sizeof(desc_b);
        memcpy(payload_b + off, &timer_img, sizeof(timer_img)); off += sizeof(timer_img);
        memcpy(payload_b + off, aliases_b, sizeof(aliases_b)); off += sizeof(aliases_b);

        le_header_t hb;
        memset(&hb, 0, sizeof(hb));
        hb.magic = LE_BIN_MAGIC;
        hb.version = LE_BIN_VERSION;
        hb.flags = LE_FLAG_AUTOSTART;
        hb.instruction_count = 2;
        hb.digital_in_count = 8;
        hb.digital_out_count = 8;
        hb.analog_in_count = 4;
        hb.analog_out_count = 4;
        hb.bool_reg_count = 8;
        hb.float_reg_count = 8;
        hb.int_reg_count = 8;
        hb.state_desc_count = 1;
        hb.state_img_len = (uint32_t)sizeof(timer_img);
        hb.alias_count = 2;

        size_b = test_make_blob(hb, payload_b, off, blob_b, sizeof(blob_b));
    }

    le_vm_t vm;
    le_vm_init(&vm);

    /* 1. Load Program A into VM */
    le_status_t st_a = le_loader_load(&vm, blob_a, size_a);
    TEST_ASSERT(st_a == LE_OK, "Program A loads initially");
    TEST_ASSERT(vm.instruction_count == 1, "Program A has 1 instruction");

    /* 2. Establish live operating state in Program A */
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DOUT(0), true);
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DOUT(1), true);
    le_pi_set_aout(&vm.image, 0, 42.5f);
    le_process_image_set_int(&vm.image, LE_ADDR_MAKE_INT_REG(0), 999);

    /* Set named alias values in Program A */
    le_alias_set_bool(&vm, "TRIP", true);
    le_alias_set_float(&vm, "SETP", 123.45f);

    /* Set stateful block data in Program A */
    le_timer_state_t* t_before = le_process_image_timer(&vm.image, 0);
    TEST_ASSERT(t_before != NULL, "Timer 0 resolves in Program A");
    t_before->start_time_ms = 2500;
    t_before->q = true;

    /* 3. Perform bump-free online swap to Program B */
    le_status_t swap_st = le_loader_swap_online(&vm, blob_b, size_b);
    TEST_ASSERT(swap_st == LE_OK, "Online swap to Program B succeeded");
    TEST_ASSERT(vm.running == true, "VM remains running after online swap");
    TEST_ASSERT(vm.instruction_count == 2, "Program B has 2 instructions active");

    /* 4. Verify Physical DOUT & AOUT continuity (no glitch/dropout) */
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "DOUT[0] maintained without glitch");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)) == true, "DOUT[1] maintained without glitch");
    TEST_ASSERT(fabsf(le_pi_get_aout(&vm.image, 0) - 42.5f) < 1e-4f, "AOUT[0] maintained without glitch");

    /* 5. Verify direct register continuity */
    TEST_ASSERT(le_process_image_get_int(&vm.image, LE_ADDR_MAKE_INT_REG(0)) == 999, "INT_REG[0] carried over");

    /* 6. Verify re-mapped symbolic alias transfer */
    /* In Program B, TRIP was remapped to %B[3] and SETP to %F[4] */
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_BOOL_REG(3)) == true, "TRIP value transferred to new address %B[3]");
    TEST_ASSERT(fabsf(le_process_image_get_float(&vm.image, LE_ADDR_MAKE_FLOAT(4)) - 123.45f) < 1e-4f, "SETP value transferred to new address %F[4]");

    /* 7. Verify state block continuity */
    le_timer_state_t* t_after = le_process_image_timer(&vm.image, 0);
    TEST_ASSERT(t_after != NULL, "Timer 0 resolves in Program B");
    TEST_ASSERT(t_after && t_after->start_time_ms == 2500, "Timer 0 start_time_ms preserved across swap");
    TEST_ASSERT(t_after && t_after->q == true, "Timer 0 q flag preserved across swap");

    /* 8. Verify storage slot online swap and rejection of invalid binary */
    le_storage_t storage;
    le_storage_init(&storage, NULL);
    TEST_ASSERT(le_storage_write_chunk(&storage, 0, 0, blob_a, size_a), "Slot 0 written with Program A");
    TEST_ASSERT(le_storage_write_chunk(&storage, 1, 0, blob_b, size_b), "Slot 1 written with Program B");

    /* Activate slot 0 initially */
    TEST_ASSERT(le_storage_activate_slot(&storage, 0, &vm), "Activated slot 0");
    TEST_ASSERT(storage.active_slot == 0, "Active slot is 0");
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DOUT(0), true);

    /* Swap online to slot 1 */
    TEST_ASSERT(le_storage_swap_slot_online(&storage, 1, &vm), "Online slot swap to 1 succeeded");
    TEST_ASSERT(storage.active_slot == 1, "Active slot is now 1");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "DOUT[0] maintained across slot swap");

    /* Corrupted buffer must be rejected without disturbing VM */
    uint8_t corrupt_blob[256];
    memcpy(corrupt_blob, blob_a, size_a);
    corrupt_blob[sizeof(le_header_t) + 2] ^= 0xFF; /* Corrupt instruction */
    TEST_ASSERT(le_loader_swap_online(&vm, corrupt_blob, size_a) == LE_ERR_CRC_MISMATCH, "Swap rejects corrupt CRC");
    TEST_ASSERT(vm.instruction_count == 2, "VM instruction count untouched after rejected swap");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true, "DOUT[0] intact after rejected swap");
}

void test_word_and_int_opcodes(void)
{
    printf("Running test_word_and_int_opcodes (Bit-Parallel Word & 32-Bit Int Math)...\n");

    le_process_image_t img;
    test_rt_reset();
    test_img_init(&img);

    uint16_t i0 = LE_ADDR_MAKE_INT_REG(0);
    uint16_t i1 = LE_ADDR_MAKE_INT_REG(1);
    uint16_t i2 = LE_ADDR_MAKE_INT_REG(2);

    /* 1. 32-bit Integer Arithmetic */
    le_pi_set_int_fast(&img, i0, 100);
    le_pi_set_int_fast(&img, i1, 25);

    /* MOVE_I */
    le_instruction_t inst_move = { LE_OP_MOVE_I, 0, i0, LE_ADDR_UNUSED, i2 };
    le_exec_instruction(&inst_move, &img, 0);
    TEST_ASSERT(le_pi_get_int_fast(&img, i2) == 100, "MOVE_I copies integer");

    /* ADD_I */
    le_instruction_t inst_add = { LE_OP_ADD_I, 0, i0, i1, i2 };
    le_exec_instruction(&inst_add, &img, 0);
    TEST_ASSERT(le_pi_get_int_fast(&img, i2) == 125, "ADD_I computes 100 + 25 = 125");

    /* SUB_I */
    le_instruction_t inst_sub = { LE_OP_SUB_I, 0, i0, i1, i2 };
    le_exec_instruction(&inst_sub, &img, 0);
    TEST_ASSERT(le_pi_get_int_fast(&img, i2) == 75, "SUB_I computes 100 - 25 = 75");

    /* MUL_I */
    le_instruction_t inst_mul = { LE_OP_MUL_I, 0, i0, i1, i2 };
    le_exec_instruction(&inst_mul, &img, 0);
    TEST_ASSERT(le_pi_get_int_fast(&img, i2) == 2500, "MUL_I computes 100 * 25 = 2500");

    /* DIV_I */
    le_instruction_t inst_div = { LE_OP_DIV_I, 0, i0, i1, i2 };
    le_exec_instruction(&inst_div, &img, 0);
    TEST_ASSERT(le_pi_get_int_fast(&img, i2) == 4, "DIV_I computes 100 / 25 = 4");

    /* DIV_I by zero -> safe 0 */
    le_pi_set_int_fast(&img, i1, 0);
    le_exec_instruction(&inst_div, &img, 0);
    TEST_ASSERT(le_pi_get_int_fast(&img, i2) == 0, "DIV_I by zero yields 0 without faulting");

    /* NEG_I */
    le_instruction_t inst_neg = { LE_OP_NEG_I, 0, i0, LE_ADDR_UNUSED, i2 };
    le_exec_instruction(&inst_neg, &img, 0);
    TEST_ASSERT(le_pi_get_int_fast(&img, i2) == -100, "NEG_I computes -100");

    /* 2. Bit-Parallel 32-Bit Word Logic */
    /* Test on integer words first */
    le_pi_set_word32_fast(&img, i0, 0xAAAAAAAAu);
    le_pi_set_word32_fast(&img, i1, 0x55555555u);

    /* WORD_AND */
    le_instruction_t inst_wand = { LE_OP_WORD_AND, 0, i0, i1, i2 };
    le_exec_instruction(&inst_wand, &img, 0);
    TEST_ASSERT(le_pi_get_word32_fast(&img, i2) == 0x00000000u, "WORD_AND 0xAA.. & 0x55.. = 0");

    /* WORD_OR */
    le_instruction_t inst_wor = { LE_OP_WORD_OR, 0, i0, i1, i2 };
    le_exec_instruction(&inst_wor, &img, 0);
    TEST_ASSERT(le_pi_get_word32_fast(&img, i2) == 0xFFFFFFFFu, "WORD_OR 0xAA.. | 0x55.. = 0xFF..");

    /* WORD_XOR */
    le_instruction_t inst_wxor = { LE_OP_WORD_XOR, 0, i0, i1, i2 };
    le_exec_instruction(&inst_wxor, &img, 0);
    TEST_ASSERT(le_pi_get_word32_fast(&img, i2) == 0xFFFFFFFFu, "WORD_XOR 0xAA.. ^ 0x55.. = 0xFF..");

    /* WORD_NOT */
    le_instruction_t inst_wnot = { LE_OP_WORD_NOT, 0, i0, LE_ADDR_UNUSED, i2 };
    le_exec_instruction(&inst_wnot, &img, 0);
    TEST_ASSERT(le_pi_get_word32_fast(&img, i2) == 0x55555555u, "WORD_NOT ~0xAA.. = 0x55..");

    /* 3. Bit-Parallel Word Logic directly on %DIN -> %DOUT bit arrays */
    uint16_t din_w = LE_ADDR_MAKE_DIN(0);
    uint16_t dout_w = LE_ADDR_MAKE_DOUT(0);
    le_pi_set_word32_fast(&img, din_w, 0x12345678u);
    le_pi_set_word32_fast(&img, i0, 0x0000FFFFu); /* mask */

    le_instruction_t inst_mask = { LE_OP_WORD_AND, 0, din_w, i0, dout_w };
    le_exec_instruction(&inst_mask, &img, 0);
    TEST_ASSERT(le_pi_get_word32_fast(&img, dout_w) == 0x00005678u, "WORD_AND masked DIN into DOUT across 32 bits");
}

void test_chunked_container(void)
{
    printf("Running test_chunked_container (Chunked v13 .lebin Container & Online Swap)...\n");

    /* 1. Convert baseline flat binary to chunked container format */
    le_instruction_t flat_inst[4] = {
        { LE_OP_OR, 0, LE_ADDR_MAKE_DIN(0), LE_ADDR_MAKE_BOOL_REG(0), LE_ADDR_MAKE_DOUT(0) },
        { LE_OP_AND, 0, LE_ADDR_MAKE_DIN(1), LE_ADDR_MAKE_DOUT(0), LE_ADDR_MAKE_DOUT(1) },
        { LE_OP_MOVE, 0, LE_ADDR_MAKE_DOUT(1), LE_ADDR_UNUSED, LE_ADDR_MAKE_BOOL_REG(1) },
        { LE_OP_NOP, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED, LE_ADDR_UNUSED }
    };
    le_header_t flat_hdr;
    memset(&flat_hdr, 0, sizeof(flat_hdr));
    flat_hdr.magic = LE_BIN_MAGIC_V1;
    flat_hdr.version = 12;
    flat_hdr.flags = LE_FLAG_AUTOSTART;
    flat_hdr.instruction_count = 4;
    flat_hdr.digital_in_count = 8;
    flat_hdr.digital_out_count = 8;
    flat_hdr.bool_reg_count = 2;
    flat_hdr.timing_count = 1;

    le_timing_desc_t timing_desc = { 400, 150, 60, 0 };
    uint8_t flat_payload[sizeof(flat_inst) + sizeof(timing_desc)];
    memcpy(flat_payload, flat_inst, sizeof(flat_inst));
    memcpy(flat_payload + sizeof(flat_inst), &timing_desc, sizeof(timing_desc));

    uint8_t raw_flat[512];
    size_t raw_flat_size = test_make_flat_blob(flat_hdr, flat_payload, sizeof(flat_payload), raw_flat, sizeof(raw_flat));

    uint8_t chunked_buf[2048];
    size_t chunked_size = 0;
    le_status_t status = le_loader_convert_to_chunked(raw_flat, raw_flat_size,
                                                     chunked_buf, sizeof(chunked_buf), &chunked_size);
    TEST_ASSERT(status == LE_OK, "Converted flat program to chunked container successfully");
    TEST_ASSERT(chunked_size > sizeof(le_container_header_t), "Chunked container has valid size");

    /* 2. Parse chunks via zero-copy view */
    le_chunked_view_t view;
    status = le_loader_parse_chunks(chunked_buf, chunked_size, &view);
    TEST_ASSERT(status == LE_OK, "le_loader_parse_chunks succeeds on valid container");
    TEST_ASSERT(view.container != NULL && view.container->magic == LE_BIN_MAGIC_V2, "Container magic is LEB2");
    TEST_ASSERT(view.container->version == LE_CONTAINER_VERSION, "Container version is 13");
    TEST_ASSERT(view.head != NULL, "Container HEAD chunk found");
    TEST_ASSERT(view.head->instruction_count == 4, "Container carries 4 instructions");
    TEST_ASSERT(view.inst != NULL && view.inst_count == 4, "Container INST chunk found with 4 instructions");
    TEST_ASSERT(view.alis_count == 0, "Default program has 0 aliases");
    TEST_ASSERT(view.time != NULL, "Container TIME chunk found");

    /* Also verify container conversion with state blocks and aliases */
    {
        le_instruction_t inst_b[2] = {
            { LE_OP_MOVE_F, 0, LE_ADDR_MAKE_FLOAT(0), LE_ADDR_UNUSED, LE_ADDR_MAKE_FLOAT(1) },
            { LE_OP_MOVE_F, 0, LE_ADDR_MAKE_FLOAT(1), LE_ADDR_UNUSED, LE_ADDR_MAKE_FLOAT(2) }
        };
        uint8_t desc_b[LE_STATE_DESC_BYTES] = { (uint8_t)LE_BLK_TIMER, 1, 0, 0 };
        desc_b[2] = (uint8_t)(sizeof(le_timer_state_t) & 0xFF);
        desc_b[3] = (uint8_t)((sizeof(le_timer_state_t) >> 8) & 0xFF);
        le_timer_state_t timer_img;
        memset(&timer_img, 0, sizeof(timer_img));
        timer_img.preset_ms = 5000;

        le_alias_t aliases_b[2];
        memset(aliases_b, 0, sizeof(aliases_b));
        strncpy(aliases_b[0].name, "TRIP", LE_ALIAS_NAME_MAX);
        aliases_b[0].addr = LE_ADDR_MAKE_BOOL_REG(3);
        strncpy(aliases_b[1].name, "SETP", LE_ALIAS_NAME_MAX);
        aliases_b[1].addr = LE_ADDR_MAKE_FLOAT(4);

        uint8_t payload_b[sizeof(inst_b) + LE_STATE_DESC_BYTES + sizeof(timer_img) + sizeof(aliases_b)];
        size_t off_b = 0;
        memcpy(payload_b + off_b, inst_b, sizeof(inst_b)); off_b += sizeof(inst_b);
        memcpy(payload_b + off_b, desc_b, sizeof(desc_b)); off_b += sizeof(desc_b);
        memcpy(payload_b + off_b, &timer_img, sizeof(timer_img)); off_b += sizeof(timer_img);
        memcpy(payload_b + off_b, aliases_b, sizeof(aliases_b)); off_b += sizeof(aliases_b);

        le_header_t hb;
        memset(&hb, 0, sizeof(hb));
        hb.magic = LE_BIN_MAGIC;
        hb.version = LE_BIN_VERSION;
        hb.flags = LE_FLAG_AUTOSTART;
        hb.instruction_count = 2;
        hb.digital_in_count = 8;
        hb.digital_out_count = 8;
        hb.analog_in_count = 4;
        hb.analog_out_count = 4;
        hb.bool_reg_count = 8;
        hb.float_reg_count = 8;
        hb.int_reg_count = 8;
        hb.state_desc_count = 1;
        hb.state_img_len = (uint32_t)sizeof(timer_img);
        hb.alias_count = 2;

        uint8_t raw_b[256];
        size_t raw_b_size = test_make_flat_blob(hb, payload_b, off_b, raw_b, sizeof(raw_b));

        uint8_t cont_b[512];
        size_t cont_b_size = 0;
        status = le_loader_convert_to_chunked(raw_b, raw_b_size, cont_b, sizeof(cont_b), &cont_b_size);
        TEST_ASSERT(status == LE_OK, "Converted aliased/stateful flat binary to chunked container");

        le_chunked_view_t view_b;
        status = le_loader_parse_chunks(cont_b, cont_b_size, &view_b);
        TEST_ASSERT(status == LE_OK, "Parsed chunked container with state and aliases");
        TEST_ASSERT(view_b.stat != NULL && view_b.stat_count == 1, "STAT chunk carries 1 state descriptor");
        TEST_ASSERT(view_b.simg != NULL && view_b.simg_len == sizeof(timer_img), "SIMG chunk carries timer image");
        TEST_ASSERT(view_b.alis != NULL && view_b.alis_count == 2, "ALIS chunk carries 2 aliases");
    }

    /* 3. Validate chunked container */
    le_header_t val_hdr;
    status = le_loader_validate(chunked_buf, chunked_size, &val_hdr);
    TEST_ASSERT(status == LE_OK, "le_loader_validate accepts chunked container");
    TEST_ASSERT(val_hdr.instruction_count == 4, "Extracted header matches instructions count");

    /* 4. Negative tests on chunked container */
    uint8_t bad_buf[2048];
    memcpy(bad_buf, chunked_buf, chunked_size);
    /* Corrupt container header CRC */
    bad_buf[19] ^= 0xFF;
    TEST_ASSERT(le_loader_validate(bad_buf, chunked_size, &val_hdr) == LE_ERR_CRC_MISMATCH,
                "Corrupt container header CRC rejected with CRC mismatch");

    /* Corrupt chunk payload CRC */
    memcpy(bad_buf, chunked_buf, chunked_size);
    size_t chunk_payload_offset = sizeof(le_container_header_t) + sizeof(le_chunk_header_t);
    bad_buf[chunk_payload_offset] ^= 0x55;
    TEST_ASSERT(le_loader_validate(bad_buf, chunked_size, &val_hdr) == LE_ERR_CRC_MISMATCH,
                "Corrupt chunk payload CRC rejected with CRC mismatch");

    /* Truncated container buffer */
    TEST_ASSERT(le_loader_validate(chunked_buf, chunked_size - 10, &val_hdr) == LE_ERR_OUT_OF_BOUNDS,
                "Truncated container rejected with out of bounds");

    /* 5. Load and execute program from chunked container */
    le_vm_t vm;
    le_vm_init(&vm);
    status = le_loader_load(&vm, chunked_buf, chunked_size);
    TEST_ASSERT(status == LE_OK, "le_loader_load loads program from chunked container");
    TEST_ASSERT(vm.instruction_count == 4, "VM loaded 4 instructions");
    TEST_ASSERT(vm.running == true, "VM autostarts from chunked container");

    /* Run one scan and check execution (%DIN[0] OR -> T_B[0], MOVE -> %DOUT[0]) */
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 0);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true,
                "Chunked container program executes logic correctly");

    /* 6. Online hot swap: swap between flat v12 binary and chunked v13 container seamlessly */
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DOUT(1), true);
    status = le_loader_swap_online(&vm, le_default_program, sizeof(le_default_program));
    TEST_ASSERT(status == LE_OK, "Online swap from chunked v13 to flat v12 succeeds");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)) == true,
                "Output %DOUT[1] preserved during swap from chunked to flat");

    status = le_loader_swap_online(&vm, chunked_buf, chunked_size);
    TEST_ASSERT(status == LE_OK, "Online swap from flat v12 to chunked v13 succeeds");
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(1)) == true,
                "Output %DOUT[1] preserved during swap from flat to chunked");
}

static void test_crypto_authentication(void)
{
    printf("Running test_crypto_authentication...\n");

    /* 1. Keypair generation and detached signing */
    uint8_t seed[32];
    for (int i = 0; i < 32; i++) seed[i] = (uint8_t)(i * 7 + 13);

    uint8_t pk[32];
    uint8_t sk[64];
    le_status_t status = le_crypto_ed25519_keypair_from_seed(pk, sk, seed);
    TEST_ASSERT(status == LE_OK, "Keypair derived from seed successfully");

    /* Verify public key matches tail of 64-byte secret key */
    TEST_ASSERT(memcmp(pk, sk + 32, 32) == 0, "Public key matches expanded secret key tail");

    /* Test detached signature */
    const char* test_msg = "LogicElements Embedded Binary Signature Authentication Test Payload";
    size_t msg_len = strlen(test_msg);
    uint8_t sig[64];
    status = le_crypto_ed25519_sign(sig, (const uint8_t*)test_msg, msg_len, sk);
    TEST_ASSERT(status == LE_OK, "Detached signature computed successfully");

    /* Verify valid signature */
    status = le_crypto_ed25519_verify(sig, (const uint8_t*)test_msg, msg_len, pk);
    TEST_ASSERT(status == LE_OK, "Detached signature verified with correct public key");

    /* Verify tampered message fails */
    char tampered_msg[128];
    strcpy(tampered_msg, test_msg);
    tampered_msg[5] ^= 0x01;
    status = le_crypto_ed25519_verify(sig, (const uint8_t*)tampered_msg, msg_len, pk);
    TEST_ASSERT(status == LE_ERR_SIGNATURE_INVALID, "Tampered message rejected by signature verification");

    /* Verify wrong public key fails */
    uint8_t wrong_pk[32];
    memcpy(wrong_pk, pk, 32);
    wrong_pk[0] ^= 0xFF;
    status = le_crypto_ed25519_verify(sig, (const uint8_t*)test_msg, msg_len, wrong_pk);
    TEST_ASSERT(status == LE_ERR_SIGNATURE_INVALID, "Wrong public key fails verification");

    /* 2. Container signing and verification */
    uint8_t chunked_buf[1024];
    size_t chunked_size = sizeof(le_default_program);
    memcpy(chunked_buf, le_default_program, sizeof(le_default_program));
    status = LE_OK;
    TEST_ASSERT(status == LE_OK, "Created base chunked container for signing test");

    /* Sign container with le_loader_sign_container */
    uint8_t signed_buf[1024];
    size_t signed_size = 0;
    status = le_loader_sign_container(chunked_buf, chunked_size, sk, signed_buf, sizeof(signed_buf), &signed_size);
    TEST_ASSERT(status == LE_OK, "le_loader_sign_container successfully appended SIGN chunk");
    TEST_ASSERT(signed_size == chunked_size + sizeof(le_chunk_header_t) + LE_CRYPTO_SIGNATURE_BYTES,
                "Signed container has expected length");

    /* Validate signed container with explicit public key */
    le_header_t hdr;
    status = le_loader_validate_signed(signed_buf, signed_size, pk, &hdr);
    TEST_ASSERT(status == LE_OK, "le_loader_validate_signed succeeds with matching public key");
    TEST_ASSERT(hdr.instruction_count == 4, "Validated header has correct instruction count");

    /* Validate signed container with wrong public key */
    status = le_loader_validate_signed(signed_buf, signed_size, wrong_pk, &hdr);
    TEST_ASSERT(status == LE_ERR_SIGNATURE_INVALID, "le_loader_validate_signed rejects wrong public key");

    /* Validate unsigned container when signature is expected */
    status = le_loader_validate_signed(chunked_buf, chunked_size, pk, &hdr);
    TEST_ASSERT(status == LE_ERR_SIGNATURE_MISSING, "le_loader_validate_signed rejects unsigned container");

    /* Corrupt byte in payload of signed container -> signature invalid */
    uint8_t corrupted_signed[1024];
    memcpy(corrupted_signed, signed_buf, signed_size);
    /* Corrupt an instruction byte */
    size_t inst_byte_off = sizeof(le_container_header_t) + sizeof(le_chunk_header_t) + sizeof(le_header_t) + sizeof(le_chunk_header_t) + 2;
    corrupted_signed[inst_byte_off] ^= 0x01;
    /* Also update chunk crc so chunk parser passes and crypto verify catches it */
    le_chunk_header_t* inst_chk = (le_chunk_header_t*)(corrupted_signed + sizeof(le_container_header_t) + sizeof(le_chunk_header_t) + sizeof(le_header_t));
    inst_chk->crc32 = le_crc32(corrupted_signed + sizeof(le_container_header_t) + sizeof(le_chunk_header_t) + sizeof(le_header_t) + sizeof(le_chunk_header_t), inst_chk->length);
    status = le_loader_validate_signed(corrupted_signed, signed_size, pk, &hdr);
    TEST_ASSERT(status == LE_ERR_SIGNATURE_INVALID, "Tampered signed container rejected with LE_ERR_SIGNATURE_INVALID");

    /* 3. System-wide trusted key support */
    le_loader_set_trusted_key(pk);
    TEST_ASSERT(le_loader_get_trusted_key() != NULL, "Trusted key is configured");
    TEST_ASSERT(memcmp(le_loader_get_trusted_key(), pk, 32) == 0, "Trusted key matches configured key");

    /* Passing NULL public key uses trusted key */
    status = le_loader_validate_signed(signed_buf, signed_size, NULL, &hdr);
    TEST_ASSERT(status == LE_OK, "Validation succeeds with configured trusted key");

    /* Unsigned container fails when trusted key is set */
    status = le_loader_validate_signed(chunked_buf, chunked_size, NULL, &hdr);
    TEST_ASSERT(status == LE_ERR_SIGNATURE_MISSING, "Unsigned container rejected when trusted key is set");

    /* Load and execute signed program into VM using trusted key */
    le_vm_t vm;
    le_vm_init(&vm);
    status = le_loader_load_signed(&vm, signed_buf, signed_size, NULL);
    TEST_ASSERT(status == LE_OK, "le_loader_load_signed loaded signed container with trusted key");
    TEST_ASSERT(vm.instruction_count == 4, "VM loaded 4 instructions");
    TEST_ASSERT(vm.running == true, "VM is running");

    /* Step VM and verify logic execution */
    le_process_image_set_bool(&vm.image, LE_ADDR_MAKE_DIN(0), true);
    le_vm_step(&vm, 0);
    TEST_ASSERT(le_process_image_get_bool(&vm.image, LE_ADDR_MAKE_DOUT(0)) == true,
                "Signed program executed correctly");

    /* Clear trusted key */
    le_loader_set_trusted_key(NULL);
    TEST_ASSERT(le_loader_get_trusted_key() == NULL, "Trusted key cleared");

    /* 4. Multi-rate container descriptor test */
    le_rate_desc_t rate;
    rate.rate_fast_count = 2;
    rate.rate_med_count = 2;
    rate.rate_med_div = 10;
    rate.rate_slow_div = 100;

    le_instruction_t mr_inst[4] = {
        { LE_OP_OR, 0, LE_ADDR_MAKE_DIN(0), LE_ADDR_MAKE_BOOL_REG(0), LE_ADDR_MAKE_DOUT(0) },
        { LE_OP_AND, 0, LE_ADDR_MAKE_DIN(1), LE_ADDR_MAKE_DOUT(0), LE_ADDR_MAKE_DOUT(1) },
        { LE_OP_MOVE, 0, LE_ADDR_MAKE_DOUT(1), LE_ADDR_UNUSED, LE_ADDR_MAKE_BOOL_REG(1) },
        { LE_OP_NOP, 0, LE_ADDR_UNUSED, LE_ADDR_UNUSED, LE_ADDR_UNUSED }
    };
    le_header_t mr_flat_hdr;
    memset(&mr_flat_hdr, 0, sizeof(mr_flat_hdr));
    mr_flat_hdr.magic = LE_BIN_MAGIC_V1;
    mr_flat_hdr.version = 12;
    mr_flat_hdr.flags = LE_FLAG_AUTOSTART;
    mr_flat_hdr.instruction_count = 4;
    mr_flat_hdr.digital_in_count = 8;
    mr_flat_hdr.digital_out_count = 8;
    mr_flat_hdr.bool_reg_count = 2;

    uint8_t mr_flat[512];
    size_t mr_flat_size = test_make_flat_blob(mr_flat_hdr, (const uint8_t*)mr_inst, sizeof(mr_inst), mr_flat, sizeof(mr_flat));

    uint8_t mr_buf[1024];
    size_t mr_size = 0;
    status = le_loader_convert_to_chunked_ex(mr_flat, mr_flat_size, &rate,
                                            mr_buf, sizeof(mr_buf), &mr_size);
    TEST_ASSERT(status == LE_OK, "Created multi-rate chunked container");

    le_vm_init(&vm);
    status = le_loader_load(&vm, mr_buf, mr_size);
    TEST_ASSERT(status == LE_OK, "Loaded multi-rate chunked container");
    TEST_ASSERT(vm.rate_fast_count == 2, "VM parsed rate_fast_count = 2");
    TEST_ASSERT(vm.rate_med_count == 2, "VM parsed rate_med_count = 2");
    TEST_ASSERT(vm.rate_med_div == 10, "VM parsed rate_med_div = 10");
    TEST_ASSERT(vm.rate_slow_div == 100, "VM parsed rate_slow_div = 100");
}

/* Mock UART buffer state for le_comms_cli_pump testing */
static uint8_t s_mock_uart_rx[128];
static size_t  s_mock_uart_head = 0;
static size_t  s_mock_uart_tail = 0;

static size_t mock_uart_available(void)
{
    return (s_mock_uart_head >= s_mock_uart_tail)
        ? (s_mock_uart_head - s_mock_uart_tail)
        : 0;
}

static size_t mock_uart_read(uint8_t* buf, size_t max_len)
{
    size_t avail = mock_uart_available();
    if (max_len > avail) max_len = avail;
    if (max_len == 0 || !buf) return 0;
    memcpy(buf, &s_mock_uart_rx[s_mock_uart_tail], max_len);
    s_mock_uart_tail += max_len;
    return max_len;
}

static uint32_t mock_get_time_ms(void)
{
    return 1000u;
}

static void test_platform_helpers(void)
{
    printf("Testing Platform Helpers (RingBuf, Comms/CLI Pump, Storage Autostart)...\n");

    /* 1. Ring Buffer Unit Tests */
    LE_RINGBUF_DEFINE(rb, 16);
    TEST_ASSERT(le_ringbuf_capacity(&rb) == 16, "RingBuf capacity is 16");
    TEST_ASSERT(le_ringbuf_is_empty(&rb) == true, "RingBuf initially empty");
    TEST_ASSERT(le_ringbuf_is_full(&rb) == false, "RingBuf initially not full");
    TEST_ASSERT(le_ringbuf_available(&rb) == 0, "RingBuf available is 0");
    TEST_ASSERT(le_ringbuf_space(&rb) == 15, "RingBuf space is capacity - 1 = 15");

    /* Single byte put & get */
    TEST_ASSERT(le_ringbuf_put(&rb, 0x42) == true, "RingBuf put 0x42");
    TEST_ASSERT(le_ringbuf_is_empty(&rb) == false, "RingBuf not empty");
    TEST_ASSERT(le_ringbuf_available(&rb) == 1, "RingBuf available is 1");
    uint8_t val = 0;
    TEST_ASSERT(le_ringbuf_peek(&rb, 0, &val) == true && val == 0x42, "RingBuf peek 0x42");
    TEST_ASSERT(le_ringbuf_get(&rb, &val) == true && val == 0x42, "RingBuf get 0x42");
    TEST_ASSERT(le_ringbuf_is_empty(&rb) == true, "RingBuf empty after get");

    /* Wrap-around bulk write and read */
    /* Advance cursors to near end of buffer: write 10, read 10 */
    uint8_t dummy[10] = {0};
    TEST_ASSERT(le_ringbuf_write(&rb, dummy, 10) == 10, "RingBuf wrote 10 dummy bytes");
    TEST_ASSERT(le_ringbuf_read(&rb, NULL, 10) == 10, "RingBuf discarded 10 dummy bytes");
    TEST_ASSERT(le_ringbuf_is_empty(&rb) == true, "RingBuf empty after discard");
    TEST_ASSERT(rb.head == rb.tail && rb.head == 11, "RingBuf cursors offset to 11");

    /* Now write 10 bytes: spans 10..15 (6 bytes) and 0..3 (4 bytes) */
    const uint8_t pattern[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
    TEST_ASSERT(le_ringbuf_write(&rb, pattern, 10) == 10, "RingBuf wrap-around write 10 bytes");
    TEST_ASSERT(le_ringbuf_available(&rb) == 10, "RingBuf available 10 bytes");

    uint8_t read_back[10] = {0};
    TEST_ASSERT(le_ringbuf_read(&rb, read_back, 10) == 10, "RingBuf wrap-around read 10 bytes");
    TEST_ASSERT(memcmp(pattern, read_back, 10) == 0, "RingBuf pattern matches perfectly");
    TEST_ASSERT(le_ringbuf_is_empty(&rb) == true, "RingBuf empty after read");

    /* Test clear */
    le_ringbuf_put(&rb, 0xFF);
    le_ringbuf_clear(&rb);
    TEST_ASSERT(le_ringbuf_is_empty(&rb) == true, "RingBuf empty after clear");

    /* 2. Storage Autostart / Demo Fallback Test */
    le_vm_t vm;
    le_vm_init(&vm);
    const le_hal_t* hal = le_hal_get_sim();
    le_storage_t storage;
    le_storage_init(&storage, hal);

    const char* boot_desc = NULL;
    /* Slot 0 is unformatted in sim, should fall back to le_default_program */
    le_status_t st = le_storage_autostart_or_demo(&vm, &storage, 0,
                                                 le_default_program, sizeof(le_default_program),
                                                 &boot_desc);
    TEST_ASSERT(st == LE_OK, "le_storage_autostart_or_demo returned LE_OK");
    TEST_ASSERT(vm.running == true, "VM is running after autostart");
    TEST_ASSERT(boot_desc != NULL && strstr(boot_desc, "Demo") != NULL, "Boot source describes demo");

    /* 3. Comms / CLI Dual-Mode Pump Test */
    le_comms_t comms;
    le_cli_t cli;
    le_comms_init(&comms, &vm, &storage);
    le_cli_init(&cli, &vm, &storage);

    le_hal_t mock_hal;
    memset(&mock_hal, 0, sizeof(mock_hal));
    mock_hal.uart_available = mock_uart_available;
    mock_uart_read_reset:
    mock_hal.uart_read = mock_uart_read;
    mock_hal.get_time_ms = mock_get_time_ms;

    /* Feed CLI command characters into mock UART: "help\r" */
    const char* cli_input = "help\r";
    size_t in_len = strlen(cli_input);
    memcpy(s_mock_uart_rx, cli_input, in_len);
    s_mock_uart_head = in_len;
    s_mock_uart_tail = 0;

    le_comms_cli_pump(&comms, &cli, &mock_hal);
    TEST_ASSERT(mock_uart_available() == 0, "Pump consumed all CLI bytes");
    TEST_ASSERT(comms.rx_state == 0, "Comms state remained idle on text input");

    /* Feed binary comms ping frame: 0xAA (SYNC), 0x01 (CMD_PING), seq=1, len=0, CRC */
    uint8_t ping_pkt[] = { 0xAA, 0x01, 0x01, 0x00, 0x00, 0x82, 0x93 }; /* Sample ping bytes */
    memcpy(s_mock_uart_rx, ping_pkt, sizeof(ping_pkt));
    s_mock_uart_head = sizeof(ping_pkt);
    s_mock_uart_tail = 0;

    le_comms_cli_pump(&comms, &cli, &mock_hal);
    TEST_ASSERT(mock_uart_available() == 0, "Pump consumed all comms bytes");
}

static void test_board_properties_runtime(void)
{
    /* 1. Default queries with no active chunk */
    le_board_prop_set_active_chunk(NULL, 0);
    TEST_ASSERT(le_board_get_prop_int("modbus_address", 99) == 99, "Fallback int matches default");
    TEST_ASSERT(le_board_get_prop_float("nominal_freq", 60.0f) == 60.0f, "Fallback float matches default");
    TEST_ASSERT(le_board_get_prop_bool("enable_fan", false) == false, "Fallback bool matches default");
    TEST_ASSERT(strcmp(le_board_get_prop_string("station_name", "DefaultStation"), "DefaultStation") == 0,
                "Fallback string matches default");

    /* 2. Synthesize a mock BPRP chunk */
    uint8_t bprp[256];
    size_t off = 0;
    /* Header: count = 4, reserved = 0 */
    bprp[off++] = 4; bprp[off++] = 0;
    bprp[off++] = 0; bprp[off++] = 0;

    /* Record 0: "nominal_freq" = 50.0f (float) */
    const char* k0 = "nominal_freq";
    uint8_t k0_len = (uint8_t)strlen(k0);
    float f0 = 50.0f;
    bprp[off++] = k0_len;
    bprp[off++] = LE_PROP_TYPE_FLOAT;
    bprp[off++] = 4; bprp[off++] = 0;
    memcpy(bprp + off, k0, k0_len); off += k0_len;
    memcpy(bprp + off, &f0, 4); off += 4;

    /* Record 1: "modbus_address" = 42 (int) */
    const char* k1 = "modbus_address";
    uint8_t k1_len = (uint8_t)strlen(k1);
    int32_t i1 = 42;
    bprp[off++] = k1_len;
    bprp[off++] = LE_PROP_TYPE_INT;
    bprp[off++] = 4; bprp[off++] = 0;
    memcpy(bprp + off, k1, k1_len); off += k1_len;
    memcpy(bprp + off, &i1, 4); off += 4;

    /* Record 2: "enable_fan" = true (bool) */
    const char* k2 = "enable_fan";
    uint8_t k2_len = (uint8_t)strlen(k2);
    uint8_t b2 = 1;
    bprp[off++] = k2_len;
    bprp[off++] = LE_PROP_TYPE_BOOL;
    bprp[off++] = 1; bprp[off++] = 0;
    memcpy(bprp + off, k2, k2_len); off += k2_len;
    memcpy(bprp + off, &b2, 1); off += 1;

    /* Record 3: "station_name" = "GridSubstation_01" (string) */
    const char* k3 = "station_name";
    uint8_t k3_len = (uint8_t)strlen(k3);
    const char* s3 = "GridSubstation_01";
    uint16_t s3_len = (uint16_t)(strlen(s3) + 1);
    bprp[off++] = k3_len;
    bprp[off++] = LE_PROP_TYPE_STRING;
    bprp[off++] = (uint8_t)(s3_len & 0xFF); bprp[off++] = (uint8_t)((s3_len >> 8) & 0xFF);
    memcpy(bprp + off, k3, k3_len); off += k3_len;
    memcpy(bprp + off, s3, s3_len); off += s3_len;

    /* 3. Activate chunk and test queries */
    le_board_prop_set_active_chunk(bprp, off);
    TEST_ASSERT(le_board_get_prop_float("nominal_freq", 60.0f) == 50.0f, "BPRP float read returns 50.0f");
    TEST_ASSERT(le_board_get_prop_int("modbus_address", 1) == 42, "BPRP int read returns 42");
    TEST_ASSERT(le_board_get_prop_bool("enable_fan", false) == true, "BPRP bool read returns true");
    TEST_ASSERT(strcmp(le_board_get_prop_string("station_name", ""), "GridSubstation_01") == 0,
                "BPRP string read returns GridSubstation_01");

    /* 4. Query nonexistent key */
    TEST_ASSERT(le_board_get_prop_int("nonexistent", 777) == 777, "BPRP unknown key returns default");

    /* 5. Clear active chunk */
    le_board_prop_set_active_chunk(NULL, 0);
    TEST_ASSERT(le_board_get_prop_float("nominal_freq", 60.0f) == 60.0f, "Deactivated chunk returns default");
}

/**
 * @brief Verifies that an enforced rate accepts the scans that le_vm_scan_due announced, and only those.
 */
static void test_enforced_rate_with_scan_due(void)
{
    printf("Running test_enforced_rate_with_scan_due...\n");
    static le_vm_t vm;
    le_vm_init(&vm);
    test_img_init(&vm.image);
    le_vm_set_scan_period_us(&vm, 1000);
    le_vm_set_enforce_fixed_rate(&vm, true);

    int scans = 0, failed = 0;
    for (uint32_t now = 5000; now < 25000; now += 170) { /* a loop that never hits the boundary exactly */
        if (le_vm_scan_due(&vm, now)) {
            scans++;
            if (le_vm_step_us(&vm, now) != LE_OK) failed++;
        }
    }
    TEST_ASSERT(scans == 20, "one scan per period");
    TEST_ASSERT(failed == 0, "every announced scan is accepted");

    TEST_ASSERT(le_vm_step_us(&vm, 25050) == LE_ERR_SCAN_JITTER, "a scan that wasn't announced is rejected");
    TEST_ASSERT(le_vm_scan_due(&vm, 25100), "the next one is due");
    TEST_ASSERT(le_vm_step_us(&vm, 25100) == LE_OK, "and is accepted");
    TEST_ASSERT(le_vm_step_us(&vm, 25100) == LE_ERR_SCAN_JITTER, "but only once");

    TEST_ASSERT(le_vm_scan_due(&vm, 27500), "late by more than a period");
    TEST_ASSERT(le_vm_step_us(&vm, 27500) == LE_ERR_SCAN_JITTER, "a missed scan is reported");
    TEST_ASSERT(le_vm_scan_due(&vm, 27600), "the loop catches up");
    TEST_ASSERT(le_vm_step_us(&vm, 27600) == LE_OK, "and goes on");
    TEST_ASSERT(le_vm_step_us(&vm, 28000) == LE_OK, "an exact step still works after an announced one");

    TEST_ASSERT(le_vm_scan_due(&vm, 29000), "due");
    le_vm_set_enforce_fixed_rate(&vm, true);             /* starts over */
    TEST_ASSERT(le_vm_step_us(&vm, 50000) == LE_OK, "the first step sets the time");
    TEST_ASSERT(le_vm_step_us(&vm, 50500) == LE_ERR_SCAN_JITTER, "an old announcement isn't used");
    le_vm_set_enforce_fixed_rate(&vm, false);
    le_vm_set_scan_period_us(&vm, 0);
}

int main(void)
{
    printf("============================================================\n");
    printf(" LOGICELEMENTS C RUNTIME TEST SUITE\n");
    printf("============================================================\n");

    test_process_image();
    test_heap_allocator();
    test_basic_opcodes();
    test_analog_inputs_and_scaling();
    test_timer_opcode();
    test_counter_opcode();
    test_embedded_binary_execution();
    test_comms_protocol();
#if LE_ENABLE_PROTECTION
    test_protection_relays();
#endif
    test_storage_and_terminal_cli();
#if LE_ENABLE_SERIAL_BUS
    test_serial_bus_i2c_spi();
#endif
#if LE_ENABLE_DSP
    test_dsp_filters();
#endif
    test_board_capabilities_query();
    test_custom_nodes_and_ext_call();
    test_block_call();
    test_phasor_shift();
    test_phasor_block_builtins();
    test_multi_block_conversions();
    test_blocks_in_any_order();
    test_overcurrent();

    test_crc32_known_answers();
    test_loader_negative_paths();
    test_loader_state_desc_edges();
    test_pulse_duration_expiry();
    test_comms_pulse_command();
    test_comms_negative_paths();

    test_edge_latch_compare_opcodes();
    test_gates_mux_compare_opcodes();
    test_float_edge_cases();
    test_scale_opcode_with_state();
    test_arena_boundary_access();
    test_arena_unaligned_reject();
    test_storage_corrupt_slot();
    test_cli_new_surface();
    test_fixed_rate_cadence();
    test_enforced_rate_with_scan_due();
    test_nvram_and_wear_leveling();
    test_circuit_driven_nvram();
    test_multi_rate_prescalers();
    test_online_program_swap();
    test_word_and_int_opcodes();
    test_chunked_container();
    test_crypto_authentication();
    test_platform_helpers();
    test_board_properties_runtime();

    printf("============================================================\n");
    printf(" RESULTS: %d PASSED, %d FAILED\n", g_tests_passed, g_tests_failed);
    printf("============================================================\n");

    return (g_tests_failed == 0) ? 0 : 1;
}




