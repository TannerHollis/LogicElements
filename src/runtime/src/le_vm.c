/**
 * @file le_vm.c
 * @brief Implementation of LogicElements Virtual Machine runtime.
 */

#include "le_vm.h"
#include "le_nvram.h"
#include "le_binary.h"
#include "le_opcodes.h"
#include "le_rt.h"
#include "le_hal.h"
#include <string.h>
#include <ctype.h>

extern volatile uint16_t g_last_exec_pc; /* le_opcodes.c */

le_status_t le_vm_init(le_vm_t* vm)
{
    if (!vm) return LE_ERR_NULL_PTR;

    memset(vm, 0, sizeof(le_vm_t));
    le_process_image_init(&vm->image);
    le_rt_bind(NULL, 0); /* unbind until a program load carves the state slice */
    le_rt_reset();       /* clear the state workspace + kind-base table */
    vm->running = false;
    vm->cycle_count = 0;
    return LE_OK;
}

static void le_vm_clear_safe_outputs(le_vm_t* vm)
{
    memset(vm->safe_dout_set, 0, sizeof(vm->safe_dout_set));
#if LE_ENABLE_ANALOG
    memset(vm->safe_aout_set, 0, sizeof(vm->safe_aout_set));
#endif
    vm->safe_active = false;
}

le_status_t le_vm_load_program(le_vm_t* vm, const le_instruction_t* instructions, uint16_t count)
{
    if (!vm) return LE_ERR_NULL_PTR;

    vm->instructions = instructions;
    vm->instruction_count = count;
    /* The initial values belong to the previous program. The loader sets the new ones. */
    vm->init_regs = NULL;
    vm->init_regs_len = 0;
    vm->init_state = NULL;
    vm->init_state_len = 0;
    vm->regs_len = 0;
    le_vm_clear_safe_outputs(vm);
    return LE_OK;
}

le_status_t le_vm_load_blocks(le_vm_t* vm, const le_block_desc_t* blocks, uint16_t count)
{
    if (!vm) return LE_ERR_NULL_PTR;

    vm->blocks = blocks;
    vm->block_count = count;
    return LE_OK;
}

/**
 * @brief Runs the instructions [first, end) of one rate group, if the group is due.
 *
 * The group runs in every div-th scan, so for its elements div periods have passed
 * since their last call. Integrators and filters get that time as their scan time.
 */
static le_status_t le_vm_run_group(le_vm_t* vm, uint16_t first, uint16_t end, uint16_t div, uint32_t now_ms)
{
    if (first >= end || div == 0 || (vm->cycle_count % div) != 0) return LE_OK;

    float dt = le_rt_scan_dt();
    if (div > 1) le_rt_set_scan_dt(dt * (float)div);
    le_status_t status = le_exec_program(vm->instructions + first, (uint16_t)(end - first),
                                         &vm->image, now_ms, vm->blocks, vm->block_count);
    if (div > 1) le_rt_set_scan_dt(dt);
    if (first > 0) g_last_exec_pc = (uint16_t)(g_last_exec_pc + first); /* diagnostics count from the program start */
    return status;
}

/* ========================================================================== */
/* Safe values of outputs                                                     */
/* ========================================================================== */

le_status_t le_vm_set_safe_outputs(le_vm_t* vm, const uint8_t* entries, uint32_t bytes)
{
    if (!vm || (!entries && bytes > 0)) return LE_ERR_NULL_PTR;
    le_vm_clear_safe_outputs(vm);
    if (bytes % sizeof(le_safe_output_t) != 0) return LE_ERR_INVALID_HEADER;

    for (uint32_t off = 0; off < bytes; off += sizeof(le_safe_output_t)) {
        le_safe_output_t e;
        memcpy(&e, entries + off, sizeof(e));
        uint16_t idx = e.address & LE_ADDR_INDEX_MASK;
        uint8_t mask = (uint8_t)(1U << (idx % 8));
        if (LE_ADDR_IS_DOUT(e.address) && idx < vm->image.dout_count && idx < LE_MAX_DIGITAL_OUT) {
            vm->safe_dout_set[idx / 8] |= mask;
            if (e.value) vm->safe_dout[idx / 8] |= mask;
            else vm->safe_dout[idx / 8] &= (uint8_t)~mask;
#if LE_ENABLE_ANALOG
        } else if (LE_ADDR_IS_AOUT(e.address) && idx < vm->image.aout_count && idx < LE_MAX_ANALOG_OUT) {
            vm->safe_aout_set[idx / 8] |= mask;
            memcpy(&vm->safe_aout[idx], &e.value, sizeof(float));
#endif
        } else {
            le_vm_clear_safe_outputs(vm);
            return LE_ERR_OUT_OF_BOUNDS;
        }
    }
    return LE_OK;
}

