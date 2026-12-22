/**
 * @file test_nvram.cpp
 * @brief Values that survive a restart, on the three kinds of region: RAM, byte memory, and flash.
 *
 * The flash here behaves like a real one: a write can only turn bits from 1 to 0, writes must be
 * aligned to the write size, and an erase sets a whole sector to 0xFF. The power can fail at any
 * write or erase, which leaves it half done. It can also erase in the background, as a QSPI flash
 * does: an erase then takes 250 ms, and the chip refuses reads and writes until it is done.
 */

#include "le_compiler.h"
#include "le_event_rec.h"
#include "le_hal.h"
#include "le_loader.h"
#include "le_nvram.h"
#include "le_ser.h"
#include "le_vm.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" const le_hal_t* le_hal_get_sim(void);

static int g_passed = 0;
static int g_failed = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_passed++; } \
    else { g_failed++; std::printf("  [FAIL] %s:%d %s\n", __FILE__, __LINE__, msg); } \
} while (0)

/* ---- A memory that can lose its power ----------------------------------------------------- */

struct Device {
    std::vector<uint8_t> mem;
    uint32_t sector = 0, write = 1;
    bool flash = false;
    long budget = -1;      /* writes and erases left before the power fails; -1 = no failure */
    bool dead = false;
    int violations = 0;    /* writes that a real flash would refuse */
    long ops = 0;
    std::vector<uint32_t> erases;
    bool bg = false;           /* erases in the background */
    int erasing = -1;          /* sector being erased */
    uint32_t now = 0, erase_until = 0;
    int erase_starts = 0;
};

static Device D;

static bool power_goes(void)
{
    if (D.dead) return true;
    if (D.budget == 0) { D.dead = true; return true; }
    if (D.budget > 0) D.budget--;
    D.ops++;
    return false;
}

/** A chip that is erasing refuses reads and writes. */
static bool chip_busy(void)
{
    if (D.erasing >= 0 && D.now < D.erase_until) { D.violations++; return true; }
    return false;
}

static bool dev_read(uint32_t off, void* buf, size_t len)
{
    if (chip_busy()) return false;
    if (off + len > D.mem.size()) return false;
    std::memcpy(buf, &D.mem[off], len);
    return true;
}

static bool dev_write(uint32_t off, const void* buf, size_t len)
{
    if (chip_busy()) return false;
    if (off + len > D.mem.size()) { D.violations++; return false; }
    if (D.flash && (off % D.write != 0 || len % D.write != 0)) D.violations++;
    const uint8_t* b = (const uint8_t*)buf;
    bool cut = power_goes();
    size_t n = cut ? len * (size_t)(D.ops % 8) / 8 : len; /* a cut lands anywhere in the write */
    for (size_t i = 0; i < n; i++) {
        if (D.flash) {
            if ((D.mem[off + i] & b[i]) != b[i]) D.violations++;
            D.mem[off + i] &= b[i];
        } else {
            D.mem[off + i] = b[i];
        }
    }
    if (cut && n < len) D.mem[off + n] &= (uint8_t)(b[n] | 0x0F); /* a byte half written */
    return !cut;
}

static bool dev_erase(uint32_t off)
{
    if (off % D.sector != 0 || off + D.sector > D.mem.size()) { D.violations++; return false; }
    if (power_goes()) {
        std::memset(&D.mem[off], 0xFF, D.sector / 2); /* half erased */
        return false;
    }
    std::memset(&D.mem[off], 0xFF, D.sector);
    D.erases[off / D.sector]++;
    return true;
}

static bool dev_erase_start(uint32_t off)
{
    if (chip_busy()) return false;
    if (off % D.sector != 0 || off + D.sector > D.mem.size()) { D.violations++; return false; }
    if (power_goes()) {
        std::memset(&D.mem[off], 0xFF, D.sector / 2);
        return false;
    }
    D.erasing = (int)(off / D.sector);
    D.erase_until = D.now + 250;
    D.erase_starts++;
    return true;
}

/** Each poll takes a millisecond, as waiting for the chip does. */
static bool dev_erase_busy(void)
{
    if (D.erasing < 0) return false;
    if (D.now >= D.erase_until) {
        std::memset(&D.mem[(size_t)D.erasing * D.sector], 0xFF, D.sector);
        D.erases[(size_t)D.erasing]++;
        D.erasing = -1;
        return false;
    }
    D.now++;
    return true;
}

/** The power fails while the chip erases in the background: half the sector is erased. */
static void cut_during_erase(void)
{
    if (D.erasing >= 0) std::memset(&D.mem[(size_t)D.erasing * D.sector], 0xFF, D.sector / 2);
    D.erasing = -1;
    D.dead = true;
}

static void make_device(bool flash, uint32_t size, uint32_t sector, uint32_t write)
{
    D = Device();
    D.flash = flash;
    D.sector = sector;
    D.write = write;
    D.mem.assign(size, flash ? 0xFF : 0x00);
    D.erases.assign(size / (sector ? sector : 1u), 0);
}

