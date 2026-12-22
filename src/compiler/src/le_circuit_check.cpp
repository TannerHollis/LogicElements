/**
 * @file le_circuit_check.cpp
 * @brief Finds names in a circuit that don't exist, and replaces formulas by their values.
 *
 * The later steps read ports and properties by name, and fall back to a default if they don't find
 * one. So a misspelled name would change what the circuit does, without a message. The table below
 * lists the names that they know. If you add a port or a property there, add it here too.
 */

#include "le_compiler_core.h"
#include "le_element_registry.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <set>
#include <sstream>

namespace LogicElements {

namespace {

/* In a list of inputs, the names of one input are separated by a comma, and inputs by a space. */
#define LE_IN_A "in,a,in_a,in_0,input_0,input,x,pv"
#define LE_IN_B "b,in_b,in_1,input_1"
#define LE_IN_ABC "a,phase_a,ia,in_a,ca b,phase_b,ib,in_b,cb c,phase_c,ic,in_c,cc"

enum class Inputs { Listed, Gate, Differential, Any };

struct ElementNames {
    const char* types;            /* main names of the types */
    const char* inputs;
    const char* outputs;          /* besides the ones in ONE_OUTPUT or ANY_OUTPUT */
    const char* numbers = "";     /* properties that can be a formula */
    const char* others = "";      /* properties with text, true or false, or a list */
    bool one_output = true;
    Inputs kind = Inputs::Listed;
};

const char* const ANY_OUTPUT = "out output";
const char* const ONE_OUTPUT = "out output q o y result value out_0 output_0";

/* Properties that every element may have */
const char* const COMMON = "name type id alias rate retentive dataType data_type feedback_state hdl_reg custom_type";

/* Remarks, and the layout of an editor. Names that start with an underscore are also allowed. */
const char* const REMARKS = "description comment comments label notes note title position pos x y width height rotation color group style";

const ElementNames NAMES[] = {
    {"DIGITALINPUT", "", "in"},
    {"DIGITALOUTPUT", "", "", "safe_state", "", true, Inputs::Any},
    {"BOOLREGISTER", "", "", "", "value", true, Inputs::Any},
    {"ANALOGINPUT", "", "in raw scaled", "channel raw_min raw_max scale_min scale_max", "mode clamp units"},
    {"ANALOGOUTPUT", "", "", "channel safe_value", "", true, Inputs::Any},
    {"INTREGISTER FLOATREGISTER", "", "", "value", "", true, Inputs::Any},
    {"COMPLEXREGISTER", "", "", "value real imag", "", true, Inputs::Any},
    {"CONSTANT", "", "", "", "value"},
    {"TAG", "", "", "", "direction tag_name", true, Inputs::Any},
    {"EVENT_REC_TRIG", "trig,trigger," LE_IN_A, "", "target_level", "trigger_edge"},

    {"AND OR XOR NAND NOR", "", "", "", "", true, Inputs::Gate},
    {"MOVE MOVE_I MOVE_F MOVE_C NOT NEG NEG_I WORD_NOT ABS SQRT SIN COS TAN ASIN ACOS ATAN EXP LOG LOG10", LE_IN_A, ""},
    {"ADD SUB MUL DIV MIN MAX ADD_I SUB_I MUL_I DIV_I WORD_AND WORD_OR WORD_XOR CADD CSUB CMUL CDIV", LE_IN_A " " LE_IN_B, ""},
    {"CMP_EQ CMP_NE CMP_GT CMP_GE CMP_LT CMP_LE", LE_IN_A " " LE_IN_B, ""},
    {"ATAN2", "a,in_a,in,input,in_0,input_0,y,pv b,in_b,in_1,input_1,x", ""},
    {"POW", LE_IN_A " b,in_b,in_1,input_1,y", ""},
    {"FMA FMS", LE_IN_A " " LE_IN_B " c,in_c,in_2,input_2,acc,addend,z", ""},
    {"MUX", "sel,select,selector,s,in_sel in0,input_0,a,in_a in1,input_1,b,in_b", ""},
    {"CLAMP", "in,value,a,in_a,x,input min,lo,low,min_val,b,in_b max,hi,high,max_val", ""},

    {"SR RS", "set,s,input_0,in,a reset,r,input_1,b", ""},
    {"LATCH", "set,s,input_0,in,a reset,r,input_1,b", "", "", "dominant"},
    {"RTRIG FTRIG", "in,clk,i,a,input,input_0 hist,h,history,b,prev", ""},
    {"TON TOF TP", "in,i,input,clk,a,input_0 pt,preset_ms,preset,time,b,input_1", "et elapsed elapsed_time val", "preset preset_ms"},
    {"CTU", "cu,count_up,clk,cnt,in,a,input,input_0 reset,r,rst,load,ld,b,input_1", "qu cv count val current_value", "preset presetvalue"},
    {"CTD", "cd,count_down,cu,clk,cnt,in,a,input,input_0 reset,load,ld,r,rst,b,input_1", "qd cv count val current_value", "preset presetvalue"},
    {"CTUD", "cu,count_up,clk,cnt,in,a,input,input_0 cd,count_down,b,input_1", "qu qd cv count val current_value", "preset presetvalue"},

    {"PID", "a,sp,setpoint,in_a,in,input,in_0,input_0 b,pv,measured,in_b,in_1,input_1", "", "kp ki kd out_min out_max"},
    {"LPF", LE_IN_A " alpha," LE_IN_B, "", "alpha"},
    {"WASHOUT", LE_IN_A, "", "alpha"},
    {"DERIVATIVE", LE_IN_A " alpha," LE_IN_B, "", "alpha gain"},
    {"BIQUAD", LE_IN_A, "", "b0 b1 b2 a1 a2"},
    {"MOVING_AVG RMS MEDIAN", LE_IN_A, "", "window_size"},
    {"RATE_LIMITER", LE_IN_A, "", "rising_rate falling_rate"},
    {"DEADBAND", LE_IN_A, "", "threshold center"},
    {"PEAK_DETECTOR", LE_IN_A, "", "decay_rate"},
    {"ZERO_CROSSING", "in,a,in_a,input,input_0,x,rate reset,rst,b,in_b,input_1", "freq freq_hz", "hysteresis"},
    {"LUT_1D", LE_IN_A, "", "num_points", "x y"},
    {"TOTALIZER", "in,a,in_a,input,input_0,x,rate reset,rst,b,in_b,input_1", "total", "time_base_sec scale_factor max_limit"},
    {"MIN_MAX_HOLD", "in,a,in_a,input,input_0,x,rate reset,rst,b,in_b,input_1", "", "mode"},

    {"PHASOR_1P", "sample,in,a,x,pv sync,sync_complex,ref,b,sync_phasor freq_hz,freq,freq_measured", "phasor", "samples_per_cycle self_sync harmonic"},
    {"PHASOR_3P", "sample_a,a,in_a,sa,x sample_b,b,in_b,sb sample_c,c,in_c,sc sync,sync_complex,ref,sync_phasor freq_hz,freq,freq_measured",
     "phasor_a phasor_b phasor_c a b c pa pb pc phase_a phase_b phase_c out_a out_b out_c", "samples_per_cycle self_sync harmonic", "", false},
    {"FREQ_EST", "sample,in,x,a,pv", "freq_hz freq valid lock tracking", "nominal_freq_hz hysteresis min_freq_hz max_freq_hz filter_alpha", "", false},
    {"SYM_COMP", "a,phase_a,ia,in_a,ca,input_0 b,phase_b,ib,in_b,cb,input_1 c,phase_c,ic,in_c,cc,input_2",
     "seq_0 seq_1 seq_2 i0 i1 i2 s0 s1 s2 zero positive negative", "", "", false},
    {"PHASE_COMP", LE_IN_ABC, "a b c pa pb pc phase_a phase_b phase_c ia ib ic out_a out_b out_c", "compensation comp tcomp", "", false},
    {"DIFF_87", "second,harmonic_2 fourth,harmonic_4 fifth,harmonic_5 enable,en,on block", "trip restrained unrestrained blocked operate restraint",
     "input_count o87p pickup slp1 irs1 ips1 slp2 u87p second_ratio fourth_ratio fifth_ratio", "restraint_mode slope_from harmonics", true, Inputs::Differential},
    {"DIST_21", "v,voltage,v_c,cplx_v,a,in_a i,current,i_c,cplx_i,b,in_b offset_on,offset_en,offset,oe", "trip",
     "reach reach_ohms line_angle line_angle_deg offset offset_ohms offset_angle offset_angle_deg prefault_v_threshold prefault_v_duration prefault_duration_ms"},
    {"FAULT_TYPE", "ia,a,i_a,current_a ib,b,i_b,current_b ic,c,i_c,current_c enable,en,on",
     "type a b c ground single ag bg cg ab bc ca", "min_current a0 a2 three_phase_current", ""},
    {"DISTANCE_21", "va,a,v_a,voltage_a vb,b,v_b,voltage_b vc,c,v_c,voltage_c ia,i_a,current_a ib,i_b,current_b ic,i_c,current_c "
     "enable,en,on block phase_permit,phase_supervision ground_permit,ground_supervision", "trip phase ground ag bg cg ab bc ca polarized",
     "reach_phase reach_ground resistance_phase resistance_ground line_angle k0 k0_angle tilt min_current_phase min_current_ground min_voltage memory_time",
     "shape_phase shape_ground direction quad_polarizing"},
    {"OVERCURRENT_51", "a,current,i_c,cplx_i,in,in_a enable,en,on,in_b,b", "trip pickup picked_up",
     "pickup time_dial curve_a curve_b curve_p a_coeff b_coeff p_coeff", "curve_type"},
    {"DIRECTIONAL_67", "v,voltage,v_c,polarizing,a,in_a i,current,i_c,b,in_b enable,en,on restraint,restraint_current,i_restraint", "forward fwd reverse rev measured",
     "angle z_forward z_reverse margin sector min_current min_current_reverse min_voltage restraint_ratio memory_time", "method without_voltage"},
    {"RECLOSE_79", "start,initiate,trip,in,a closed,breaker,breaker_closed,b enable,en,on block,drive_to_lockout pause,stall permit,permission,supervision "
     "advance,skip,count_shot reset,rst,r dead_time,open_time", "close ready cycle lockout success shot state reason time_left",
     "shots open_time_1 open_time_2 open_time_3 open_time_4 open_time_5 open_time_6 open_time_7 open_time_8 reset_time lockout_reset_time close_time permit_timeout trip_timeout",
     "close_mode open_time_from opened_without_start power_up"},
    {"BREAKER_FAILURE_50BF", "start,initiate,trip,in a,ia,current,i b,ib c,ic closed,breaker,breaker_closed enable,en,on reset,rst,r", "trip retrip timing flowing time_left",
     "pickup ground_pickup trip_time retrip_time hold_time seal_in", "check reset_mode"},

    {"COMPLEX2POLAR", "in,a,c,complex,in_a", "mag magnitude angle ang", "", "", false},
    {"COMPLEX2RECT", "in,a,c,complex,in_a", "real re r imag im i", "", "", false},
    {"RECT2COMPLEX", "real,a,in_a,in,x imag,imaginary,b,in_b,y", ""},
    {"POLAR2COMPLEX", "mag,magnitude,a,in_a,in angle,ang,b,in_b", ""},
    {"RECT2POLAR", "a,real,in_a,in b,imag,in_b,imaginary", "mag magnitude angle ang", "", "", false},
    {"POLAR2RECT", "a,mag,in_a,magnitude,in b,angle,in_b,ang", "real imag", "", "", false},
    {"PHASOR_SHIFT", "a,real,in_a,in b,imag,in_b delta_rad,delta,angle", "real imag", "", "", false},

    {"I2C", LE_IN_A " " LE_IN_B, "", "addr poll_rate_ms poll_tx_len poll_rx_len", "data_dest_addr"},
    {"SPI", LE_IN_A " " LE_IN_B, "", "cs_pin poll_rate_ms poll_len", "data_dest_addr"},
};

/* Values that a property can have. Anything else would be cut off, or replaced by the default. */
struct Range { const char* types; const char* properties; double low; double high; bool whole; };
const Range RANGES[] = {
    {"", "alpha filter_alpha decay_rate", 0, 1, false},
    {"TON TOF TP", "preset preset_ms", 0, 4294967295.0, false},
    {"MOVING_AVG", "window_size", 1, LE_MOVING_AVG_MAX_WINDOW, true},
    {"RMS", "window_size", 1, LE_RMS_MAX_WINDOW, true},
    {"MEDIAN", "window_size", 1, LE_MAX_MEDIAN_WINDOW, true},
    {"LUT_1D", "num_points", 2, LE_MAX_LUT_POINTS, true},
    {"MIN_MAX_HOLD", "mode", 0, 2, true},
    {"", "samples_per_cycle", 1, LE_MAX_RAW_SAMPLES, true},
    {"PHASOR_1P PHASOR_3P", "harmonic", 1, LE_MAX_RAW_SAMPLES / 2 - 1, true},
    {"DIFF_87", "input_count", 2, 30, true},
    {"DIFF_87", "u87p second_ratio fourth_ratio fifth_ratio", 0, 1e9, false},
    {"BREAKER_FAILURE_50BF", "pickup ground_pickup", 0, 1e9, false},
    {"BREAKER_FAILURE_50BF", "trip_time retrip_time hold_time", 0, 4000000, false},
    {"DISTANCE_21", "reach_phase reach_ground resistance_phase resistance_ground min_current_phase min_current_ground min_voltage", 0, 1e9, false},
    {"DISTANCE_21", "line_angle", 5, 90, false},
    {"DISTANCE_21", "k0", 0, 10, false},
    {"DISTANCE_21", "k0_angle", -180, 180, false},
    {"DISTANCE_21", "tilt", -45, 45, false},
    {"DISTANCE_21", "memory_time", 0, 10, false},
    {"FAULT_TYPE", "min_current three_phase_current", 0, 1e9, false},
    {"FAULT_TYPE", "a0 a2", 0, 10, false},
    {"DIRECTIONAL_67", "min_current min_current_reverse min_voltage restraint_ratio memory_time", 0, 1e9, false},
    {"DIRECTIONAL_67", "margin", 0, 1, false},
    {"DIRECTIONAL_67", "sector", 1, 90, false},
    {"DIRECTIONAL_67", "angle", -360, 360, false},
    {"RECLOSE_79", "shots", 0, LE_RECLOSE_MAX_SHOTS, true},
    {"RECLOSE_79", "open_time_1 open_time_2 open_time_3 open_time_4 open_time_5 open_time_6 open_time_7 open_time_8 reset_time lockout_reset_time close_time permit_timeout trip_timeout",
     0, 4000000, false},
    {"PHASE_COMP", "compensation comp tcomp", 0, 12, true},
    {"", "channel", 0, LE_ADDR_INDEX_MASK, true},
    {"I2C", "addr", 0, 127, true},
    {"SPI", "cs_pin", 0, 255, true},
    {"", "poll_rate_ms", 0, 4294967295.0, false},
    {"", "poll_tx_len poll_rx_len poll_len", 0, 16, true},
};

/* Words that a property can have, in lower case. Only the first ones are shown. */
struct Words { const char* types; const char* property; std::vector<std::string> shown; std::vector<std::string> also; };
const Words WORDS[] = {
    {"ANALOGINPUT", "mode", {"raw", "scaled"}, {"float"}},
    {"LATCH", "dominant", {"Set Dominant", "Reset Dominant"}, {"set", "reset"}},
    {"", "rate", {"fast", "medium", "slow"}, {"med", "control", "supervisory", "rate0", "rate1", "rate2", "0", "1", "2"}},
    {"TAG", "direction", {"send", "receive"}, {"recv"}},
    {"DISTANCE_21", "shape_phase", {"Mho", "Quadrilateral", "Both", "Off"}, {"quad"}},
    {"DISTANCE_21", "shape_ground", {"Mho", "Quadrilateral", "Both", "Off"}, {"quad"}},
    {"DISTANCE_21", "direction", {"Forward", "Reverse"}, {}},
    {"DISTANCE_21", "quad_polarizing", {"Negative sequence", "Zero sequence"}, {"i2", "ig", "3i0", "negative", "zero"}},
    {"DIRECTIONAL_67", "method", {"Impedance", "Angle"}, {}},
    {"DIRECTIONAL_67", "without_voltage", {"Neither", "Forward"}, {}},
    {"RECLOSE_79", "close_mode", {"Until closed", "Pulse"}, {}},
    {"RECLOSE_79", "open_time_from", {"Breaker open", "Start"}, {}},
    {"RECLOSE_79", "opened_without_start", {"Lockout", "Ignore", "Reclose"}, {}},
    {"RECLOSE_79", "power_up", {"Lockout", "Ready"}, {}},
    {"DIFF_87", "restraint_mode", {"Sum", "Half sum", "Average", "Largest"}, {"half"}},
    {"DIFF_87", "slope_from", {"Pickup", "Zero"}, {}},
    {"DIFF_87", "harmonics", {"Block", "Restrain"}, {}},
    {"BREAKER_FAILURE_50BF", "check", {"Current", "Contact", "Either", "None"}, {}},
    {"BREAKER_FAILURE_50BF", "reset_mode", {"Breaker open", "Reset input"}, {}},
};

struct Curve { const char* name; const char* short_name; int number; };
const Curve CURVES[] = {
    {"IEC_NORMAL", "C1", LE_CURVE_IEC_NORMAL}, {"IEC_VERY", "C2", LE_CURVE_IEC_VERY}, {"IEC_EXTREME", "C3", LE_CURVE_IEC_EXTREME},
    {"IEC_LONG", "C4", LE_CURVE_IEC_LONG}, {"IEC_SHORT", "C5", LE_CURVE_IEC_SHORT},
    {"IEEE_MODERATELY", nullptr, LE_CURVE_IEEE_MODERATELY}, {"IEEE_VERY", nullptr, LE_CURVE_IEEE_VERY}, {"IEEE_EXTREME", nullptr, LE_CURVE_IEEE_EXTREME},
    {"IEEE_SHORT", nullptr, LE_CURVE_IEEE_SHORT}, {"IEEE_LONG", nullptr, LE_CURVE_IEEE_LONG},
    {"US_MODERATELY", "U1", LE_CURVE_US_MODERATELY}, {"US_INVERSE", "U2", LE_CURVE_US_INVERSE}, {"US_VERY", "U3", LE_CURVE_US_VERY},
    {"US_EXTREME", "U4", LE_CURVE_US_EXTREME}, {"US_SHORT", "U5", LE_CURVE_US_SHORT},
    {"DEFINITE_TIME", nullptr, LE_CURVE_DEFINITE}};

/* Elements whose value the board can keep when the power goes off */
const char* const CAN_BE_RETENTIVE = "BOOLREGISTER INTREGISTER FLOATREGISTER COMPLEXREGISTER LATCH SR RS";

std::string upper(std::string s) { for (char& c : s) c = (char)std::toupper((unsigned char)c); return s; }
std::string lower(std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; }

std::string trim(const std::string& s)
{
    const size_t b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? "" : s.substr(b, e - b + 1);
}

std::vector<std::string> split(const std::string& list, char separator)
{
    std::vector<std::string> out;
    std::istringstream in(list);
    for (std::string item; std::getline(in, item, separator);) if (!item.empty()) out.push_back(item);
    return out;
}

void append(std::vector<std::string>& to, const std::vector<std::string>& from) { to.insert(to.end(), from.begin(), from.end()); }
bool contains(const std::vector<std::string>& list, const std::string& s) { return std::find(list.begin(), list.end(), s) != list.end(); }

const ElementNames* names_of(const std::string& main_type)
{
    for (const auto& n : NAMES) if (contains(split(n.types, ' '), main_type)) return &n;
    return nullptr;
}

/** Number of characters to insert, delete, replace, or swap with their neighbor. */
size_t distance(const std::string& a, const std::string& b)
{
    std::vector<std::vector<size_t>> d(a.size() + 1, std::vector<size_t>(b.size() + 1));
    for (size_t i = 0; i <= a.size(); i++) {
        for (size_t j = 0; j <= b.size(); j++) {
            if (i == 0 || j == 0) { d[i][j] = i + j; continue; }
            d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] != b[j - 1])});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
        }
    }
    return d[a.size()][b.size()];
}

