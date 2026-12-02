#include "bridge_utils.h"

#include "m68k.h"
#include "shim_api.h"

#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

static uint32_t g_bridge_activity_epoch = 0;

static int bridge_save_nested_cpu_context(uint32_t outer_stop_pc,
                                          void**   out_context) {
    unsigned context_size;

    if (!out_context)
        return 0;
    *out_context = NULL;
    if (outer_stop_pc == 0u)
        return 1;

    context_size = m68k_context_size();
    if (context_size == 0u)
        return 0;
    *out_context = malloc(context_size);
    if (!*out_context)
        return 0;
    m68k_get_context(*out_context);
    return 1;
}

static void bridge_restore_nested_cpu_context(void* context) {
    if (!context)
        return;
    m68k_set_context(context);
    free(context);
}

static int bridge_use_nop_stop_marker(void) {
    const char* cpu_name = m68k_get_cpu_name();
    if (!cpu_name)
        return 0;
    return (_stricmp(cpu_name, "68020") == 0) ||
           (_stricmp(cpu_name, "68030") == 0) ||
           (_stricmp(cpu_name, "68040") == 0);
}

uint32_t bridge_get_activity_epoch(void) { return g_bridge_activity_epoch; }

void bridge_note_activity(void) { g_bridge_activity_epoch++; }

int bridge_activity_changed(uint32_t* last_epoch) {
    uint32_t current_epoch;

    if (!last_epoch)
        return 0;
    current_epoch = bridge_get_activity_epoch();
    if (*last_epoch == current_epoch)
        return 0;
    *last_epoch = current_epoch;
    return 1;
}

void bridge_write_stop_marker(uint8_t* code, uint32_t marker_offset) {
    if (!code)
        return;
    if (bridge_use_nop_stop_marker()) {
        code[marker_offset + 0u] = BRIDGE_STOP_MARKER_OP0_NOP;
        code[marker_offset + 1u] = BRIDGE_STOP_MARKER_OP1_NOP;
        return;
    }
    code[marker_offset + 0u] = BRIDGE_STOP_MARKER_OP0_ILLEGAL;
    code[marker_offset + 1u] = BRIDGE_STOP_MARKER_OP1_ILLEGAL;
}

unsigned bridge_steps_from_cycles(uint32_t cycles_budget,
                                  unsigned cycles_per_step) {
    uint32_t step_width = (uint32_t)(cycles_per_step ? cycles_per_step : 1u);
    uint32_t steps;

    if (g_no_max_cycles)
        return 0u;

    if (cycles_budget == 0u) {
        return 1u;
    }

    steps = (cycles_budget + (step_width - 1u)) / step_width;
    if (steps == 0u) {
        return 1u;
    }
    return (unsigned)steps;
}

unsigned bridge_steps_from_override_or_steps(uint32_t override_cycles,
                                             unsigned default_steps,
                                             unsigned cycles_per_step) {
    if (g_no_max_cycles)
        return 0u;
    if (override_cycles > 0u) {
        return bridge_steps_from_cycles(override_cycles, cycles_per_step);
    }
    return default_steps ? default_steps : 1u;
}

unsigned bridge_steps_from_override_or_cycles(uint32_t override_cycles,
                                              uint32_t default_cycles,
                                              unsigned cycles_per_step) {
    if (g_no_max_cycles)
        return 0u;
    uint32_t effective_cycles =
        (override_cycles > 0u) ? override_cycles : default_cycles;
    return bridge_steps_from_cycles(effective_cycles, cycles_per_step);
}

void bridge_set_call_context(uint32_t sp) {
    m68k_set_reg(M68K_REG_USP, sp);
    m68k_set_reg(M68K_REG_ISP, sp);
    m68k_set_reg(M68K_REG_MSP, sp);
    m68k_set_reg(M68K_REG_A7, sp);
    m68k_set_reg(M68K_REG_SR, 0x0000);
}