/** @brief Is this a pulse that holds a digital output on, over the program? */
static bool le_vm_pulse_holds(const le_pulse_t* pulse)
{
    return pulse->active && LE_ADDR_IS_DOUT(pulse->addr);
}

static void le_vm_end_pulse(le_vm_t* vm, le_pulse_t* pulse)
{
    if (le_vm_pulse_holds(pulse)) le_process_image_set_bool(&vm->image, pulse->addr, pulse->program_value);
    else le_process_image_set_active(&vm->image, pulse->addr, false);
    pulse->active = false;
    pulse->clear_after_ms = 0;
    if (vm->pulse_count > 0) vm->pulse_count--;
}

void le_vm_end_output_pulses(le_vm_t* vm)
{
    if (!vm || vm->pulse_count == 0) return;
    for (uint8_t i = 0; i < LE_MAX_PULSES; i++) {
        if (le_vm_pulse_holds(&vm->pulses[i])) le_vm_end_pulse(vm, &vm->pulses[i]);
    }
}

/** @brief Before a scan: the program reads what it wrote, and not the pulse. */
static void le_vm_release_pulsed_outputs(le_vm_t* vm)
{
    if (vm->pulse_count == 0) return;
    for (uint8_t i = 0; i < LE_MAX_PULSES; i++) {
        const le_pulse_t* pulse = &vm->pulses[i];
        if (le_vm_pulse_holds(pulse)) le_process_image_set_bool(&vm->image, pulse->addr, pulse->program_value);
    }
}

/** @brief After a scan: keeps what the program wrote, and turns the output on again. */
static void le_vm_hold_pulsed_outputs(le_vm_t* vm)
{
    if (vm->pulse_count == 0) return;
    for (uint8_t i = 0; i < LE_MAX_PULSES; i++) {
        le_pulse_t* pulse = &vm->pulses[i];
        if (!le_vm_pulse_holds(pulse)) continue;
        pulse->program_value = le_process_image_get_bool(&vm->image, pulse->addr);
        le_process_image_set_bool(&vm->image, pulse->addr, true);
    }
}

void le_vm_apply_safe_outputs(le_vm_t* vm)
{
    if (!vm || !vm->image.regs) return;

    le_vm_end_output_pulses(vm);
    for (uint16_t i = 0; i < vm->image.dout_count && i < LE_MAX_DIGITAL_OUT; i++) {
        uint8_t mask = (uint8_t)(1U << (i % 8));
        if (!(vm->safe_dout_set[i / 8] & mask)) continue;
        if (!vm->safe_active) {
            if (le_process_image_get_bool(&vm->image, LE_ADDR_MAKE_DOUT(i))) vm->held_dout[i / 8] |= mask;
            else vm->held_dout[i / 8] &= (uint8_t)~mask;
        }
        le_process_image_set_bool(&vm->image, LE_ADDR_MAKE_DOUT(i), (vm->safe_dout[i / 8] & mask) != 0);
    }
#if LE_ENABLE_ANALOG
    for (uint16_t i = 0; i < vm->image.aout_count && i < LE_MAX_ANALOG_OUT; i++) {
        if (!(vm->safe_aout_set[i / 8] & (1U << (i % 8)))) continue;
        if (!vm->safe_active) vm->held_aout[i] = le_pi_get_aout(&vm->image, i);
        le_pi_set_aout(&vm->image, i, vm->safe_aout[i]);
    }
#endif
    vm->safe_active = true;
}