/** "; did you mean 'x'?" for a similar name, or a list of the names that exist. */
std::string hint(const std::string& wrong, const std::vector<std::string>& names, const std::string& list_title = "",
                 const std::vector<std::string>& list = {})
{
    const std::string* best = nullptr;
    size_t best_distance = std::min<size_t>(3, (wrong.size() + 1) / 2 + 1);
    for (const auto& n : names) {
        const size_t d = distance(lower(wrong), lower(n));
        if (d < best_distance && d < wrong.size()) { best = &n; best_distance = d; }
    }
    if (best) return "; did you mean '" + *best + "'?";
    if (list_title.empty()) return ".";
    if (list.empty()) return "; it has none.";
    std::string s = "; " + list_title + ": ";
    for (size_t i = 0; i < list.size(); i++) s += (i ? ", " : "") + list[i];
    return s + ".";
}

/** Index of the input that a port of a gate or a differential belongs to, or -1. */
int numbered_input(const std::string& port, bool differential)
{
    for (int k = 0; k < 3; k++) {
        static const char* const GATE[] = {"a,in_a,in_0,input_0,in,input", "b,in_b,in_1,input_1", "c,in_c,in_2,input_2"};
        static const char* const DIFF[] = {"in,a,input_0,in_0,complex,in_a,i1,i_1,ia", "b,input_1,in_1,in_b,i2,i_2,ib", "c,input_2,in_2"};
        if (contains(split(differential ? DIFF[k] : GATE[k], ','), port)) return k;
    }
    if (port.size() == 1 && port[0] >= 'd' && port[0] <= 'z') return port[0] - 'a';
    if (!differential && port.size() == 4 && port.rfind("in_", 0) == 0 && port[3] >= 'd' && port[3] <= 'z') return port[3] - 'a';
    for (const std::string prefix : {"in_", "input_"}) {
        if (port.rfind(prefix, 0) != 0) continue;
        const std::string n = port.substr(prefix.size());
        if (n.empty() || n.size() > 2 || !std::all_of(n.begin(), n.end(), [](unsigned char c) { return std::isdigit(c); })) continue;
        const int k = std::stoi(n);
        if (std::to_string(k) == n) return k;
    }
    return -1;
}