static le_nvram_device_t device(void)
{
    le_nvram_device_t d;
    std::memset(&d, 0, sizeof(d));
    d.size = (uint32_t)D.mem.size();
    d.sector_size = D.flash ? D.sector : 0;
    d.write_size = D.write;
    d.rated_erases = 10000;
    d.read = dev_read;
    d.write = dev_write;
    d.erase = D.flash ? dev_erase : nullptr;
    if (D.flash && D.bg) {
        d.erase_start = dev_erase_start;
        d.erase_busy = dev_erase_busy;
    }
    return d;
}

/* ---- Programs ------------------------------------------------------------------------------- */

static std::string net(const char* from, const char* to, const char* port)
{
    return std::string(R"({"output":{"name":")") + from + R"(","port":"out"},"inputs":[{"name":")" + to + R"(","port":")" + port + "\"}]}";
}

/** A lockout: TRIP sets LOCK, RST clears it, and OUT shows it. A setpoint, a level and a phasor are kept too. */
static std::string relay(const char* setpoint = "SETPT", int record_length = 40)
{
    return std::string(R"({"name":"R","elements":[)") +
        R"({"name":"TRIP","type":"DIGITALINPUT","address":"%DIN0"},)"
        R"({"name":"RST","type":"DIGITALINPUT","address":"%DIN1"},)"
        R"({"name":"LOCK","type":"LATCH","retentive":true},)"
        R"({"name":"OUT","type":"DIGITALOUTPUT","address":"%DOUT0"},)"
        R"({"name":")" + setpoint + R"(","type":"INTREGISTER","alias":"SETPT","retentive":true},)"
        R"({"name":"LEVEL","type":"FLOATREGISTER","alias":"LEVEL","value":1.5,"retentive":true},)"
        R"({"name":"PH","type":"COMPLEXREGISTER","alias":"PH","retentive":true},)"
        R"({"name":"TEMP","type":"INTREGISTER","alias":"TEMP"}],)"
        R"("nets":[)" + net("TRIP", "LOCK", "set") + "," + net("RST", "LOCK", "reset") + "," + net("LOCK", "OUT", "in") + "]," +
        R"("ser":{"capacity":16,"channels":["TRIP","LOCK"]},)"
        R"("event_recorder":{"trigger":"TRIP","levels":[{"length":)" + std::to_string(record_length) +
        R"(,"pre_trigger":10,"registers":["TRIP","LOCK","SETPT","LEVEL"]}]}})";
}

static std::vector<uint8_t> compile(const std::string& json)
{
    le_compile_result_t r;
    std::memset(&r, 0, sizeof(r));
    std::vector<uint8_t> out;
    if (le_compile_json(json.c_str(), nullptr, &r) == 0 && r.success) {
        out.assign(r.binary_data, r.binary_data + r.binary_size);
    } else {
        std::printf("  compile: %s\n", r.error_message ? r.error_message : "?");
    }
    le_compile_result_free(&r);
    return out;
}

/* ---- The board ------------------------------------------------------------------------------ */

static le_vm_t s_vm;
static uint32_t s_now_us = 0, s_now_ms = 0;
static std::vector<uint8_t> s_ram(16384, 0);

enum Kind { RAM, BYTES, FLASH };

/** Starts the board: the region, then the program, as a port does. */
static bool boot(Kind kind, const std::vector<uint8_t>& prog)
{
    le_hal_set(le_hal_get_sim());
    le_nvram_deinit();
    bool ok;
    le_nvram_device_t d = device();
    if (kind == RAM) ok = le_nvram_init_ram(s_ram.data(), (uint32_t)s_ram.size());
    else if (kind == BYTES) ok = le_nvram_init_bytes(&d);
    else ok = le_nvram_init_flash(&d);
    le_vm_init(&s_vm);
    ok = ok && le_loader_load(&s_vm, prog.data(), prog.size()) == LE_OK;
    le_vm_start(&s_vm);
    return ok;
}

/** The power comes back: the device works again. */
static void power_on(void) { D.dead = false; D.budget = -1; }

static void scan(int n, bool trip = false, bool rst = false)
{
    for (int i = 0; i < n; i++) {
        le_process_image_set_bool(&s_vm.image, LE_ADDR_MAKE_DIN(0), trip);
        le_process_image_set_bool(&s_vm.image, LE_ADDR_MAKE_DIN(1), rst);
        s_now_us += 1000;
        s_now_ms += 1;
        D.now += 1;
        le_vm_step_us(&s_vm, s_now_us);
        le_nvram_service(s_now_ms);
    }
}

static uint16_t addr(const char* alias)
{
    for (uint16_t i = 0; i < s_vm.alias_count; i++) {
        if (std::strncmp(s_vm.aliases[i].name, alias, LE_ALIAS_NAME_MAX) == 0) return s_vm.aliases[i].addr;
    }
    return 0xFFFF;
}

