/**
 * @file le_event_recorder.cpp
 * @brief Implementation of the event recorder settings in the compiler.
 */

#include "le_event_recorder.h"
#include "le_compiler_core.h"
#include "le_event_rec.h"
#include "le_ser.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace LogicElements {

static const std::string PROBE_PREFIX = "__event_recorder_probe_";

static std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static std::string trimmed(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

static std::string type_of(const JsonValue& element)
{
    return lower(element.get("type").as_string());
}

static bool is_tag(const std::string& type) { return type == "tag"; }

static bool is_send_tag(const JsonValue& element)
{
    return is_tag(type_of(element)) && lower(element.get("direction").as_string()) == "send";
}

static bool is_pin(uint16_t addr)
{
    return LE_ADDR_IS_DIN(addr) || LE_ADDR_IS_DOUT(addr) || LE_ADDR_IS_AIN(addr) || LE_ADDR_IS_AOUT(addr);
}

static const JsonValue* find_element(const JsonValue& circuit, const std::string& name)
{
    for (const auto& el : circuit.get("elements").as_array()) {
        if (el.is_object() && el.get("name").as_string() == name) return &el;
    }
    return nullptr;
}

/** Finds the element and output port wired to an element with one input. */
static bool find_driver(const JsonValue& circuit, const std::string& name, std::string& element, std::string& port)
{
    for (const auto& net : circuit.get("nets").as_array()) {
        for (const auto& input : net.get("inputs").as_array()) {
            if (input.get("name").as_string() != name) continue;
            element = net.get("output").get("name").as_string();
            port = net.get("output").get("port").as_string();
            return true;
        }
    }
    return false;
}

bool EventRecorderPlan::fail(const std::string& message)
{
    m_error = std::string(m_section) + " Error: " + message;
    return false;
}

bool EventRecorderPlan::read_count(const JsonValue& level, const char* key, int fallback, int lowest, int id, int& out)
{
    double value = level.contains(key) ? level.get(key).as_double(-1.0) : fallback;
    if (!(value >= lowest && value <= 65535.0) || value != static_cast<int>(value)) {
        return fail("\"" + std::string(key) + "\" of level " + std::to_string(id) + " must be a whole number from " +
                    std::to_string(lowest) + " to 65535.");
    }
    out = static_cast<int>(value);
    return true;
}

bool EventRecorderPlan::read_edge(const JsonValue& value, int& out)
{
    std::string edge = lower(trimmed(value.as_string()));
    if (edge == "rising") out = LE_SER_EDGE_RISING;
    else if (edge == "falling") out = LE_SER_EDGE_FALLING;
    else if (edge == "both") out = LE_SER_EDGE_BOTH;
    else return fail("trigger edge '" + edge + "' isn't \"rising\", \"falling\", or \"both\".");
    return true;
}

template <typename Fn> bool EventRecorderPlan::each_signal(Fn fn)
{
    m_section = "Event Recorder";
    for (Level& level : m_levels) {
        if (!fn(level.trigger)) return false;
        for (Signal& channel : level.channels) {
            if (!fn(channel)) return false;
        }
    }
    m_section = "Sequence of Events";
    for (SerChannel& channel : m_ser) {
        if (!fn(channel.signal)) return false;
    }
    return true;
}

bool EventRecorderPlan::match_element(JsonValue& circuit, const JsonValue& element, const std::string& port, Signal& out)
{
    out.element = element.get("name").as_string();
    const std::string type = type_of(element);
    if (type != "hdl_block") {
        out.port = lower(port);
        return true;
    }

    out.port = port;
    if (port.empty()) {
        const auto& outputs = element.get("outputs").as_array();
        if (outputs.size() != 1) {
            return fail("'" + out.label + "' has " + std::to_string(outputs.size()) +
                        " outputs. Name the one to record, such as '" + out.element + ".output'.");
        }
        out.port = outputs[0].get("name").as_string();
    }

    /* Expanding the block moves this net to the element that ends up driving the output */
    out.probe = m_probe_count++;
    JsonValue source, target, net;
    source.set("name", out.element);
    source.set("port", out.port);
    target.set("name", PROBE_PREFIX + std::to_string(out.probe));
    target.set("port", "in");
    net.set("output", source);
    net.set("inputs", std::vector<JsonValue>{target});
    circuit["nets"].push_back(net);
    return true;
}

bool EventRecorderPlan::match(JsonValue& circuit, const std::map<std::string, std::string>& board_aliases,
                              const std::string& raw_label, Signal& out, int depth)
{
    const std::string label = trimmed(raw_label);
    if (depth == 0) out.label = label;
    if (label.empty()) return fail("a signal has no name.");

    /* An element, by name or by name and output */
    if (const JsonValue* el = find_element(circuit, label)) return match_element(circuit, *el, "", out);
    size_t dot = label.rfind('.');
    if (dot != std::string::npos && dot > 0 && dot + 1 < label.size()) {
        if (const JsonValue* el = find_element(circuit, label.substr(0, dot))) {
            return match_element(circuit, *el, label.substr(dot + 1), out);
        }
    }

    uint16_t address = 0;
    const bool is_address = CompilerCore::parse_register_addr(label, &address);
    if (is_address && is_pin(address)) {
        out.address = address;
        return true;
    }

    /* An alias, an address given to an element, or a name that only differs in case */
    const JsonValue* same_name = nullptr;
    int same_name_count = 0;
    for (const auto& el : circuit.get("elements").as_array()) {
        if (!el.is_object()) continue;
        if (el.get("alias").as_string() == label) {
            return match_element(circuit, el, "", out);
        }
        if (lower(el.get("name").as_string()) == lower(label)) {
            same_name = &el;
            same_name_count++;
        }
    }
    if (depth == 0) {
        const JsonValue& target = circuit.get("aliases").get(label);
        if (target.is_string()) return match(circuit, board_aliases, target.as_string(), out, 1);
        auto it = board_aliases.find(label);
        if (it != board_aliases.end()) return match(circuit, board_aliases, it->second, out, 1);
    }
    if (same_name_count == 1) return match_element(circuit, *same_name, "", out);

    if (is_address) {
        return fail("can't tell which register '" + out.label + "' is, because the compiler chooses the places of registers. "
                    "Use the name of the element instead.");
    }
    return fail("there is no signal named '" + out.label + "' in the circuit.");
}

bool EventRecorderPlan::prepare(JsonValue& circuit, const std::map<std::string, std::string>& board_aliases)
{
    return prepare_levels(circuit, board_aliases) && prepare_ser(circuit, board_aliases);
}

bool EventRecorderPlan::prepare_ser(JsonValue& circuit, const std::map<std::string, std::string>& board_aliases)
{
    m_section = "Sequence of Events";
    const JsonValue ser = circuit.get("ser");
    if (!ser.is_object() || !ser.get("enabled").as_bool(true)) return true;

    const double capacity = ser.contains("capacity") ? ser.get("capacity").as_double(-1.0) : 64;
    if (!(capacity >= 1 && capacity <= 65535.0) || capacity != static_cast<int>(capacity)) {
        return fail("\"capacity\" must be a whole number from 1 to 65535.");
    }
    m_ser_capacity = static_cast<int>(capacity);

    const auto& channels = ser.get("channels").as_array();
    if (channels.empty()) {
        m_warnings.push_back("Warning: The sequence of events has no signals, so it stays empty.");
        return true;
    }
    if (channels.size() > LE_SER_MAX_CHANNELS) {
        return fail("the circuit lists the changes of " + std::to_string(channels.size()) + " signals. The limit is " +
                    std::to_string(LE_SER_MAX_CHANNELS) + ".");
    }
    for (const auto& item : channels) {
        SerChannel channel;
        const bool plain = item.is_string();
        if (!plain && !item.get("trigger").as_string().empty() && !read_edge(item.get("trigger"), channel.edge)) return false;
        if (!match(circuit, board_aliases, (plain ? item : item.get("address")).as_string(), channel.signal)) return false;
        m_ser.push_back(channel);
    }
    return true;
}

bool EventRecorderPlan::prepare_levels(JsonValue& circuit, const std::map<std::string, std::string>& board_aliases)
{
    m_section = "Event Recorder";
    const JsonValue recorder = circuit.get("event_recorder");
    if (!recorder.is_object() || !recorder.get("enabled").as_bool(true)) return true;

    /* Trigger blocks on the drawing. One without a level number triggers every level. */
    struct Block { int level; std::string edge; std::string source; };
    std::vector<Block> blocks;
    for (const auto& el : circuit.get("elements").as_array()) {
        if (!el.is_object() || type_of(el) != "event_rec_trig") continue;
        std::string source, port;
        if (!find_driver(circuit, el.get("name").as_string(), source, port)) continue;
        blocks.push_back({el.get("target_level").as_int(0), el.get("trigger_edge").as_string(),
                          port.empty() ? source : source + "." + port});
    }

    int default_edge = LE_SER_EDGE_RISING;
    if (!recorder.get("trigger_edge").as_string().empty() && !read_edge(recorder.get("trigger_edge"), default_edge)) {
        return false;
    }

    const auto& levels = recorder.get("levels").as_array();
    for (size_t i = 0; i < levels.size(); i++) {
        const JsonValue& item = levels[i];
        if (!item.is_object() || !item.get("enabled").as_bool(true)) continue;

        Level level;
        level.id = item.get("level").as_int(static_cast<int>(i) + 1);
        const std::string title = "level " + std::to_string(level.id);
        if (level.id < 1 || level.id > 255) return fail("level numbers go from 1 to 255.");
        if (!read_count(item, "rate_div", 1, 1, level.id, level.rate_div) ||
            !read_count(item, "length", 32, 1, level.id, level.capacity) ||
            !read_count(item, "pre_trigger", level.capacity / 4, 0, level.id, level.pre_trigger)) {
            return false;
        }
        if (level.pre_trigger >= level.capacity) {
            return fail(title + " keeps " + std::to_string(level.pre_trigger) + " samples from before the trigger, "
                        "so its length must be more than that (it is " + std::to_string(level.capacity) + ").");
        }

        const auto& channels = item.get("registers").as_array();
        if (channels.empty()) {
            m_warnings.push_back("Warning: Event recorder " + title + " has no signals, so it won't record.");
            continue;
        }
        if (channels.size() > LE_EVENT_REC_MAX_CHANNELS) {
            return fail(title + " has " + std::to_string(channels.size()) + " signals. The limit is " +
                        std::to_string(LE_EVENT_REC_MAX_CHANNELS) + ".");
        }

        /* In order: the level's own trigger, a block for this level, the common trigger, a block for all levels */
        std::string trigger = trimmed(item.get("trigger").as_string());
        std::string edge = item.get("trigger_edge").as_string();
        auto use_block = [&](int target) {
            for (const Block& block : blocks) {
                if (!trigger.empty() || block.level != target) continue;
                trigger = block.source;
                edge = block.edge;
            }
        };
        use_block(level.id);
        if (trigger.empty()) trigger = trimmed(recorder.get("trigger").as_string());
        use_block(0);
        if (trigger.empty()) {
            m_warnings.push_back("Warning: Event recorder " + title + " has no trigger, so it won't record.");
            continue;
        }
        level.edge = default_edge;
        if (!edge.empty() && !read_edge(edge, level.edge)) return false;

        if (!match(circuit, board_aliases, trigger, level.trigger)) return false;
        for (const auto& channel : channels) {
            Signal signal;
            if (!match(circuit, board_aliases, channel.as_string(), signal)) return false;
            level.channels.push_back(signal);
        }
        m_levels.push_back(level);
    }
    if (m_levels.size() > LE_EVENT_REC_MAX_LEVELS) {
        return fail("the circuit has " + std::to_string(m_levels.size()) + " recording levels. The limit is " +
                    std::to_string(LE_EVENT_REC_MAX_LEVELS) + ".");
    }
    return true;
}

/** Tags and trigger blocks only pass a value on, so this moves the signal to the element behind them. */
bool EventRecorderPlan::follow(const JsonValue& circuit, Signal& signal)
{
    for (int hops = 0; hops < 64; hops++) {
        const JsonValue* el = find_element(circuit, signal.element);
        if (!el) return true;
        const std::string type = type_of(*el);
        if (!is_tag(type) && type != "event_rec_trig") return true;

        std::string from = signal.element;
        if (is_tag(type) && !is_send_tag(*el)) {
            const std::string tag = el->get("tag_name").as_string(signal.element);
            from.clear();
            for (const auto& other : circuit.get("elements").as_array()) {
                const std::string name = other.get("name").as_string();
                if (is_send_tag(other) && other.get("tag_name").as_string(name) == tag) from = name;
            }
        }
        std::string element, port;
        if (from.empty() || !find_driver(circuit, from, element, port)) {
            return fail("nothing drives '" + signal.label + "'.");
        }
        signal.element = element;
        signal.port = lower(port);
    }
    return fail("the tags behind '" + signal.label + "' form a loop.");
}

bool EventRecorderPlan::locate(JsonValue& circuit)
{
    if (m_probe_count > 0) {
        std::map<int, std::pair<std::string, std::string>> found;
        auto& nets = circuit["nets"].arr_val;
        nets.erase(std::remove_if(nets.begin(), nets.end(), [&](const JsonValue& net) {
            const auto& inputs = net.get("inputs").as_array();
            if (inputs.size() != 1) return false;
            const std::string name = inputs[0].get("name").as_string();
            if (name.rfind(PROBE_PREFIX, 0) != 0) return false;
            found[std::stoi(name.substr(PROBE_PREFIX.size()))] = {net.get("output").get("name").as_string(),
                                                                  net.get("output").get("port").as_string()};
            return true;
        }), nets.end());

        bool ok = each_signal([&](Signal& signal) {
            if (signal.probe < 0) return true;
            auto it = found.find(signal.probe);
            if (it == found.end() || it->second.first == signal.element) {
                return fail("'" + signal.element + "' doesn't drive an output named '" + signal.port + "'.");
            }
            signal.element = it->second.first;
            signal.port = lower(it->second.second);
            return true;
        });
        if (!ok) return false;
    }

    return each_signal([&](Signal& signal) {
        if (signal.element.empty()) return true;
        if (!follow(circuit, signal)) return false;
        m_pinned[signal.element].insert(signal.port);
        return true;
    });
}

bool EventRecorderPlan::assign(const std::map<std::string, uint16_t>& outputs,
                               const std::map<std::string, std::map<std::string, uint16_t>>& port_outputs)
{
    bool ok = each_signal([&](Signal& signal) {
        if (signal.element.empty()) return true;
        auto it_ports = port_outputs.find(signal.element);
        if (!signal.port.empty() && it_ports != port_outputs.end()) {
            auto it = it_ports->second.find(signal.port);
            if (it != it_ports->second.end()) {
                signal.address = it->second;
                return true;
            }
            if (signal.port != "out" && signal.port != "output") {
                return fail("'" + signal.element + "' has no output named '" + signal.port + "'.");
            }
        }
        auto it = outputs.find(signal.element);
        if (it == outputs.end() || it->second == LE_ADDR_UNUSED) {
            /* The list of changes often has every output, also those that aren't connected yet */
            for (const SerChannel& channel : m_ser) {
                if (&channel.signal == &signal) return true;
            }
            return fail("'" + signal.label + "' has no value to record.");
        }
        signal.address = it->second;
        return true;
    });
    if (!ok) return false;

    for (const SerChannel& channel : m_ser) {
        const uint16_t addr = channel.signal.address;
        if (addr == LE_ADDR_UNUSED || LE_ADDR_IS_CONST(addr)) {
            m_warnings.push_back("Warning: '" + channel.signal.label + "' in the sequence of events never changes.");
        } else if (!LE_ADDR_IS_BOOL(addr) && !LE_ADDR_IS_DIN(addr) && !LE_ADDR_IS_DOUT(addr)) {
            return fail("'" + channel.signal.label + "' isn't a digital signal.");
        }
    }
    m_section = "Event Recorder";
    for (const Level& level : m_levels) {
        const uint16_t addr = level.trigger.address;
        if (!LE_ADDR_IS_BOOL(addr) && !LE_ADDR_IS_DIN(addr) && !LE_ADDR_IS_DOUT(addr)) {
            return fail("trigger '" + level.trigger.label + "' of level " + std::to_string(level.id) +
                        (LE_ADDR_IS_CONST(addr) ? " never changes." : " isn't a digital signal."));
        }
    }
    return true;
}

bool EventRecorderPlan::check_pins(const le_header_t& header)
{
    return each_signal([&](Signal& signal) {
        uint16_t count = 0;
        if (LE_ADDR_IS_DIN(signal.address)) count = header.digital_in_count;
        else if (LE_ADDR_IS_DOUT(signal.address)) count = header.digital_out_count;
        else if (LE_ADDR_IS_AIN(signal.address)) count = header.analog_in_count;
        else if (LE_ADDR_IS_AOUT(signal.address)) count = header.analog_out_count;
        else return true;
        return (signal.address & LE_ADDR_INDEX_MASK) < count || fail("the circuit doesn't use '" + signal.label + "'.");
    });
}

std::vector<uint8_t> EventRecorderPlan::serialize() const
{
    std::vector<uint8_t> out;
    auto append = [&](const void* data, size_t size) {
        const uint8_t* bytes = static_cast<const uint8_t*>(data);
        out.insert(out.end(), bytes, bytes + size);
    };
    le_evrc_header_t header{};
    header.version = LE_EVRC_VERSION;
    header.level_count = static_cast<uint8_t>(m_levels.size());
    append(&header, sizeof(header));
    for (const Level& level : m_levels) {
        le_evrc_level_t record{};
        record.level_id = static_cast<uint8_t>(level.id);
        record.trigger_edge = static_cast<uint8_t>(level.edge);
        record.trigger_address = level.trigger.address;
        record.rate_div = static_cast<uint16_t>(level.rate_div);
        record.capacity = static_cast<uint16_t>(level.capacity);
        record.pre_trigger = static_cast<uint16_t>(level.pre_trigger);
        record.channel_count = static_cast<uint16_t>(level.channels.size());
        append(&record, sizeof(record));
        for (const Signal& channel : level.channels) append(&channel.address, sizeof(channel.address));
    }
    return out;
}

std::vector<uint8_t> EventRecorderPlan::serialize_ser() const
{
    le_serc_header_t header{};
    header.version = LE_SERC_VERSION;
    header.channel_count = static_cast<uint8_t>(m_ser.size());
    header.capacity = static_cast<uint16_t>(m_ser_capacity);
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&header);
    std::vector<uint8_t> out(bytes, bytes + sizeof(header));
    for (const SerChannel& item : m_ser) {
        le_ser_channel_t channel{};
        channel.address = item.signal.address;
        channel.trigger_mode = static_cast<uint8_t>(item.edge);
        bytes = reinterpret_cast<const uint8_t*>(&channel);
        out.insert(out.end(), bytes, bytes + sizeof(channel));
    }
    return out;
}