/** New name of a type that was renamed, with quotes, or an empty string. */
std::string renamed_type(const std::string& type)
{
    static const std::map<std::string, std::string> NEW_NAMES = {
        {"INPUT", "DIGITALINPUT"}, {"OUTPUT", "DIGITALOUTPUT"}, {"ANALOG_INPUT", "ANALOGINPUT"}, {"ANALOG_OUTPUT", "ANALOGOUTPUT"},
        {"AOUT", "ANALOGOUTPUT"}, {"ADD_F", "ADD"}, {"SUB_F", "SUB"}, {"MUL_F", "MUL"}, {"DIV_F", "DIV"}, {"NEG_F", "NEG"},
        {"SUBTRACT", "SUB"}, {"MULTIPLY", "MUL"}, {"DIVIDE", "DIV"}, {"LN", "LOG"}, {"POWER", "POW"}, {"MAC", "FMA"},
        {"C_ADD", "CADD"}, {"C_SUB", "CSUB"}, {"C_MUL", "CMUL"}, {"C_DIV", "CDIV"}, {"LPF_1P", "LPF"}, {"BIQUAD_IIR", "BIQUAD"},
        {"WINDOW_AVG", "MOVING_AVG"}, {"SLEW_LIMITER", "RATE_LIMITER"}, {"ENVELOPE", "PEAK_DETECTOR"}, {"MEDIAN_FILTER", "MEDIAN"},
        {"LUT", "LUT_1D"}, {"OVERCURRENT", "OVERCURRENT_51"}, {"1P_WINDING", "PHASOR_1P"}, {"FREQ_TRACKER", "FREQ_EST"}, {"DIRECTIONAL", "DIRECTIONAL_67"},
        {"BREAKER_FAILURE", "BREAKER_FAILURE_50BF"}, {"RECLOSE", "RECLOSE_79"}, {"RECLOSER", "RECLOSE_79"},
        {"ANSI_81", "FREQ_EST"}, {"DIFF", "DIFF_87"}, {"TRANSFORM_33", "PHASE_COMP"}, {"TCOMP", "PHASE_COMP"},
        {"CODE_BLOCK", "HDL_BLOCK"}, {"CODEBLOCK", "HDL_BLOCK"}, {"HDLBLOCK", "HDL_BLOCK"}, {"CUSTOMNODE", "CUSTOM"},
        {"NODE_CUSTOM", "CUSTOM"}, {"OP_EXT_CALL", "CUSTOM"}, {"EXT_CALL", "CUSTOM"}};
    const std::string name = type.rfind("LE_", 0) == 0 ? type.substr(3) : type;
    if (name == "TAG_SEND") return "'TAG', with \"direction\": \"send\"";
    if (name == "TAG_RECEIVE") return "'TAG', with \"direction\": \"receive\"";
    if (name == "PHASOR_1P_SELF_SYNC") return "'PHASOR_1P', with \"self_sync\": true";
    const auto it = NEW_NAMES.find(name);
    if (it != NEW_NAMES.end()) return "'" + it->second + "'";
    return name != type && (names_of(name) || name == "CUSTOM" || name == "HDL_BLOCK") ? "'" + name + "'" : "";
}