static bool locked() { return le_process_image_get_bool(&s_vm.image, LE_ADDR_MAKE_DOUT(0)); }
static int32_t setpt() { return le_process_image_get_int(&s_vm.image, addr("SETPT")); }
static void set_setpt(int32_t v) { le_process_image_set_int(&s_vm.image, addr("SETPT"), v); }
/** Sets the setpoint, and a level and a phasor that belong to it, so that a mix of two saves shows. */
static void set_all(int32_t v)
{
    set_setpt(v);
    le_process_image_set_float(&s_vm.image, addr("LEVEL"), (float)v * 0.5f);
    le_complex_t ph = { (float)v, -(float)v };
    le_process_image_set_complex(&s_vm.image, addr("PH"), ph);
}
/** The level and the phasor belong to the setpoint. */
static bool consistent()
{
    int32_t v = setpt();
    le_complex_t ph = le_process_image_get_complex(&s_vm.image, addr("PH"));
    return le_process_image_get_float(&s_vm.image, addr("LEVEL")) == (float)v * 0.5f && ph.r == (float)v && ph.i == -(float)v;
}
static float level() { return le_process_image_get_float(&s_vm.image, addr("LEVEL")); }

static uint32_t total_erases()
{
    uint32_t n = 0;
    for (uint32_t e : D.erases) n += e;
    return n;
}

/* ---- Tests ---------------------------------------------------------------------------------- */

/** RAM: values survive a reset, a new upload of the same program, and a restart of the firmware. */
static void test_ram(const std::vector<uint8_t>& a, const std::vector<uint8_t>& other)
{
    std::printf("RAM\n");
    std::fill(s_ram.begin(), s_ram.end(), 0);
    CHECK(boot(RAM, a), "Starts with a region of RAM that was never used");
    CHECK(addr("SETPT") != 0xFFFF && addr("LEVEL") != 0xFFFF && addr("PH") != 0xFFFF, "The kept registers have names");
    scan(3);
    CHECK(!locked() && setpt() == 0 && level() == 1.5f, "A new board starts from the program's values");
    scan(2, true);
    scan(2);
    set_setpt(42);
    le_process_image_set_float(&s_vm.image, addr("LEVEL"), 2.5f);
    le_complex_t ph = { 1.0f, -2.0f };
    le_process_image_set_complex(&s_vm.image, addr("PH"), ph);
    le_process_image_set_int(&s_vm.image, addr("TEMP"), 7);
    scan(1);
    CHECK(locked(), "The trip locked out");

    le_vm_reset(&s_vm);
    le_vm_start(&s_vm);
    scan(3);
    CHECK(locked(), "The lockout holds through a reset");
    CHECK(setpt() == 42 && level() == 2.5f, "So do the setpoint and the level");
    le_complex_t back = le_process_image_get_complex(&s_vm.image, addr("PH"));
    CHECK(back.r == 1.0f && back.i == -2.0f, "And the phasor");
    CHECK(le_process_image_get_int(&s_vm.image, addr("TEMP")) == 0, "A register that isn't kept starts over");

    CHECK(le_loader_load(&s_vm, a.data(), a.size()) == LE_OK, "The same program is uploaded again");
    le_vm_start(&s_vm);
    scan(3);
    CHECK(locked() && setpt() == 42, "It gets its values back");

    CHECK(boot(RAM, a), "The firmware starts again, with the RAM left as it was");
    scan(3);
    CHECK(locked() && setpt() == 42 && level() == 2.5f, "The values are back");

    CHECK(le_loader_load(&s_vm, other.data(), other.size()) == LE_OK, "Another program, with other names");
    le_vm_start(&s_vm);
    scan(3);
    CHECK(!locked() && setpt() == 0 && level() == 1.5f, "It doesn't get the first program's values");
    set_setpt(99);
    scan(2);
    CHECK(le_loader_load(&s_vm, a.data(), a.size()) == LE_OK, "The first program again");
    le_vm_start(&s_vm);
    scan(3);
    CHECK(locked() && setpt() == 42, "It still gets its own values back");

    scan(2, false, true);
    CHECK(!locked(), "The reset input clears the lockout");
    le_vm_reset(&s_vm);
    le_vm_start(&s_vm);
    scan(2);
    CHECK(!locked(), "And it stays cleared through a reset");
}

/** Byte memory: a power cycle, and a power cut at each write of a save. */
static void test_bytes(const std::vector<uint8_t>& a)
{
    std::printf("Bytes\n");
    make_device(false, 8192, 0, 1);
    CHECK(boot(BYTES, a), "Starts with a memory chip of 8 KB");
    scan(2, true);
    set_all(1000);
    scan(2);
    CHECK(boot(BYTES, a), "The power cycles");
    scan(2);
    CHECK(locked() && setpt() == 1000, "The lockout and the setpoint are back");

    /* A power cut at each write: afterwards the board has the old value or the new one */
    int bad = 0, newer = 0;
    const std::vector<uint8_t> before = D.mem;
    for (long k = 0; k < 40; k++) {
        D.mem = before;
        power_on();
        boot(BYTES, a);
        scan(1);
        set_all(2000 + (int32_t)k);
        D.budget = k;
        scan(1);
        power_on();
        boot(BYTES, a);
        scan(1);
        if (setpt() == 2000 + k) newer++;
        else if (setpt() != 1000) bad++;
        if (!locked() || !consistent()) bad++;
    }
    CHECK(bad == 0, "A power cut leaves the old value or the new one, and the lockout");
    CHECK(newer > 0 && newer < 40, "Early cuts keep the old value, late ones the new");
}