int bridge_set_call_context_for_call(uint32_t  requested_sp,
                                     uint32_t  outer_stop_pc,
                                     uint32_t* out_effective_sp) {
    uint32_t current_sp = m68k_get_reg(NULL, M68K_REG_A7);
    uint32_t effective_sp;
    uint32_t stack_lower;
    uint32_t stack_upper;

    if (!bridge_resolve_call_sp(requested_sp, current_sp, outer_stop_pc,
                                &effective_sp) ||
        !bridge_stack_bounds_for_sp(effective_sp, &stack_lower, &stack_upper) ||
        !ptr_in_ram_range(stack_lower, stack_upper - stack_lower)) {
        print_trace(
            "[BRIDGE][STACK] reject requested=0x%08X current=0x%08X "
            "outer_stop=0x%08X\n",
            requested_sp, current_sp, outer_stop_pc);
        return 0;
    }

    if (outer_stop_pc != 0u) {
        print_trace(
            "[BRIDGE][STACK] nested requested=0x%08X current=0x%08X "
            "selected=0x%08X outer_stop=0x%08X\n",
            requested_sp, current_sp, effective_sp, outer_stop_pc);
    }
    bridge_set_call_context(effective_sp);
    if (out_effective_sp)
        *out_effective_sp = effective_sp;
    return 1;
}

void bridge_save_ctrl_ctx(bridge_ctrl_ctx_t* ctx) {
    if (!ctx)
        return;
    ctx->usp = m68k_get_reg(NULL, M68K_REG_USP);
    ctx->isp = m68k_get_reg(NULL, M68K_REG_ISP);
    ctx->msp = m68k_get_reg(NULL, M68K_REG_MSP);
    ctx->a7 = m68k_get_reg(NULL, M68K_REG_A7);
    ctx->a6 = m68k_get_reg(NULL, M68K_REG_A6);
    ctx->sr = m68k_get_reg(NULL, M68K_REG_SR);
}

void bridge_restore_ctrl_ctx(const bridge_ctrl_ctx_t* ctx) {
    if (!ctx)
        return;
    m68k_set_reg(M68K_REG_USP, ctx->usp);
    m68k_set_reg(M68K_REG_ISP, ctx->isp);
    m68k_set_reg(M68K_REG_MSP, ctx->msp);
    m68k_set_reg(M68K_REG_A7, ctx->a7);
    m68k_set_reg(M68K_REG_A6, ctx->a6);
    m68k_set_reg(M68K_REG_SR, ctx->sr);
}

void bridge_save_stop_ctx(bridge_stop_ctx_t* ctx) {
    if (!ctx)
        return;
    ctx->pc = g_exec_stop_pc;
    ctx->hits = g_exec_stop_hits;
    ctx->last_hit_pc = g_exec_stop_last_hit_pc;
}

void bridge_restore_stop_ctx(const bridge_stop_ctx_t* ctx) {
    if (!ctx)
        return;
    g_exec_stop_pc = ctx->pc;
    g_exec_stop_hits = ctx->hits;
    g_exec_stop_last_hit_pc = ctx->last_hit_pc;
}

int bridge_stop_marker_hit(uint32_t marker_pc) {
    return marker_pc != 0u && g_exec_stop_hits != 0u;
}

int bridge_install_autoinit_vectors(uint32_t lib_base, uint32_t func_table,
                                    uint32_t first_lvo_slot,
                                    uint32_t max_entries, uint32_t entry_bias,
                                    uint32_t resident_stub_count) {
    uint32_t index;

    if (lib_base == 0 || func_table == 0 || max_entries == 0)
        return 0;
    if (first_lvo_slot == 0)
        first_lvo_slot = 1;

    if (func_table + 1 < RAM_SIZE && m68k_mem_rd16be_at(func_table) == 0xFFFFu) {
        uint32_t pos = func_table + 2;

        for (index = 1; index <= resident_stub_count; index++) {
            uint32_t vec_addr = lib_base - (index * 6u);
            if (vec_addr + 5 >= RAM_SIZE)
                break;
            g_ram[vec_addr + 0] = 0x4E;
            g_ram[vec_addr + 1] = 0x75;
            g_ram[vec_addr + 2] = 0x4E;
            g_ram[vec_addr + 3] = 0x71;
            g_ram[vec_addr + 4] = 0x4E;
            g_ram[vec_addr + 5] = 0x71;
        }

        for (index = 0; index < max_entries; index++) {
            int16_t  offset;
            uint32_t target;
            uint32_t vec_addr;
            if (pos + 1 >= RAM_SIZE)
                break;
            offset = (int16_t)m68k_mem_rd16be_at(pos);
            pos += 2;
            if (offset == (int16_t)-1)
                break;

            target = (uint32_t)((int32_t)func_table + (int32_t)offset +
                                (int32_t)entry_bias);
            if (target >= RAM_SIZE)
                break;

            vec_addr = lib_base - ((index + first_lvo_slot) * 6u);
            if (vec_addr + 5 >= RAM_SIZE)
                break;

            g_ram[vec_addr + 0] = 0x4E;
            g_ram[vec_addr + 1] = 0xF9;
            m68k_mem_wr32be_at(vec_addr + 2, target);
        }

        return (int)index;
    }

    for (index = 0; index < max_entries; index++) {
        uint32_t entry_addr = func_table + (index * 4u);
        uint32_t target;
        uint32_t vec_addr;
        if (entry_addr + 3 >= RAM_SIZE)
            break;

        target = m68k_mem_rd32be_at(entry_addr);
        if (target == 0xFFFFFFFFu || target == 0u)
            break;
        if (target >= RAM_SIZE)
            break;

        vec_addr = lib_base - ((index + first_lvo_slot) * 6u);
        if (vec_addr + 5 >= RAM_SIZE)
            break;

        g_ram[vec_addr + 0] = 0x4E;
        g_ram[vec_addr + 1] = 0xF9;
        m68k_mem_wr32be_at(vec_addr + 2, target);
    }

    return (int)index;
}

