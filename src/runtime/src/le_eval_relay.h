/**
 * @file le_eval_relay.h
 * @brief Inline evaluation handlers for control, protective relaying, and serial communication.
 */

#ifndef LE_EVAL_RELAY_H
#define LE_EVAL_RELAY_H

#include "le_types.h"
#include "le_process_image.h"
#include "le_hal.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

#if LE_ENABLE_DSP
static inline le_status_t le_eval_pid(const le_instruction_t* inst, uint8_t mod,
                                      le_process_image_t* img, uint32_t now_ms, float scan_dt)
{
    (void)mod;
    uint16_t pid_idx = inst->modifier & 0xFF;
    le_pid_state_t* p = (le_pid_state_t*)le_process_image_kind_state(img, LE_BLK_PID, pid_idx);
    if (!p) return LE_ERR_OUT_OF_BOUNDS;
    float sp = le_pi_get_float_fast(img, inst->in_a);
    float pv = le_pi_get_float_fast(img, inst->in_b);
    float error = sp - pv;

    float dt = (now_ms - p->last_time_ms) * 0.001f;
    if (dt <= 0.0f || dt > 1.0f) dt = scan_dt; /* default to the enforced scan period */
    p->last_time_ms = now_ms;

    /* Proportional */
    float p_out = p->kp * error;

    /* Integral */
    p->integral += p->ki * error * dt;
    /* Anti-windup */
    if (p->integral > p->out_max) p->integral = p->out_max;
    if (p->integral < p->out_min) p->integral = p->out_min;

    /* Derivative */
    float d_out = p->kd * (error - p->prev_error) / dt;
    p->prev_error = error;

    float output = p_out + p->integral + d_out;
    if (output > p->out_max) output = p->out_max;
    if (output < p->out_min) output = p->out_min;

    le_pi_set_float_fast(img, inst->out, output);
    return LE_OK;
}
#endif /* LE_ENABLE_DSP */

#if LE_ENABLE_PROTECTION
/** @brief Fortescue transformation of the three phase phasors in @p sc. */
static inline void le_symcomp_calculate(le_symcomp_state_t* sc)
{
    /* alpha = 1 < 120 deg = -0.5 + j(sqrt(3)/2) */
    const le_complex_t alpha  = { -0.5f,  0.8660254f };
    /* alpha^2 = 1 < 240 deg = -0.5 - j(sqrt(3)/2) */
    const le_complex_t alpha2 = { -0.5f, -0.8660254f };

    /* I0 = (A + B + C) / 3 */
    le_complex_t sum0 = le_c_add(le_c_add(sc->phase_a, sc->phase_b), sc->phase_c);
    sc->seq_0 = le_c_scale(sum0, 1.0f / 3.0f);

    /* I1 = (A + alpha*B + alpha2*C) / 3 */
    le_complex_t sum1 = le_c_add(sc->phase_a, le_c_add(le_c_mul(alpha, sc->phase_b), le_c_mul(alpha2, sc->phase_c)));
    sc->seq_1 = le_c_scale(sum1, 1.0f / 3.0f);

    /* I2 = (A + alpha2*B + alpha*C) / 3 */
    le_complex_t sum2 = le_c_add(sc->phase_a, le_c_add(le_c_mul(alpha2, sc->phase_b), le_c_mul(alpha, sc->phase_c)));
    sc->seq_2 = le_c_scale(sum2, 1.0f / 3.0f);
}

/** @brief Symmetrical components of any three phasors (block function LE_FUNC_SYM_COMP). */
static inline le_status_t le_eval_relay_sym_comp(const le_block_desc_t* desc, const uint16_t* args,
                                                 le_process_image_t* img)
{
    if (desc->in_count < 3 || desc->out_count < 3) return LE_ERR_OUT_OF_BOUNDS;
    le_symcomp_state_t* sc = (le_symcomp_state_t*)le_process_image_kind_state(img, LE_BLK_SYMCOMP, desc->reserved);
    if (!sc) return LE_ERR_OUT_OF_BOUNDS;
    sc->phase_a = le_pi_get_complex_fast(img, args[0]);
    sc->phase_b = le_pi_get_complex_fast(img, args[1]);
    sc->phase_c = le_pi_get_complex_fast(img, args[2]);
    le_symcomp_calculate(sc);
    le_pi_set_complex_fast(img, args[3], sc->seq_0);
    le_pi_set_complex_fast(img, args[4], sc->seq_1);
    le_pi_set_complex_fast(img, args[5], sc->seq_2);
    return LE_OK;
}

/** @brief Instruction LE_OP_SYM_COMP: reads three PHASOR_1P states in a row, and writes |I1|.
 *  The compiler uses the block function instead, which takes any phasor. */
static inline le_status_t le_eval_sym_comp(const le_instruction_t* inst, uint8_t mod,
                                          le_process_image_t* img)
{
    (void)mod;
    uint16_t sc_idx = inst->modifier & 0x07;
    uint16_t base_p = (inst->in_a != LE_ADDR_UNUSED) ? (inst->in_a & 0xFF) : 0;

    le_symcomp_state_t* sc = (le_symcomp_state_t*)le_process_image_kind_state(img, LE_BLK_SYMCOMP, sc_idx);
    if (!sc) return LE_ERR_OUT_OF_BOUNDS;
    le_phasor_state_t* pa = (le_phasor_state_t*)le_process_image_kind_state(img, LE_BLK_PHASOR, base_p);
    le_phasor_state_t* pb = (le_phasor_state_t*)le_process_image_kind_state(img, LE_BLK_PHASOR, base_p + 1);
    le_phasor_state_t* pc = (le_phasor_state_t*)le_process_image_kind_state(img, LE_BLK_PHASOR, base_p + 2);
    sc->phase_a = pa ? pa->phasor : le_c_make(0, 0);
    sc->phase_b = pb ? pb->phasor : le_c_make(0, 0);
    sc->phase_c = pc ? pc->phasor : le_c_make(0, 0);

    le_symcomp_calculate(sc);

    /* Write positive sequence magnitude to out */
    le_pi_set_float_fast(img, inst->out, le_c_mag(sc->seq_1));
    return LE_OK;
}
#endif /* LE_ENABLE_PROTECTION */

#if LE_ENABLE_SERIAL_BUS
static inline le_status_t le_eval_i2c(const le_instruction_t* inst, le_process_image_t* img, uint32_t now_ms)
{
    uint8_t idx = inst->modifier;
    le_i2c_device_state_t* dev =
        (le_i2c_device_state_t*)le_process_image_kind_state(img, LE_BLK_I2C, idx);
    if (!dev) return LE_ERR_OUT_OF_BOUNDS;

    /* 1. Startup Code: execute on first scan if not initialized */
    if (!dev->initialized) {
        if (dev->startup_len > 0 && g_le_hal && g_le_hal->i2c_write) {
            dev->initialized = g_le_hal->i2c_write(dev->addr_7bit, dev->startup_data, dev->startup_len);
        } else {
            dev->initialized = true;
        }
    }

    /* 2. Rising-edge trigger evaluation on in_a */
    bool trigger = le_process_image_get_bool(img, inst->in_a);
    bool rising_edge = (trigger && !dev->prev_trigger);
    dev->prev_trigger = trigger;

    /* 3. Determine if poll should occur: rising edge OR polling rate expired */
    bool do_poll = false;
    if (rising_edge) {
        do_poll = true;
    } else if (dev->poll_rate_ms > 0 && (now_ms - dev->last_poll_ms >= dev->poll_rate_ms)) {
        do_poll = true;
    }

    bool success = false;
    if (do_poll) {
        dev->last_poll_ms = now_ms;
        if (g_le_hal) {
            if (dev->poll_tx_len > 0 && g_le_hal->i2c_write_read) {
                success = g_le_hal->i2c_write_read(dev->addr_7bit, dev->poll_tx_data, dev->poll_tx_len,
                                                   dev->rx_buf, dev->poll_rx_len);
            } else if (g_le_hal->i2c_read && dev->poll_rx_len > 0) {
                success = g_le_hal->i2c_read(dev->addr_7bit, dev->rx_buf, dev->poll_rx_len);
            }
        }

        if (success) {
            dev->poll_count++;
            dev->last_success = true;

            /* Store received data in process image if destination configured */
            if (dev->data_dest_addr != LE_ADDR_UNUSED) {
                if (LE_ADDR_IS_FLOAT(dev->data_dest_addr)) {
                    float val = 0.0f;
                    if (dev->poll_rx_len >= 4) {
                        memcpy(&val, dev->rx_buf, 4);
                    } else if (dev->poll_rx_len >= 2) {
                        int16_t raw16 = (int16_t)(((uint16_t)dev->rx_buf[0] << 8) | dev->rx_buf[1]);
                        val = (float)raw16;
                    } else if (dev->poll_rx_len == 1) {
                        val = (float)dev->rx_buf[0];
                    }
                    le_process_image_set_float(img, dev->data_dest_addr, val);
                } else {
                    bool b = (dev->rx_buf[0] != 0);
                    le_process_image_set_bool(img, dev->data_dest_addr, b);
                }
            }
        } else {
            dev->last_success = false;
        }
    }

    /* 4. Output status / strobe */
    if (inst->out != LE_ADDR_UNUSED) {
        le_process_image_set_bool(img, inst->out, do_poll ? success : dev->last_success);
    }
    return LE_OK;
}