/** Flash: wear spreads over all sectors, nothing is written twice without an erase, and values survive. */
static void test_flash_wear(const std::vector<uint8_t>& a)
{
    std::printf("Flash wear\n");
    make_device(true, 8 * 1024, 1024, 8);
    CHECK(boot(FLASH, a), "Starts with 8 sectors of 1 KB of erased flash");
    le_nvram_policy_t fast = { 1, 1 };
    le_nvram_set_policy(&fast);
    scan(5);
    scan(2, true);
    scan(40);
    CHECK(s_vm.event_rec.levels[0].state.completed, "The trip took a record");
    const uint32_t changes = s_vm.ser.last_id;
    for (int32_t i = 1; i <= 3000; i++) {
        set_all(i);
        scan(1);
    }
    le_nvram_stats_t st;
    CHECK(le_nvram_get_stats(&st) && st.kind == LE_NVRAM_FLASH, "The board reports flash");
    CHECK(st.saves >= 3000, "Each change was saved");
    CHECK(st.failed_saves == 0, "No save failed");
    uint32_t lo = 0xFFFFFFFFu, hi = 0;
    for (uint32_t e : D.erases) { if (e < lo) lo = e; if (e > hi) hi = e; }
    CHECK(hi > 10 && hi - lo <= 2, "Every sector was erased about as often as the others");
    CHECK(st.max_erase_count == hi && st.min_erase_count == lo, "The report agrees with the flash");
    CHECK(D.violations == 0, "Writes were aligned, and only to erased flash");
    CHECK(boot(FLASH, a), "The power cycles");
    scan(2);
    CHECK(locked() && setpt() == 3000 && consistent(), "The newest values are back");
    CHECK(s_vm.ser.last_id == changes && le_ser_count(&s_vm.ser) == changes, "The list of changes from before thousands of saves is back");
    CHECK(s_vm.event_rec.levels[0].state.completed, "And so is the record");
    CHECK(D.violations == 0, "Starting again wrote nothing out of order either");
}

/** Flash: a power cut at each write or erase, while saves go on and old sectors are cleared. */
static void test_flash_power_cuts(const std::vector<uint8_t>& a)
{
    std::printf("Flash power cuts\n");
    make_device(true, 6 * 1024, 1024, 16);
    boot(FLASH, a);
    le_nvram_policy_t fast = { 1, 1 };
    le_nvram_set_policy(&fast);
    scan(2, true);
    for (int32_t i = 1; i <= 120; i++) { set_all(i); scan(1); }
    const std::vector<uint8_t> before = D.mem;
    const std::vector<uint32_t> before_erases = D.erases;

    int bad = 0, cuts = 0, erased_during = 0;
    for (long k = 0; k < 160; k++) {
        D.mem = before;
        D.erases = before_erases;
        power_on();
        boot(FLASH, a);
        le_nvram_set_policy(&fast);
        scan(1);
        int32_t last_saved = setpt();
        D.budget = k;
        uint32_t erases_before = total_erases();
        int32_t i = 0;
        while (!D.dead && i < 400) { set_all(10000 + (int32_t)k * 1000 + i); scan(1); if (!D.dead) last_saved = setpt(); i++; }
        if (total_erases() > erases_before) erased_during++;
        if (!D.dead) continue;
        cuts++;
        int32_t trying = setpt();
        power_on();
        boot(FLASH, a);
        scan(1);
        if (setpt() != last_saved && setpt() != trying) bad++;
        if (!locked() || !consistent()) bad++;
        /* And the board goes on working after the cut */
        set_setpt(-5);
        scan(2);
        boot(FLASH, a);
        scan(1);
        if (setpt() != -5) bad++;
    }
    CHECK(cuts == 160, "The power failed at each of 160 writes and erases");
    CHECK(erased_during > 0, "Some of them while an old sector was cleared");
    CHECK(bad == 0, "Each time the board came back with the last value saved, or the one being saved, and kept working");
    CHECK(D.violations == 0, "No write went to flash that wasn't erased");
}

/** The places of all kept values of the loaded program, from its NVMD chunk. */
static std::vector<uint16_t> kept_places(const std::vector<uint8_t>& prog)
{
    std::vector<uint16_t> out;
    le_chunked_view_t view;
    if (le_loader_parse_chunks(prog.data(), prog.size(), &view) != LE_OK || !view.nvmd) return out;
    le_nvram_desc_t d;
    std::memcpy(&d, view.nvmd, sizeof(d));
    for (uint16_t r = 0; r < d.range_count; r++) {
        le_nvram_range_t rng;
        std::memcpy(&rng, view.nvmd + sizeof(d) + r * sizeof(rng), sizeof(rng));
        for (uint16_t i = 0; i < rng.count; i++) out.push_back((uint16_t)(rng.start_addr + i));
    }
    return out;
}

