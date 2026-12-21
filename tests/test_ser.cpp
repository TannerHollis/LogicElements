/**
 * @file test_ser.cpp
 * @brief Tests the sequence of events from the circuit file to the changes that a host reads.
 */

#include "bench.h"
#include <atomic>
#include <thread>

static const std::string INPUTS =
    "{\"name\":\"IN0\",\"type\":\"DIGITALINPUT\",\"address\":\"%DIN0\"},"
    "{\"name\":\"IN1\",\"type\":\"DIGITALINPUT\",\"address\":\"%DIN1\"},"
    "{\"name\":\"OUT0\",\"type\":\"DIGITALOUTPUT\",\"address\":\"%DOUT0\"},"
    "{\"name\":\"A\",\"type\":\"AND\"},{\"name\":\"N\",\"type\":\"NOT\"}";

/** A = IN0 and IN1, N = not A, OUT0 = N */
static std::string circuit(const std::string& ser, const std::string& more = "", const std::string& more_nets = "")
{
    return "{\"name\":\"T\",\"elements\":[" + INPUTS + more + "],\"nets\":[" + net("IN0", "out", "A", "a") + "," +
           net("IN1", "out", "A", "b") + "," + net("A", "out", "N", "in") + "," + net("N", "out", "OUT0", "in") +
           more_nets + "],\"ser\":" + ser + "}";
}

static le_ser_status_t status(Bench& b)
{
    le_ser_status_t s;
    memset(&s, 0, sizeof(s));
    CHECK(le_host_ser_status(b.host, &s, 200) == 0);
    return s;
}

static std::vector<le_ser_event_t> read(Bench& b, uint32_t after = 0)
{
    std::vector<le_ser_event_t> events(300);
    int count = le_host_ser_read(b.host, after, events.data(), events.size(), 200);
    CHECK(count >= 0);
    events.resize(count > 0 ? count : 0);
    return events;
}

/* ---- Tests ---------------------------------------------------------------------------------- */

static void test_changes_match_the_scans()
{
    for (int level = 0; level <= 3; level++) {
        Bench b;
        REQUIRE(b.compile(circuit(R"({"capacity":100,"channels":[{"address":"IN0","trigger":"both"},
            {"address":"A","trigger":"rising"},{"address":"N","trigger":"falling"},"OUT0"]})"), nullptr, level));
        REQUIRE(b.load());

        struct Change { uint64_t time; int channel, value; };
        std::vector<Change> expected;
        bool before[4] = {false};
        for (int i = 0; i < 40; i++) {
            bool in0 = ((i * 7) & 4) != 0, in1 = (i % 3) == 0;
            b.input(0, in0); b.input(1, in1);
            REQUIRE(b.step());
            const bool now[4] = {in0, in0 && in1, !(in0 && in1), !(in0 && in1)};
            const int edges[4] = {3, 1, 2, 3};
            for (int c = 0; c < 4; c++) {
                if (i > 0 && now[c] != before[c] && (edges[c] & (now[c] ? 1 : 2))) expected.push_back({b.now, c, now[c]});
                before[c] = now[c];
            }
        }
        std::vector<le_ser_event_t> events = read(b);
        REQUIRE(expected.size() > 30 && events.size() == expected.size());
        bool same = true;
        for (size_t i = 0; i < events.size(); i++) {
            same = same && events[i].timestamp_us == expected[i].time && events[i].channel == expected[i].channel &&
                   events[i].value == expected[i].value && events[i].sequence_id == i + 1;
        }
        CHECK(same);
        CHECK(status(b).count == events.size() && status(b).last_id == events.size() && status(b).lost == 0);
        CHECK(status(b).board_time_us == b.now && status(b).capacity == 100);
    }
}

static void test_ring_and_reading()
{
    Bench b;
    REQUIRE(b.compile(circuit(R"({"capacity":10,"channels":["IN0"]})")) && b.load());
    CHECK(status(b).count == 0 && status(b).last_id == 0 && read(b).empty());
    auto toggle = [&](int times) {
        for (int i = 0; i < times; i++) {
            b.input(0, !le_process_image_get_bool(&b.vm.image, LE_ADDR_MAKE_DIN(0)));
            b.step();
        }
    };
    b.step();
    toggle(4);
    CHECK(read(b).size() == 4 && read(b, 2).size() == 2 && read(b, 4).empty() && read(b, 99).empty());
    CHECK(read(b, 2)[0].sequence_id == 3);

    toggle(21); /* 25 in all: the ring keeps 16 to 25 */
    std::vector<le_ser_event_t> events = read(b, 4);
    REQUIRE(events.size() == 10);
    CHECK(events[0].sequence_id == 16 && events[9].sequence_id == 25 && events[9].timestamp_us == b.now);
    CHECK(status(b).count == 10 && status(b).lost == 15);

    /* Clearing takes only what the host has seen, and the numbers go on */
    CHECK(le_host_ser_clear(b.host, 23, 200) == 0);
    CHECK(read(b).size() == 2 && read(b)[0].sequence_id == 24 && status(b).lost == 0);
    CHECK(le_host_ser_clear(b.host, 10, 200) == 0 && read(b).size() == 2);
    CHECK(le_host_ser_clear(b.host, 0xFFFFFFFFu, 200) == 0 && read(b).empty());
    toggle(1);
    CHECK(read(b).size() == 1 && read(b)[0].sequence_id == 26);

    /* A damaged packet is asked for again */
    toggle(9);
    g_corrupt_at = 30;
    CHECK(read(b).size() == 10);
    CHECK(g_corrupt_at == -1);
}