/** @brief Gives the program back what it had written, except where someone forced another value since. */
static void le_vm_release_safe_outputs(le_vm_t* vm)
{
    if (!vm->safe_active) return;
    vm->safe_active = false;
    for (uint16_t i = 0; i < vm->image.dout_count && i < LE_MAX_DIGITAL_OUT; i++) {
        uint8_t mask = (uint8_t)(1U << (i % 8));
        if (!(vm->safe_dout_set[i / 8] & mask)) continue;
        bool safe = (vm->safe_dout[i / 8] & mask) != 0;
        if (le_process_image_get_bool(&vm->image, LE_ADDR_MAKE_DOUT(i)) == safe) {
            le_process_image_set_bool(&vm->image, LE_ADDR_MAKE_DOUT(i), (vm->held_dout[i / 8] & mask) != 0);
        }
    }
#if LE_ENABLE_ANALOG
    for (uint16_t i = 0; i < vm->image.aout_count && i < LE_MAX_ANALOG_OUT; i++) {
        if (!(vm->safe_aout_set[i / 8] & (1U << (i % 8)))) continue;
        if (le_pi_get_aout(&vm->image, i) == vm->safe_aout[i]) le_pi_set_aout(&vm->image, i, vm->held_aout[i]);
    }
#endif
}

/** @brief Milliseconds for the timers. The microseconds start over every 71.6 minutes. Dividing them by
 *  1000 would then let the time jump, and every timer that runs would end at once. */
static uint32_t le_vm_clock_ms(le_vm_t* vm, uint32_t now_us)
{
    const uint32_t elapsed = now_us - vm->clock_us;
    if (vm->clock_started && elapsed < 0x80000000UL) {
        const uint32_t rest = elapsed % 1000u + vm->clock_rest_us;
        vm->clock_ms += elapsed / 1000u + rest / 1000u;
        vm->clock_rest_us = (uint16_t)(rest % 1000u);
    } else { /* the first step, or the clock of the host went back */
        vm->clock_ms = now_us / 1000u;
        vm->clock_rest_us = (uint16_t)(now_us % 1000u);
        vm->clock_started = 1;
    }
    vm->clock_us = now_us;
    return vm->clock_ms;
}

le_status_t le_vm_step_us(le_vm_t* vm, uint32_t now_us)
{
    if (!vm) return LE_ERR_NULL_PTR;

    /* Fixed-rate cadence enforcement: every scan must land EXACTLY one period
     * after the previous one. Any skip/retry is a host bug (silent drift would
     * corrupt DSP/phasing/timing-dependent logic).
     * le_vm_scan_due has already moved last_scan_us to the boundary of the scan it
     * announced. That scan may start late, but not after its period is over. */
    bool granted = (vm->scan_granted != 0);
    vm->scan_granted = 0;
    if (vm->enforce_fixed_rate && vm->scan_period_us > 0) {
        bool on_time = granted ? ((uint32_t)(now_us - vm->last_scan_us) < vm->scan_period_us)
                               : (vm->last_scan_us == 0 || now_us == vm->last_scan_us + vm->scan_period_us);
        if (!on_time) {
            vm->last_step_status = LE_ERR_SCAN_JITTER;
            return LE_ERR_SCAN_JITTER;
        }
        if (!granted) vm->last_scan_us = now_us;
    }

    const uint32_t now_ms = le_vm_clock_ms(vm, now_us);
    uint32_t t0 = (g_le_hal && g_le_hal->get_time_us) ? g_le_hal->get_time_us() : 0u;
#if LE_ENABLE_EVENT_REC
    uint64_t record_time_us = le_event_rec_tick(&vm->event_rec, now_us);
#endif

    /* Sweep pending pulses first so they clear even if the VM is currently
     * stopped (the simulator/CLI keeps calling step with an advancing clock). */
    if (vm->pulse_count > 0) {
        for (uint8_t i = 0; i < LE_MAX_PULSES; i++) {
            if (!vm->pulses[i].active) continue;
            if (vm->pulses[i].clear_after_ms == 0) {
                /* Anchor the pulse duration to this scan's clock. */
                vm->pulses[i].clear_after_ms = now_ms + vm->pulses[i].duration_ms;
                continue;
            }
            if ((uint32_t)(now_ms - vm->pulses[i].clear_after_ms) < 0x80000000UL) {
                le_vm_end_pulse(vm, &vm->pulses[i]);
            }
        }
    }

    if (!vm->running || !vm->instructions || vm->instruction_count == 0) {
        return LE_OK;
    }
    le_vm_release_pulsed_outputs(vm);
    le_vm_release_safe_outputs(vm);

    /* Multi-rate domain prescaling (Phase 4.2): each group has its own divisor. */
    le_status_t status;
    if (vm->rate_fast_count > 0 && vm->rate_fast_count < vm->instruction_count) {
        uint16_t med_end = (uint16_t)(vm->rate_fast_count + vm->rate_med_count);
        if (med_end > vm->instruction_count) med_end = vm->instruction_count;
        status = le_vm_run_group(vm, 0, vm->rate_fast_count, 1, now_ms);
        if (status == LE_OK) status = le_vm_run_group(vm, vm->rate_fast_count, med_end, vm->rate_med_div, now_ms);
        if (status == LE_OK) status = le_vm_run_group(vm, med_end, vm->instruction_count, vm->rate_slow_div, now_ms);
    } else {
        status = le_exec_program(vm->instructions, vm->instruction_count,
                                 &vm->image, now_ms,
                                 vm->blocks, vm->block_count);
    }
    vm->last_step_status = status;
    if (status != LE_OK) {
        /* The scan ended halfway. Don't leave a mix of old and new values on the pins. */
        le_vm_apply_safe_outputs(vm);
        return status;
    }

    le_vm_hold_pulsed_outputs(vm); /* before the records, which show what the pins do */
    vm->cycle_count++;

#if LE_ENABLE_EVENT_REC
    /* Sample inputs, logic, and outputs of the same scan. Counts toward the measured duration. */
    le_event_rec_scan(&vm->event_rec, &vm->image, vm->cycle_count, record_time_us);
    le_ser_scan(&vm->ser, &vm->image, record_time_us);
#endif

    /* Measure the actual scan duration and gauge the margin (HAL clock only). */
    if (t0 != 0u && g_le_hal && g_le_hal->get_time_us) {
        uint32_t spent = (uint32_t)(g_le_hal->get_time_us() - t0);
        if (spent > vm->observed_worst_us) vm->observed_worst_us = spent;
        if (vm->scan_period_us > 0 && spent > vm->scan_period_us) vm->scan_overruns++;
    }
    return LE_OK;
}

