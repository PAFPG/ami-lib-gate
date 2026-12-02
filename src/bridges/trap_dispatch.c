#include "m68k.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

uint32_t g_trap15_hits = 0;
uint32_t g_exec_stop_pc = 0;
uint32_t g_exec_stop_hits = 0;
uint32_t g_exec_stop_last_hit_pc = 0;
int      g_unimplemented_lvo_hit = 0;
uint32_t g_last_exec_pc = 0;
uint32_t g_prev_exec_pc = 0;

void m68k_instruction_hook(unsigned int pc_arg) {
    uint32_t pc = (uint32_t)pc_arg;
    g_prev_exec_pc = g_last_exec_pc;
    g_last_exec_pc = pc;

    if (g_trace_enabled && pc >= RAM_SIZE) {
        print_trace(
            "[M68K][WARN] invalid PC=0x%08X from 0x%08X A7=0x%08X "
            "A0=0x%08X A1=0x%08X\n",
            pc, g_prev_exec_pc, m68k_get_reg(NULL, M68K_REG_A7),
            m68k_get_reg(NULL, M68K_REG_A0),
            m68k_get_reg(NULL, M68K_REG_A1));
    }

    if (g_trace_enabled && pc >= 0x0061E7C0u && pc < 0x0061E840u) {
        print_trace(
            "[M68K][CALLER] pc=0x%08X op=0x%04X next=0x%04X "
            "A0=0x%08X A1=0x%08X A2=0x%08X A6=0x%08X A7=0x%08X\n",
            pc, m68k_mem_rd16be_at(pc), m68k_mem_rd16be_at(pc + 2u),
            m68k_get_reg(NULL, M68K_REG_A0),
            m68k_get_reg(NULL, M68K_REG_A1),
            m68k_get_reg(NULL, M68K_REG_A2),
            m68k_get_reg(NULL, M68K_REG_A6),
            m68k_get_reg(NULL, M68K_REG_A7));
    }

    if (g_trace_enabled && pc >= 0x006136C0u && pc < 0x006136E0u) {
        print_trace(
            "[M68K][RETURN] pc=0x%08X op=0x%04X next=0x%04X "
            "A0=0x%08X A4=0x%08X A5=0x%08X A6=0x%08X A7=0x%08X "
            "stack0=0x%08X stack4=0x%08X field=0x%08X\n",
            pc, m68k_mem_rd16be_at(pc), m68k_mem_rd16be_at(pc + 2u),
            m68k_get_reg(NULL, M68K_REG_A0),
            m68k_get_reg(NULL, M68K_REG_A4),
            m68k_get_reg(NULL, M68K_REG_A5),
            m68k_get_reg(NULL, M68K_REG_A6),
            m68k_get_reg(NULL, M68K_REG_A7),
            ptr_in_ram_range(m68k_get_reg(NULL, M68K_REG_A7), 4u)
                ? m68k_mem_rd32be_at(m68k_get_reg(NULL, M68K_REG_A7))
                : 0u,
            ptr_in_ram_range(m68k_get_reg(NULL, M68K_REG_A7) + 4u, 4u)
                ? m68k_mem_rd32be_at(m68k_get_reg(NULL, M68K_REG_A7) + 4u)
                : 0u,
            m68k_get_reg(NULL, M68K_REG_A4) >= 516u &&
                    ptr_in_ram_range(m68k_get_reg(NULL, M68K_REG_A4) - 516u,
                                     4u)
                ? m68k_mem_rd32be_at(m68k_get_reg(NULL, M68K_REG_A4) -
                                     516u)
                : 0u);
    }

    if (g_trace_enabled && pc >= 0x00611090u && pc < 0x006110D8u) {
        uint32_t a4 = m68k_get_reg(NULL, M68K_REG_A4);
        print_trace(
            "[M68K][STARTUP] pc=0x%08X op=0x%04X next=0x%04X "
            "A4=0x%08X D0=0x%08X d4=0x%08X d44=0x%08X d48=0x%08X "
            "d516=0x%08X\n",
            pc, m68k_mem_rd16be_at(pc), m68k_mem_rd16be_at(pc + 2u),
            a4, m68k_get_reg(NULL, M68K_REG_D0),
            ptr_in_ram_range(a4 - 4u, 4u) ? m68k_mem_rd32be_at(a4 - 4u)
                                          : 0u,
            ptr_in_ram_range(a4 - 44u, 4u)
                ? m68k_mem_rd32be_at(a4 - 44u)
                : 0u,
            ptr_in_ram_range(a4 - 48u, 4u)
                ? m68k_mem_rd32be_at(a4 - 48u)
                : 0u,
            ptr_in_ram_range(a4 - 516u, 4u)
                ? m68k_mem_rd32be_at(a4 - 516u)
                : 0u);
    }

    if (g_trace_enabled && pc >= 0x00612270u && pc < 0x006122B0u) {
        uint32_t a4 = m68k_get_reg(NULL, M68K_REG_A4);
        print_trace(
            "[M68K][INIT] pc=0x%08X op=0x%04X next=0x%04X "
            "A4=0x%08X D0=0x%08X d516=0x%08X\n",
            pc, m68k_mem_rd16be_at(pc), m68k_mem_rd16be_at(pc + 2u),
            a4, m68k_get_reg(NULL, M68K_REG_D0),
            ptr_in_ram_range(a4 - 516u, 4u)
                ? m68k_mem_rd32be_at(a4 - 516u)
                : 0u);
    }

    if (pc == 0) {
        uint32_t sp = m68k_get_reg(NULL, M68K_REG_A7);
        uint32_t stack_0 = 0;
        uint32_t stack_4 = 0;
        if (ptr_in_ram_range(sp, 8u)) {
            stack_0 = m68k_mem_rd32be_at(sp);
            stack_4 = m68k_mem_rd32be_at(sp + 4u);
        }
        print_trace(
            "[M68K][WARN] null PC reached from 0x%08X A7=0x%08X "
            "stack=[0x%08X,0x%08X] A0=0x%08X A1=0x%08X\n",
            g_prev_exec_pc, sp, stack_0, stack_4,
            m68k_get_reg(NULL, M68K_REG_A0),
            m68k_get_reg(NULL, M68K_REG_A1));
        m68k_end_timeslice();
        return;
    }

    if (trap_try_handle_exec_setfunction_thunk(pc)) {
        m68k_end_timeslice();
        return;
    }
    if (pc >= EXEC_FAKE_BASE - 4096u && pc <= TIMER_FAKE_BASE &&
        trap_try_handle_vector_dispatch(pc))
        return;
    if (g_exec_stop_pc && pc == g_exec_stop_pc &&
        trap_try_handle_stop_marker(pc))
        return;
    if (pc == XFD_SCAN_HOOK_STUB_ADDR && trap_try_handle_xfd_scan_hook(pc))
        return;
    if (pc == TRAP15_HANDLER && trap_try_handle_svc_dispatch(pc))
        return;
}