static void test_start_reset_and_new_program()
{
    Bench b;
    const std::string json = circuit(R"({"channels":["IN0","N"]})");
    REQUIRE(b.compile(json) && b.load());
    b.input(0, true); /* already on when the program starts, and N turns on by itself */
    b.step();
    b.step();
    CHECK(status(b).count == 0);
    b.input(0, false);
    b.step();
    CHECK(status(b).count == 1);

    const le_ser_status_t before = status(b);
    le_vm_reset(&b.vm);
    CHECK(status(b).count == 0 && status(b).last_id == 1);
    b.input(0, true);
    b.step();
    CHECK(status(b).count == 0);
    b.input(0, false);
    b.step();
    REQUIRE(read(b).size() == 1);
    CHECK(read(b)[0].sequence_id == 2 && read(b)[0].channel == 0 && read(b)[0].address == LE_ADDR_MAKE_DIN(0));
    CHECK(status(b).program_id == before.program_id);

    /* Another program doesn't reuse numbers either */
    const std::vector<uint8_t> first = b.program;
    REQUIRE(b.compile(circuit(R"({"channels":["IN1"]})")) && b.load());
    CHECK(status(b).program_id != before.program_id && status(b).channel_count == 1 && status(b).count == 0);
    b.step();
    b.input(1, true);
    b.step();
    REQUIRE(read(b).size() == 1);
    CHECK(read(b)[0].sequence_id == 3);

    /* A swap while the program runs, with a signal that is on before and after it */
    const std::vector<uint8_t> running = b.program;
    REQUIRE(le_loader_load(&b.vm, running.data(), running.size()) == LE_OK);
    le_vm_start(&b.vm);
    b.input(0, true);
    b.input(1, true);
    b.step();
    REQUIRE(le_loader_swap_online(&b.vm, first.data(), first.size()) == LE_OK);
    b.input(0, true);
    b.input(1, true);
    b.step();
    b.step();
    CHECK(status(b).channel_count == 2 && status(b).count == 0);
    b.input(1, false);
    b.step();
    REQUIRE(read(b).size() == 1);
    CHECK(read(b)[0].channel == 1 && read(b)[0].value == 1); /* N = not (1 and 0) */
}

static void test_channels()
{
    Bench b;
    std::string list, elements;
    for (int i = 0; i < 64; i++) {
        const std::string name = "G" + std::to_string(i);
        elements += ",{\"name\":\"" + name + "\",\"type\":\"NOT\"}";
        list += (i ? "," : "") + ("{\"address\":\"" + name + "\",\"trigger\":\"" + (i % 2 ? "falling" : "rising") + "\"}");
    }
    std::string nets;
    for (int i = 0; i < 64; i++) nets += "," + net("IN0", "out", ("G" + std::to_string(i)).c_str(), "in");
    REQUIRE(b.compile(circuit("{\"capacity\":70,\"channels\":[" + list + "]}", elements, nets), nullptr, 0) && b.load());

    std::vector<le_ser_channel_t> channels(status(b).channel_count);
    REQUIRE(channels.size() == 64);
    REQUIRE(le_host_ser_channels(b.host, channels.data(), 64, 200) == 0);
    bool same = true;
    for (int i = 0; i < 64; i++) same = same && channels[i].trigger_mode == (i % 2 ? 2 : 1) && LE_ADDR_IS_BOOL(channels[i].address);
    CHECK(same);

    b.step();
    b.input(0, true); /* every one turns off: the odd half is listed, in order */
    b.step();
    std::vector<le_ser_event_t> events = read(b);
    REQUIRE(events.size() == 32);
    CHECK(events[0].channel == 1 && events[31].channel == 63 && events[31].address == channels[63].address);
    CHECK(events[0].timestamp_us == events[31].timestamp_us);

    list += ",\"IN0\"";
    CHECK(!b.compile(circuit("{\"channels\":[" + list + "]}", elements, nets)) && b.error_has("The limit is 64"));
}