static inline le_status_t le_eval_spi(const le_instruction_t* inst, le_process_image_t* img, uint32_t now_ms)
{
    uint8_t idx = inst->modifier;
    le_spi_device_state_t* dev =
        (le_spi_device_state_t*)le_process_image_kind_state(img, LE_BLK_SPI, idx);
    if (!dev) return LE_ERR_OUT_OF_BOUNDS;

    /* 1. Startup Code: execute on first scan if not initialized */
    if (!dev->initialized) {
        if (dev->startup_len > 0 && g_le_hal && g_le_hal->spi_transfer) {
            dev->initialized = g_le_hal->spi_transfer(dev->cs_pin, dev->startup_data, NULL, dev->startup_len);
        } else {
            dev->initialized = true;
        }
    }

    /* 2. Rising-edge trigger evaluation on in_a */
    bool trigger = le_process_image_get_bool(img, inst->in_a);
    bool rising_edge = (trigger && !dev->prev_trigger);
    dev->prev_trigger = trigger;

    /* 3. Determine if poll should occur */
    bool do_poll = false;
    if (rising_edge) {
        do_poll = true;
    } else if (dev->poll_rate_ms > 0 && (now_ms - dev->last_poll_ms >= dev->poll_rate_ms)) {
        do_poll = true;
    }

    bool success = false;
    if (do_poll) {
        dev->last_poll_ms = now_ms;
        if (g_le_hal && g_le_hal->spi_transfer) {
            success = g_le_hal->spi_transfer(dev->cs_pin, dev->poll_tx_data, dev->rx_buf, dev->poll_len);
        }

        if (success) {
            dev->poll_count++;
            dev->last_success = true;

            if (dev->data_dest_addr != LE_ADDR_UNUSED) {
                if (LE_ADDR_IS_FLOAT(dev->data_dest_addr)) {
                    float val = 0.0f;
                    if (dev->poll_len >= 4) {
                        memcpy(&val, dev->rx_buf, 4);
                    } else if (dev->poll_len >= 2) {
                        int16_t raw16 = (int16_t)(((uint16_t)dev->rx_buf[0] << 8) | dev->rx_buf[1]);
                        val = (float)raw16;
                    } else if (dev->poll_len == 1) {
                        val = (float)dev->rx_buf[0];
                    }
                    le_process_image_set_float(img, dev->data_dest_addr, val);
                } else {
                    bool b = (dev->rx_buf[0] != 0);
                    le_process_image_set_bool(img, dev->data_dest_addr, b);
                }
            }
        } else {
            dev->last_success = false;
        }
    }

    if (inst->out != LE_ADDR_UNUSED) {
        le_process_image_set_bool(img, inst->out, do_poll ? success : dev->last_success);
    }
    return LE_OK;
}
#endif /* LE_ENABLE_SERIAL_BUS */

#if LE_ENABLE_PROTECTION
/** @brief A phasor of size 1 at @p times the angle of @p c. A harmonic turns that much faster than the reference. */
static inline le_complex_t le_c_turned(le_complex_t c, uint16_t times)
{
    const float size = le_c_mag(c);
    if (!(size > 1e-6f)) return le_c_make(0.0f, 0.0f);
    const le_complex_t one = le_c_scale(c, 1.0f / size);
    le_complex_t out = one;
    for (uint16_t k = 1; k < times; k++) out = le_c_mul(out, one);
    return out;
}

static inline le_status_t le_eval_relay_phasor_1p(const le_block_desc_t* desc, const uint16_t* args,
                                                  le_process_image_t* img, float scan_srate)
{
    if (desc->in_count < 2 || desc->out_count < 1) return LE_ERR_OUT_OF_BOUNDS;
    uint16_t p_idx = desc->reserved;
    le_phasor_state_t* p = (le_phasor_state_t*)le_process_image_kind_state(img, LE_BLK_PHASOR, p_idx);
    if (!p) p = (le_phasor_state_t*)le_process_image_kind_state(img, LE_BLK_PHASOR, 0);
    if (!p) return LE_ERR_OUT_OF_BOUNDS;

    float sample = le_pi_get_float_fast(img, args[0]);
    le_complex_t sync = le_pi_get_complex_fast(img, args[1]);
    float freq_hz = 60.0f;
    uint16_t out_addr = args[2];
    if (desc->in_count >= 3) {
        freq_hz = le_pi_get_float_fast(img, args[2]);
        out_addr = args[3];
    }

    float sample_rate = scan_srate;
    if (freq_hz <= 0.0f) freq_hz = 60.0f;
    if (freq_hz > sample_rate / 2.0f) freq_hz = sample_rate / 2.0f;

    float samples_per_cycle = sample_rate / freq_hz;
    if (samples_per_cycle < 4.0f) samples_per_cycle = 4.0f;
    if (samples_per_cycle > (float)LE_MAX_RAW_SAMPLES) samples_per_cycle = (float)LE_MAX_RAW_SAMPLES;

    uint16_t N = (uint16_t)(samples_per_cycle + 0.5f);
    if (N < 4) N = 4;
    if (N > LE_MAX_RAW_SAMPLES) N = LE_MAX_RAW_SAMPLES;
    p->samples_per_cycle = (uint8_t)N;

    if (p->raw_write_idx >= N) p->raw_write_idx = 0;
    p->raw_samples[p->raw_write_idx] = sample;
    p->raw_write_idx++;
    if (p->raw_write_idx >= N) p->raw_write_idx = 0;

    float sum_cos = 0.0f, sum_sin = 0.0f;
    const uint16_t harmonic = (p->harmonic > 1) ? p->harmonic : 1;
    float angle_step = 2.0f * (float)M_PI * (float)harmonic / (float)N;
    float sin_step, cos_step;
    le_sincos(angle_step, &sin_step, &cos_step);
    float c = 1.0f, s = 0.0f;

    uint16_t s_idx = p->raw_write_idx;
    for (uint16_t k = 0; k < N; k++) {
        float s_val = p->raw_samples[s_idx];
        sum_cos += s_val * c;
        sum_sin -= s_val * s;
        s_idx++;
        if (s_idx >= N) s_idx = 0;
        float c_next = c * cos_step - s * sin_step;
        float s_next = s * cos_step + c * sin_step;
        c = c_next;
        s = s_next;
    }

    const float scale = (2u * harmonic < N) ? 2.0f / (float)N : 0.0f; /* too few samples for this harmonic */
    le_complex_t ph = le_c_make(scale * sum_cos, scale * sum_sin);

    le_complex_t out;
    float mag, ang;
    if (p->self_sync) {
        mag = le_c_mag(ph);
        ang = 0.0f;
        out = le_c_make(mag, 0.0f);
    } else {
        if (harmonic > 1) sync = le_c_turned(sync, harmonic);
        float sync_sq = sync.r * sync.r + sync.i * sync.i;
        if (sync_sq > 1e-12f) {
            float inv = 1.0f / le_fast_sqrt(sync_sq); /* only the angle of sync counts, not its size */
            float out_r = (ph.r * sync.r + ph.i * sync.i) * inv;
            float out_i = (ph.i * sync.r - ph.r * sync.i) * inv;
            out = le_c_make(out_r, out_i);
            mag = le_fast_cmplx_mag(out_r, out_i);
            ang = le_fast_atan2(out_i, out_r);
        } else {
            out = ph;
            mag = le_c_mag(ph);
            ang = le_c_ang(ph);
        }
    }

    p->magnitude = mag;
    p->angle_rad = ang;
    p->phasor = out;
    le_pi_set_complex_fast(img, out_addr, out);
    return LE_OK;
}

