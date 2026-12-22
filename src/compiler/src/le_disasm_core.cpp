#include "le_disasm_core.h"
#include "le_compiler_core.h"
#include "le_types.h"
#include "le_rt.h"
#include "le_loader.h"
#include <sstream>
#include <iomanip>
#include <cstring>
#include <vector>

namespace LogicElements {

std::string format_address(uint16_t addr, int user_bool_count, int user_float_count, int user_int_count)
{
    if (addr == LE_ADDR_UNUSED) return "-";
    if (addr == LE_CONST_FALSE) return "FALSE";
    if (addr == LE_CONST_TRUE) return "TRUE";
    if (addr == LE_CONST_ZERO_F) return "0.0f";
    if (addr == LE_CONST_ONE_F) return "1.0f";
    if (addr == LE_CONST_60_F) return "60.0f";
    if (addr == LE_CONST_ZERO_C) return "0+0j";

    uint16_t region = addr & LE_ADDR_REGION_MASK;
    uint16_t idx = addr & LE_ADDR_INDEX_MASK;

    if (region == LE_REGION_DIN) return "%DIN[" + std::to_string(idx) + "]";
    if (region == LE_REGION_DOUT) return "%DOUT[" + std::to_string(idx) + "]";
    if (region == LE_REGION_AIN) return "%AIN[" + std::to_string(idx) + "]";
    if (region == LE_REGION_AOUT) return "%AOUT[" + std::to_string(idx) + "]";
    if ((addr & 0xE000) == LE_REGION_BOOL_REG) {
        int b_idx = addr & 0x1FFF;
        if (user_bool_count >= 0 && b_idx >= user_bool_count) {
            return "T_B[" + std::to_string(b_idx - user_bool_count) + "]";
        }
        return "%B[" + std::to_string(b_idx) + "]";
    }
    if ((addr & 0xE000) == LE_REGION_INT_REG) {
        int i_idx = addr & 0x1FFF;
        if (user_int_count >= 0 && i_idx >= user_int_count) {
            return "T_N[" + std::to_string(i_idx - user_int_count) + "]";
        }
        return "%N[" + std::to_string(i_idx) + "]";
    }
    if ((addr & 0xE000) == LE_REGION_FLOAT) {
        int f_idx = addr & 0x1FFF;
        if (user_float_count >= 0 && f_idx >= user_float_count) {
            return "T_F[" + std::to_string(f_idx - user_float_count) + "]";
        }
        return "%F[" + std::to_string(f_idx) + "]";
    }
#if LE_ENABLE_COMPLEX
    if (region == LE_REGION_CMPLX) return "%C[" + std::to_string(idx) + "]";
#endif

    std::ostringstream ss;
    ss << "0x" << std::hex << std::uppercase << std::setw(4) << std::setfill('0') << addr;
    return ss.str();
}

std::string format_opcode(uint8_t op, uint8_t mod)
{
    switch (op) {
        case LE_OP_NOP: return "NOP";
        case LE_OP_MOVE: return "MOVE";
        case LE_OP_NOT: return "NOT";
        case LE_OP_AND: return "AND";
        case LE_OP_OR: return "OR";
        case LE_OP_XOR: return "XOR";
        case LE_OP_NAND: return "NAND";
        case LE_OP_NOR: return "NOR";
        case LE_OP_MUX: return "MUX";
        case LE_OP_WORD_AND: return "WORD_AND";
        case LE_OP_WORD_OR: return "WORD_OR";
        case LE_OP_WORD_XOR: return "WORD_XOR";
        case LE_OP_WORD_NOT: return "WORD_NOT";

        case LE_OP_MOVE_I: return "MOVE_I";
        case LE_OP_ADD_I: return "ADD_I";
        case LE_OP_SUB_I: return "SUB_I";
        case LE_OP_MUL_I: return "MUL_I";
        case LE_OP_DIV_I: return "DIV_I";
        case LE_OP_NEG_I: return "NEG_I";
        case LE_OP_LOAD_I: return "LOAD_I";

        case LE_OP_RTRIG: return "RTRIG";
        case LE_OP_FTRIG: return "FTRIG";
        case LE_OP_SR: return "SR";
        case LE_OP_RS: return "RS";

        case LE_OP_TON: return "TON";
        case LE_OP_TOF: return "TOF";
        case LE_OP_TP: return "TP";
        case LE_OP_CTU: return "CTU";
        case LE_OP_CTD: return "CTD";
        case LE_OP_CTUD: return "CTUD";
        case LE_OP_COUNTER_CV: return "COUNTER_CV";
        case LE_OP_COUNTER_QD: return "COUNTER_QD";
        case LE_OP_TIMER_ET: return "TIMER_ET";

        case LE_OP_MOVE_F: return "MOVE_F";
        case LE_OP_ADD_F: return "ADD_F";
        case LE_OP_SUB_F: return "SUB_F";
        case LE_OP_MUL_F: return "MUL_F";
        case LE_OP_DIV_F: return "DIV_F";
        case LE_OP_NEG_F: return "NEG_F";
        case LE_OP_ABS_F: return "ABS_F";
        case LE_OP_MIN_F: return "MIN_F";
        case LE_OP_MAX_F: return "MAX_F";
        case LE_OP_CLAMP_F: return "CLAMP_F";
        case LE_OP_SCALE_F: return "SCALE_F";
#if LE_ENABLE_COMPLEX
        case LE_OP_CADD_F: return "CADD_F";
        case LE_OP_CSUB_F: return "CSUB_F";
        case LE_OP_CMUL_F: return "CMUL_F";
        case LE_OP_CDIV_F: return "CDIV_F";
        case LE_OP_MOVE_C: return "MOVE_C";
#endif
        case LE_OP_FMA_F: return "FMA_F";
        case LE_OP_FMS_F: return "FMS_F";
        case LE_OP_LOAD_F: return "LOAD_F";
        case LE_OP_SQRT_F: return "SQRT_F";
        case LE_OP_SIN_F: return "SIN_F";
        case LE_OP_COS_F: return "COS_F";
        case LE_OP_TAN_F: return "TAN_F";
        case LE_OP_ASIN_F: return "ASIN_F";
        case LE_OP_ACOS_F: return "ACOS_F";
        case LE_OP_ATAN_F: return "ATAN_F";
        case LE_OP_ATAN2_F: return "ATAN2_F";
        case LE_OP_EXP_F: return "EXP_F";
        case LE_OP_LOG_F: return "LOG_F";
        case LE_OP_LOG10_F: return "LOG10_F";
        case LE_OP_POW_F: return "POW_F";

        case LE_OP_CMP_GT: return "CMP_GT";
        case LE_OP_CMP_LT: return "CMP_LT";
        case LE_OP_CMP_GE: return "CMP_GE";
        case LE_OP_CMP_LE: return "CMP_LE";
        case LE_OP_CMP_EQ: return "CMP_EQ";
        case LE_OP_CMP_NE: return "CMP_NE";

        #if LE_ENABLE_PROTECTION
        case LE_OP_PID: return "PID";
        case LE_OP_SYM_COMP: return "SYM_COMP";
        case LE_OP_DIST_21: return "DIST_21";
#endif
#if LE_ENABLE_SERIAL_BUS
        case LE_OP_I2C: return "I2C";
        case LE_OP_SPI: return "SPI";
#endif
#if LE_ENABLE_DSP
        case LE_OP_LPF_1P: return "LPF_1P";
        case LE_OP_BIQUAD_IIR: return "BIQUAD_IIR";
        case LE_OP_MOVING_AVG: return "MOVING_AVG";
        case LE_OP_RATE_LIMITER: return "RATE_LIMITER";
        case LE_OP_DEADBAND: return "DEADBAND";
        case LE_OP_WASHOUT: return "WASHOUT";
        case LE_OP_PEAK_DETECTOR: return "PEAK_DETECTOR";
        case LE_OP_RMS: return "RMS";
        case LE_OP_MEDIAN: return "MEDIAN";
        case LE_OP_DERIVATIVE: return "DERIVATIVE";
        case LE_OP_ZERO_CROSSING: return "ZERO_CROSSING";
        case LE_OP_LUT_1D: return "LUT_1D";
        case LE_OP_TOTALIZER: return "TOTALIZER";
        case LE_OP_MIN_MAX_HOLD: return "MIN_MAX_HOLD";
#endif
        case LE_OP_EXT_CALL: return "EXT_CALL";
        case LE_OP_BLOCK:
            switch (mod) {
                case LE_FUNC_MUX_SELECT: return "MUX";
                case LE_FUNC_MUX_SELECT_F: return "MUX_F";
                case LE_FUNC_MUX_SELECT_I: return "MUX_I";
                case LE_FUNC_MUX_SELECT_C: return "MUX_C";
                case LE_FUNC_RECT2POLAR: return "RECT2POLAR";
                case LE_FUNC_POLAR2RECT: return "POLAR2RECT";
                case LE_FUNC_PHASOR_SHIFT: return "PHASOR_SHIFT";
                case LE_FUNC_PHASOR_1P: case LE_FUNC_PHASOR_1P_HARMONIC: return "PHASOR_1P";
                case LE_FUNC_PHASOR_3P: case LE_FUNC_PHASOR_3P_HARMONIC: return "PHASOR_3P";
                case LE_FUNC_FREQ_EST: return "FREQ_EST";
                case LE_FUNC_COMPLEX2POLAR: return "COMPLEX2POLAR";
                case LE_FUNC_COMPLEX2RECT: return "COMPLEX2RECT";
                case LE_FUNC_RECT2COMPLEX: return "RECT2COMPLEX";
                case LE_FUNC_POLAR2COMPLEX: return "POLAR2COMPLEX";
                case LE_FUNC_CLAMP_F: return "CLAMP_F";
                case LE_FUNC_PHASE_COMP: return "PHASE_COMP";
                case LE_FUNC_SYM_COMP: return "SYM_COMP";
                case LE_FUNC_DIFF_87: case LE_FUNC_DIFF_87_HARMONIC: return "DIFF_87";
                case LE_FUNC_DIST_21: return "DIST_21";
                case LE_FUNC_OVERCURRENT_51: case LE_FUNC_OVERCURRENT_51_PICKUP: return "OVERCURRENT_51";
                case LE_FUNC_DIRECTIONAL_67: return "DIRECTIONAL_67";
                case LE_FUNC_RECLOSE_79: return "RECLOSE_79";
                case LE_FUNC_BREAKER_FAILURE_50BF: return "BREAKER_50BF"; /* the column has 14 places */
                case LE_FUNC_DISTANCE_21: return "DISTANCE_21";
                case LE_FUNC_FAULT_TYPE: return "FAULT_TYPE";
                default: return "BLOCK";
            }

        default: {
            std::ostringstream ss;
            ss << "0x" << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << static_cast<int>(op);
            return ss.str();
        }
    }
}

std::string format_modifier(uint8_t op, uint8_t mod)
{
    switch (op) {
        case LE_OP_TON:
        case LE_OP_TOF:
        case LE_OP_TP:
        case LE_OP_CTU:
        case LE_OP_CTD:
        case LE_OP_CTUD:
        case LE_OP_COUNTER_CV:
        case LE_OP_COUNTER_QD:
        case LE_OP_TIMER_ET:
#if LE_ENABLE_PROTECTION
        case LE_OP_PID:
#endif
#if LE_ENABLE_DSP
        case LE_OP_LPF_1P:
        case LE_OP_BIQUAD_IIR:
        case LE_OP_MOVING_AVG:
        case LE_OP_RATE_LIMITER:
        case LE_OP_DEADBAND:
        case LE_OP_WASHOUT:
        case LE_OP_PEAK_DETECTOR:
        case LE_OP_RMS:
        case LE_OP_MEDIAN:
        case LE_OP_DERIVATIVE:
        case LE_OP_ZERO_CROSSING:
        case LE_OP_LUT_1D:
        case LE_OP_TOTALIZER:
        case LE_OP_MIN_MAX_HOLD:
#endif
            return "#" + std::to_string(mod);

        case LE_OP_SCALE_F:
            return "#" + std::to_string(mod);

        case LE_OP_EXT_CALL: {
            if (mod >= LE_FUNC_CUSTOM_BASE) return "custom " + std::to_string(mod - LE_FUNC_CUSTOM_BASE);
            std::ostringstream ss;
            ss << "fn:0x" << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << static_cast<int>(mod);
            return ss.str();
        }

        case LE_OP_BLOCK: {
            if (mod >= LE_FUNC_CUSTOM_BASE) return "custom " + std::to_string(mod - LE_FUNC_CUSTOM_BASE);
            std::ostringstream ss;
            ss << "fn:0x" << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << static_cast<int>(mod);
            return ss.str();
        }

        default: {
            if (mod == 0) {
                return "0x00";
            }
            std::string s;
            if (mod & LE_MOD_INVERT_A) s += "~A";
            if (mod & LE_MOD_INVERT_B) {
                if (!s.empty()) s += ",";
                s += "~B";
            }
            if (mod & LE_MOD_INVERT_OUT) {
                if (!s.empty()) s += ",";
                s += "~OUT";
            }
            uint8_t extra = mod & ~(LE_MOD_INVERT_A | LE_MOD_INVERT_B | LE_MOD_INVERT_OUT);
            if (extra != 0) {
                if (!s.empty()) s += "+";
                std::ostringstream ss;
                ss << "0x" << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << static_cast<int>(extra);
                s += ss.str();
            }
            return s.empty() ? "0x00" : s;
        }
    }
}

std::string block_kind_name(uint8_t kind)
{
    return le_rt_kind_name(kind);
}

static std::string fmt_cx(le_complex_t c)
{
    std::ostringstream ss;
    ss << "(" << c.r << ", " << c.i << ")";
    return ss.str();
}

/* Emits every field of a decoded state struct (the properties baked into the
 * preconfigured state image) as `    <field>  =  <value>`. */
static void emit_state_props(std::ostringstream& out, uint8_t kind, const uint8_t* p)
{
    auto row = [&](const char* name, std::string val) {
        out << "    " << std::left << std::setw(22) << std::setfill(' ') << name << "= " << val << "\n";
    };
    auto rows = [&](const char* name, float v) { row(name, std::to_string(v)); };
    auto rowd = [&](const char* name, double v) { row(name, std::to_string(v)); };
    switch (kind) {
        case LE_BLK_TIMER: {
            const le_timer_state_t* s = (const le_timer_state_t*)p;
            row("start_time_ms", std::to_string(s->start_time_ms));
            row("preset_ms", std::to_string(s->preset_ms));
            row("elapsed_ms", std::to_string(s->elapsed_ms));
            row("prev_in", s->prev_in ? "true" : "false");
            row("q", s->q ? "true" : "false");
            break;
        }
        case LE_BLK_COUNTER: {
            const le_counter_state_t* s = (const le_counter_state_t*)p;
            row("count", std::to_string(s->count));
            row("preset", std::to_string(s->preset));
            row("qu", s->qu ? "true" : "false");
            row("qd", s->qd ? "true" : "false");
            break;
        }
        case LE_BLK_PID: {
            const le_pid_state_t* s = (const le_pid_state_t*)p;
            rows("kp", s->kp); rows("ki", s->ki); rows("kd", s->kd);
            rows("integrator_min", s->out_min); rows("integrator_max", s->out_max);
            break;
        }
        case LE_BLK_SCALER: {
            const le_scale_state_t* s = (const le_scale_state_t*)p;
            rows("raw_min", s->raw_min); rows("raw_max", s->raw_max);
            rows("scale_min", s->scale_min); rows("scale_max", s->scale_max);
            row("clamp", s->clamp ? "true" : "false");
            break;
        }
        case LE_BLK_OVERCURRENT: {
            const le_overcurrent_state_t* s = (const le_overcurrent_state_t*)p;
            rows("pickup", s->pickup); rows("time_dial", s->time_dial);
            row("curve_type", std::to_string((int)s->curve_type));
            rows("a_coeff", s->a_coeff); rows("b_coeff", s->b_coeff); rows("p_coeff", s->p_coeff);
            break;
        }
        case LE_BLK_PHASOR: {
            const le_phasor_state_t* s = (const le_phasor_state_t*)p;
            row("samples_per_cycle", std::to_string(s->samples_per_cycle));
            if (s->harmonic > 1) row("harmonic", std::to_string((int)s->harmonic));
            row("self_sync", s->self_sync ? "true" : "false");
            row("phasor", fmt_cx(s->phasor));
            rows("magnitude", s->magnitude); rows("angle_rad", s->angle_rad);
            break;
        }
        case LE_BLK_PHASOR3: {
            const le_phasor3_state_t* s = (const le_phasor3_state_t*)p;
            row("samples_per_cycle", std::to_string(s->samples_per_cycle));
            if (s->harmonic > 1) row("harmonic", std::to_string((int)s->harmonic));
            row("self_sync", s->self_sync ? "true" : "false");
            row("phasor_a", fmt_cx(s->phasor_a)); row("phasor_b", fmt_cx(s->phasor_b)); row("phasor_c", fmt_cx(s->phasor_c));
            rows("magnitude_a", s->magnitude_a); rows("angle_rad_a", s->angle_rad_a);
            rows("magnitude_b", s->magnitude_b); rows("angle_rad_b", s->angle_rad_b);
            rows("magnitude_c", s->magnitude_c); rows("angle_rad_c", s->angle_rad_c);
            break;
        }
        case LE_BLK_FREQ_EST: {
            const le_freq_est_state_t* s = (const le_freq_est_state_t*)p;
            rows("nominal_freq_hz", s->nominal_freq_hz); rows("hysteresis", s->hysteresis);
            rows("min_freq_hz", s->min_freq_hz); rows("max_freq_hz", s->max_freq_hz);
            rows("filter_alpha", s->filter_alpha); rows("tracked_freq_hz", s->tracked_freq_hz);
            row("valid", s->valid ? "true" : "false");
            break;
        }
        case LE_BLK_SYMCOMP: {
            const le_symcomp_state_t* s = (const le_symcomp_state_t*)p;
            row("phase_a", fmt_cx(s->phase_a)); row("phase_b", fmt_cx(s->phase_b));
            row("phase_c", fmt_cx(s->phase_c));
            break;
        }
        case LE_BLK_21: {
            const le_dist21_state_t* s = (const le_dist21_state_t*)p;
            rows("reach_ohms", s->reach_ohms); rows("line_angle_deg", s->line_angle_deg);
            rows("offset", s->offset_mag); rows("offset_angle_deg", s->offset_angle_deg);
            rows("prefault_v_threshold", s->prefault_v_threshold);
            row("prefault_v_duration_ms", std::to_string(s->prefault_duration_ms));
            break;
        }
        case LE_BLK_DIRECTIONAL: {
            const le_directional_state_t* s = (const le_directional_state_t*)p;
            row("method", s->method == LE_DIRECTION_ANGLE ? "angle" : "impedance");
            row("turn", fmt_cx(s->turn));
            rows("z_forward", s->z_forward); rows("z_reverse", s->z_reverse); rows("margin", s->margin);
            rows("cos_sector", s->cos_sector);
            rows("min_current", s->min_current); rows("min_current_reverse", s->min_current_reverse);
            rows("min_voltage", s->min_voltage); rows("restraint_ratio", s->restraint_ratio);
            rows("memory_s", s->memory_s);
            row("forward_without_v", s->forward_without_v ? "true" : "false");
            break;
        }
        case LE_BLK_RECLOSE: {
            const le_reclose_state_t* s = (const le_reclose_state_t*)p;
            row("shots", std::to_string((int)s->shots));
            for (int k = 0; k < s->shots && k < LE_RECLOSE_MAX_SHOTS; k++) {
                row(("open_ms_" + std::to_string(k + 1)).c_str(), std::to_string(s->open_ms[k]));
            }
            row("reset_ms", std::to_string(s->reset_ms)); row("lockout_reset_ms", std::to_string(s->lockout_reset_ms));
            row("close_ms", std::to_string(s->close_ms)); row("permit_ms", std::to_string(s->permit_ms));
            row("trip_ms", std::to_string(s->trip_ms));
            row("fixed_pulse", s->fixed_pulse ? "true" : "false");
            row("time_from_start", s->time_from_start ? "true" : "false");
            row("opened", s->opened == LE_OPENED_RECLOSE ? "reclose" : s->opened == LE_OPENED_IGNORE ? "ignore" : "lockout");
            row("ready_at_power_up", s->ready_at_power_up ? "true" : "false");
            break;
        }
        case LE_BLK_DIFF_87: {
            const le_diff87_state_t* s = (const le_diff87_state_t*)p;
            rows("o87p (pickup)", s->o87p);
            rows("slp1", s->slp1);
            rows("irs1 (knee)", s->irs1);
            rows("slp2", s->slp2);
            rows("operate", s->operate);
            rows("restraint", s->restraint);
            row("tripped", s->tripped ? "true" : "false");
            break;
        }
        case LE_BLK_DIFF_87H: {
            const le_diff87h_state_t* s = (const le_diff87h_state_t*)p;
            static const char* const MODES[] = {"sum", "half sum", "average", "largest"};
            rows("o87p (pickup)", s->o87p); rows("slp1", s->slp1); rows("irs1 (knee)", s->irs1); rows("slp2", s->slp2);
            rows("u87p", s->u87p);
            rows("ratio_2", s->ratio_2); rows("ratio_4", s->ratio_4); rows("ratio_5", s->ratio_5);
            row("restraint_mode", MODES[s->restraint_mode & 3]);
            row("slope_from", s->from_zero ? "zero" : "pickup");
            row("harmonics", s->harmonic_restraint ? "restrain" : "block");
            break;
        }
        case LE_BLK_DISTANCE: {
            const le_distance_state_t* s = (const le_distance_state_t*)p;
            static const char* const SHAPES[] = {"off", "mho", "quadrilateral", "both"};
            const double degrees = 180.0 / 3.14159265358979323846;
            const double line = std::atan2((double)s->line.i, (double)s->line.r) * degrees;
            row("direction", s->reverse ? "reverse" : "forward");
            rows("line_angle", (float)(s->reverse ? line + (line < 0 ? 180.0 : -180.0) : line));
            row("shape_phase", SHAPES[s->shape_phase & 3]); row("shape_ground", SHAPES[s->shape_ground & 3]);
            rows("reach_phase", s->reach_phase); rows("reach_ground", s->reach_ground);
            rows("resistance_phase", s->resistance_phase); rows("resistance_ground", s->resistance_ground);
            rows("k0", std::sqrt(s->k0.r * s->k0.r + s->k0.i * s->k0.i));
            rows("k0_angle", (float)(std::atan2((double)s->k0.i, (double)s->k0.r) * degrees));
            rows("tilt", (float)(std::atan2((double)s->tilt.i, (double)s->tilt.r) * degrees));
            row("quad_polarizing", s->zero_sequence_pol ? "zero sequence" : "negative sequence");
            rows("min_current_phase", s->min_current_phase); rows("min_current_ground", s->min_current_ground);
            rows("min_voltage", s->min_voltage); rows("memory_time", s->memory_s);
            break;
        }
        case LE_BLK_FAULT_TYPE: {
            const le_fault_type_state_t* s = (const le_fault_type_state_t*)p;
            rows("min_current", s->min_current); rows("a0", s->a0); rows("a2", s->a2);
            rows("three_phase_current", s->three_phase);
            break;
        }
        case LE_BLK_BREAKER_FAILURE: {
            const le_breaker_failure_state_t* s = (const le_breaker_failure_state_t*)p;
            static const char* const CHECKS[] = {"current", "contact", "either", "none"};
            rows("pickup", s->pickup); rows("ground_pickup", s->ground_pickup);
            row("trip_ms", std::to_string(s->trip_ms)); row("retrip_ms", std::to_string(s->retrip_ms)); row("hold_ms", std::to_string(s->hold_ms));
            row("check", CHECKS[s->check & 3]);
            row("seal_in", s->seal_in ? "true" : "false"); row("latched", s->latched ? "true" : "false");
            break;
        }
        case LE_BLK_PHASE_COMP: {
            const le_comp33_state_t* s = (const le_comp33_state_t*)p;
            row("comp (SEL k 1-12)", std::to_string((int)s->comp));
            break;
        }
        case LE_BLK_I2C: {
            const le_i2c_device_state_t* s = (const le_i2c_device_state_t*)p;
            row("addr_7bit", std::to_string((int)s->addr_7bit));
            row("poll_rate_ms", std::to_string(s->poll_rate_ms));
            row("poll_tx_len", std::to_string((int)s->poll_tx_len));
            row("poll_rx_len", std::to_string((int)s->poll_rx_len));
            row("data_dest_addr", s->data_dest_addr == LE_ADDR_UNUSED ? "none" : format_address(s->data_dest_addr, 0xFFFF, 0xFFFF, 0xFFFF));
            break;
        }
        case LE_BLK_SPI: {
            const le_spi_device_state_t* s = (const le_spi_device_state_t*)p;
            row("cs_pin", std::to_string((int)s->cs_pin));
            row("poll_rate_ms", std::to_string(s->poll_rate_ms));
            row("poll_len", std::to_string((int)s->poll_len));
            row("data_dest_addr", s->data_dest_addr == LE_ADDR_UNUSED ? "none" : format_address(s->data_dest_addr, 0xFFFF, 0xFFFF, 0xFFFF));
            break;
        }
        case LE_BLK_LPF: {
            const le_lpf_state_t* s = (const le_lpf_state_t*)p;
            rows("alpha", s->alpha);
            break;
        }
        case LE_BLK_BIQUAD: {
            const le_biquad_state_t* s = (const le_biquad_state_t*)p;
            rows("b0", s->b0); rows("b1", s->b1); rows("b2", s->b2);
            rows("a1", s->a1); rows("a2", s->a2);
            break;
        }
        case LE_BLK_MOVING_AVG: {
            const le_moving_avg_state_t* s = (const le_moving_avg_state_t*)p;
            row("window_size", std::to_string(s->window_size));
            break;
        }
        case LE_BLK_RATE_LIMITER: {
            const le_rate_limiter_state_t* s = (const le_rate_limiter_state_t*)p;
            rows("rising_rate", s->rising_rate); rows("falling_rate", s->falling_rate);
            break;
        }
        case LE_BLK_DEADBAND: {
            const le_deadband_state_t* s = (const le_deadband_state_t*)p;
            rows("threshold", s->threshold); rows("center", s->center);
            break;
        }
        case LE_BLK_WASHOUT: {
            const le_washout_state_t* s = (const le_washout_state_t*)p;
            rows("alpha", s->alpha);
            break;
        }
        case LE_BLK_PEAK: {
            const le_peak_state_t* s = (const le_peak_state_t*)p;
            rows("decay_rate", s->decay_rate);
            break;
        }
        case LE_BLK_RMS: {
            const le_rms_state_t* s = (const le_rms_state_t*)p;
            row("window_size", std::to_string(s->window_size));
            break;
        }
        case LE_BLK_MEDIAN: {
            const le_median_state_t* s = (const le_median_state_t*)p;
            row("window_size", std::to_string(s->window_size));
            break;
        }
        case LE_BLK_DERIVATIVE: {
            const le_derivative_state_t* s = (const le_derivative_state_t*)p;
            rows("alpha", s->alpha); rows("gain", s->gain);
            break;
        }
        case LE_BLK_ZERO_CROSSING: {
            const le_zero_crossing_state_t* s = (const le_zero_crossing_state_t*)p;
            rows("hysteresis", s->hysteresis);
            break;
        }
        case LE_BLK_LUT_1D: {
            const le_lut_1d_state_t* s = (const le_lut_1d_state_t*)p;
            row("num_points", std::to_string(s->num_points));
            std::ostringstream xs, ys;
            for (int k = 0; k < LE_MAX_LUT_POINTS; k++) { if (k) { xs << " "; ys << " "; } xs << std::to_string(s->x[k]); ys << std::to_string(s->y[k]); }
            row("x[]", xs.str()); row("y[]", ys.str());
            break;
        }
        case LE_BLK_TOTALIZER: {
            const le_totalizer_state_t* s = (const le_totalizer_state_t*)p;
            rowd("accumulator", s->accumulator);
            rows("time_base_sec", s->time_base_sec); rows("scale_factor", s->scale_factor);
            rows("max_limit", s->max_limit);
            break;
        }
        case LE_BLK_MIN_MAX_HOLD: {
            const le_min_max_hold_state_t* s = (const le_min_max_hold_state_t*)p;
            row("mode", std::to_string((int)s->mode));
            break;
        }
        default: break;
    }
}

/* Appends the preconfigured state image (the RAM block) as a hex dump plus a
 * per-element decoding of every state struct's properties. */
static void emit_state_section_direct(std::ostringstream& out, const le_state_desc_t* st_desc, uint16_t state_desc_count, const uint8_t* img, uint32_t state_img_len)
{
    if (state_desc_count == 0 && state_img_len == 0) return;
    if (!img) return;

    out << "\nState RAM (preconfigured state image, " << state_img_len << " bytes):\n";
    out << "------------------------------------------------------------\n";
    for (size_t off = 0; off < state_img_len; off += 16) {
        out << std::hex << std::uppercase << std::setw(4) << std::setfill('0') << off << ":  ";
        for (int k = 0; k < 16; k++) {
            if (off + (size_t)k < state_img_len) {
                out << std::setw(2) << std::setfill('0') << (int)img[off + k] << " ";
            } else {
                out << "   ";
            }
        }
        out << " | ";
        for (int k = 0; k < 16 && off + (size_t)k < state_img_len; k++) {
            uint8_t c = img[off + k];
            out << (char)((c >= 32 && c < 127) ? c : '.');
        }
        out << "\n";
    }
    out << std::dec;

    if (state_desc_count > 0 && st_desc) {
        out << "\nState properties per element:\n";
        out << "------------------------------------------------------------\n";
        size_t base = 0;
        for (uint16_t s = 0; s < state_desc_count; s++) {
            const le_state_desc_t* sd = &st_desc[s];
            if (sd->kind == LE_BLK_NONE || sd->count == 0) continue;
            for (uint16_t i = 0; i < sd->count; i++) {
                size_t off = base + (size_t)i * sd->size;
                if (off + sd->size > state_img_len) break;
                out << block_kind_name(sd->kind) << "[" << i << "]  (LE_BLK_" << (int)sd->kind
                    << ", off=" << off << ", size=" << sd->size << ")\n";
                emit_state_props(out, sd->kind, img + off);
            }
            base += (size_t)sd->count * sd->size;
        }
    }
    out << "\n";
}

/* Appends the preconfigured state image (the RAM block) as a hex dump plus a
 * per-element decoding of every state struct's properties. */
static void emit_state_section(std::ostringstream& out, const uint8_t* bin_data, size_t bin_len, const le_header_t& h)
{
    if (h.state_desc_count == 0 && h.state_img_len == 0) return;

    /* Locate the state-desc table and the state image (same layout as the loader). */
    size_t inst_end = sizeof(le_header_t) + (size_t)h.instruction_count * sizeof(le_instruction_t);
    size_t bt_size = 0;
    {
        size_t off = inst_end;
        for (uint16_t b = 0; b < h.block_count; b++) {
            if (off + (size_t)LE_BLOCK_DESC_HEADER_BYTES > bin_len) break;
            const le_block_desc_t* d = (const le_block_desc_t*)(bin_data + off);
            size_t dsize = (size_t)LE_BLOCK_DESC_HEADER_BYTES +
                           ((size_t)d->in_count + (size_t)d->out_count) * sizeof(uint16_t);
            if (off + dsize > bin_len) break;
            off += dsize; bt_size = off - inst_end;
        }
    }
    const le_state_desc_t* st_desc = (const le_state_desc_t*)(bin_data + inst_end + bt_size);
    const uint8_t* img = (const uint8_t*)st_desc + (size_t)h.state_desc_count * LE_STATE_DESC_BYTES;
    emit_state_section_direct(out, st_desc, h.state_desc_count, img, h.state_img_len);
}

/* Prints the custom board nodes declared in a board profile (their function
 * ids, names, and declared I/O). Custom nodes are not stateful, so they are
 * not part of the state image; their config lives in the board profile. */
static void emit_custom_node_section(std::ostringstream& out, const std::string& board_profile_json)
{
    if (board_profile_json.empty()) return;
    try {
        JsonValue board = JsonValue::parse(board_profile_json);
        if (!board.is_object() || !board.contains("custom_nodes") || !board.get("custom_nodes").is_array())
            return;
        auto arr = board.get("custom_nodes").as_array();
        if (arr.empty()) return;

        out << "Custom board nodes (from board profile):\n";
        out << "------------------------------------------------------------\n";
        for (const auto& cn_val : arr) {
            if (!cn_val.is_object()) continue;
            std::string type_id = cn_val.get("type_id").as_string(cn_val.get("type").as_string(cn_val.get("name").as_string()));
            std::string name = cn_val.get("display_name").as_string(type_id);
            int fn_id = cn_val.get("function_id").as_int(0);
            std::string cat = cn_val.get("category").as_string("Custom");

            out << name << "  custom " << fn_id << "  (function_id=" << fn_id << ", type_id=\"" << type_id << "\", category=" << cat << ")\n";

            std::vector<std::string> ins, outs;
            if (cn_val.contains("inputs") && cn_val.get("inputs").is_array()) {
                for (const auto& p : cn_val.get("inputs").as_array()) {
                    if (!p.is_object()) continue;
                    std::string pn = p.get("name").as_string();
                    std::string pt = p.get("type").as_string("bool");
                    ins.push_back(pn + ":" + pt);
                }
            }
            if (cn_val.contains("outputs") && cn_val.get("outputs").is_array()) {
                for (const auto& p : cn_val.get("outputs").as_array()) {
                    if (!p.is_object()) continue;
                    std::string pn = p.get("name").as_string();
                    std::string pt = p.get("type").as_string("bool");
                    outs.push_back(pn + ":" + pt);
                }
            }
            out << "    inputs:  ";
            if (ins.empty()) out << "(none)";
            else for (size_t k = 0; k < ins.size(); k++) { if (k) out << ", "; out << ins[k]; }
            out << "\n";
            out << "    outputs: ";
            if (outs.empty()) out << "(none)";
            else for (size_t k = 0; k < outs.size(); k++) { if (k) out << ", "; out << outs[k]; }
            out << "\n";
        }
        out << "\n";
    } catch (...) {
        out << "Custom board nodes: (unable to parse board profile)\n";
    }
}

std::string disassemble_binary(const uint8_t* bin_data, size_t bin_len, int user_bool_count, int user_float_count, int user_int_count, const std::string& board_profile_json)
{
    if (!bin_data || bin_len < 4) {
        return "Error: Data size smaller than the .lebin header";
    }

    uint32_t magic = 0;
    std::memcpy(&magic, bin_data, sizeof(uint32_t));

    le_header_t h;
    const le_instruction_t* p_inst = nullptr;
    size_t inst_count = 0;
    const le_alias_t* p_alis = nullptr;
    size_t alis_count = 0;
    const le_timing_desc_t* p_timing = nullptr;
    const le_state_desc_t* p_stat = nullptr;
    uint16_t stat_count = 0;
    const uint8_t* p_simg = nullptr;
    uint32_t simg_len = 0;
    const uint8_t* p_rimg = nullptr;
    uint32_t rimg_len = 0;
    std::vector<const le_block_desc_t*> block_descriptors;
    bool is_chunked = false;
    uint32_t container_version = 0;
    uint16_t container_flags = 0;
    uint16_t container_chunks = 0;
    const le_rate_desc_t* p_rate = nullptr;
    const uint8_t* p_sign = nullptr;
    uint32_t sign_len = 0;
    le_event_rec_cfg_t recorder{};
    const le_ser_channel_t* ser_channels = nullptr;
    uint16_t ser_count = 0, ser_capacity = 0;
    const uint8_t* p_safe = nullptr;
    size_t safe_len = 0;

    if (magic == LE_BIN_MAGIC) {
        le_chunked_view_t view;
        le_status_t st = le_loader_parse_chunks(bin_data, bin_len, &view);
        if (st != LE_OK) {
            std::ostringstream ss;
            ss << "Error: Failed to parse chunked container (.lebin v13), status=" << st;
            return ss.str();
        }
        is_chunked = true;
        container_version = view.container->version;
        container_flags = view.container->flags;
        container_chunks = view.container->chunk_count;
        h = *view.head;
        p_inst = view.inst;
        inst_count = view.inst_count;
        p_alis = view.alis;
        alis_count = view.alis_count;
        p_timing = view.time;
        p_stat = view.stat;
        stat_count = (uint16_t)view.stat_count;
        p_simg = view.simg;
        simg_len = view.simg_len;
        p_rimg = view.rimg;
        rimg_len = view.rimg_len;
        p_rate = view.rate;
        p_sign = view.sign;
        sign_len = view.sign_len;
        p_safe = view.safe;
        safe_len = view.safe_len;
        if (view.evrc) le_event_rec_parse_chunk(view.evrc, (size_t)view.evrc_len, &recorder);
        if (view.serc) le_ser_parse_chunk(view.serc, (size_t)view.serc_len, &ser_channels, &ser_count, &ser_capacity);
        if (view.blck && view.blck_bytes > 0) {
            size_t boff = 0;
            const uint8_t* bptr = (const uint8_t*)view.blck;
            while (boff + LE_BLOCK_DESC_HEADER_BYTES <= view.blck_bytes) {
                const le_block_desc_t* d = (const le_block_desc_t*)(bptr + boff);
                block_descriptors.push_back(d);
                boff += (size_t)LE_BLOCK_DESC_HEADER_BYTES +
                        ((size_t)d->in_count + (size_t)d->out_count) * sizeof(uint16_t);
            }
        }
    } else if (magic == LE_BIN_MAGIC_V1) {
        return "Error: Legacy LEB1 flat binary format is obsolete. Please recompile circuit to LEB2 (.lebin v13).";
    } else {
        std::ostringstream ss;
        ss << "Error: Invalid binary magic: 0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0')
           << magic << " (expected 'LEB2')";
        return ss.str();
    }

    std::ostringstream out;
    out << "============================================================\n";
    out << " LOGICELEMENTS CONTAINER DISASSEMBLY (.lebin v" << container_version << " Chunked)\n";
    out << "============================================================\n";
    out << "Magic:               0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0')
        << LE_BIN_MAGIC << " ('LEB2')\n";
    out << std::dec;
    out << "Version:             " << (is_chunked ? container_version : h.version) << "\n";
    out << "Flags:               0x" << std::hex << std::uppercase << std::setw(4) << std::setfill('0')
        << (is_chunked ? container_flags : h.flags)
        << " (Autostart: " << (((is_chunked ? container_flags : h.flags) & LE_FLAG_AUTOSTART) ? "True" : "False") << ")\n";
    out << std::dec;
    if (is_chunked) {
        out << "Chunk Count:         " << container_chunks << "\n";
    }
    out << "Instruction Count:   " << h.instruction_count << "\n";

    std::string bool_summary = "BOOL:" + std::to_string(h.bool_reg_count);
    if (user_bool_count >= 0) {
        int temp_bools = h.bool_reg_count - user_bool_count;
        if (temp_bools < 0) temp_bools = 0;
        bool_summary += " (User:" + std::to_string(user_bool_count) + ", Temp:" + std::to_string(temp_bools) + ")";
    }

    std::string float_summary = "FLOAT:" + std::to_string(h.float_reg_count);
    if (user_float_count >= 0) {
        int temp_floats = h.float_reg_count - user_float_count;
        if (temp_floats < 0) temp_floats = 0;
        float_summary += " (User:" + std::to_string(user_float_count) + ", Temp:" + std::to_string(temp_floats) + ")";
    }

    out << "I/O Allocation:      DIN:" << h.digital_in_count << "  DOUT:" << h.digital_out_count
        << "  " << bool_summary << "  " << float_summary
        << "  INT:" << h.int_reg_count
#if LE_ENABLE_ANALOG
        << "  AIN:" << h.analog_in_count << "  AOUT:" << h.analog_out_count
#endif
#if LE_ENABLE_COMPLEX
        << "  CMPLX:" << h.complex_reg_count
#endif
        << "  StateGroups:" << h.state_desc_count
        << "  StateImage:" << h.state_img_len << " bytes"
        << (rimg_len > 0 ? ("  RegImage:" + std::to_string(rimg_len) + " bytes") : "")
        << "  Aliases:" << h.alias_count << "\n";

    if (p_timing) {
        out << "Timing Model:        " << p_timing->abstract_cycles << " abstract cycles x " << p_timing->safety_margin_pct
            << "% safety  " << (p_timing->design_scan_rate_hz > 0 ? ("scan_rate_hz " + std::to_string(p_timing->design_scan_rate_hz)) : "rate unspecified") << "\n";
    }

    if (p_rate) {
        size_t slow_count = (inst_count > (size_t)(p_rate->rate_fast_count + p_rate->rate_med_count)) ?
                            (inst_count - (size_t)(p_rate->rate_fast_count + p_rate->rate_med_count)) : 0;
        out << "Execution Rates:     Fast: " << p_rate->rate_fast_count << " insts (1x)  Medium: "
            << p_rate->rate_med_count << " insts (" << p_rate->rate_med_div << "x div)  Slow: "
            << slow_count << " insts (" << p_rate->rate_slow_div << "x div)\n";
    }

    for (int i = 0; i < recorder.active_levels; i++) {
        const le_event_level_cfg_t& lvl = recorder.levels[i];
        auto address = [&](uint16_t a) { return format_address(a, user_bool_count, user_float_count, user_int_count); };
        static const char* const edges[] = { "", "rising", "falling", "both" };
        out << "Event Recorder:      Level " << (int)lvl.level_id << ": " << lvl.capacity << " samples ("
            << lvl.pre_trigger << " before the trigger), 1 every " << lvl.rate_div << " scan(s), "
            << le_event_rec_calc_level_bytes(&lvl) << " bytes of RAM\n"
            << "                     Trigger: " << address(lvl.trigger_address) << " " << edges[lvl.trigger_edge & 3]
            << "  Signals:";
        for (int c = 0; c < lvl.channel_count; c++) out << " " << address(lvl.channels[c]);
        out << "\n";
    }

    if (ser_count > 0) {
        static const char* const edges[] = { "", " (on)", " (off)", "" };
        out << "Sequence of Events:  " << ser_capacity << " changes, " << le_ser_pool_bytes(ser_capacity) << " bytes of RAM\n"
            << "                     Signals:";
        for (int c = 0; c < ser_count; c++) {
            out << " " << format_address(ser_channels[c].address, user_bool_count, user_float_count, user_int_count)
                << edges[ser_channels[c].trigger_mode & 3];
        }
        out << "\n";
    }

    for (size_t off = 0; off + sizeof(le_safe_output_t) <= safe_len; off += sizeof(le_safe_output_t)) {
        le_safe_output_t e;
        std::memcpy(&e, p_safe + off, sizeof(e));
        out << (off == 0 ? "Safe Outputs:        " : "                     ")
            << format_address(e.address, user_bool_count, user_float_count, user_int_count) << " = ";
        if (LE_ADDR_IS_AOUT(e.address)) {
            float value;
            std::memcpy(&value, &e.value, sizeof(value));
            out << value << "\n";
        } else {
            out << (e.value ? "on" : "off") << "\n";
        }
    }

    if (p_sign && sign_len >= 64) {
        out << "Cryptographic Auth:  Ed25519 Signature Present (64 bytes)\n";
    }

    if (!is_chunked) {
        out << "Header CRC32:        0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << h.crc32 << "\n";
        size_t payload_size = bin_len - sizeof(le_header_t);
        const uint8_t* payload_ptr = bin_data + sizeof(le_header_t);
        uint32_t calc_crc = CompilerCore::compute_crc32(payload_ptr, payload_size);
        out << "Payload Integrity:   " << (calc_crc == h.crc32 ? "MATCH (OK)" : "CRC MISMATCH (CORRUPTED)") << "\n";
    } else {
        out << "Payload Integrity:   MATCH (OK, Chunked Container v" << container_version << ")\n";
    }

    out << "-----------------------------------------------------------------------\n";
    out << "INDEX   OPCODE         MOD       IN_A         IN_B         OUT         \n";
    out << "-----------------------------------------------------------------------\n";

    for (size_t i = 0; i < inst_count; i++) {
        le_instruction_t inst = p_inst[i];

        std::string block_out;
        std::string op_str = format_opcode(inst.opcode, inst.modifier);
        std::string mod_str = format_modifier(inst.opcode, inst.modifier);
        std::string in_a_str = format_address(inst.in_a, user_bool_count, user_float_count, user_int_count);
        std::string in_b_str;
        if (inst.opcode == LE_OP_SCALE_F) {
            in_b_str = "SCL[" + std::to_string(inst.modifier) + "]";
        } else if (inst.opcode == LE_OP_LOAD_F) {
            uint32_t raw = ((uint32_t)inst.in_b << 16) | (uint32_t)inst.in_a;
            float val;
            std::memcpy(&val, &raw, sizeof(float));
            std::ostringstream ss;
            ss << val;
            in_a_str = ss.str();
            in_b_str = "-";
        } else if (inst.opcode == LE_OP_LOAD_I) {
            int32_t val = (int32_t)(((uint32_t)inst.in_b << 16) | (uint32_t)inst.in_a);
            in_a_str = std::to_string(val);
            in_b_str = "-";
        } else if (inst.opcode == LE_OP_EXT_CALL) {
            in_b_str = format_address(inst.in_b, user_bool_count, user_float_count, user_int_count);
        } else if (inst.opcode == LE_OP_BLOCK) {
            in_a_str = "BLK[" + std::to_string(inst.in_a) + "]";
            if (inst.in_a < block_descriptors.size()) {
                const le_block_desc_t* d = block_descriptors[inst.in_a];
                const uint16_t* argsA = (const uint16_t*)(d + 1);
                std::ostringstream a2;
                a2 << (int)d->in_count << "->" << (int)d->out_count << " [";
                for (int k = 0; k < d->in_count; k++) { if (k) a2 << " "; a2 << format_address(argsA[k], user_bool_count, user_float_count, user_int_count); }
                a2 << " | ";
                for (int k = 0; k < d->out_count; k++) { if (k) a2 << " "; a2 << format_address(argsA[d->in_count + k], user_bool_count, user_float_count, user_int_count); }
                a2 << "]";
                block_out = a2.str();
            }
            in_b_str = "-";
        } else {
            in_b_str = format_address(inst.in_b, user_bool_count, user_float_count, user_int_count);
        }
        std::string out_str = format_address(inst.out, user_bool_count, user_float_count, user_int_count);
        if (inst.opcode == LE_OP_BLOCK) out_str = block_out;

        out << "[" << std::dec << std::right << std::setw(4) << std::setfill('0') << i << "]  "
            << std::left << std::setw(14) << std::setfill(' ') << op_str << " "
            << std::setw(9) << mod_str << " "
            << std::setw(12) << in_a_str << " "
            << std::setw(12) << in_b_str << " -> "
            << std::setw(12) << out_str << "\n";
    }

    out << "============================================================\n";
    emit_state_section_direct(out, p_stat, stat_count, p_simg, simg_len);

    if (alis_count > 0 && p_alis) {
        out << "Register Aliases (" << std::dec << alis_count << "):\n";
        for (uint16_t i = 0; i < alis_count; i++) {
            std::string nm(p_alis[i].name, LE_ALIAS_NAME_MAX);
            while (!nm.empty() && (nm.back() == '\0' || nm.back() == ' ')) nm.pop_back();
            std::string display_nm = nm;
            if (display_nm.rfind("%", 0) != 0) {
                display_nm = "%" + display_nm;
            }
            out << "  " << std::left << std::setw(9) << display_nm << " -> "
                << format_address(p_alis[i].addr, user_bool_count, user_float_count, user_int_count) << "\n";
        }
    }
    if (!board_profile_json.empty()) {
        emit_custom_node_section(out, board_profile_json);
    }
    return out.str();
}

} // namespace LogicElements