static void test_circuit_errors()
{
    Bench b;
    auto rejects = [&](const char* ser, const char* text) {
        bool ok = !b.compile(circuit(ser)) && b.error_has(text) && b.error_has("Sequence of Events Error");
        if (!ok) printf("  [%s] gave: %s\n", ser, b.error().c_str());
        return ok;
    };
    CHECK(rejects(R"({"channels":["NOPE"]})", "no signal named 'NOPE'"));
    CHECK(rejects(R"({"channels":["%DOUT9"]})", "doesn't use '%DOUT9'"));
    CHECK(rejects(R"({"channels":["%B3"]})", "Use the name of the element"));
    CHECK(rejects(R"({"channels":[{"address":"IN0","trigger":"up"}]})", "'up'"));
    CHECK(rejects(R"({"capacity":0,"channels":["IN0"]})", "\"capacity\""));
    CHECK(rejects(R"({"capacity":70000,"channels":["IN0"]})", "\"capacity\""));
    CHECK(!b.compile(circuit(R"({"channels":["AI"]})", R"(,{"name":"AI","type":"ANALOGINPUT","channel":0,"mode":"raw"})")));
    CHECK(b.error_has("'AI' isn't a digital signal"));

    /* An output that isn't connected yet is a warning, so that a half-finished circuit still runs */
    REQUIRE(b.compile(circuit(R"({"channels":["OUT1","IN0"]})", R"(,{"name":"OUT1","type":"DIGITALOUTPUT","address":"%DOUT1"})")));
    REQUIRE(b.load());
    CHECK(status(b).channel_count == 2);
    b.step();
    b.input(0, true);
    b.step();
    REQUIRE(read(b).size() == 1);
    CHECK(read(b)[0].channel == 1);

    CHECK(b.compile(circuit(R"({"enabled":true,"channels":[]})")));
    CHECK(b.result.warnings && strstr(b.result.warnings, "no signals"));
    REQUIRE(b.load());
    CHECK(status(b).channel_count == 0 && status(b).capacity == 0 && read(b).empty());
    le_ser_channel_t channel;
    CHECK(le_host_ser_channels(b.host, &channel, 1, 200) == -4);
    CHECK(b.compile(circuit(R"({"enabled":false,"channels":["NOPE"]})")));
}

static void test_together_with_a_waveform()
{
    Bench b;
    std::string json = circuit(R"({"capacity":20,"channels":["IN0"]})");
    json.insert(1, R"("event_recorder":{"trigger":"IN0","levels":[{"length":31,"pre_trigger":1,"registers":["IN0","N","A"]}]},)");
    REQUIRE(b.compile(json) && b.load());
    CHECK(b.vm.ser.events && ((uintptr_t)b.vm.ser.events % 8) == 0);
    CHECK((uint8_t*)(b.vm.ser.events + 20) <= b.vm.ram_workspace + sizeof(b.vm.ram_workspace));
    CHECK(b.vm.event_rec.levels[0].sample_buffer + b.vm.event_rec.levels[0].buffer_bytes <= (uint8_t*)b.vm.ser.events);
    for (int i = 0; i < 40; i++) {
        b.input(0, i % 2);
        b.step();
    }
    /* Both use the same clock */
    std::vector<uint8_t> raw(31 * 11);
    le_event_rec_status_t record = b.status();
    REQUIRE(le_host_event_read(b.host, &record, raw.data(), raw.size(), 200) == 0);
    const std::vector<le_ser_event_t> events = read(b);
    REQUIRE(events.size() == 20 && events[0].sequence_id == 20);
    bool same = true;
    for (uint16_t r = 0; r < 31; r++) {
        uint64_t time = 0;
        double value = -1;
        CHECK(le_host_event_value(&record, raw.data(), r, 0, &time, &value, nullptr));
        for (const auto& e : events) same = same && (e.timestamp_us != time || e.value == value);
    }
    CHECK(same);
    CHECK(record.trigger_time_us + 18000 + 1000 == events[0].timestamp_us);
}

static void test_board_limits()
{
    const std::string json = circuit(R"({"capacity":100,"channels":["IN0"]})"); /* 1608 bytes */
    Bench b;
    CHECK(b.compile(json, R"({"device":{"name":"Large"},"limits":{"workspace_bytes":2048}})"));
    CHECK(!b.compile(json, R"({"device":{"name":"Small"},"limits":{"workspace_bytes":1024}})"));
    CHECK(b.error_has("1608 bytes sequence of events"));
    CHECK(!b.compile(json, R"({"device":{"name":"None"},"features":{"event_recorder":false}})"));
    CHECK(b.error_has("doesn't support it"));
    CHECK(!b.compile(json, nullptr, 2, false, 12) && b.error_has("container version 12"));

    /* The board checks as well */
    REQUIRE(b.compile(circuit(R"({"capacity":60000,"channels":["IN0"]})")));
    CHECK(le_loader_load(&b.vm, b.program.data(), b.program.size()) == LE_ERR_CAPACITY);
}