void bridge_apply_simple_data_init(uint32_t lib_base, uint32_t data_tab) {
    uint32_t pos = data_tab;
    unsigned guard = 0;

    if (lib_base == 0 || data_tab == 0 || data_tab >= RAM_SIZE)
        return;

    while (pos < RAM_SIZE && guard++ < 128) {
        uint8_t op = g_ram[pos++];
        if (op == 0x00) {
            break;
        }

        if (op == 0x80) {
            uint32_t off;
            uint32_t val;
            if (pos + 4 >= RAM_SIZE)
                break;
            off = g_ram[pos++];
            val = m68k_mem_rd32be_at(pos);
            pos += 4;
            if ((lib_base + off + 3) < RAM_SIZE) {
                m68k_mem_wr32be_at(lib_base + off, val);
            }
            continue;
        }

        if (op == 0x90) {
            uint32_t off;
            uint16_t val;
            if (pos + 2 >= RAM_SIZE)
                break;
            off = g_ram[pos++];
            val = m68k_mem_rd16be_at(pos);
            pos += 2;
            if ((lib_base + off + 1) < RAM_SIZE) {
                m68k_mem_wr16be_at(lib_base + off, val);
            }
            continue;
        }

        if (op == 0xA0) {
            uint32_t off;
            uint8_t  value;
            if (pos + 2 >= RAM_SIZE)
                break;
            off = g_ram[pos++];
            value = g_ram[pos++];
            pos++;
            if (lib_base + off < RAM_SIZE)
                g_ram[lib_base + off] = value;
            continue;
        }

        break;
    }
}