static inline le_status_t le_eval_relay_phasor_3p(const le_block_desc_t* desc, const uint16_t* args,
                                                  le_process_image_t* img, float scan_srate)
{
    if (desc->in_count < 5 || desc->out_count < 3) return LE_ERR_OUT_OF_BOUNDS;
    uint16_t p_idx = desc->reserved;
    le_phasor3_state_t* p = (le_phasor3_state_t*)le_process_image_kind_state(img, LE_BLK_PHASOR3, p_idx);
    if (!p) p = (le_phasor3_state_t*)le_process_image_kind_state(img, LE_BLK_PHASOR3, 0);
    if (!p) return LE_ERR_OUT_OF_BOUNDS;

    le_complex_t sync = le_pi_get_complex_fast(img, args[3]);
    float freq_hz = le_pi_get_float_fast(img, args[4]);

    float sample_rate = scan_srate;
    if (freq_hz <= 0.0f) freq_hz = 60.0f;
    if (freq_hz > sample_rate / 2.0f) freq_hz = sample_rate / 2.0f;

    float samples_per_cycle = sample_rate / freq_hz;
    if (samples_per_cycle < 4.0f) samples_per_cycle = 4.0f;
    if (samples_per_cycle > (float)LE_MAX_RAW_SAMPLES) samples_per_cycle = (float)LE_MAX_RAW_SAMPLES;

    uint16_t N = (uint16_t)(samples_per_cycle + 0.5f);
    if (N < 4) N = 4;
    if (N > LE_MAX_RAW_SAMPLES) N = LE_MAX_RAW_SAMPLES;
    p->samples_per_cycle = (uint8_t)N;

    float sample_a = le_pi_get_float_fast(img, args[0]);
    float sample_b = le_pi_get_float_fast(img, args[1]);
    float sample_c = le_pi_get_float_fast(img, args[2]);

    if (p->raw_write_idx_a >= N) p->raw_write_idx_a = 0;
    p->raw_samples_a[p->raw_write_idx_a] = sample_a;
    p->raw_write_idx_a++;
    if (p->raw_write_idx_a >= N) p->raw_write_idx_a = 0;

    if (p->raw_write_idx_b >= N) p->raw_write_idx_b = 0;
    p->raw_samples_b[p->raw_write_idx_b] = sample_b;
    p->raw_write_idx_b++;
    if (p->raw_write_idx_b >= N) p->raw_write_idx_b = 0;

    if (p->raw_write_idx_c >= N) p->raw_write_idx_c = 0;
    p->raw_samples_c[p->raw_write_idx_c] = sample_c;
    p->raw_write_idx_c++;
    if (p->raw_write_idx_c >= N) p->raw_write_idx_c = 0;

    const uint16_t harmonic = (p->harmonic > 1) ? p->harmonic : 1;
    float angle_step = 2.0f * (float)M_PI * (float)harmonic / (float)N;
    float sin_step, cos_step;
    le_sincos(angle_step, &sin_step, &cos_step);

    float sum_cos_a = 0.0f, sum_sin_a = 0.0f;
    float sum_cos_b = 0.0f, sum_sin_b = 0.0f;
    float sum_cos_c = 0.0f, sum_sin_c = 0.0f;
    float c = 1.0f, s = 0.0f;

    uint16_t idx_a = p->raw_write_idx_a;
    uint16_t idx_b = p->raw_write_idx_b;
    uint16_t idx_c = p->raw_write_idx_c;

    for (uint16_t k = 0; k < N; k++) {
        float sa = p->raw_samples_a[idx_a];
        float sb = p->raw_samples_b[idx_b];
        float sc = p->raw_samples_c[idx_c];

        sum_cos_a += sa * c; sum_sin_a -= sa * s;
        sum_cos_b += sb * c; sum_sin_b -= sb * s;
        sum_cos_c += sc * c; sum_sin_c -= sc * s;

        idx_a++; if (idx_a >= N) idx_a = 0;
        idx_b++; if (idx_b >= N) idx_b = 0;
        idx_c++; if (idx_c >= N) idx_c = 0;

        float c_next = c * cos_step - s * sin_step;
        float s_next = s * cos_step + c * sin_step;
        c = c_next;
        s = s_next;
    }

    const float scale = (2u * harmonic < N) ? 2.0f / (float)N : 0.0f; /* too few samples for this harmonic */
    le_complex_t ph_a = le_c_make(scale * sum_cos_a, scale * sum_sin_a);
    le_complex_t ph_b = le_c_make(scale * sum_cos_b, scale * sum_sin_b);
    le_complex_t ph_c = le_c_make(scale * sum_cos_c, scale * sum_sin_c);

    le_complex_t out_a, out_b, out_c;
    float mag_a, mag_b, mag_c;
    float ang_a, ang_b, ang_c;

    if (p->self_sync) {
        mag_a = le_c_mag(ph_a); ang_a = 0.0f; out_a = le_c_make(mag_a, 0.0f);
        mag_b = le_c_mag(ph_b); ang_b = 0.0f; out_b = le_c_make(mag_b, 0.0f);
        mag_c = le_c_mag(ph_c); ang_c = 0.0f; out_c = le_c_make(mag_c, 0.0f);
    } else {
        if (harmonic > 1) sync = le_c_turned(sync, harmonic);
        float sync_sq = sync.r * sync.r + sync.i * sync.i;
        if (sync_sq > 1e-12f) {
            float inv = 1.0f / le_fast_sqrt(sync_sq); /* only the angle of sync counts, not its size */
            float out_ar = (ph_a.r * sync.r + ph_a.i * sync.i) * inv;
            float out_ai = (ph_a.i * sync.r - ph_a.r * sync.i) * inv;
            out_a = le_c_make(out_ar, out_ai);
            mag_a = le_fast_cmplx_mag(out_ar, out_ai);
            ang_a = le_fast_atan2(out_ai, out_ar);

            float out_br = (ph_b.r * sync.r + ph_b.i * sync.i) * inv;
            float out_bi = (ph_b.i * sync.r - ph_b.r * sync.i) * inv;
            out_b = le_c_make(out_br, out_bi);
            mag_b = le_fast_cmplx_mag(out_br, out_bi);
            ang_b = le_fast_atan2(out_bi, out_br);

            float out_cr = (ph_c.r * sync.r + ph_c.i * sync.i) * inv;
            float out_ci = (ph_c.i * sync.r - ph_c.r * sync.i) * inv;
            out_c = le_c_make(out_cr, out_ci);
            mag_c = le_fast_cmplx_mag(out_cr, out_ci);
            ang_c = le_fast_atan2(out_ci, out_cr);
        } else {
            out_a = ph_a; mag_a = le_c_mag(ph_a); ang_a = le_c_ang(ph_a);
            out_b = ph_b; mag_b = le_c_mag(ph_b); ang_b = le_c_ang(ph_b);
            out_c = ph_c; mag_c = le_c_mag(ph_c); ang_c = le_c_ang(ph_c);
        }
    }

    p->magnitude_a = mag_a; p->angle_rad_a = ang_a; p->phasor_a = out_a;
    p->magnitude_b = mag_b; p->angle_rad_b = ang_b; p->phasor_b = out_b;
    p->magnitude_c = mag_c; p->angle_rad_c = ang_c; p->phasor_c = out_c;

    le_pi_set_complex_fast(img, args[5], out_a);
    le_pi_set_complex_fast(img, args[6], out_b);
    le_pi_set_complex_fast(img, args[7], out_c);
    return LE_OK;
}

static inline le_status_t le_eval_relay_freq_est(const le_block_desc_t* desc, const uint16_t* args,
                                                 le_process_image_t* img, float scan_srate)
{
    if (desc->in_count < 1 || desc->out_count < 2) return LE_ERR_OUT_OF_BOUNDS;
    uint16_t f_idx = desc->reserved;
    le_freq_est_state_t* p = (le_freq_est_state_t*)le_process_image_kind_state(img, LE_BLK_FREQ_EST, f_idx);
    if (!p) p = (le_freq_est_state_t*)le_process_image_kind_state(img, LE_BLK_FREQ_EST, 0);
    if (!p) return LE_ERR_OUT_OF_BOUNDS;

    float sample = le_pi_get_float_fast(img, args[0]);
    float fs = scan_srate;

    int8_t cur = p->armed_state;
    bool fresh_cross = false;
    if (sample <= -p->hysteresis) {
        cur = -1;
    } else if (sample >= p->hysteresis && p->armed_state == -1) {
        cur = 1;
        fresh_cross = true;
    }

    p->samples_since_cross++;

    bool measured = false;
    if (fresh_cross) {
        float frac = 0.5f;
        float denom = sample - p->prev_sample;
        if (denom > 1e-12f) {
            frac = (0.0f - p->prev_sample) / denom;
            if (frac < 0.0f) frac = 0.0f;
            if (frac > 1.0f) frac = 1.0f;
        }
        if (p->initialized) {
            float n_period = (float)p->samples_since_cross + frac - p->prev_cross_frac;
            if (n_period > 1.0f) {
                float f_raw = fs / n_period;
                float prev_out = p->tracked_freq_hz;
                float f_out = (p->filter_alpha > 0.0f)
                    ? (prev_out + p->filter_alpha * (f_raw - prev_out))
                    : f_raw;
                if (f_raw >= p->min_freq_hz && f_raw <= p->max_freq_hz) {
                    p->tracked_freq_hz = f_out;
                    p->valid = true;
                } else {
                    p->tracked_freq_hz = f_out;
                    p->valid = false;
                }
                measured = true;
            }
        }
        p->prev_cross_frac = frac;
        p->samples_since_cross = 0;
        p->initialized = true;
    }
    p->armed_state = cur;
    p->prev_sample = sample;

    float n_timeout = 1.25f * (fs / p->min_freq_hz);
    if (!measured && p->samples_since_cross > (uint32_t)n_timeout) {
        p->tracked_freq_hz = p->nominal_freq_hz;
        p->valid = false;
    }

    le_pi_set_float_fast(img, args[1], p->tracked_freq_hz);
    le_pi_set_bool_fast(img, args[2], p->valid);
    return LE_OK;
}