/** Flash: 600 kept values take several sectors. A cut in the middle leaves all old or all new. */
static void test_large_values(const std::vector<uint8_t>& many)
{
    std::printf("Large values\n");
    const std::vector<uint16_t> places = kept_places(many);
    CHECK(places.size() == 600, "The program keeps 600 values");
    auto set = [&](float v) { for (uint16_t p : places) le_process_image_set_float(&s_vm.image, p, v); };
    auto all = [&](float v) { for (uint16_t p : places) if (le_process_image_get_float(&s_vm.image, p) != v) return false; return true; };

    make_device(true, 16 * 1024, 1024, 8);
    CHECK(boot(FLASH, many), "Starts with 16 sectors of 1 KB");
    le_nvram_policy_t fast = { 1, 1 };
    le_nvram_set_policy(&fast);
    set(1.0f);
    scan(2);
    CHECK(boot(FLASH, many), "The power cycles");
    CHECK(all(1.0f), "All 600 values are back");
    const std::vector<uint8_t> before = D.mem;

    int bad = 0, newer = 0, cuts = 0;
    for (long k = 0; k < 40; k++) {
        D.mem = before;
        power_on();
        boot(FLASH, many);
        le_nvram_set_policy(&fast);
        set(2.0f + (float)k);
        D.budget = k;
        scan(1);
        if (D.dead) cuts++;
        power_on();
        boot(FLASH, many);
        if (all(2.0f + (float)k)) newer++;
        else if (!all(1.0f)) bad++;
    }
    CHECK(cuts >= 8, "The power failed at each write of a save that takes many");
    CHECK(bad == 0, "Each time, all 600 values were the old ones or all the new ones");
    CHECK(newer > 0 && newer < 40, "Early cuts keep the old values, late ones the new");
}

/** Flash: le_nvram_power_fail saves at once, without an erase. */
static void test_power_fail(const std::vector<uint8_t>& a)
{
    std::printf("Power fail\n");
    make_device(true, 8 * 1024, 1024, 8);
    boot(FLASH, a);
    le_nvram_policy_t slow = { 60000, 60000 };
    le_nvram_set_policy(&slow);
    scan(2);
    set_setpt(5);
    scan(1); /* the first save is allowed at once */
    set_setpt(6);
    scan(5, true);
    scan(5);
    CHECK(boot(FLASH, a), "Without a power-fail warning, the power cycles");
    scan(1);
    CHECK(setpt() == 5 && !locked(), "Changes within a minute of the last save are lost");

    le_nvram_set_policy(&slow);
    scan(1);
    set_setpt(7);
    scan(5, true);
    scan(5);
    uint32_t erases = total_erases();
    le_nvram_stats_t st1, st2;
    le_nvram_get_stats(&st1);
    le_nvram_power_fail();
    le_nvram_service(s_now_ms);
    le_nvram_get_stats(&st2);
    CHECK(st2.saves > st1.saves && st2.failed_saves == st1.failed_saves, "A power-fail warning saves at once");
    CHECK(total_erases() == erases, "Without an erase");
    D.budget = 0; /* and the power is gone */
    CHECK(boot(FLASH, (power_on(), a)), "The power comes back");
    scan(1);
    CHECK(setpt() == 7 && locked(), "The values from just before the power failed are back");

    std::vector<le_ser_event_t> ev(16);
    uint16_t n = le_ser_read(&s_vm.ser, 0, ev.data(), 16);
    CHECK(n >= 2, "The list of changes is back too");
    bool trip_seen = false;
    for (uint16_t i = 0; i < n; i++) if (ev[i].address == LE_ADDR_MAKE_DIN(0) && ev[i].value == 1) trip_seen = true;
    CHECK(trip_seen, "With the trip in it");
    CHECK(s_vm.ser.last_id >= n, "And its numbers go on from where they were");
}