/**
 * @brief Compatibility wrapper: steps at millisecond resolution. When the scan
 * period is not an integer number of milliseconds, use @ref le_vm_step_us.
 */
le_status_t le_vm_step(le_vm_t* vm, uint32_t now_ms)
{
    return le_vm_step_us(vm, now_ms * 1000u);
}

le_status_t le_vm_set_scan_period_us(le_vm_t* vm, uint32_t period_us)
{
    if (!vm) return LE_ERR_NULL_PTR;
    vm->scan_period_us = period_us;
    vm->last_scan_us = 0;
    vm->scan_granted = 0;
    le_rt_set_scan_dt((period_us > 0) ? ((float)period_us / 1000000.0f) : LE_DEFAULT_SCAN_DT_SEC);
    return LE_OK;
}

le_status_t le_vm_set_scan_rate_hz(le_vm_t* vm, uint32_t rate_hz)
{
    if (!vm) return LE_ERR_NULL_PTR;

    uint32_t period_us = 0;
    if (rate_hz > 0) {
        period_us = (1000000u + rate_hz / 2u) / rate_hz;
    }

    le_status_t st = le_vm_set_scan_period_us(vm, period_us);
    if (st != LE_OK) return st;

    /* Notify board hardware timer / clock callback if implemented by HAL */
    if (g_le_hal && g_le_hal->set_timer_rate) {
        g_le_hal->set_timer_rate(rate_hz, period_us);
    }

    return LE_OK;
}

bool le_vm_scan_due(le_vm_t* vm, uint32_t now_us)
{
    if (!vm || vm->scan_period_us == 0) return false;

    if (vm->last_scan_us == 0) {
        vm->last_scan_us = now_us;
        vm->scan_granted = 1;
        return true;
    }

    uint32_t next = vm->last_scan_us + vm->scan_period_us;
    if ((int32_t)(now_us - next) >= 0) {
        vm->last_scan_us = next;
        vm->scan_granted = 1;
        return true;
    }

    return false;
}