static inline le_status_t le_eval_relay_phase_comp(const le_block_desc_t* desc, const uint16_t* args,
                                                   le_process_image_t* img)
{
    if (desc->in_count < 3 || desc->out_count < 3) return LE_ERR_OUT_OF_BOUNDS;
    uint16_t c_idx = desc->reserved;
    le_comp33_state_t* c33 = (le_comp33_state_t*)le_process_image_kind_state(img, LE_BLK_PHASE_COMP, c_idx);
    if (!c33) c33 = (le_comp33_state_t*)le_process_image_kind_state(img, LE_BLK_PHASE_COMP, 0);
    if (!c33) return LE_ERR_OUT_OF_BOUNDS;
    int k = (int)c33->comp;
    if (k < 1) k = 1;
    if (k > 12) k = 12;
    float s = (k & 1) ? (1.0f / sqrtf(3.0f)) : (1.0f / 3.0f);

    le_complex_t ia = le_pi_get_complex_fast(img, args[0]);
    le_complex_t ib = le_pi_get_complex_fast(img, args[1]);
    le_complex_t ic = le_pi_get_complex_fast(img, args[2]);

    int8_t m[3][3];
    switch (k) {
        case 1:  m[0][0]=1;m[0][1]=-1;m[0][2]=0;  m[1][0]=0;m[1][1]=1;m[1][2]=-1; m[2][0]=-1;m[2][1]=0;m[2][2]=1; break;
        case 2:  m[0][0]=1;m[0][1]=-2;m[0][2]=1;  m[1][0]=1;m[1][1]=1;m[1][2]=-2; m[2][0]=-2;m[2][1]=1;m[2][2]=1; break;
        case 3:  m[0][0]=0;m[0][1]=-1;m[0][2]=1;  m[1][0]=1;m[1][1]=0;m[1][2]=-1; m[2][0]=-1;m[2][1]=1;m[2][2]=0; break;
        case 4:  m[0][0]=-1;m[0][1]=-1;m[0][2]=2;  m[1][0]=2;m[1][1]=-1;m[1][2]=-1; m[2][0]=-1;m[2][1]=2;m[2][2]=-1; break;
        case 5:  m[0][0]=-1;m[0][1]=0;m[0][2]=1;  m[1][0]=1;m[1][1]=-1;m[1][2]=0; m[2][0]=0;m[2][1]=1;m[2][2]=-1; break;
        case 6:  m[0][0]=-2;m[0][1]=1;m[0][2]=1;  m[1][0]=1;m[1][1]=-2;m[1][2]=1; m[2][0]=1;m[2][1]=1;m[2][2]=-2; break;
        case 7:  m[0][0]=-1;m[0][1]=1;m[0][2]=0;  m[1][0]=0;m[1][1]=-1;m[1][2]=1; m[2][0]=1;m[2][1]=0;m[2][2]=-1; break;
        case 8:  m[0][0]=-1;m[0][1]=2;m[0][2]=-1;  m[1][0]=-1;m[1][1]=-1;m[1][2]=2; m[2][0]=2;m[2][1]=-1;m[2][2]=-1; break;
        case 9:  m[0][0]=0;m[0][1]=1;m[0][2]=-1;  m[1][0]=-1;m[1][1]=0;m[1][2]=1; m[2][0]=1;m[2][1]=-1;m[2][2]=0; break;
        case 10: m[0][0]=1;m[0][1]=1;m[0][2]=-2;  m[1][0]=-2;m[1][1]=1;m[1][2]=1; m[2][0]=1;m[2][1]=-2;m[2][2]=1; break;
        case 11: m[0][0]=1;m[0][1]=0;m[0][2]=-1;  m[1][0]=-1;m[1][1]=1;m[1][2]=0; m[2][0]=0;m[2][1]=-1;m[2][2]=1; break;
        default: m[0][0]=2;m[0][1]=-1;m[0][2]=-1;  m[1][0]=-1;m[1][1]=2;m[1][2]=-1; m[2][0]=-1;m[2][1]=-1;m[2][2]=2; break; /* k=12 */
    }

    le_complex_t oa = le_c_scale(le_c_add(le_c_add(le_c_scale(ia, (float)m[0][0]), le_c_scale(ib, (float)m[0][1])), le_c_scale(ic, (float)m[0][2])), s);
    le_complex_t ob = le_c_scale(le_c_add(le_c_add(le_c_scale(ia, (float)m[1][0]), le_c_scale(ib, (float)m[1][1])), le_c_scale(ic, (float)m[1][2])), s);
    le_complex_t oc = le_c_scale(le_c_add(le_c_add(le_c_scale(ia, (float)m[2][0]), le_c_scale(ib, (float)m[2][1])), le_c_scale(ic, (float)m[2][2])), s);
    le_pi_set_complex_fast(img, args[3], oa);
    le_pi_set_complex_fast(img, args[4], ob);
    le_pi_set_complex_fast(img, args[5], oc);
    return LE_OK;
}

static inline le_status_t le_eval_relay_diff_87(const le_block_desc_t* desc, const uint16_t* args,
                                                le_process_image_t* img)
{
    if (desc->in_count < 2 || desc->out_count < 1) return LE_ERR_OUT_OF_BOUNDS;
    int cin = desc->in_count;
    uint16_t d_idx = desc->reserved;
    le_diff87_state_t* d87 = (le_diff87_state_t*)le_process_image_kind_state(img, LE_BLK_DIFF_87, d_idx);
    if (!d87) d87 = (le_diff87_state_t*)le_process_image_kind_state(img, LE_BLK_DIFF_87, 0);
    if (!d87) return LE_ERR_OUT_OF_BOUNDS;
    le_complex_t op_sum = le_c_make(0.0f, 0.0f);
    float rt_sum = 0.0f;
    for (int k = 0; k < cin; k++) {
        le_complex_t c = le_pi_get_complex_fast(img, args[k]);
        op_sum = le_c_add(op_sum, c);
        rt_sum += le_c_mag(c);
    }
    float i_op = le_c_mag(op_sum);
    float i_rt = rt_sum;
    d87->operate = i_op;
    d87->restraint = i_rt;

    float o87p = (d87->o87p > 0.0f) ? d87->o87p : 0.3f;
    float slp1 = (d87->slp1 > 0.0f) ? d87->slp1 : 0.25f;
    float irs1 = d87->irs1;
    float slp2 = (d87->slp2 > 0.0f) ? d87->slp2 : 0.60f;
    float trip_threshold = o87p;
    if (i_rt <= irs1) trip_threshold += slp1 * i_rt;
    else trip_threshold += slp1 * irs1 + slp2 * (i_rt - irs1);

    d87->tripped = (i_op > trip_threshold);
    le_pi_set_bool_fast(img, args[cin], d87->tripped);
    return LE_OK;
}

/** @brief Differential protection with harmonics, an unrestrained trip, and measured values. */
static inline le_status_t le_eval_relay_diff_87_harmonic(const le_block_desc_t* desc, const uint16_t* args, le_process_image_t* img)
{
    if (desc->in_count < 7 || desc->out_count < 6) return LE_ERR_OUT_OF_BOUNDS;
    le_diff87h_state_t* s = (le_diff87h_state_t*)le_process_image_kind_state(img, LE_BLK_DIFF_87H, desc->reserved);
    if (!s) return LE_ERR_OUT_OF_BOUNDS;
    const int currents = desc->in_count - 5;
    const uint16_t* more = args + currents;
    const uint16_t* out = args + desc->in_count;

    le_complex_t sum = le_c_make(0.0f, 0.0f);
    float sizes = 0.0f, largest = 0.0f;
    for (int k = 0; k < currents; k++) {
        const le_complex_t c = le_pi_get_complex_fast(img, args[k]);
        const float size = le_c_mag(c);
        sum = le_c_add(sum, c);
        sizes += size;
        if (size > largest) largest = size;
    }
    const float operate = le_c_mag(sum);
    const float restraint = (s->restraint_mode == LE_RESTRAINT_HALF) ? 0.5f * sizes
                          : (s->restraint_mode == LE_RESTRAINT_AVERAGE) ? sizes / (float)currents
                          : (s->restraint_mode == LE_RESTRAINT_LARGEST) ? largest : sizes;

    float limit = (restraint <= s->irs1) ? s->slp1 * restraint : s->slp1 * s->irs1 + s->slp2 * (restraint - s->irs1);
    if (!s->from_zero) limit += s->o87p;

    const float second = (s->ratio_2 > 0.0f) ? le_c_mag(le_pi_get_complex_fast(img, more[0])) / s->ratio_2 : 0.0f;
    const float fourth = (s->ratio_4 > 0.0f) ? le_c_mag(le_pi_get_complex_fast(img, more[1])) / s->ratio_4 : 0.0f;
    const float fifth  = (s->ratio_5 > 0.0f) ? le_c_mag(le_pi_get_complex_fast(img, more[2])) / s->ratio_5 : 0.0f;
    bool blocked = fifth > operate;
    if (s->harmonic_restraint) limit += second + fourth;
    else blocked = blocked || second > operate || fourth > operate;
    blocked = blocked && operate > s->o87p; /* the parts of a tiny current mean nothing */

    const bool enable = le_pi_get_bool_fast(img, more[3]);
    const bool block = le_pi_get_bool_fast(img, more[4]);
    const bool restrained = enable && !block && !blocked && operate > limit && operate > s->o87p;
    const bool unrestrained = enable && s->u87p > 0.0f && operate > s->u87p;

    s->operate = operate;
    s->restraint = restraint;
    s->tripped = restrained || unrestrained;
    le_pi_set_bool_fast(img, out[0], s->tripped);
    le_pi_set_bool_fast(img, out[1], restrained);
    le_pi_set_bool_fast(img, out[2], unrestrained);
    le_pi_set_bool_fast(img, out[3], blocked);
    le_pi_set_float_fast(img, out[4], operate);
    le_pi_set_float_fast(img, out[5], restraint);
    return LE_OK;
}