/** What an element of the circuit offers to nets and other names. */
struct Element {
    std::string type;                 /* as written, for messages */
    Inputs input_kind = Inputs::Any;
    int input_count = 32;
    bool exact_case = false;          /* HDL blocks tell upper case from lower case */
    bool any_output = false;
    std::vector<std::string> inputs, shown_inputs;
    std::map<std::string, std::string> same_input;   /* other name of an input -> its first name */
    std::map<std::string, std::string> driven_by;    /* input -> element that drives it */
    std::vector<std::string> outputs, shown_outputs;
};

std::string shown_number(double v)
{
    std::ostringstream text;
    text << std::setprecision(10) << v;
    return text.str();
}

/** Curve of an overcurrent relay, as in LE_CURVE_..., or -1. Accepts "IEC_VERY" as well as "IEC Very Inverse". */
int curve_of(const std::string& text)
{
    std::string letters;
    for (char c : upper(text)) if (std::isalpha((unsigned char)c)) letters += c;
    if (letters.rfind("DEFINITE", 0) == 0) return LE_CURVE_DEFINITE;
    for (const Curve& curve : CURVES) {
        if (curve.short_name && upper(trim(text)) == curve.short_name) return curve.number;
        const std::vector<std::string> parts = split(curve.name, '_');
        const std::string word = parts[1].substr(0, 6); /* "EXTREMELY" is as good as "EXTREME" */
        if (letters.rfind(parts[0], 0) == 0 && letters.compare(parts[0].size(), word.size(), word) == 0) return curve.number;
    }
    return -1;
}