/** A flash that erases in the background: the scan never waits for an erase. */
static void test_background_erase(const std::vector<uint8_t>& a, const std::vector<uint8_t>& big)
{
    std::printf("Erases in the background\n");
    make_device(true, 8 * 1024, 1024, 8);
    D.bg = true;
    CHECK(boot(FLASH, a), "Starts on a flash that erases in the background");
    le_nvram_policy_t fast = { 1, 1 };
    le_nvram_set_policy(&fast);
    scan(5);
    scan(2, true);
    scan(40);
    for (int32_t i = 1; i <= 3000; i++) {
        set_all(i);
        scan(1);
    }
    le_nvram_stats_t st;
    le_nvram_get_stats(&st);
    CHECK(D.erase_starts > 10, "Sectors were erased in the background");
    CHECK(st.erase_waits == 0, "The scan never waited for an erase");
    CHECK(D.violations == 0, "Nothing touched the flash while it erased");
    CHECK(st.failed_saves == 0, "No save failed");
    CHECK(st.saves > 20, "Saves went on between the erases");
    uint32_t lo = 0xFFFFFFFFu, hi = 0;
    for (uint32_t e : D.erases) { if (e < lo) lo = e; if (e > hi) hi = e; }
    CHECK(hi - lo <= 2, "The wear is still spread over every sector");

    /* The power fails, perhaps in the middle of an erase: the save waits for it, and then saves everything */
    while (!(le_nvram_get_stats(&st), st.erasing)) { set_all(s_now_ms % 1000 + 5000); scan(1); }
    const int32_t last = setpt();
    le_nvram_power_fail();
    le_nvram_service(s_now_ms);
    le_nvram_get_stats(&st);
    CHECK(st.erase_waits == 1 && !st.erasing, "A power failure during an erase waits for it");
    D.budget = 0;
    power_on();
    CHECK(boot(FLASH, a), "The power comes back");
    scan(1);
    CHECK(setpt() == last && consistent() && locked(), "The values from just before the power failed are back");
    CHECK(D.violations == 0, "Still nothing touched the flash while it erased");

    /* The power is cut in the middle of an erase, without a warning */
    int good = 0, tries = 0;
    for (int k = 0; k < 12; k++) {
        int32_t before = setpt();
        int guard = 0;
        while (!(le_nvram_get_stats(&st), st.erasing) && guard++ < 5000) { set_all(before + 1 + guard); scan(1); }
        scan(k * 20);
        cut_during_erase();
        power_on();
        tries++;
        if (boot(FLASH, a)) {
            scan(1);
            if (consistent() && locked() && setpt() > before) good++;
        }
        le_nvram_set_policy(&fast);
    }
    CHECK(good == tries, "After a cut in the middle of an erase, the values are whole, and from after the erase began");
    CHECK(D.violations == 0, "And recovering touched nothing out of turn");

    /* A record larger than the free room: the save waits for erases in the background */
    make_device(true, 128 * 1024, 4096, 8);
    D.bg = true;
    CHECK(boot(FLASH, big), "Starts with a long record");
    le_nvram_set_policy(&fast);
    scan(20);
    for (int32_t i = 1; i <= 2500; i++) { set_all(i); scan(1); } /* the region fills with old saves */
    scan(3, true);
    le_event_rec_level_t* lvl = &s_vm.event_rec.levels[0];
    int guard = 0;
    while (!lvl->state.completed && guard++ < 20000) scan(1, true);
    CHECK(lvl->state.completed, "A record was taken");
    std::vector<uint8_t> samples(lvl->sample_buffer, lvl->sample_buffer + lvl->buffer_bytes);
    le_nvram_stats_t before;
    le_nvram_get_stats(&before);
    scan(6000); /* enough for the erases that make its room */
    le_nvram_get_stats(&st);
    CHECK(st.failed_saves == 0 && st.erase_waits == 0, "It was saved, once the room was erased, and the scan never waited");
    CHECK(st.erases > before.erases, "It needed erases first");
    CHECK(boot(FLASH, big), "The power cycles");
    lvl = &s_vm.event_rec.levels[0];
    CHECK(lvl->state.completed && std::memcmp(samples.data(), lvl->sample_buffer, samples.size()) == 0, "The whole record is back");
    CHECK(D.violations == 0, "Nothing touched the flash while it erased");
}

/** Event records: a finished record survives a power cycle, and re-arming clears it there too. */
static void test_records(const std::vector<uint8_t>& prog, uint32_t region, uint32_t sector, const char* what)
{
    std::printf("Records: %s\n", what);
    make_device(true, region, sector, 8);
    CHECK(boot(FLASH, prog), "Starts");
    le_nvram_stats_t st;
    le_nvram_get_stats(&st);
    CHECK(st.keeps_regs && st.keeps_ser && st.keeps_records, "Everything fits");
    set_setpt(77);
    scan(20);
    scan(3, true);
    le_event_rec_level_t* lvl = &s_vm.event_rec.levels[0];
    int guard = 0;
    while (!lvl->state.completed && guard++ < 20000) scan(1, true);
    CHECK(lvl->state.completed, "A record was taken");
    scan(2, true);
    std::vector<uint8_t> samples(lvl->sample_buffer, lvl->sample_buffer + lvl->buffer_bytes);
    uint32_t id = lvl->record_id;
    le_nvram_get_stats(&st);
    CHECK(st.failed_saves == 0, "It was saved");

    CHECK(boot(FLASH, prog), "The power cycles");
    lvl = &s_vm.event_rec.levels[0];
    CHECK(lvl->state.completed && lvl->record_id == id, "The record is back, with its number");
    CHECK(std::memcmp(samples.data(), lvl->sample_buffer, samples.size()) == 0, "And all of its samples");
    scan(5);
    CHECK(lvl->state.completed, "A finished record waits to be read, as before");

    le_event_rec_arm(&s_vm.event_rec);
    scan(2);
    CHECK(boot(FLASH, prog), "Re-armed, and the power cycles");
    CHECK(!s_vm.event_rec.levels[0].state.completed, "The old record stays gone");
    CHECK(D.violations == 0, "Nothing was written out of order");
}