static inline le_status_t le_eval_relay_dist_21(const le_block_desc_t* desc, const uint16_t* args,
                                                le_process_image_t* img, uint32_t now_ms)
{
    if (desc->in_count < 3 || desc->out_count < 1) return LE_ERR_OUT_OF_BOUNDS;
    uint16_t d_idx = desc->reserved;
    le_dist21_state_t* dist = (le_dist21_state_t*)le_process_image_kind_state(img, LE_BLK_21, d_idx);
    if (!dist) dist = (le_dist21_state_t*)le_process_image_kind_state(img, LE_BLK_21, 0);
    if (!dist) return LE_ERR_OUT_OF_BOUNDS;

    le_complex_t v = le_pi_get_complex_fast(img, args[0]);
    le_complex_t i = le_pi_get_complex_fast(img, args[1]);
    bool offset_on = le_pi_get_bool_fast(img, args[2]);

    float v_mag = le_c_mag(v);
    bool faulted = (dist->prefault_v_threshold > 0.0f) && (v_mag < dist->prefault_v_threshold);
    if (!faulted) {
        dist->prefault_v = v;
        dist->prefault_armed = false;
        dist->prefault_arm_ms = 0;
    } else if (!dist->prefault_armed) {
        dist->prefault_armed = true;
        dist->prefault_arm_ms = now_ms;
    }

    le_complex_t v_use = v;
    if (dist->prefault_armed) {
        if (now_ms - dist->prefault_arm_ms < dist->prefault_duration_ms) {
            v_use = dist->prefault_v;
        } else {
            dist->prefault_armed = false;
            v_use = v;
        }
    }

    float i_mag = le_c_mag(i);
    if (i_mag < 0.05f) {
        le_pi_set_bool_fast(img, args[3], false);
        return LE_OK;
    }

    le_complex_t z = le_c_div(v_use, i);
    dist->r_meas = z.r;
    dist->x_meas = z.i;

    if (!dist->geom_cached) {
        float la = dist->line_angle_deg * (float)M_PI / 180.0f;
        float sla, cla;
        le_sincos(la, &sla, &cla);
        float radius = dist->reach_ohms * 0.5f;
        dist->radius_sq = radius * radius;
        dist->r_center_norm = radius * cla;
        dist->x_center_norm = radius * sla;

        if (dist->offset_mag > 0.0f) {
            float oa = dist->offset_angle_deg * (float)M_PI / 180.0f;
            float soa, coa;
            le_sincos(oa, &soa, &coa);
            float oc = dist->offset_mag * coa;
            float os = dist->offset_mag * soa;
            dist->r_center_off = dist->r_center_norm + oc;
            dist->x_center_off = dist->x_center_norm + os;
        } else {
            dist->r_center_off = dist->r_center_norm;
            dist->x_center_off = dist->x_center_norm;
        }
        dist->geom_cached = true;
    }

    float r_center = (offset_on && dist->offset_mag > 0.0f) ? dist->r_center_off : dist->r_center_norm;
    float x_center = (offset_on && dist->offset_mag > 0.0f) ? dist->x_center_off : dist->x_center_norm;
    float dr = dist->r_meas - r_center;
    float dx = dist->x_meas - x_center;
    dist->tripped = ((dr * dr + dx * dx) <= dist->radius_sq);
    le_pi_set_bool_fast(img, args[3], dist->tripped);
    return LE_OK;
}

/** @brief Remembers the positive-sequence voltage for DISTANCE_21. The memory follows the voltage with the
 *  time constant memory_s, and turns with it, so phasors that aren't aligned to a reference work too.
 *  Without voltage it keeps turning and fades. Returns true while it is large enough to polarize. */
static inline bool le_distance_memory(le_distance_state_t* s, le_complex_t v1, float dt)
{
    const float part = (s->memory_s > dt) ? dt / s->memory_s : 1.0f;
    const float size = le_c_mag(v1);
    if (size > 0.0f && size >= s->min_voltage) {
        if (s->learned == 0) {
            s->memory = v1;
            s->learned = 1;
        } else {
            const float both = size * le_c_mag(s->prev_v1);
            if (both > 1e-30f) {
                const le_complex_t moved = le_c_scale(le_c_mul(v1, le_c_make(s->prev_v1.r, -s->prev_v1.i)), 1.0f / both);
                /* Slowly, so that the jump at the start of a fault hardly counts */
                const float slow = (s->learned == 1) ? 1.0f : (dt < 0.5f ? dt * 2.0f : 1.0f);
                const le_complex_t step = le_c_add(le_c_scale(s->step, 1.0f - slow), le_c_scale(moved, slow));
                const float length = le_c_mag(step);
                s->step = (length > 1e-6f) ? le_c_scale(step, 1.0f / length) : moved;
                s->learned = 2;
            }
            const le_complex_t kept = (s->learned == 2) ? le_c_mul(s->memory, s->step) : s->memory;
            s->memory = le_c_add(le_c_scale(kept, 1.0f - part), le_c_scale(v1, part));
        }
        s->prev_v1 = v1;
    } else if (s->learned) {
        const le_complex_t kept = (s->learned == 2) ? le_c_mul(s->memory, s->step) : s->memory;
        s->memory = le_c_scale(kept, 1.0f - part);
    }
    return s->learned != 0 && le_c_mag(s->memory) > 0.0f && le_c_mag(s->memory) >= s->min_voltage;
}

/** @brief One loop of DISTANCE_21: true if the fault is inside the zone.
 *  @param v   loop voltage
 *  @param i   loop current, with the zero-sequence compensation for a ground loop
 *  @param vp  polarizing voltage, from the memory
 *  @param ip  current that sets the slope of the reactance line */
static inline bool le_distance_loop(const le_distance_state_t* s, uint8_t shape, float reach, float resistance,
                                    le_complex_t v, le_complex_t i, le_complex_t vp, le_complex_t ip)
{
    const le_complex_t iz = le_c_mul(i, s->line);          /* the voltage of one ohm of line */
    const float toward = iz.r * vp.r + iz.i * vp.i;          /* Re(iz vp*): in the direction of the zone */
    if (!(toward > 0.0f)) return false;
    if (shape & LE_DIST_MHO) {
        /* Inside the circle: Re((reach iz - v) vp*) >= 0. The memory widens it toward the source. */
        if (v.r * vp.r + v.i * vp.i <= reach * toward) return true;
    }
    if (shape & LE_DIST_QUAD) {
        if (s->reverse) ip = le_c_make(-ip.r, -ip.i);       /* it turns with the current, as line does */
        const float below = iz.i * ip.r - iz.r * ip.i;       /* Im(iz ip*) */
        const float measured = v.i * ip.r - v.r * ip.i;      /* Im(v ip*) */
        if (below > 0.0f && measured <= reach * below) {
            /* Fault resistance: how far v / i lies beside the line through the origin */
            const le_complex_t z = le_c_div(v, i);
            const float beside = z.i * s->line.r - z.r * s->line.i;
            if (beside <= resistance * s->sin_line && -beside <= resistance * s->sin_line) return true;
        }
    }
    return false;
}

/** @brief One zone of distance protection over the six loops (block function LE_FUNC_DISTANCE_21). */
static inline le_status_t le_eval_relay_distance_21(const le_block_desc_t* desc, const uint16_t* args,
                                                    le_process_image_t* img, float dt)
{
    if (desc->in_count < 10 || desc->out_count < 10) return LE_ERR_OUT_OF_BOUNDS;
    le_distance_state_t* s = (le_distance_state_t*)le_process_image_kind_state(img, LE_BLK_DISTANCE, desc->reserved);
    if (!s) return LE_ERR_OUT_OF_BOUNDS;
    const le_complex_t v[3] = {le_pi_get_complex_fast(img, args[0]), le_pi_get_complex_fast(img, args[1]), le_pi_get_complex_fast(img, args[2])};
    const le_complex_t i[3] = {le_pi_get_complex_fast(img, args[3]), le_pi_get_complex_fast(img, args[4]), le_pi_get_complex_fast(img, args[5])};
    const bool enable = le_pi_get_bool_fast(img, args[6]);
    const bool block = le_pi_get_bool_fast(img, args[7]);
    const bool phase_permit = le_pi_get_bool_fast(img, args[8]);
    const bool ground_permit = le_pi_get_bool_fast(img, args[9]);
    const uint16_t* out = args + desc->in_count;

    const le_complex_t a = le_c_make(-0.5f, 0.86602540f);   /* 1 at 120 degrees */
    const le_complex_t a2 = le_c_make(-0.5f, -0.86602540f); /* 1 at 240 degrees */
    const le_complex_t v1 = le_c_scale(le_c_add(v[0], le_c_add(le_c_mul(a, v[1]), le_c_mul(a2, v[2]))), 1.0f / 3.0f);
    const bool polarized = le_distance_memory(s, v1, dt);

    uint8_t loops = 0;
    if (enable && !block && polarized) {
        const le_complex_t m = s->memory;
        /* The positive-sequence memory of each phase: A, B = a^2 A, C = a A */
        const le_complex_t mp[3] = {m, le_c_mul(a2, m), le_c_mul(a, m)};
        if (s->shape_ground && s->reach_ground > 0.0f && ground_permit) {
            const le_complex_t residual = le_c_add(i[0], le_c_add(i[1], i[2]));
            if (le_c_mag(residual) >= s->min_current_ground) {
                const le_complex_t kr = le_c_mul(s->k0, residual);
                const le_complex_t i2 = le_c_scale(le_c_add(i[0], le_c_add(le_c_mul(a2, i[1]), le_c_mul(a, i[2]))), 1.0f / 3.0f);
                const le_complex_t i2p[3] = {i2, le_c_mul(a, i2), le_c_mul(a2, i2)};
                for (int k = 0; k < 3; k++) {
                    if (le_c_mag(i[k]) < s->min_current_ground) continue;
                    const le_complex_t ip = le_c_mul(s->zero_sequence_pol ? residual : i2p[k], s->tilt);
                    if (le_distance_loop(s, s->shape_ground, s->reach_ground, s->resistance_ground, v[k], le_c_add(i[k], kr), mp[k], ip))
                        loops |= (uint8_t)(1u << k);
                }
            }
        }
        if (s->shape_phase && s->reach_phase > 0.0f && phase_permit) {
            for (int k = 0; k < 3; k++) {             /* AB, BC, CA */
                const int n = (k + 1) % 3;
                const le_complex_t il = le_c_sub(i[k], i[n]);
                if (le_c_mag(il) < s->min_current_phase) continue;
                if (le_distance_loop(s, s->shape_phase, s->reach_phase, s->resistance_phase,
                                     le_c_sub(v[k], v[n]), il, le_c_sub(mp[k], mp[n]), il))
                    loops |= (uint8_t)(1u << (3 + k));
            }
        }
    }
    s->loops = loops;
    const bool phase = (loops & 0x38u) != 0, ground = (loops & 0x07u) != 0;
    le_pi_set_bool_fast(img, out[0], phase || ground);
    le_pi_set_bool_fast(img, out[1], phase);
    le_pi_set_bool_fast(img, out[2], ground);
    for (int k = 0; k < 6; k++) le_pi_set_bool_fast(img, out[3 + k], (loops >> k) & 1u);
    le_pi_set_bool_fast(img, out[9], polarized);
    return LE_OK;
}