/** Reports values that the program can't hold, and words that don't exist. Formulas are numbers by now. */
void check_values(JsonValue& el, const std::string& type, const std::string& who, std::vector<std::string>& errors)
{
    auto applies = [&](const char* types) { return *types == 0 || contains(split(types, ' '), type); };
    for (const Range& range : RANGES) {
        if (!applies(range.types)) continue;
        for (const std::string& key : split(range.properties, ' ')) {
            if (!el.contains(key) || !el.get(key).is_number()) continue;
            const double v = el.get(key).as_double();
            if (v >= range.low && v <= range.high && (!range.whole || v == std::floor(v))) continue;
            errors.push_back(who + ", property '" + key + "': " + shown_number(v) + " isn't possible. Use a " + (range.whole ? "whole " : "") +
                             "number from " + shown_number(range.low) + " to " + shown_number(range.high) + ".");
        }
    }
    for (const Words& words : WORDS) {
        if (!applies(words.types) || !el.contains(words.property)) continue;
        const JsonValue& value = el.get(words.property);
        const std::string text = value.is_number() ? shown_number(value.as_double()) : trim(value.as_string());
        if (text.empty() || contains(words.also, lower(text))) continue;
        std::string list;
        bool found = false;
        for (const std::string& word : words.shown) {
            found = found || lower(word) == lower(text);
            list += (list.empty() ? "'" : &word == &words.shown.back() ? (words.shown.size() > 2 ? ", or '" : " or '") : ", '") + word + "'";
        }
        if (!found) errors.push_back(who + ", property '" + words.property + "': unknown word '" + text + "'; use " + list + ".");
    }

    if (type == "OVERCURRENT_51") {
        auto number = [&](const char* key, const char* other, double missing) {
            return el.contains(key) ? el.get(key).as_double() : el.contains(other) ? el.get(other).as_double() : missing;
        };
        bool own_curve = false;
        for (const char* key : {"curve_a", "curve_b", "curve_p", "a_coeff", "b_coeff", "p_coeff"}) own_curve = own_curve || el.contains(key);
        if (own_curve) {
            if (!(number("curve_a", "a_coeff", 0) > 0)) errors.push_back(who + ": a curve of your own needs a 'curve_a' greater than 0.");
            if (!(number("curve_p", "p_coeff", 1) > 0)) errors.push_back(who + ": a curve of your own needs a 'curve_p' greater than 0.");
        } else if (el.contains("curve_type")) {
            const JsonValue& value = el.get("curve_type");
            const double n = value.is_number() ? value.as_double() : curve_of(value.as_string());
            const bool known = std::any_of(std::begin(CURVES), std::end(CURVES), [&](const Curve& curve) { return n == curve.number; });
            if (known) {
                el["curve_type"] = JsonValue(n);
            } else {
                std::string list;
                for (const Curve& curve : CURVES) list += (list.empty() ? "" : ", ") + std::string(curve.name);
                errors.push_back(who + ", property 'curve_type': unknown curve '" + (value.is_number() ? shown_number(n) : value.as_string()) + "'; use one of " + list + ".");
            }
        }
    }

    if (type == "DIRECTIONAL_67") {
        const double forward = el.contains("z_forward") ? el.get("z_forward").as_double() : 0.0;
        const double reverse = el.contains("z_reverse") ? el.get("z_reverse").as_double() : forward;
        if (reverse < forward) errors.push_back(who + ": 'z_reverse' must not be less than 'z_forward'. They are " + shown_number(reverse) + " and " + shown_number(forward) + ".");
    }
    if (type == "FREQ_EST" && (el.contains("min_freq_hz") || el.contains("max_freq_hz"))) {
        const double low = el.contains("min_freq_hz") ? el.get("min_freq_hz").as_double() : 45.0;
        const double high = el.contains("max_freq_hz") ? el.get("max_freq_hz").as_double() : 65.0;
        if (!(low > 0 && high > low)) errors.push_back(who + ": 'min_freq_hz' must be greater than 0, and 'max_freq_hz' greater than 'min_freq_hz'. They are " +
                                                       shown_number(low) + " and " + shown_number(high) + ".");
    }

    if (type == "LUT_1D" && el.get("x").is_array() && el.get("y").is_array()) {
        const size_t count = el.get("x").as_array().size();
        if (count != el.get("y").as_array().size()) errors.push_back(who + ": 'x' and 'y' need the same number of points.");
        else if (count < 2 || count > LE_MAX_LUT_POINTS) errors.push_back(who + ": a table has 2 to " + std::to_string(LE_MAX_LUT_POINTS) + " points.");
        else if (!el.contains("num_points")) el["num_points"] = JsonValue((double)count);
        else if (el.get("num_points").as_double() > (double)count) errors.push_back(who + ": 'num_points' is greater than the number of points in 'x' and 'y'.");
    }
}