void le_vm_set_enforce_fixed_rate(le_vm_t* vm, bool enable)
{
    if (!vm) return;
    vm->enforce_fixed_rate = enable ? 1 : 0;
    vm->last_scan_us = 0;
    vm->scan_granted = 0;
}

le_status_t le_vm_run_scan(le_vm_t* vm)
{
    if (!vm) return LE_ERR_NULL_PTR;
    if (vm->scan_period_us == 0) return LE_ERR_TIMING_BUDGET;

    uint32_t now_us = (g_le_hal && g_le_hal->get_time_us) ? (uint32_t)g_le_hal->get_time_us() : 0u;
    uint32_t next = (vm->last_scan_us != 0) ? (vm->last_scan_us + vm->scan_period_us) : now_us;

    /* Busy-wait until the fixed-rate boundary (the timer is the truth). */
    if (g_le_hal && g_le_hal->get_time_us) {
        while ((int32_t)((uint32_t)g_le_hal->get_time_us() - next) < 0) { /* spin */ }
    }
    return le_vm_step_us(vm, next);
}

void le_vm_start(le_vm_t* vm)
{
    if (vm) vm->running = true;
}

void le_vm_stop(le_vm_t* vm)
{
    if (!vm) return;
    le_vm_end_output_pulses(vm);
    le_nvram_save_values(vm); /* while the program is still there to say which values */
    vm->running = false;
    le_vm_apply_safe_outputs(vm);
}

void le_vm_reset(le_vm_t* vm)
{
    if (!vm) return;
    le_vm_end_output_pulses(vm);
    le_nvram_save_values(vm);
    /* Clear the shared RAM workspace: register arena + state slice. */
    memset(vm->ram_workspace, 0, sizeof(vm->ram_workspace));
    if (vm->regs_len > 0) {
        /* The program stays loaded, so its memory layout stays too. Only the values start over. */
        if (vm->init_regs) memcpy(vm->ram_workspace, vm->init_regs, vm->init_regs_len);
        if (vm->init_state) memcpy(vm->ram_workspace + vm->regs_len, vm->init_state, vm->init_state_len);
#if LE_ENABLE_EVENT_REC
        le_event_rec_restart(&vm->event_rec);
        le_ser_restart(&vm->ser);
#endif
    } else {
        le_process_image_init(&vm->image);
        le_rt_reset(); /* zeroes bound slice (if any) + clears kind bases */
#if LE_ENABLE_EVENT_REC
        le_event_rec_clear(&vm->event_rec);
        le_ser_stop(&vm->ser);
#endif
    }
    vm->cycle_count = 0;
    vm->pulse_count = 0;
    for (uint8_t i = 0; i < LE_MAX_PULSES; i++) {
        vm->pulses[i].active = false;
    }
    vm->last_scan_us = 0;
    vm->scan_granted = 0;
    vm->observed_worst_us = 0;
    vm->scan_overruns = 0;
    vm->safe_active = false; /* the program starts over, so what it had written is gone */
    le_nvram_restore_values(vm); /* retained values come back after a reset too */
    if (!vm->running) le_vm_apply_safe_outputs(vm);
}

/* ========================================================================== */
/* Alias + pulse support                                                      */
/* ========================================================================== */

/**
 * @brief Compares an alias's stored name against a user-supplied name.
 *
 * Comparison is case-insensitive. The user-supplied @p query may carry an
 * optional leading '%' for convenience; the stored name (in @p stored) is
 * NUL-/space-padded to LE_ALIAS_NAME_MAX characters.
 *
 * @param stored Alias name bytes as stored in the compact alias table.
 * @param query  User-facing name to match (leading '%' is ignored).
 * @return True if @p query matches @p stored, false otherwise.
 */
static bool le_alias_name_eq(const char* stored, const char* query)
{
    if (!stored || !query) return false;
    size_t q = 0;
    if (query[q] == '%') q++;
    for (size_t i = 0; i < LE_ALIAS_NAME_MAX; i++) {
        char a = stored[i];
        if (a == '\0' || a == ' ') a = '\0';
        char b = (q < strlen(query)) ? query[q] : '\0';
        if (a == '\0' && (b == '\0' || b == ' ')) return true;
        if (a == '\0' || b == '\0' || b == ' ') return false;
        if ((char)tolower((unsigned char)a) != (char)tolower((unsigned char)b)) return false;
        q++;
    }
    /* stored name already consumed: match only if query is also exhausted */
    while (q < strlen(query) && query[q] == ' ') q++;
    return q >= strlen(query);
}