static void test_damaged_settings_are_refused()
{
    uint8_t chunk[4 + 8] = {LE_SERC_VERSION, 2, 16, 0, 0x00, 0x00, 3, 0, 0x01, 0x00, 1, 0};
    const le_ser_channel_t* channels = nullptr;
    uint16_t count = 0, capacity = 0;
    CHECK(le_ser_parse_chunk(chunk, sizeof(chunk), &channels, &count, &capacity) == LE_OK && count == 2 && capacity == 16);
    for (size_t len = 0; len < sizeof(chunk); len++) {
        CHECK(le_ser_parse_chunk(chunk, len, &channels, &count, &capacity) == LE_ERR_INVALID_HEADER);
    }
    auto with = [&](int at, uint8_t value) {
        std::vector<uint8_t> copy(chunk, chunk + sizeof(chunk));
        copy[at] = value;
        return le_ser_parse_chunk(copy.data(), copy.size(), &channels, &count, &capacity);
    };
    CHECK(with(0, 9) == LE_ERR_INVALID_VERSION);
    CHECK(with(1, 0) == LE_ERR_INVALID_HEADER && with(1, 65) == LE_ERR_CAPACITY);
    CHECK(with(2, 0) == LE_ERR_INVALID_HEADER);
    CHECK(with(6, 0) == LE_ERR_INVALID_HEADER && with(6, 4) == LE_ERR_INVALID_HEADER);
}

/** Reads on one thread while the scan runs on another, as on a board with two cores. */
static void test_reading_while_scans_run()
{
    le_process_image_t img;
    le_header_t header;
    memset(&header, 0, sizeof(header));
    header.digital_in_count = 8;
    alignas(8) uint8_t memory[64] = {0};
    uint32_t used = 0;
    REQUIRE(le_process_image_bind(&img, memory, sizeof(memory), &header, &used) == LE_OK);

    le_ser_channel_t channels[8];
    for (int i = 0; i < 8; i++) channels[i] = {LE_ADDR_MAKE_DIN(i), LE_SER_EDGE_BOTH, 0};
    le_ser_event_t ring[16];
    le_ser_t ser;
    memset(&ser, 0, sizeof(ser));
    le_ser_setup(&ser, channels, 8, ring, 16);

    std::atomic<bool> done{false};
    std::thread scan([&] {
        for (uint64_t t = 1; t <= 300000; t++) {
            for (int i = 0; i < 8; i++) le_process_image_set_bool(&img, LE_ADDR_MAKE_DIN(i), (t >> i) & 1);
            le_ser_scan(&ser, &img, t);
            if (t % 8 == 0) std::this_thread::yield();
        }
        done = true;
    });
    uint32_t last = 0;
    size_t seen = 0;
    bool intact = true;
    while (!done || last != ser.last_id) {
        le_ser_event_t events[7];
        uint16_t count = le_ser_read(&ser, last, events, 7);
        for (uint16_t i = 0; i < count; i++) {
            const le_ser_event_t& e = events[i];
            intact = intact && e.sequence_id > last && (i == 0 || e.sequence_id == last + 1) &&
                     e.value == ((e.timestamp_us >> e.channel) & 1) && e.address == LE_ADDR_MAKE_DIN(e.channel);
            last = e.sequence_id;
            seen++;
        }
    }
    scan.join();
    CHECK(intact);
    CHECK(seen > 100);
}

#if !LE_ENABLE_EVENT_REC
/** The program runs, and the host learns that the board has no list. */
static void test_board_without_list()
{
    Bench b;
    REQUIRE(b.compile(circuit(R"({"channels":["IN0"]})")) && b.load() && b.step());
    le_ser_status_t s;
    CHECK(le_host_ser_status(b.host, &s, 200) == -3);
}
#endif

int main()
{
    le_hal_t hal = *le_hal_get_sim();
    hal.uart_write = board_uart_write;
    le_hal_set(&hal);

#if !LE_ENABLE_EVENT_REC
    test_board_without_list();
#else
    test_changes_match_the_scans();
    test_ring_and_reading();
    test_start_reset_and_new_program();
    test_channels();
    test_circuit_errors();
    test_together_with_a_waveform();
    test_board_limits();
    test_damaged_settings_are_refused();
    test_reading_while_scans_run();
#endif

    printf("Sequence of events: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