int bridge_call_abs_with_regs_ex(uint32_t exec_at, uint32_t call_sp,
                                 unsigned max_steps, unsigned cycles_per_step,
                                 uint32_t target, uint32_t d0, uint32_t d1,
                                 uint32_t a0, uint32_t a1, uint32_t a6,
                                 uint32_t* out_d0, uint32_t* out_a0) {
    uint8_t*          p;
    bridge_ctrl_ctx_t saved;
    bridge_stop_ctx_t outer_stop;
    void*             nested_cpu_context;
    unsigned          step;
    unsigned          idle_steps;
    uint32_t          activity_epoch;

    if (exec_at + 7u >= RAM_SIZE || cycles_per_step == 0u)
        return 0;

    p = &g_ram[exec_at];
    p[0] = 0x4E;
    p[1] = 0xB9;
    m68k_mem_wr32be_ptr(&p[2], target);
    bridge_write_stop_marker(p, 6u);

    bridge_save_stop_ctx(&outer_stop);
    if (!bridge_save_nested_cpu_context(outer_stop.pc, &nested_cpu_context)) {
        return 0;
    }

    g_exec_stop_hits = 0;
    g_exec_stop_last_hit_pc = 0;
    g_exec_stop_pc = exec_at + 6u;

    bridge_save_ctrl_ctx(&saved);

    m68k_set_reg(M68K_REG_D0, d0);
    m68k_set_reg(M68K_REG_D1, d1);
    m68k_set_reg(M68K_REG_A0, a0);
    m68k_set_reg(M68K_REG_A1, a1);
    m68k_set_reg(M68K_REG_A6, a6);
    if (!bridge_set_call_context_for_call(call_sp, outer_stop.pc, NULL)) {
        bridge_restore_ctrl_ctx(&saved);
        bridge_restore_nested_cpu_context(nested_cpu_context);
        bridge_restore_stop_ctx(&outer_stop);
        return 0;
    }
    m68k_set_reg(M68K_REG_PC, exec_at);
    activity_epoch = bridge_get_activity_epoch();

    for (step = 0, idle_steps = 0;
         max_steps == 0u || idle_steps < max_steps; step++, idle_steps++) {
        uint32_t pc;
        m68k_execute(cycles_per_step);
        pc = m68k_get_reg(NULL, M68K_REG_PC);
        if (bridge_activity_changed(&activity_epoch))
            idle_steps = 0;
        if (bridge_stop_marker_hit(exec_at + 6u))
            break;
        if (pc == 0 || pc >= RAM_SIZE)
            break;
    }

    if (out_d0)
        *out_d0 = m68k_get_reg(NULL, M68K_REG_D0);
    if (out_a0)
        *out_a0 = m68k_get_reg(NULL, M68K_REG_A0);
    bridge_restore_ctrl_ctx(&saved);
    {
        int returned = bridge_stop_marker_hit(exec_at + 6u);
        bridge_restore_nested_cpu_context(nested_cpu_context);
        bridge_restore_stop_ctx(&outer_stop);
        return returned;
    }
}

int bridge_call_abs_with_regs_d6(uint32_t exec_at, uint32_t call_sp,
                                 unsigned max_steps, unsigned cycles_per_step,
                                 uint32_t target, uint32_t d0, uint32_t d1,
                                 uint32_t d6, uint32_t a0, uint32_t a1,
                                 uint32_t a6, uint32_t* out_d0,
                                 uint32_t* out_a0) {
    uint32_t saved_d6 = m68k_get_reg(NULL, M68K_REG_D6);
    int      returned;

    m68k_set_reg(M68K_REG_D6, d6);
    returned = bridge_call_abs_with_regs_ex(
        exec_at, call_sp, max_steps, cycles_per_step, target, d0, d1, a0, a1,
        a6, out_d0, out_a0);
    m68k_set_reg(M68K_REG_D6, saved_d6);
    return returned;
}