/** @brief Which phases a fault involves (block function LE_FUNC_FAULT_TYPE). */
static inline le_status_t le_eval_relay_fault_type(const le_block_desc_t* desc, const uint16_t* args, le_process_image_t* img)
{
    if (desc->in_count < 4 || desc->out_count < 12) return LE_ERR_OUT_OF_BOUNDS;
    le_fault_type_state_t* s = (le_fault_type_state_t*)le_process_image_kind_state(img, LE_BLK_FAULT_TYPE, desc->reserved);
    if (!s) return LE_ERR_OUT_OF_BOUNDS;
    const le_complex_t i[3] = {le_pi_get_complex_fast(img, args[0]), le_pi_get_complex_fast(img, args[1]), le_pi_get_complex_fast(img, args[2])};
    const bool enable = le_pi_get_bool_fast(img, args[3]);
    const uint16_t* out = args + desc->in_count;

    /* Loops: bits 0-2 AG BG CG, bits 3-5 AB BC CA. Phases: bits 0-2 A B C. */
    uint8_t type = LE_FAULT_NONE, loops = 0x3Fu, phases = 0;
    bool ground = false;
    if (enable) {
        const le_complex_t a = le_c_make(-0.5f, 0.86602540f), a2 = le_c_make(-0.5f, -0.86602540f);
        const le_complex_t i0 = le_c_scale(le_c_add(i[0], le_c_add(i[1], i[2])), 1.0f / 3.0f);
        const le_complex_t i1 = le_c_scale(le_c_add(i[0], le_c_add(le_c_mul(a, i[1]), le_c_mul(a2, i[2]))), 1.0f / 3.0f);
        const le_complex_t i2 = le_c_scale(le_c_add(i[0], le_c_add(le_c_mul(a2, i[1]), le_c_mul(a, i[2]))), 1.0f / 3.0f);
        const float m0 = le_c_mag(i0), m1 = le_c_mag(i1), m2 = le_c_mag(i2);
        ground = 3.0f * m0 >= s->min_current && m0 >= s->a0 * m1 && m0 > 0.0f;
        const bool unbalanced = 3.0f * m2 >= s->min_current && m2 >= s->a2 * m1 && m2 > 0.0f;
        const float mag[3] = {le_c_mag(i[0]), le_c_mag(i[1]), le_c_mag(i[2])};
        if (ground && unbalanced) {
            /* I2 of phase A against I0: near 0 degrees for A, -120 for B, +120 for C */
            const le_complex_t d = le_c_mul(i2, le_c_make(i0.r, -i0.i));
            int k = 0;
            if (d.r < 0.5f * le_c_mag(d)) k = d.i < 0.0f ? 1 : 2;   /* outside +-60 degrees */
            const int n = (k + 1) % 3, p = (k + 2) % 3;
            if (mag[k] >= mag[n] && mag[k] >= mag[p]) {             /* one phase to ground */
                type = (uint8_t)(LE_FAULT_AG + k);
                loops = (uint8_t)(1u << k);
                phases = (uint8_t)(1u << k);
            } else {                                                 /* the two others to ground: BCG, CAG, ABG */
                static const uint8_t PAIR[3] = {LE_FAULT_BCG, LE_FAULT_CAG, LE_FAULT_ABG};
                type = PAIR[k];
                loops = (uint8_t)(1u << (3 + n));                    /* the loop BC for A, CA for B, AB for C */
                phases = (uint8_t)((1u << n) | (1u << p));
            }
        } else if (unbalanced) {
            /* Between two phases: the loop with the largest current */
            int best = 0;
            float most = -1.0f;
            for (int k = 0; k < 3; k++) {
                const float m = le_c_mag(le_c_sub(i[k], i[(k + 1) % 3]));
                if (m > most) { most = m; best = k; }
            }
            type = (uint8_t)(LE_FAULT_AB + best);
            loops = (uint8_t)(1u << (3 + best));
            phases = (uint8_t)((1u << best) | (1u << ((best + 1) % 3)));
        } else {
            /* Balanced: only the loops between phases. With a current above three_phase, a fault on all three */
            loops = 0x38u;
            const float largest = mag[0] > mag[1] ? (mag[0] > mag[2] ? mag[0] : mag[2]) : (mag[1] > mag[2] ? mag[1] : mag[2]);
            if (s->three_phase > 0.0f && largest >= s->three_phase) {
                type = LE_FAULT_ABC;
                phases = 0x07u;
            }
            ground = ground && type == LE_FAULT_ABC;
        }
    }
    s->type = type;
    le_pi_set_int_fast(img, out[0], type);
    for (int k = 0; k < 3; k++) le_pi_set_bool_fast(img, out[1 + k], (phases >> k) & 1u);
    le_pi_set_bool_fast(img, out[4], ground && type != LE_FAULT_NONE);
    le_pi_set_bool_fast(img, out[5], type >= LE_FAULT_AG && type <= LE_FAULT_CG);
    for (int k = 0; k < 6; k++) le_pi_set_bool_fast(img, out[6 + k], (loops >> k) & 1u);
    return LE_OK;
}

static inline le_status_t le_eval_relay_overcurrent_51(const le_block_desc_t* desc, const uint16_t* args,
                                                      le_process_image_t* img, float scan_dt)
{
    if (desc->in_count < 2 || desc->out_count < 1) return LE_ERR_OUT_OF_BOUNDS;
    uint16_t oc_idx = desc->reserved;
    le_overcurrent_state_t* oc = (le_overcurrent_state_t*)le_process_image_kind_state(img, LE_BLK_OVERCURRENT, oc_idx);
    if (!oc) oc = (le_overcurrent_state_t*)le_process_image_kind_state(img, LE_BLK_OVERCURRENT, 0);
    if (!oc) return LE_ERR_OUT_OF_BOUNDS;

    if (oc->pickup <= 0.0f) oc->pickup = 1.0f;

    if (oc->curve_type == LE_CURVE_DEFINITE) {
        /* Counts scans, because adding up a small part of a long time loses digits. Half a scan is
         * the largest error, and a time of 0 trips in the first scan. */
        const float period = (scan_dt > 0.0f) ? scan_dt : 0.01f;
        const bool above = le_pi_get_bool_fast(img, args[1]) && le_c_mag(le_pi_get_complex_fast(img, args[0])) > oc->pickup;
        if (!above) oc->accumulator = 0.0f;
        else if (oc->accumulator < 16777216.0f) oc->accumulator += 1.0f;
        oc->tripped = above && (oc->tripped || (oc->accumulator + 0.5f) * period >= oc->time_dial);
        le_pi_set_bool_fast(img, args[2], oc->tripped);
        if (desc->out_count > 1) le_pi_set_bool_fast(img, args[3], above);
        return LE_OK;
    }
    if (oc->time_dial <= 0.0f) oc->time_dial = 1.0f;

    if (oc->a_coeff == 0.0f && oc->b_coeff == 0.0f && oc->p_coeff == 0.0f) {
        float A = 13.5f, B = 0.0f, P = 1.0f;
        switch (oc->curve_type) {
            case LE_CURVE_IEC_NORMAL:      A = 0.14f;     B = 0.0f;    P = 0.02f; break;
            case LE_CURVE_IEC_VERY:        A = 13.5f;     B = 0.0f;    P = 1.0f;  break;
            case LE_CURVE_IEC_EXTREME:     A = 80.0f;     B = 0.0f;    P = 2.0f;  break;
            case LE_CURVE_IEEE_MODERATELY: A = 0.0515f;   B = 0.1140f; P = 0.02f; break;
            case LE_CURVE_IEEE_VERY:       A = 19.61f;    B = 0.491f;  P = 2.0f;  break;
            case LE_CURVE_IEEE_EXTREME:    A = 28.2f;     B = 0.1217f; P = 2.0f;  break;
            case LE_CURVE_IEEE_SHORT:      A = 0.00342f;  B = 0.00262f;P = 0.02f; break;
            case LE_CURVE_IEEE_LONG:       A = 26.13f;    B = 0.349f;  P = 2.0f;  break;
            default: break;
        }
        oc->a_coeff = A; oc->b_coeff = B; oc->p_coeff = P;
    }
    if (!(oc->a_coeff > 0.0f) || !(oc->p_coeff > 0.0f)) {
        oc->a_coeff = 13.5f; oc->b_coeff = 0.0f; oc->p_coeff = 1.0f;
    }

    le_complex_t i_c = le_pi_get_complex_fast(img, args[0]);
    bool enable = le_pi_get_bool_fast(img, args[1]);
    float M = le_c_mag(i_c) / oc->pickup;
    float time_dial = oc->time_dial;

    float dt = (scan_dt > 0.0f) ? scan_dt : 0.01f;

    if (enable && M > 1.0f) {
        float mp;
        if (oc->p_coeff == 1.0f) {
            mp = M;
        } else if (oc->p_coeff == 2.0f) {
            mp = M * M;
        } else {
            mp = powf(M, oc->p_coeff);
        }
        float denom = mp - 1.0f;
        if (denom < 1e-6f) denom = 1e-6f;
        float t_operate = time_dial * (oc->a_coeff / denom + oc->b_coeff);
        if (!(t_operate > 1e-6f)) t_operate = 1e-6f;
        oc->accumulator += dt / t_operate;
        if (oc->accumulator >= 1.0f) oc->accumulator = 1.0f;
    } else {
        float Mr = M;
        if (Mr < 0.0f) Mr = 0.0f;
        if (Mr >= 0.999f) Mr = 0.999f;
        float denom_r = 1.0f - Mr * Mr;
        if (denom_r < 1e-6f) denom_r = 1e-6f;
        float t_reset = time_dial * (4.6f / denom_r);
        if (!(t_reset > 1e-6f)) t_reset = 1e-6f;
        oc->accumulator -= dt / t_reset;
        if (oc->accumulator < 0.0f) oc->accumulator = 0.0f;
    }

    oc->tripped = (oc->accumulator >= 1.0f);
    le_pi_set_bool_fast(img, args[2], oc->tripped);
    if (desc->out_count > 1) le_pi_set_bool_fast(img, args[3], enable && M > 1.0f);
    return LE_OK;
}

