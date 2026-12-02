#include "m68k.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

#include <stdio.h>

static int is_plausible_ret_pc(uint32_t pc) {
    if ((pc & 1u) != 0)
        return 0;
    if (pc < 0x00000400)
        return 0;
    if (pc >= RAM_SIZE)
        return 0;
    return 1;
}

void trap_emulate_vector_return(uint32_t vector_pc, uint32_t d0_ret) {
    uint32_t sp = m68k_get_reg(NULL, M68K_REG_A7);
    uint32_t ret_pc = 0;
    int      valid_frame = 0;

    if (sp >= 4 && (sp + 3) < RAM_SIZE) {
        ret_pc = m68k_mem_rd32be_at(sp);
        valid_frame = is_plausible_ret_pc(ret_pc);
    }

    m68k_set_reg(M68K_REG_D0, d0_ret);

    if (valid_frame) {
        m68k_set_reg(M68K_REG_A7, sp + 4);
        m68k_set_reg(M68K_REG_PC, ret_pc);
        return;
    }

    print_trace(
        "[TRACE][WARN] invalid return frame at vectorPC=0x%08X A7=0x%08X "
        "retPC=0x%08X, forcing controlled return\n",
        vector_pc, sp, ret_pc);

    if (g_exec_stop_pc && g_exec_stop_pc < RAM_SIZE) {
        m68k_set_reg(M68K_REG_PC, g_exec_stop_pc);
    } else {
        m68k_set_reg(M68K_REG_PC, TRAP15_HANDLER + 2);
    }
}

void trap_log_private_lvo_trace(int32_t lvo, uint32_t pc,
                                const trap_regs_t* regs) {
    uint32_t ret_pc = 0;
    if (regs->a7 + 3 < RAM_SIZE) {
        ret_pc = m68k_mem_rd32be_at(regs->a7);
    }

    print_trace(
        "[TRACE] private LVO %d callerPC=0x%08X A7=0x%08X retPC=0x%08X "
        "A0=0x%08X A1=0x%08X D0=0x%08X D1=0x%08X\n",
        lvo, pc, regs->a7, ret_pc, regs->a0, regs->a1, regs->d0,
        regs->d1);

    if (pc + 7 < RAM_SIZE) {
        print_trace(
            "[TRACE] caller bytes: %02X %02X %02X %02X %02X %02X %02X %02X\n",
            g_ram[pc], g_ram[pc + 1], g_ram[pc + 2], g_ram[pc + 3], g_ram[pc + 4],
            g_ram[pc + 5], g_ram[pc + 6], g_ram[pc + 7]);
    }
}

void trap_read_regs(trap_regs_t* regs) {
    regs->a0 = m68k_get_reg(NULL, M68K_REG_A0);
    regs->a1 = m68k_get_reg(NULL, M68K_REG_A1);
    regs->a2 = m68k_get_reg(NULL, M68K_REG_A2);
    regs->a3 = m68k_get_reg(NULL, M68K_REG_A3);
    regs->a7 = m68k_get_reg(NULL, M68K_REG_A7);
    regs->d0 = m68k_get_reg(NULL, M68K_REG_D0);
    regs->d1 = m68k_get_reg(NULL, M68K_REG_D1);
    regs->d2 = m68k_get_reg(NULL, M68K_REG_D2);
    regs->d3 = m68k_get_reg(NULL, M68K_REG_D3);
}

int trap_try_handle_stop_marker(uint32_t pc) {
    if (g_exec_stop_pc && pc == g_exec_stop_pc) {
        g_exec_stop_hits++;
        g_exec_stop_last_hit_pc = pc;
        print_trace("[HOOK] stop marker hit @0x%08X (hits=%u)\n", pc,
                    g_exec_stop_hits);
        m68k_end_timeslice();
        return 1;
    }
    return 0;
}

int trap_try_handle_xfd_scan_hook(uint32_t pc) {
    uint32_t hook_ptr;
    int      ret;

    if (pc != XFD_SCAN_HOOK_STUB_ADDR) {
        return 0;
    }

    hook_ptr = m68k_get_reg(NULL, M68K_REG_A0);
    ret = xfd_handle_scan_hook(hook_ptr);
    print_trace("[HOOK] XFD scan hook @0x%08X hook=0x%08X ret=%d\n", pc, hook_ptr,
                ret);
    trap_emulate_vector_return(pc, (uint32_t)ret);
    m68k_end_timeslice();
    return 1;
}