int bridge_call_abs_with_regs_ex2(uint32_t exec_at, uint32_t call_sp,
                                  unsigned max_steps, unsigned cycles_per_step,
                                  uint32_t target, uint32_t d0, uint32_t d1,
                                  uint32_t d2, uint32_t a0, uint32_t a1,
                                  uint32_t a2, uint32_t a5, uint32_t a6,
                                  uint32_t* out_d0, uint32_t* out_a0,
                                  uint32_t timeout_ms,
                                  int*     out_budget_exhausted,
                                  int*     out_timed_out) {
    uint8_t*          p;
    bridge_ctrl_ctx_t saved;
    bridge_stop_ctx_t outer_stop;
    void*             nested_cpu_context;
    uint32_t          started_at_ms;
    unsigned          step;
    unsigned          idle_steps;
    uint32_t          activity_epoch;

    if (out_budget_exhausted)
        *out_budget_exhausted = 0;
    if (out_timed_out)
        *out_timed_out = 0;
    if (exec_at + 7u >= RAM_SIZE || cycles_per_step == 0u)
        return 0;

    p = &g_ram[exec_at];
    p[0] = 0x4E;
    p[1] = 0xB9;
    m68k_mem_wr32be_ptr(&p[2], target);
    bridge_write_stop_marker(p, 6u);

    bridge_save_stop_ctx(&outer_stop);
    if (!bridge_save_nested_cpu_context(outer_stop.pc, &nested_cpu_context)) {
        return 0;
    }

    g_exec_stop_hits = 0;
    g_exec_stop_last_hit_pc = 0;
    g_exec_stop_pc = exec_at + 6u;
    g_unimplemented_lvo_hit = 0;

    bridge_save_ctrl_ctx(&saved);

    m68k_set_reg(M68K_REG_D0, d0);
    m68k_set_reg(M68K_REG_D1, d1);
    m68k_set_reg(M68K_REG_D2, d2);
    m68k_set_reg(M68K_REG_A0, a0);
    m68k_set_reg(M68K_REG_A1, a1);
    m68k_set_reg(M68K_REG_A2, a2);
    m68k_set_reg(M68K_REG_A5, a5);
    m68k_set_reg(M68K_REG_A6, a6);
    if (!bridge_set_call_context_for_call(call_sp, outer_stop.pc, NULL)) {
        bridge_restore_ctrl_ctx(&saved);
        bridge_restore_nested_cpu_context(nested_cpu_context);
        bridge_restore_stop_ctx(&outer_stop);
        return 0;
    }
    m68k_set_reg(M68K_REG_PC, exec_at);
    started_at_ms = GetTickCount();
    activity_epoch = bridge_get_activity_epoch();

    for (step = 0, idle_steps = 0;
         max_steps == 0u || idle_steps < max_steps; step++, idle_steps++) {
        uint32_t pc;
        m68k_execute(cycles_per_step);
        pc = m68k_get_reg(NULL, M68K_REG_PC);
        if (bridge_activity_changed(&activity_epoch))
            idle_steps = 0;
        if (bridge_stop_marker_hit(exec_at + 6u))
            break;
        if (g_unimplemented_lvo_hit)
            break;
        if (pc == 0 || pc >= RAM_SIZE)
            break;
        if (timeout_ms > 0u && (step & 63u) == 63u &&
            GetTickCount() - started_at_ms >= timeout_ms) {
            if (out_timed_out)
                *out_timed_out = 1;
            break;
        }
    }

    if (out_d0)
        *out_d0 = m68k_get_reg(NULL, M68K_REG_D0);
    if (out_a0)
        *out_a0 = m68k_get_reg(NULL, M68K_REG_A0);
    if (out_budget_exhausted && max_steps > 0u &&
        !bridge_stop_marker_hit(exec_at + 6u) && idle_steps >= max_steps)
        *out_budget_exhausted = 1;
    bridge_restore_ctrl_ctx(&saved);
    {
        int returned = bridge_stop_marker_hit(exec_at + 6u);
        bridge_restore_nested_cpu_context(nested_cpu_context);
        bridge_restore_stop_ctx(&outer_stop);
        return returned;
    }
}

int bridge_call_abs_with_stack3_ex(uint32_t exec_at, uint32_t call_sp,
                                   unsigned max_steps, unsigned cycles_per_step,
                                   uint32_t target, uint32_t arg0,
                                   uint32_t arg1, uint32_t arg2, uint32_t d0,
                                   uint32_t a0, uint32_t a6, uint32_t* out_d0,
                                   uint32_t* out_a0) {
    uint8_t*          p;
    bridge_ctrl_ctx_t saved;
    bridge_stop_ctx_t outer_stop;
    void*             nested_cpu_context;
    unsigned          step;
    unsigned          idle_steps;
    uint32_t          activity_epoch;

    if (exec_at + 29u >= RAM_SIZE || cycles_per_step == 0u)
        return 0;

    p = &g_ram[exec_at];
    p[0] = 0x2F;
    p[1] = 0x3C;
    m68k_mem_wr32be_ptr(&p[2], arg2);
    p[6] = 0x2F;
    p[7] = 0x3C;
    m68k_mem_wr32be_ptr(&p[8], arg1);
    p[12] = 0x2F;
    p[13] = 0x3C;
    m68k_mem_wr32be_ptr(&p[14], arg0);
    p[18] = 0x4E;
    p[19] = 0xB9;
    m68k_mem_wr32be_ptr(&p[20], target);
    p[24] = 0x4F;
    p[25] = 0xEF;
    p[26] = 0x00;
    p[27] = 0x0C;
    bridge_write_stop_marker(p, 28u);

    bridge_save_stop_ctx(&outer_stop);
    if (!bridge_save_nested_cpu_context(outer_stop.pc, &nested_cpu_context)) {
        return 0;
    }

    g_exec_stop_hits = 0;
    g_exec_stop_last_hit_pc = 0;
    g_exec_stop_pc = exec_at + 28u;

    bridge_save_ctrl_ctx(&saved);

    m68k_set_reg(M68K_REG_D0, d0);
    m68k_set_reg(M68K_REG_A0, a0);
    m68k_set_reg(M68K_REG_A6, a6);
    if (!bridge_set_call_context_for_call(call_sp, outer_stop.pc, NULL)) {
        bridge_restore_ctrl_ctx(&saved);
        bridge_restore_nested_cpu_context(nested_cpu_context);
        bridge_restore_stop_ctx(&outer_stop);
        return 0;
    }
    m68k_set_reg(M68K_REG_PC, exec_at);
    activity_epoch = bridge_get_activity_epoch();

    for (step = 0, idle_steps = 0;
         max_steps == 0u || idle_steps < max_steps; step++, idle_steps++) {
        uint32_t pc;
        m68k_execute(cycles_per_step);
        pc = m68k_get_reg(NULL, M68K_REG_PC);
        if (bridge_activity_changed(&activity_epoch))
            idle_steps = 0;
        if (bridge_stop_marker_hit(exec_at + 28u))
            break;
        if (pc == 0 || pc >= RAM_SIZE)
            break;
    }

    if (out_d0)
        *out_d0 = m68k_get_reg(NULL, M68K_REG_D0);
    if (out_a0)
        *out_a0 = m68k_get_reg(NULL, M68K_REG_A0);
    bridge_restore_ctrl_ctx(&saved);
    {
        int returned = bridge_stop_marker_hit(exec_at + 28u);
        bridge_restore_nested_cpu_context(nested_cpu_context);
        bridge_restore_stop_ctx(&outer_stop);
        return returned;
    }
}