/** @brief Remembers the voltage. The memory turns with it, so it also works with phasors that aren't
 *  aligned to a reference. Returns true if @p v is there, or the memory is still good. */
static inline bool le_directional_voltage(le_directional_state_t* s, le_complex_t* v, float dt)
{
    const float size = le_c_mag(*v);
    if (size > 0.0f && size >= s->min_voltage) {
        if (s->learned == 0 || s->gone_s > s->memory_s) {
            s->memory = *v;
            s->learned = 1;
        } else {
            const float both = size * le_c_mag(s->prev_v);
            if (s->gone_s <= 0.0f && both > 1e-30f) {
                const le_complex_t moved = le_c_scale(le_c_mul(*v, le_c_make(s->prev_v.r, -s->prev_v.i)), 1.0f / both);
                /* Slowly, so that the jump at the start of a fault hardly counts */
                const float part = (s->learned == 1) ? 1.0f : (dt < 0.5f ? dt * 2.0f : 1.0f);
                le_complex_t step = le_c_add(le_c_scale(s->step, 1.0f - part), le_c_scale(moved, part));
                const float length = le_c_mag(step);
                s->step = (length > 1e-6f) ? le_c_scale(step, 1.0f / length) : moved;
                s->learned = 2;
            }
            const float part = (dt < 0.05f) ? dt * 20.0f : 1.0f;
            const le_complex_t kept = (s->learned == 2) ? le_c_mul(s->memory, s->step) : s->memory;
            s->memory = le_c_add(le_c_scale(kept, 1.0f - part), le_c_scale(*v, part));
        }
        s->prev_v = *v;
        s->gone_s = 0.0f;
        return true;
    }
    if (s->learned == 0) return false;
    if (s->learned == 2) s->memory = le_c_mul(s->memory, s->step);
    if (s->gone_s <= s->memory_s) s->gone_s += dt;
    *v = s->memory;
    return s->gone_s <= s->memory_s;
}

/** @brief Direction of a fault, from a voltage and a current (block function LE_FUNC_DIRECTIONAL_67). */
static inline le_status_t le_eval_relay_directional_67(const le_block_desc_t* desc, const uint16_t* args,
                                                       le_process_image_t* img, float scan_dt)
{
    if (desc->in_count < 4 || desc->out_count < 3) return LE_ERR_OUT_OF_BOUNDS;
    le_directional_state_t* s = (le_directional_state_t*)le_process_image_kind_state(img, LE_BLK_DIRECTIONAL, desc->reserved);
    if (!s) return LE_ERR_OUT_OF_BOUNDS;

    le_complex_t v = le_pi_get_complex_fast(img, args[0]);
    const le_complex_t i = le_pi_get_complex_fast(img, args[1]);
    const float amps = le_c_mag(i);
    const le_complex_t turned = le_c_mul(i, s->turn);
    const float weakest = (s->min_current < s->min_current_reverse) ? s->min_current : s->min_current_reverse;
    const bool strong = amps > 1e-9f && amps >= weakest;

    if (s->method == LE_DIRECTION_ANGLE) {
        const bool usable = le_directional_voltage(s, &v, (scan_dt > 0.0f) ? scan_dt : 0.01f);
        if (!strong) {
            s->direction = 0;
            s->decided = false;
            s->value = 0.0f;
        } else if (usable) {
            /* V times the conjugate of the turned current: its angle is the one between them. */
            const le_complex_t way = le_c_mul(v, le_c_make(turned.r, -turned.i));
            const float limit = s->cos_sector * le_c_mag(way);
            s->direction = (way.r > limit) ? 1 : (way.r < -limit) ? -1 : 0;
            s->decided = true;
            s->value = atan2f(way.i, way.r) * 57.29577951f;
        } else if (!s->decided && s->forward_without_v) {
            s->direction = 1;
        } /* else the answer stays while the current lasts */
    } else if (!strong) {
        s->direction = 0;
        s->value = 0.0f;
    } else {
        const float z = (v.r * turned.r + v.i * turned.i) / (amps * amps);
        /* The limits move apart with the voltage, for a margin where the source is weak. */
        const float apart = s->margin * le_c_mag(v) / amps;
        const float below = s->z_forward * (s->z_forward > 0.0f ? 1.0f + s->margin : 1.0f - s->margin) - apart;
        const float above = s->z_reverse * (s->z_reverse > 0.0f ? 1.0f - s->margin : 1.0f + s->margin) + apart;
        s->direction = (z < below) ? 1 : (z > above) ? -1 : 0;
        s->value = z;
    }

    bool on = le_pi_get_bool_fast(img, args[2]);
    if (s->restraint_ratio > 0.0f && amps <= s->restraint_ratio * le_c_mag(le_pi_get_complex_fast(img, args[3]))) on = false;
    le_pi_set_bool_fast(img, args[4], on && s->direction > 0 && amps >= s->min_current);
    le_pi_set_bool_fast(img, args[5], on && s->direction < 0 && amps >= s->min_current_reverse);
    le_pi_set_float_fast(img, args[6], s->value);
    return LE_OK;
}

/** @brief Trips the breakers around if this one doesn't open. */
static inline le_status_t le_eval_relay_breaker_failure_50bf(const le_block_desc_t* desc, const uint16_t* args,
                                                             le_process_image_t* img, uint32_t now_ms)
{
    if (desc->in_count < 7 || desc->out_count < 5) return LE_ERR_OUT_OF_BOUNDS;
    le_breaker_failure_state_t* s = (le_breaker_failure_state_t*)le_process_image_kind_state(img, LE_BLK_BREAKER_FAILURE, desc->reserved);
    if (!s) return LE_ERR_OUT_OF_BOUNDS;

    const bool start = le_pi_get_bool_fast(img, args[0]);
    const bool contact = le_pi_get_bool_fast(img, args[4]);
    const bool enable = le_pi_get_bool_fast(img, args[5]);
    const bool reset = le_pi_get_bool_fast(img, args[6]);

    le_complex_t sum = le_c_make(0.0f, 0.0f);
    bool flowing = false;
    for (int k = 1; k <= 3; k++) {
        const le_complex_t c = le_pi_get_complex_fast(img, args[k]);
        sum = le_c_add(sum, c);
        flowing = flowing || le_c_mag(c) > s->pickup;
    }
    if (s->ground_pickup > 0.0f && le_c_mag(sum) > s->ground_pickup) flowing = true;
    const bool closed = (s->check == LE_BF_NONE) || (s->check != LE_BF_CONTACT && flowing) ||
                        (s->check != LE_BF_CURRENT && contact);

    const uint32_t passed = s->running ? now_ms - s->last_ms : 0;
    s->last_ms = now_ms;
    s->running = true;

    if (!enable) {
        s->started = false;
        s->tripped = false;
    } else {
        /* A start that was sealed in ends with the open breaker. Without a check, it ends with the trip. */
        const bool over = !closed || (s->check == LE_BF_NONE && s->tripped);
        s->started = start || (s->seal_in && s->started && !over);
    }

    const bool timing = s->started && closed;
    if (!timing || !s->timing) s->elapsed_ms = 0;
    else s->elapsed_ms = (s->elapsed_ms + passed < s->elapsed_ms) ? UINT32_MAX : s->elapsed_ms + passed;
    s->timing = timing;

    const bool failing = timing && s->elapsed_ms >= s->trip_ms;
    if (failing && !s->tripped) {
        s->tripped = true;
        s->held_ms = 0;
    } else if (s->tripped) {
        s->held_ms = (s->held_ms + passed < s->held_ms) ? UINT32_MAX : s->held_ms + passed;
        if (!failing && s->held_ms >= s->hold_ms && (!s->latched || reset)) s->tripped = false;
    }

    le_pi_set_bool_fast(img, args[7], s->tripped);
    le_pi_set_bool_fast(img, args[8], timing && s->elapsed_ms >= s->retrip_ms);
    le_pi_set_bool_fast(img, args[9], timing);
    le_pi_set_bool_fast(img, args[10], flowing);
    le_pi_set_float_fast(img, args[11], (timing && s->trip_ms > s->elapsed_ms) ? (float)(s->trip_ms - s->elapsed_ms) * 0.001f : 0.0f);
    return LE_OK;
}