uint32_t EventRecorderPlan::ser_bytes() const
{
    return ser_active() ? le_ser_pool_bytes(static_cast<uint16_t>(m_ser_capacity)) : 0;
}

uint32_t EventRecorderPlan::sample_bytes() const
{
    if (!active()) return 0;
    /* Read the settings back the way a board does, so that both agree on the size */
    const std::vector<uint8_t> chunk = serialize();
    le_event_rec_cfg_t cfg;
    return (le_event_rec_parse_chunk(chunk.data(), chunk.size(), &cfg) == LE_OK) ? le_event_rec_pool_bytes(&cfg) : 0;
}

uint32_t EventRecorderPlan::abstract_cycles() const
{
    /* In the worst case, every level takes a sample in the same scan */
    uint32_t total = 0;
    for (const Level& level : m_levels) {
        total += 4; /* trigger, timestamp, and ring */
        for (const Signal& channel : level.channels) total += LE_ADDR_IS_CMPLX(channel.address) ? 2 : 1;
    }
    /* and every signal of the list changes: read it, and write the change */
    if (ser_active()) total += 2 + 4 * static_cast<uint32_t>(m_ser.size());
    return total;
}

std::vector<uint32_t> EventRecorderPlan::level_bytes() const
{
    std::vector<uint32_t> out;
    if (!active()) return out;
    const std::vector<uint8_t> chunk = serialize();
    le_event_rec_cfg_t cfg;
    if (le_event_rec_parse_chunk(chunk.data(), chunk.size(), &cfg) != LE_OK) return out;
    for (uint8_t i = 0; i < cfg.active_levels && i < LE_EVENT_REC_MAX_LEVELS; i++) out.push_back(le_event_rec_calc_level_bytes(&cfg.levels[i]));
    return out;
}

} // namespace LogicElements