/** A region too small for the records still keeps the retained values. */
static void test_small_region(const std::vector<uint8_t>& big)
{
    std::printf("Small region\n");
    make_device(true, 4 * 1024, 1024, 8);
    CHECK(boot(FLASH, big), "Starts with 4 KB of flash for a program with a 40 KB record");
    le_nvram_stats_t st;
    le_nvram_get_stats(&st);
    CHECK(st.keeps_regs && !st.keeps_records, "It keeps the retained values, and not the records");
    set_setpt(11);
    scan(3, true);
    int guard = 0;
    while (!s_vm.event_rec.levels[0].state.completed && guard++ < 20000) scan(1, true);
    le_nvram_power_fail();
    scan(1);
    le_nvram_get_stats(&st);
    CHECK(st.failed_saves == 0, "No save failed: the record wasn't tried");
    power_on();
    CHECK(boot(FLASH, big), "The power cycles");
    scan(1);
    CHECK(setpt() == 11 && locked(), "The retained values are back");
    CHECK(!s_vm.event_rec.levels[0].state.completed, "The record isn't");
}

/** A lockout in an HDL block: `retain reg` keeps it through a power cycle, plain `reg` doesn't. */
static void test_hdl_retain()
{
    std::printf("HDL retain\n");
    auto lockout = [](const char* decl) {
        return std::string(R"({"name":"H","elements":[)"
            R"({"name":"TRIP","type":"DIGITALINPUT","address":"%DIN0"},)"
            R"({"name":"RST","type":"DIGITALINPUT","address":"%DIN1"},)"
            R"({"name":"L86","type":"HDL_BLOCK","inputs":[{"name":"trip","type":"bool"},{"name":"reset","type":"bool"}],)"
            R"("outputs":[{"name":"t","type":"bool"}],"code":")") + decl +
            R"( held = false;\nwire bool now = trip || (held && !reset);\nheld = now;\nt = now;"},)"
            R"({"name":"OUT","type":"DIGITALOUTPUT","address":"%DOUT0"}],"nets":[)" +
            net("TRIP", "L86", "trip") + "," + net("RST", "L86", "reset") + "," +
            R"({"output":{"name":"L86","port":"t"},"inputs":[{"name":"OUT","port":"in"}]}]})";
    };
    const std::vector<uint8_t> kept = compile(lockout("retain reg bool"));
    const std::vector<uint8_t> plain = compile(lockout("reg bool"));
    CHECK(!kept.empty() && !plain.empty(), "Both lockouts compile");
    CHECK(kept.size() > plain.size(), "Only the one with retain has a list of kept values");

    for (int retained = 1; retained >= 0; retained--) {
        const std::vector<uint8_t>& prog = retained ? kept : plain;
        make_device(true, 8 * 1024, 1024, 8);
        boot(FLASH, prog);
        scan(3);
        scan(2, true);
        scan(3);
        CHECK(locked(), retained ? "retain reg: the trip locks out" : "reg: the trip locks out");
        le_nvram_power_fail();
        scan(1);
        power_on();
        boot(FLASH, prog);
        scan(2);
        if (retained) CHECK(locked(), "retain reg: still locked out after a power cycle");
        else CHECK(!locked(), "reg: the lockout is gone after a power cycle");
    }
    scan(1, false, true);
    CHECK(!locked(), "The reset still clears it");

    le_compile_result_t r;
    std::memset(&r, 0, sizeof(r));
    const std::string wrong = lockout("retain bool");
    CHECK(le_compile_json(wrong.c_str(), nullptr, &r) != 0 || !r.success, "'retain' without 'reg' is refused");
    CHECK(r.error_message && std::strstr(r.error_message, "'retain' goes before 'reg'"), "and the error says how to write it");
    le_compile_result_free(&r);
}