/** Adds a pin of an HDL block. An array has one port for each item. */
void add_block_pin(const JsonValue& pin, bool output, std::vector<std::string>& ports, std::vector<std::string>& shown)
{
    const std::string name = pin.get("name").as_string();
    const std::string type = pin.get("type").as_string();
    const size_t bracket = type.find('[');
    if (bracket == std::string::npos) {
        ports.push_back(name);
        shown.push_back(name);
        return;
    }
    const int count = std::clamp(std::atoi(type.c_str() + bracket + 1), 0, 4096);
    for (int k = 0; k < count; k++) {
        const std::string n = std::to_string(k);
        ports.push_back(name + "_" + n);
        if (output) append(ports, {name + "[" + n + "]", name + "." + n});
    }
    shown.push_back(name + "_0 to " + name + "_" + std::to_string(count - 1));
}

} // namespace

bool CompilerCore::check_circuit(JsonValue& circuit_doc, const std::map<std::string, CustomNodeInfo>& custom_nodes, const std::map<std::string, std::string>& pin_names, std::string& out_error)
{
    std::vector<std::string> errors;
    std::map<std::string, Element> by_name;

    auto evaluate_property = [&](JsonValue& v, const std::string& where) {
        if (v.is_number()) return;
        if (v.is_bool()) { v = JsonValue(v.as_bool() ? 1.0 : 0.0); return; }
        if (!v.is_string()) { errors.push_back(where + " needs a number or a formula."); return; }
        if (trim(v.as_string()).empty()) return;
        std::string error;
        const double value = evaluate(v.as_string(), error);
        if (!error.empty()) errors.push_back(where + ": " + error + ".");
        else v = JsonValue(value);
    };

    if (circuit_doc.contains("variables") && !circuit_doc.get("variables").is_object()) {
        errors.push_back("'variables' has to be an object, such as {\"LIMIT\": 120}.");
    }

    if (circuit_doc.contains("elements")) {
        for (JsonValue& el : circuit_doc["elements"].arr_val) {
            if (!el.is_object()) continue;
            const std::string name = el.get("name").as_string();
            const std::string raw_type = el.get("type").as_string();
            std::string type = upper(trim(raw_type));
            if (name.empty()) { errors.push_back("An element of the type '" + raw_type + "' has no name."); continue; }
            const std::string who = "Element '" + name + "'";
            if (by_name.count(name)) errors.push_back("There is more than one element with the name '" + name + "'.");
            Element& info = by_name[name];
            info = Element();
            info.type = raw_type;

            if (el.contains("retentive") && !(el.get("retentive").is_bool() && !el.get("retentive").as_bool()) &&
                !contains(split(CAN_BE_RETENTIVE, ' '), type)) {
                errors.push_back(who + " can't be retentive. Connect it to a register, and make the register retentive.");
            }

            /* Nodes of the board profile, and calls of a function by its number */
            const std::string custom_type = el.get("custom_type").as_string(raw_type);
            const auto custom = custom_nodes.find(custom_type);
            if (custom != custom_nodes.end()) {
                info.input_kind = Inputs::Listed;
                info.inputs = {"in", "a", "b"};
                for (size_t i = 0; i < custom->second.inputs.size(); i++) {
                    info.inputs.push_back(lower(custom->second.inputs[i].name));
                    info.inputs.push_back("input_" + std::to_string(i));
                    info.same_input["input_" + std::to_string(i)] = lower(custom->second.inputs[i].name);
                    info.shown_inputs.push_back(custom->second.inputs[i].name);
                }
                info.outputs = split(ONE_OUTPUT, ' ');
                if (!custom->second.outputs.empty()) { /* only the first one can be used */
                    info.outputs.push_back(lower(custom->second.outputs[0].name));
                    info.shown_outputs.push_back(custom->second.outputs[0].name);
                }
                continue;
            }
            if (type == "CUSTOM") {
                if (el.contains("custom_type")) {
                    errors.push_back(who + ": unknown custom node '" + custom_type + "'. Compile with the board profile that describes it.");
                }
                if (el.contains("function_id")) evaluate_property(el["function_id"], who + ", property 'function_id'");
                const std::string id_error = custom_function_error(el);
                if (!id_error.empty()) errors.push_back(who + " " + id_error);
                info.any_output = true;
                continue;
            }

            /* HDL blocks have the ports that they declare. Their code is checked when it is compiled. */
            if (type == "HDL_BLOCK") {
                info.input_kind = Inputs::Listed;
                info.exact_case = true;
                for (const auto& pin : el.get("inputs").as_array()) add_block_pin(pin, false, info.inputs, info.shown_inputs);
                for (const auto& pin : el.get("outputs").as_array()) add_block_pin(pin, true, info.outputs, info.shown_outputs);
                std::vector<std::string> known = split("code inputs outputs variables", ' ');
                append(known, split(COMMON, ' '));
                append(known, split(REMARKS, ' '));
                for (const auto& kv : el.as_object()) {
                    if (kv.first.empty() || kv.first[0] == '_' || contains(known, kv.first)) continue;
                    errors.push_back(who + " (" + raw_type + ") has no property '" + kv.first + "'" + hint(kv.first, known));
                }
                continue;
            }

            const ElementNames* names = names_of(type);
            if (!names) {
                std::vector<std::string> known = ElementRegistry::type_names();
                known.push_back("CONSTANT");
                known.push_back("EVENT_REC_TRIG");
                known.push_back("CUSTOM");
                known.push_back("HDL_BLOCK");
                for (const auto& cn : custom_nodes) known.push_back(cn.first);
                const std::string renamed = renamed_type(type);
                const std::string h = renamed.empty() ? hint(raw_type, known) : "; it's now called " + renamed + ".";
                errors.push_back(who + ": unknown type '" + raw_type + "'" + h +
                                 (h == "." ? " A custom node needs the board profile that describes it." : ""));
                info.any_output = true;
                continue;
            }
            el["type"] = JsonValue(type);

            /* Data type */
            const char* dt_key = el.contains("dataType") ? "dataType" : "data_type";
            std::string dt = lower(trim(el.get(dt_key).as_string()));
            if (!dt.empty()) {
                if (dt == "boolean") dt = "bool";
                else if (dt == "real" || dt == "double") dt = "float";
                else if (dt == "integer" || dt == "int32" || dt == "uint32") dt = "int";
                if (dt != "bool" && dt != "float" && dt != "int" && dt != "complex") {
                    errors.push_back(who + ": unknown data type '" + el.get(dt_key).as_string() + "'; use bool, int, float, or complex.");
                } else if (type == "CONSTANT" && dt == "complex") {
                    errors.push_back(who + ": a constant can't be complex. Use a COMPLEXREGISTER with 'real' and 'imag'.");
                } else {
                    el[dt_key] = JsonValue(dt);
                }
            }

            /* Properties */
            const std::vector<std::string> numbers = split(names->numbers, ' ');
            std::vector<std::string> own = numbers;
            append(own, split(names->others, ' '));
            std::vector<std::string> known = own;
            append(known, split(COMMON, ' '));
            append(known, split(REMARKS, ' '));
            const bool is_pin = contains({"DIGITALINPUT", "DIGITALOUTPUT", "ANALOGINPUT", "ANALOGOUTPUT"}, type);
            const bool is_register = contains({"BOOLREGISTER", "INTREGISTER", "FLOATREGISTER", "COMPLEXREGISTER"}, type);
            if (is_pin) known.push_back("address");
            for (auto& kv : el.obj_val) {
                const std::string& key = kv.first;
                JsonValue& value = kv.second;
                const std::string where = who + ", property '" + key + "'";
                if (key.empty() || key[0] == '_') continue;
                if (key == "address" && is_register) {
                    if (value.is_string() && trim(value.as_string()).empty()) continue;
                    errors.push_back(who + ": a register has no 'address', because the compiler chooses its place. "
                                     "To find it from outside, give it an 'alias'.");
                } else if (!contains(known, key)) {
                    errors.push_back(who + " (" + raw_type + ") has no property '" + key + "'" + hint(key, known, "it has", own));
                } else if (contains(numbers, key)) {
                    evaluate_property(value, where);
                } else if (key == "value" && type == "CONSTANT" && (dt == "float" || dt == "int")) {
                    evaluate_property(value, where);
                } else if ((key == "value" && contains(own, key)) || key == "clamp" || key == "retentive") {
                    evaluate_property(value, where);
                    const double number = value.as_double();
                    if (key == "value" && value.is_number() && number != 0 && number != 1 && (type != "CONSTANT" || dt.empty())) {
                        errors.push_back(where + ": " + shown_number(number) + " isn't possible, because " +
                                         (type == "CONSTANT" ? "a constant is Boolean unless it has \"dataType\": \"float\" or \"int\"." : "the register is Boolean. Use 0 or 1."));
                    }
                    value = JsonValue(number != 0.0);
                } else if (type == "LUT_1D" && (key == "x" || key == "y")) {
                    if (!value.is_array()) errors.push_back(where + " needs a list.");
                    for (size_t i = 0; i < value.arr_val.size(); i++) evaluate_property(value.arr_val[i], where + ", point " + std::to_string(i + 1));
                }
            }
            const bool whole_value = type == "INTREGISTER" || (type == "CONSTANT" && dt == "int");
            if (whole_value && el.get("value").is_number() && el.get("value").as_double() != std::floor(el.get("value").as_double())) {
                errors.push_back(who + ", property 'value': " + shown_number(el.get("value").as_double()) + " isn't possible. Use a whole number.");
            }
            check_values(el, type, who, errors);

            /* The pin. An address that isn't understood must not lead to another pin. */
            const bool analog = type == "ANALOGINPUT" || type == "ANALOGOUTPUT";
            std::string address = trim(el.get("address").as_string());
            const auto pin_name = pin_names.find(address);
            if (pin_name != pin_names.end()) {
                address = pin_name->second;
                el["address"] = JsonValue(address);
            }
            if (!address.empty() && (analog || type == "DIGITALINPUT" || type == "DIGITALOUTPUT")) {
                const bool input = type == "ANALOGINPUT" || type == "DIGITALINPUT";
                const uint16_t region = analog ? (input ? LE_REGION_AIN : LE_REGION_AOUT) : (input ? LE_REGION_DIN : LE_REGION_DOUT);
                uint16_t pin = 0;
                if (!parse_register_addr(address, &pin) || (pin & LE_ADDR_REGION_MASK) != region) {
                    const std::string example = analog ? (input ? "%AIN0" : "%AOUT0") : (input ? "%DIN0" : "%DOUT0");
                    errors.push_back(who + ": '" + address + "' isn't the address of " + (analog ? "an analog " : "a digital ") +
                                     (input ? "input" : "output") + ". Write it like '" + example + "'.");
                } else if (analog) {
                    const int index = pin & LE_ADDR_INDEX_MASK;
                    if (el.contains("channel") && el.get("channel").is_number() && el.get("channel").as_int() != index) {
                        errors.push_back(who + ": the address '" + address + "' and the channel " + std::to_string(el.get("channel").as_int()) + " contradict each other.");
                    }
                    el["channel"] = JsonValue((double)index);
                }
            }

            /* Ports */
            info.input_kind = names->kind;
            for (const auto& input : split(names->inputs, ' ')) {
                const std::vector<std::string> spellings = split(input, ',');
                append(info.inputs, spellings);
                for (const auto& s : spellings) info.same_input.emplace(s, spellings[0]);
                if (spellings[0] == "b" && info.shown_inputs.size() == 1 && info.shown_inputs[0] == "in") info.shown_inputs[0] = "a";
                info.shown_inputs.push_back(spellings[0]);
            }
            if (names->kind == Inputs::Differential) {
                info.input_count = std::clamp((int)el.get("input_count").as_double(2.0), 2, 30);
            }
            info.outputs = split(names->one_output ? ONE_OUTPUT : ANY_OUTPUT, ' ');
            info.shown_outputs = {"out"};
            append(info.outputs, split(names->outputs, ' '));
            append(info.shown_outputs, split(names->outputs, ' '));
        }
    }

    std::vector<std::string> element_names;
    for (const auto& kv : by_name) element_names.push_back(kv.first);

    auto check_input = [&](Element& e, const std::string& name, std::string port, const std::string& source) {
        const std::string written = port;
        if (!e.exact_case) port = lower(port);
        std::string input = e.same_input.count(port) ? e.same_input[port] : port;
        const std::string start = "Element '" + name + "' (" + e.type + ") has no input '" + written + "'";
        const bool listed = e.input_kind == Inputs::Differential && contains(e.inputs, port);
        if (!listed && (e.input_kind == Inputs::Gate || e.input_kind == Inputs::Differential)) {
            const bool differential = e.input_kind == Inputs::Differential;
            const int k = numbered_input(port, differential);
            input = std::to_string(k);
            if (k < 0) {
                std::string others;
                for (const std::string& other : e.shown_inputs) others += ", " + other;
                errors.push_back(start + "; its inputs are: a, b, c, ... or input_0, input_1, ..." + others);
                return;
            }
            if (k >= e.input_count) {
                errors.push_back(start + "; it has " + std::to_string(e.input_count) + " inputs" + (differential ? ". Set 'input_count' to change that." : "."));
            }
        } else if (e.input_kind == Inputs::Listed && !contains(e.inputs, port)) {
            errors.push_back(start + hint(written, e.inputs, "its inputs are", e.shown_inputs));
            return;
        } else if (e.input_kind == Inputs::Any) {
            if (e.any_output) return;   /* unknown type, already reported */
            input = "in";
        }
        const auto first = e.driven_by.emplace(input, source);
        if (!first.second && first.first->second != source) {
            errors.push_back("The input '" + written + "' of the element '" + name + "' has two sources, '" + first.first->second + "' and '" + source + "'.");
        }
    };

    for (const JsonValue& net : circuit_doc.get("nets").as_array()) {
        if (!net.is_object()) continue;
        const std::string source = net.get("output").get("name").as_string();
        const std::vector<JsonValue>& inputs = net.get("inputs").as_array();
        const auto from = by_name.find(source);
        if (from == by_name.end()) {
            std::string to = inputs.empty() ? "" : inputs[0].get("name").as_string();
            errors.push_back((source.empty() ? "A net has no source" : "A net comes from the element '" + source + "', which doesn't exist") +
                             (to.empty() ? "" : " (it goes to '" + to + "')") + (source.empty() ? "." : hint(source, element_names)));
        } else if (!from->second.any_output) {
            const Element& e = from->second;
            const std::string port = net.get("output").get("port").as_string(e.exact_case ? "" : "out");
            if (!contains(e.outputs, e.exact_case ? port : lower(port))) {
                errors.push_back("Element '" + source + "' (" + e.type + ") has no output '" + port + "'" +
                                 hint(port, e.outputs, "its outputs are", e.shown_outputs));
            }
        }
        const std::string source_port = lower(net.get("output").get("port").as_string("out"));
        const std::string from_signal = source_port == "out" ? source : source + "." + source_port;
        for (const JsonValue& input : inputs) {
            if (!input.is_object()) continue;
            const std::string target = input.get("name").as_string();
            const auto to = by_name.find(target);
            if (to == by_name.end()) {
                errors.push_back("A net from '" + source + "' goes to the element '" + target + "', which doesn't exist" + hint(target, element_names));
            } else {
                check_input(to->second, target, input.get("port").as_string(to->second.exact_case ? "" : "input_0"), from_signal);
            }
        }
    }

    /* Where a bus element stores what it receives. Nothing else may write there. */
    for (const JsonValue& el : circuit_doc.get("elements").as_array()) {
        const std::string type = upper(el.get("type").as_string());
        if ((type != "I2C" && type != "SPI") || !el.contains("data_dest_addr")) continue;
        const std::string who = "Element '" + el.get("name").as_string() + "', property 'data_dest_addr'";
        const std::string target = el.get("data_dest_addr").as_string();
        const auto found = by_name.find(target);
        if (found == by_name.end() || (found->second.type != "BOOLREGISTER" && found->second.type != "FLOATREGISTER")) {
            errors.push_back(who + " needs the name of a FLOATREGISTER or BOOLREGISTER, where the received data goes.");
        } else if (!found->second.driven_by.empty()) {
            errors.push_back(who + ": the register '" + target + "' also has a net at its input, from '" + found->second.driven_by.begin()->second + "'. Use one of them.");
        }
    }

    if (errors.empty()) return true;
    out_error = "Circuit Error: ";
    if (errors.size() > 1) out_error += std::to_string(errors.size()) + " problems:";
    const size_t shown = std::min<size_t>(errors.size(), 20);
    for (size_t i = 0; i < shown; i++) out_error += (errors.size() > 1 ? "\n  " : "") + errors[i];
    if (errors.size() > shown) out_error += "\n  ... and " + std::to_string(errors.size() - shown) + " more.";
    return false;
}

} // namespace LogicElements
