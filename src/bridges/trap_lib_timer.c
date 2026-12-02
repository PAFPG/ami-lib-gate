#include "m68k.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

static uint32_t g_timer_fake_secs = 0u;
static uint32_t g_timer_fake_micros = 0u;

int trap_handle_timer_vector(int32_t lvo, uint32_t pc,
                             const trap_regs_t* regs) {
    if (lvo == -66) {
        if (ptr_in_ram_range(regs->a0, 8u)) {
            m68k_mem_wr32be_at(regs->a0, g_timer_fake_secs);
            m68k_mem_wr32be_at(regs->a0 + 4u, g_timer_fake_micros);
        }

        g_timer_fake_micros += 20000u;
        while (g_timer_fake_micros >= 1000000u) {
            g_timer_fake_micros -= 1000000u;
            g_timer_fake_secs++;
        }

        print_trace("[TIMERVEC] GetSysTime(tv=0x%08X) -> %u.%06u\n",
                    regs->a0, (unsigned)g_timer_fake_secs,
                    (unsigned)g_timer_fake_micros);
        trap_emulate_vector_return(pc, 0);
        return 1;
    }

    if (lvo != -48) {
        return 0;
    }

    if (ptr_in_ram_range(regs->a1 + 30u, 2u)) {
        m68k_mem_wr16be_at(regs->a1 + 30u, 0u);
    }
    if (ptr_in_ram_range(regs->a1 + 32u, 4u)) {
        m68k_mem_wr32be_at(regs->a1 + 32u, 0u);
    }

    print_trace("[TIMERVEC] BeginIO(io=0x%08X) -> completed\n", regs->a1);
    trap_emulate_vector_return(pc, regs->d0);
    return 1;
}
