/**
 * @file le_event_recorder.h
 * @brief Turns the "event_recorder" and "ser" sections of a circuit into the EVRC and SERC chunks of a program.
 */

#ifndef LE_EVENT_RECORDER_H
#define LE_EVENT_RECORDER_H

#include "le_json.h"
#include "le_types.h"
#include "le_binary.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace LogicElements {

/**
 * @brief Collects what a circuit records and follows those signals through compilation.
 *
 * Call the steps in order: @ref prepare, expand the HDL blocks, @ref locate, emit the instructions
 * while keeping the elements in @ref pinned, @ref assign, and the serialize functions. Every step that
 * returns false leaves a message in @ref error.
 */
class EventRecorderPlan {
public:
    /** @brief Reads the settings and matches every signal to an element or a physical pin. */
    bool prepare(JsonValue& circuit, const std::map<std::string, std::string>& board_aliases);

    /** @brief Finds the signals again after HDL blocks were replaced by ordinary elements. */
    bool locate(JsonValue& circuit);

    /** @brief Looks up the register of every signal. */
    bool assign(const std::map<std::string, uint16_t>& outputs,
                const std::map<std::string, std::map<std::string, uint16_t>>& port_outputs);

    /** @brief Checks that physical pins exist in the compiled program. */
    bool check_pins(const le_header_t& header);

    /** @brief True if the program records waveforms. */
    bool active() const { return !m_levels.empty(); }

    /** @brief True if the program lists the changes of signals (SER). */
    bool ser_active() const { return !m_ser.empty(); }

    /** @brief Elements that must keep their value until the end of the scan, with the ports in use. */
    const std::map<std::string, std::set<std::string>>& pinned() const { return m_pinned; }

    /** @brief Contents of the EVRC chunk. Channels keep the order of the circuit file. */
    std::vector<uint8_t> serialize() const;

    /** @brief Contents of the SERC chunk. Channels keep the order of the circuit file. */
    std::vector<uint8_t> serialize_ser() const;

    /** @brief Bytes of RAM for the list of changes. */
    uint32_t ser_bytes() const;

    /** @brief Bytes of RAM for the samples. */
    uint32_t sample_bytes() const;

    /** @brief Entries in the list of changes, 0 if there is none. */
    uint32_t ser_capacity() const { return ser_active() ? static_cast<uint32_t>(m_ser_capacity) : 0u; }

    /** @brief Bytes of the samples of each level, as a board works them out. */
    std::vector<uint32_t> level_bytes() const;

    /** @brief Worst-case cost of recording in one scan, in abstract cycles. */
    uint32_t abstract_cycles() const;

    const std::string& error() const { return m_error; }
    const std::vector<std::string>& warnings() const { return m_warnings; }

private:
    struct Signal {
        std::string label;                 /**< Name in the circuit file, for messages. */
        std::string element;               /**< Element that drives the signal, or empty for a pin. */
        std::string port;                  /**< Output port, or empty for the main output. */
        int probe = -1;                    /**< Number of the net that follows an HDL block output. */
        uint16_t address = LE_ADDR_UNUSED; /**< Register or pin. */
    };
    struct Level {
        int id = 1;
        int edge = 1;
        int rate_div = 1;
        int capacity = 32;
        int pre_trigger = 0;
        Signal trigger;
        std::vector<Signal> channels;
    };
    struct SerChannel {
        int edge = 3;
        Signal signal;
    };

    bool fail(const std::string& message);
    bool read_count(const JsonValue& level, const char* key, int fallback, int lowest, int id, int& out);
    bool read_edge(const JsonValue& value, int& out);
    bool prepare_levels(JsonValue& circuit, const std::map<std::string, std::string>& board_aliases);
    bool prepare_ser(JsonValue& circuit, const std::map<std::string, std::string>& board_aliases);
    bool match(JsonValue& circuit, const std::map<std::string, std::string>& board_aliases,
               const std::string& raw_label, Signal& out, int depth = 0);
    bool match_element(JsonValue& circuit, const JsonValue& element, const std::string& port, Signal& out);
    bool follow(const JsonValue& circuit, Signal& signal);
    template <typename Fn> bool each_signal(Fn fn);

    std::vector<Level> m_levels;
    std::vector<SerChannel> m_ser;
    int m_ser_capacity = 0;
    const char* m_section = "Event Recorder"; /**< What a message is about. */
    std::map<std::string, std::set<std::string>> m_pinned;
    int m_probe_count = 0;
    std::string m_error;
    std::vector<std::string> m_warnings;
};

} // namespace LogicElements

#endif /* LE_EVENT_RECORDER_H */