/**
 * @brief Locates an alias by name, checking program aliases then board aliases.
 *
 * Program (circuit-declared) aliases take precedence over host/board aliases on
 * name collision.
 *
 * @param vm   The virtual machine whose alias tables are searched.
 * @param name Alias name to resolve (optional leading '%' is tolerated).
 * @return A pointer to the matching @ref le_alias_t entry, or NULL if none.
 */
static const le_alias_t* le_vm_find_alias(const le_vm_t* vm, const char* name)
{
    /* Program aliases take precedence, then board aliases. */
    for (uint16_t i = 0; i < vm->alias_count && vm->aliases; i++) {
        if (le_alias_name_eq(vm->aliases[i].name, name)) return &vm->aliases[i];
    }
    for (uint16_t i = 0; i < vm->board_alias_count && vm->board_aliases; i++) {
        if (le_alias_name_eq(vm->board_aliases[i].name, name)) return &vm->board_aliases[i];
    }
    return NULL;
}

le_status_t le_vm_load_aliases(le_vm_t* vm, const le_alias_t* aliases, uint16_t count)
{
    if (!vm) return LE_ERR_NULL_PTR;
    vm->aliases = aliases;
    vm->alias_count = count;
    return LE_OK;
}

le_status_t le_vm_load_board_aliases(le_vm_t* vm, const le_alias_t* aliases, uint16_t count)
{
    if (!vm) return LE_ERR_NULL_PTR;
    vm->board_aliases = aliases;
    vm->board_alias_count = count;
    return LE_OK;
}

le_status_t le_alias_lookup(const le_vm_t* vm, const char* name, uint16_t* out_addr)
{
    if (!vm || !name || !out_addr) return LE_ERR_NULL_PTR;
    const le_alias_t* a = le_vm_find_alias(vm, name);
    if (!a) return LE_ERR_NOT_FOUND;
    *out_addr = a->addr;
    return LE_OK;
}

le_status_t le_alias_set_bool(le_vm_t* vm, const char* name, bool val)
{
    uint16_t addr;
    le_status_t st = le_alias_lookup(vm, name, &addr);
    if (st != LE_OK) return st;
    if (!vm) return LE_ERR_NULL_PTR;
    le_process_image_set_bool(&vm->image, addr, val);
    return LE_OK;
}

le_status_t le_alias_set_float(le_vm_t* vm, const char* name, float val)
{
    uint16_t addr;
    le_status_t st = le_alias_lookup(vm, name, &addr);
    if (st != LE_OK) return st;
    if (!vm) return LE_ERR_NULL_PTR;
    le_process_image_set_float(&vm->image, addr, val);
    return LE_OK;
}

le_status_t le_alias_set_int(le_vm_t* vm, const char* name, int32_t val)
{
    uint16_t addr;
    le_status_t st = le_alias_lookup(vm, name, &addr);
    if (st != LE_OK) return st;
    if (!vm) return LE_ERR_NULL_PTR;
    le_process_image_set_int(&vm->image, addr, val);
    return LE_OK;
}

le_status_t le_alias_toggle(le_vm_t* vm, const char* name)
{
    uint16_t addr;
    le_status_t st = le_alias_lookup(vm, name, &addr);
    if (st != LE_OK) return st;
    if (!vm) return LE_ERR_NULL_PTR;
    bool cur = le_process_image_get_bool(&vm->image, addr);
    le_process_image_set_bool(&vm->image, addr, !cur);
    return LE_OK;
}

