#include "bridge_utils.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

#include <stdio.h>

static uint32_t g_intuition_fake_secs = 0u;
static uint32_t g_intuition_fake_micros = 0u;

static void log_display_alert(uint32_t alert_num, uint32_t body_ptr,
                              uint32_t height) {
    print_trace("[INTUITION] DisplayAlert(alert=0x%08X body=0x%08X height=%u)\n",
                alert_num, body_ptr, height);

    if (body_ptr == 0 || body_ptr >= RAM_SIZE) {
        print_trace("[INTUITION] DisplayAlert body pointer invalid\n");
    }
}

void xpk_progress_console_begin(int is_unpack) { (void)is_unpack; }

void xpk_progress_console_finalize(int success) { (void)success; }

int trap_handle_intuition_vector(int32_t lvo, uint32_t pc,
                                 const trap_regs_t* regs) {
    if (lvo == -84) {
        if (ptr_in_ram_range(regs->a0, 4u)) {
            m68k_mem_wr32be_at(regs->a0, g_intuition_fake_secs);
        }
        if (ptr_in_ram_range(regs->a1, 4u)) {
            m68k_mem_wr32be_at(regs->a1, g_intuition_fake_micros);
        }

        g_intuition_fake_micros += 20000u;
        while (g_intuition_fake_micros >= 1000000u) {
            g_intuition_fake_micros -= 1000000u;
            g_intuition_fake_secs++;
        }

        trap_emulate_vector_return(pc, 0);
        return 1;
    }

    if (lvo == -90) {
        log_display_alert(regs->d0, regs->a0, regs->d1);
        print_trace("[EXECVEC:intuition] DisplayAlert handled -> D0=1\n");
        trap_emulate_vector_return(pc, 1);
        return 1;
    }

    if (lvo == -510) {
        xpk_note_password_request();
        print_trace("[EXECVEC:intuition] LockPubScreen headless -> D0=0\n");
        trap_emulate_vector_return(pc, 0);
        return 1;
    }

    if (lvo == -516) {
        print_trace("[EXECVEC:intuition] UnlockPubScreen headless no-op\n");
        trap_emulate_vector_return(pc, 0);
        return 1;
    }
    if (g_trace_enabled) {
        print_trace(
            "[EXECVEC:intuition] unhandled LVO=%d A0=0x%08X "
            "A1=0x%08X A2=0x%08X D0=0x%08X D1=0x%08X\n",
            (int)lvo, regs->a0, regs->a1, regs->a2, regs->d0, regs->d1);
    }
    return 0;
}