uint32_t bridge_call_hook_pkt(uint32_t exec_at, uint32_t call_sp,
                              uint32_t entry, uint32_t hook, uint32_t object,
                              uint32_t message, unsigned max_steps,
                              unsigned cycles_per_step) {
    uint8_t*          p;
    bridge_ctrl_ctx_t saved;
    bridge_stop_ctx_t outer_stop;
    void*             nested_cpu_context;
    uint32_t          ret;
    unsigned          step;
    unsigned          idle_steps;
    uint32_t          activity_epoch;

    if (exec_at + 7u >= RAM_SIZE || !ptr_in_ram_range(entry, 2) ||
        cycles_per_step == 0u) {
        return 0;
    }

    p = &g_ram[exec_at];
    p[0] = 0x4E;
    p[1] = 0xB9;
    m68k_mem_wr32be_ptr(&p[2], entry);
    bridge_write_stop_marker(p, 6u);

    bridge_save_stop_ctx(&outer_stop);
    if (!bridge_save_nested_cpu_context(outer_stop.pc, &nested_cpu_context)) {
        return 0;
    }

    g_exec_stop_hits = 0;
    g_exec_stop_last_hit_pc = 0;
    g_exec_stop_pc = exec_at + 6u;

    bridge_save_ctrl_ctx(&saved);

    m68k_set_reg(M68K_REG_A0, hook);
    m68k_set_reg(M68K_REG_A1, message);
    m68k_set_reg(M68K_REG_A2, object);
    if (!bridge_set_call_context_for_call(call_sp, outer_stop.pc, NULL)) {
        bridge_restore_ctrl_ctx(&saved);
        bridge_restore_nested_cpu_context(nested_cpu_context);
        bridge_restore_stop_ctx(&outer_stop);
        return 0;
    }
    m68k_set_reg(M68K_REG_PC, exec_at);
    activity_epoch = bridge_get_activity_epoch();

    for (step = 0, idle_steps = 0;
         max_steps == 0u || idle_steps < max_steps; step++, idle_steps++) {
        uint32_t pc;
        m68k_execute(cycles_per_step);
        pc = m68k_get_reg(NULL, M68K_REG_PC);
        if (bridge_activity_changed(&activity_epoch))
            idle_steps = 0;
        if (bridge_stop_marker_hit(exec_at + 6u))
            break;
        if (pc == 0 || pc >= RAM_SIZE)
            break;
    }

    ret = m68k_get_reg(NULL, M68K_REG_D0);

    bridge_restore_ctrl_ctx(&saved);
    bridge_restore_nested_cpu_context(nested_cpu_context);
    bridge_restore_stop_ctx(&outer_stop);

    return ret;
}