le_status_t le_vm_pulse(le_vm_t* vm, uint16_t addr, uint32_t duration_ms)
{
    if (!vm) return LE_ERR_NULL_PTR;
    if (addr == LE_ADDR_UNUSED || (addr & LE_ADDR_REGION_MASK) == LE_REGION_CONST) {
        return LE_ERR_OUT_OF_BOUNDS;
    }
    if (LE_ADDR_IS_DOUT(addr) && !vm->running) return LE_ERR_NOT_RUNNING; /* it would come on at the next start */
    if (duration_ms == 0) duration_ms = 1000;

    /* Reuse an existing slot for the same address to refresh its duration. */
    uint8_t slot = LE_MAX_PULSES;
    for (uint8_t i = 0; i < LE_MAX_PULSES; i++) {
        if (vm->pulses[i].active && vm->pulses[i].addr == addr) { slot = i; break; }
    }
    if (slot == LE_MAX_PULSES) {
        for (uint8_t i = 0; i < LE_MAX_PULSES; i++) {
            if (!vm->pulses[i].active) { slot = i; break; }
        }
    }
    if (slot == LE_MAX_PULSES) return LE_ERR_CAPACITY;

    if (!vm->pulses[slot].active) {
        vm->pulse_count++;
        vm->pulses[slot].program_value = LE_ADDR_IS_DOUT(addr) && le_process_image_get_bool(&vm->image, addr);
    }
    vm->pulses[slot].addr = addr;
    vm->pulses[slot].active = true;
    vm->pulses[slot].duration_ms = duration_ms;
    vm->pulses[slot].clear_after_ms = 0; /* anchored on the next le_vm_step */

    /* Set the register active immediately. */
    le_process_image_set_active(&vm->image, addr, true);
    return LE_OK;
}

le_status_t le_alias_pulse_for(le_vm_t* vm, const char* name, float seconds)
{
    uint16_t addr;
    le_status_t st = le_alias_lookup(vm, name, &addr);
    if (st != LE_OK) return st;
    uint32_t ms = (seconds > 0.0f) ? (uint32_t)(seconds * 1000.0f) : 1000u;
    return le_vm_pulse(vm, addr, ms);
}

le_status_t le_alias_pulse(le_vm_t* vm, const char* name)
{
    return le_alias_pulse_for(vm, name, 1.0f); /* default: 1 second */
}

le_status_t le_vm_sync_inputs(le_vm_t* vm)
{
    if (!vm) return LE_ERR_NULL_PTR;
    if (g_le_hal) {
        if (g_le_hal->gpio_read) {
            for (uint16_t i = 0; i < vm->image.din_count; i++) {
                bool b = g_le_hal->gpio_read((uint8_t)i);
                le_pi_set_bool_fast(&vm->image, LE_ADDR_MAKE_DIN(i), b);
            }
        }
        if (g_le_hal->adc_read) {
            for (uint16_t i = 0; i < vm->image.ain_count; i++) {
                float a = g_le_hal->adc_read((uint8_t)i);
                le_process_image_set_float(&vm->image, LE_ADDR_MAKE_AIN(i), a);
            }
        }
    }
    return LE_OK;
}

le_status_t le_vm_sync_outputs(le_vm_t* vm)
{
    if (!vm) return LE_ERR_NULL_PTR;
    if (g_le_hal) {
        if (g_le_hal->gpio_write) {
            for (uint16_t i = 0; i < vm->image.dout_count; i++) {
                bool b = le_pi_get_bool_fast(&vm->image, LE_ADDR_MAKE_DOUT(i));
                g_le_hal->gpio_write((uint8_t)i, b);
            }
        }
        if (g_le_hal->dac_write) {
            for (uint16_t i = 0; i < vm->image.aout_count; i++) {
                float a = le_pi_get_aout(&vm->image, i);
                g_le_hal->dac_write((uint8_t)i, a);
            }
        }
    }
    return LE_OK;
}

le_status_t le_vm_set_rate_prescalers(le_vm_t* vm, uint16_t fast_count, uint16_t med_count,
                                      uint16_t med_div, uint16_t slow_div)
{
    if (!vm) return LE_ERR_NULL_PTR;
    vm->rate_fast_count = fast_count;
    vm->rate_med_count = med_count;
    vm->rate_med_div = med_div;
    vm->rate_slow_div = slow_div;
    return LE_OK;
}

void le_vm_get_rate_prescalers(const le_vm_t* vm, uint16_t* fast_count, uint16_t* med_count,
                               uint16_t* med_div, uint16_t* slow_div)
{
    if (!vm) return;
    if (fast_count) *fast_count = vm->rate_fast_count;
    if (med_count)  *med_count  = vm->rate_med_count;
    if (med_div)    *med_div    = vm->rate_med_div;
    if (slow_div)   *slow_div   = vm->rate_slow_div;
}