static inline void le_reclose_go(le_reclose_state_t* s, uint8_t step)
{
    s->step = step;
    s->elapsed_ms = 0;
}

static inline void le_reclose_lockout(le_reclose_state_t* s, uint8_t reason)
{
    le_reclose_go(s, LE_RECLOSE_LOCKOUT);
    s->reason = reason;
}

/** @brief A trip that wants a reclosing, or the last one. */
static inline void le_reclose_begin(le_reclose_state_t* s)
{
    if (s->shot >= s->shots) le_reclose_lockout(s, LE_LOCKOUT_LAST_SHOT);
    else le_reclose_go(s, LE_RECLOSE_TRIPPING);
}

/** @brief Reclosing of a breaker (block function LE_FUNC_RECLOSE_79). */
static inline le_status_t le_eval_relay_reclose_79(const le_block_desc_t* desc, const uint16_t* args,
                                                   le_process_image_t* img, uint32_t now_ms)
{
    if (desc->in_count < 9 || desc->out_count < 9) return LE_ERR_OUT_OF_BOUNDS;
    le_reclose_state_t* s = (le_reclose_state_t*)le_process_image_kind_state(img, LE_BLK_RECLOSE, desc->reserved);
    if (!s) return LE_ERR_OUT_OF_BOUNDS;

    const bool start = le_pi_get_bool_fast(img, args[0]);
    const bool closed = le_pi_get_bool_fast(img, args[1]);
    const bool enable = le_pi_get_bool_fast(img, args[2]);
    const bool block = le_pi_get_bool_fast(img, args[3]);
    const bool pause = le_pi_get_bool_fast(img, args[4]);
    const bool permit = le_pi_get_bool_fast(img, args[5]);
    const bool advance = le_pi_get_bool_fast(img, args[6]);
    const bool reset = le_pi_get_bool_fast(img, args[7]);
    const float own_time = le_pi_get_float_fast(img, args[8]);
    const bool one_more = advance && !s->prev_advance;
    const bool start_over = reset && !s->prev_reset;
    s->prev_advance = advance;
    s->prev_reset = reset;

    const uint32_t passed = s->running ? now_ms - s->last_ms : 0;
    s->last_ms = now_ms;
    s->running = true;
    /* A pause holds the times that lead to closing. The times that lead to new shots start over, because the breaker
     * has to stay closed without one for all of that time. The limits for the breaker go on. */
    const bool holds = pause && s->step != LE_RECLOSE_TRIPPING && s->step != LE_RECLOSE_CLOSING;
    if (!holds) s->elapsed_ms = (s->elapsed_ms + passed < s->elapsed_ms) ? UINT32_MAX : s->elapsed_ms + passed;

    if (pause && (s->step == LE_RECLOSE_RECLAIM || s->step == LE_RECLOSE_LOCKOUT)) s->elapsed_ms = 0;

    bool success = false;
    if (!enable) {
        le_reclose_go(s, LE_RECLOSE_OFF);
        s->shot = 0;
        s->reason = LE_LOCKOUT_NONE;
    } else if (s->step == LE_RECLOSE_OFF) {
        if (closed && !start && s->ready_at_power_up) le_reclose_go(s, LE_RECLOSE_READY);
        else le_reclose_lockout(s, LE_LOCKOUT_POWER_UP);
    }

    if (enable && one_more && s->step != LE_RECLOSE_LOCKOUT && s->shot < s->shots) {
        s->shot++;
        if (s->step == LE_RECLOSE_READY || s->step == LE_RECLOSE_RECLAIM) le_reclose_go(s, LE_RECLOSE_RECLAIM);
    }
    if (enable && block && s->step != LE_RECLOSE_LOCKOUT) le_reclose_lockout(s, LE_LOCKOUT_BLOCKED);

    /* Closed, or it should be */
    if (s->step == LE_RECLOSE_READY || s->step == LE_RECLOSE_RECLAIM) {
        if (start) {
            le_reclose_begin(s);
        } else if (!closed) {
            if (s->opened == LE_OPENED_RECLOSE) le_reclose_begin(s);
            else if (s->opened == LE_OPENED_LOCKOUT) le_reclose_lockout(s, LE_LOCKOUT_OPENED);
            else s->elapsed_ms = 0;
        } else if (s->step == LE_RECLOSE_RECLAIM && (start_over || s->elapsed_ms >= s->reset_ms)) {
            le_reclose_go(s, LE_RECLOSE_READY);
            s->shot = 0;
            success = true;
        }
    }

    /* The close signal */
    if (s->step == LE_RECLOSE_CLOSING) {
        if (start) le_reclose_begin(s);
        else if (closed && !s->fixed_pulse) le_reclose_go(s, LE_RECLOSE_RECLAIM);
        else if (s->elapsed_ms >= s->close_ms) {
            if (closed) le_reclose_go(s, LE_RECLOSE_RECLAIM);
            else le_reclose_lockout(s, LE_LOCKOUT_NOT_CLOSED);
        }
    }

    if (s->step == LE_RECLOSE_TRIPPING) {
        if (!closed) {
            const uint32_t since_start = s->elapsed_ms;
            le_reclose_go(s, LE_RECLOSE_OPEN);
            if (s->time_from_start) s->elapsed_ms = since_start;
        } else if (s->trip_ms > 0 && s->elapsed_ms >= s->trip_ms) {
            le_reclose_lockout(s, LE_LOCKOUT_NOT_OPEN);
        }
    }

    /* Open: wait for the time, then for the permission. A shot that was skipped may have been the last one. */
    uint32_t open_ms = 0;
    if (s->step == LE_RECLOSE_OPEN || s->step == LE_RECLOSE_WAIT) {
        if (closed) {
            if (s->shot < s->shots) s->shot++;
            le_reclose_go(s, LE_RECLOSE_RECLAIM);
        } else if (s->shot >= s->shots) {
            le_reclose_lockout(s, LE_LOCKOUT_LAST_SHOT);
        } else if (s->step == LE_RECLOSE_OPEN) {
            open_ms = s->open_ms[s->shot < LE_RECLOSE_MAX_SHOTS ? s->shot : LE_RECLOSE_MAX_SHOTS - 1];
            if (own_time > 0.0f) open_ms = (own_time < 4000000.0f) ? (uint32_t)(own_time * 1000.0f + 0.5f) : 4000000000u;
            if (s->elapsed_ms >= open_ms) le_reclose_go(s, LE_RECLOSE_WAIT);
        }
    }
    if (s->step == LE_RECLOSE_WAIT) {
        if (permit && !pause && !start) {
            le_reclose_go(s, LE_RECLOSE_CLOSING);
            s->shot++;
        } else if (s->permit_ms > 0 && s->elapsed_ms >= s->permit_ms) {
            le_reclose_lockout(s, LE_LOCKOUT_NO_PERMIT);
        }
    }

    if (s->step == LE_RECLOSE_LOCKOUT) {
        s->shot = s->shots;
        if (!closed || start || block) s->elapsed_ms = 0;
        else if (start_over || (s->lockout_reset_ms > 0 && s->elapsed_ms >= s->lockout_reset_ms)) {
            le_reclose_go(s, LE_RECLOSE_READY);
            s->shot = 0;
        }
    }
    if (s->step != LE_RECLOSE_LOCKOUT) s->reason = LE_LOCKOUT_NONE;

    uint32_t whole = 0;
    switch (s->step) {
        case LE_RECLOSE_TRIPPING: whole = s->trip_ms; break;
        case LE_RECLOSE_OPEN:     whole = open_ms; break;
        case LE_RECLOSE_WAIT:     whole = s->permit_ms; break;
        case LE_RECLOSE_CLOSING:  whole = s->close_ms; break;
        case LE_RECLOSE_RECLAIM:  whole = s->reset_ms; break;
        case LE_RECLOSE_LOCKOUT:  whole = closed ? s->lockout_reset_ms : 0; break;
        default: break;
    }

    le_pi_set_bool_fast(img, args[9], s->step == LE_RECLOSE_CLOSING);
    le_pi_set_bool_fast(img, args[10], s->step == LE_RECLOSE_READY && closed);
    le_pi_set_bool_fast(img, args[11], s->step >= LE_RECLOSE_TRIPPING && s->step <= LE_RECLOSE_RECLAIM);
    le_pi_set_bool_fast(img, args[12], s->step == LE_RECLOSE_LOCKOUT);
    le_pi_set_bool_fast(img, args[13], success);
    le_pi_set_int_fast(img, args[14], s->shot);
    le_pi_set_int_fast(img, args[15], s->step);
    le_pi_set_int_fast(img, args[16], s->reason);
    le_pi_set_float_fast(img, args[17], (whole > s->elapsed_ms) ? (float)(whole - s->elapsed_ms) * 0.001f : 0.0f);
    return LE_OK;
}
#endif /* LE_ENABLE_PROTECTION */

#endif /* LE_EVAL_RELAY_H */