/** What the compiler reports a board keeps is what a board keeps, for regions from too small to large. */
static void test_plan()
{
    std::printf("Plan\n");
    const std::string circuit = relay("SETPT", 300);
    int agree = 0, tried = 0;
    bool seen[4] = { false, false, false, false };
    for (uint32_t kb = 3; kb <= 64; kb++) {
        const std::string board = R"({"device":{"name":"B","firmware_version":"1.0","protocol_version":1},"limits":{"nvram_total_bytes":)" +
            std::to_string(kb * 1024u) + R"(,"nvram_block_size":1024,"slot_size_bytes":1048576,"workspace_bytes":131072}})";
        le_compiler_options_t opts = le_compiler_options_init_default();
        le_compile_result_t r;
        std::memset(&r, 0, sizeof(r));
        if (le_compile_json_ex(circuit.c_str(), board.c_str(), &opts, &r) != 0 || !r.success) {
            /* Too small for the retained values: the compiler refuses, and the board keeps nothing */
            make_device(true, kb * 1024u, 1024, 1);
            const std::vector<uint8_t> prog = compile(circuit);
            le_nvram_stats_t st;
            tried++;
            if (boot(FLASH, prog) && le_nvram_get_stats(&st) && !st.keeps_regs) { agree++; seen[0] = true; }
            le_compile_result_free(&r);
            continue;
        }
        const std::vector<uint8_t> prog(r.binary_data, r.binary_data + r.binary_size);
        const bool v = r.keeps_values != 0, c = r.keeps_changes != 0, k = r.keeps_records != 0;
        le_compile_result_free(&r);
        make_device(true, kb * 1024u, 1024, 1);
        le_nvram_stats_t st;
        tried++;
        if (boot(FLASH, prog) && le_nvram_get_stats(&st) && st.keeps_regs == v && st.keeps_ser == c && st.keeps_records == k) agree++;
        seen[(v ? 1 : 0) + (c ? 1 : 0) + (k ? 1 : 0)] = true;
    }
    CHECK(tried == 62 && agree == tried, "For 62 sizes of region, the compiler and the board agree on what is kept");
    CHECK(seen[1] && seen[2] && seen[3], "Among them: the values, the values and the list of changes, and everything");
}

static void test_setup_and_checks(const std::vector<uint8_t>& a)
{
    std::printf("Setup\n");
    make_device(true, 2 * 1024, 1024, 8);
    le_nvram_device_t d = device();
    CHECK(!le_nvram_init_flash(&d), "Two sectors are too few");
    make_device(true, 8 * 1024, 1024, 3);
    d = device();
    CHECK(!le_nvram_init_flash(&d), "A write size must be a power of two");
    make_device(true, 128 * 1024, 1024, 8);
    d = device();
    CHECK(!le_nvram_init_flash(&d), "128 sectors are more than the library manages");
    d.sector_size = 4096;
    CHECK(le_nvram_init_flash(&d), "Larger sectors make it fit");
    CHECK(!le_nvram_init_ram(s_ram.data(), 512), "RAM needs 1 KB at least");

    make_device(true, 8 * 1024, 1024, 8);
    boot(FLASH, a);
    set_setpt(3);
    scan(2, true);
    CHECK(le_nvram_format(), "Format");
    CHECK(boot(FLASH, a), "The power cycles");
    scan(1);
    CHECK(setpt() == 0 && !locked(), "Formatted, the board starts from the program's values");

    le_nvram_deinit();
    le_vm_init(&s_vm);
    CHECK(le_loader_load(&s_vm, a.data(), a.size()) == LE_OK, "A board without a region runs programs with retained values");
    le_nvram_stats_t st;
    CHECK(!le_nvram_get_stats(&st), "It has nothing to report");

    uint8_t desc[sizeof(le_nvram_desc_t) + sizeof(le_nvram_range_t)];
    le_nvram_desc_t h = { 0x1234, 4, 1, 0 };
    le_nvram_range_t r = { LE_ADDR_MAKE_INT_REG(0), 1 };
    std::memcpy(desc, &h, sizeof(h));
    std::memcpy(desc + sizeof(h), &r, sizeof(r));
    CHECK(le_nvram_check_desc(desc, sizeof(desc)) == LE_OK, "A right description of retained values passes");
    h.payload_bytes = 8;
    std::memcpy(desc, &h, sizeof(h));
    CHECK(le_nvram_check_desc(desc, sizeof(desc)) != LE_OK, "Wrong sizes don't");
    h.payload_bytes = 4; h.range_count = 2;
    std::memcpy(desc, &h, sizeof(h));
    CHECK(le_nvram_check_desc(desc, sizeof(desc)) != LE_OK, "Nor more ranges than are there");
}

int main()
{
    std::printf("=== Kept values ===\n");
    const std::vector<uint8_t> a = compile(relay());
    const std::vector<uint8_t> other = compile(relay("OTHER"));
    const std::vector<uint8_t> big = compile(relay("SETPT", 2000));
    std::string m = R"({"name":"M","elements":[)";
    for (int i = 0; i < 600; i++) m += R"({"name":"K)" + std::to_string(i) + R"(","type":"FLOATREGISTER","retentive":true},)";
    m += R"({"name":"Z","type":"BOOLREGISTER"}],"nets":[]})";
    const std::vector<uint8_t> many = compile(m);
    if (a.empty() || other.empty() || big.empty() || many.empty()) {
        std::printf("A test program didn't compile\n");
        return 1;
    }
    test_ram(a, other);
    test_bytes(a);
    test_flash_wear(a);
    test_flash_power_cuts(a);
    test_large_values(many);
    test_power_fail(a);
    test_background_erase(a, big);
    test_records(a, 16 * 1024, 1024, "one sector each");
    test_records(big, 128 * 1024, 4096, "40 KB, over many sectors");
    test_small_region(big);
    test_hdl_retain();
    test_plan();
    test_setup_and_checks(a);
    std::printf("\n%d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
