#include "m68k.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

int trap_try_handle_svc_dispatch(uint32_t pc) {
    trap_regs_t regs;
    int32_t     ret = 0;

    if (pc != TRAP15_HANDLER) {
        return 0;
    }

    g_trap15_hits++;
    trap_read_regs(&regs);

    print_trace(
        "[TRAP] hit @0x%08X SVC=0x%X A0=0x%08X A1=0x%08X D1=0x%08X D2=0x%08X\n",
        pc, regs.d0, regs.a0, regs.a1, regs.d1, regs.d2);

    switch (regs.d0) {
        case SVC_EXEC_AllocMem:
            print_trace("[TRAP] SVC_EXEC_AllocMem size=%u flags=0x%X\n", regs.d1,
                        regs.d2);
            ret = svc_allocmem(regs.d1, regs.d2);
            break;

        case SVC_EXEC_FreeMem:
            print_trace("[TRAP] SVC_EXEC_FreeMem addr=0x%08X\n", regs.a0);
            ret = svc_freemem(regs.a0);
            break;

        case SVC_EXEC_OpenLibrary:
            print_trace("[TRAP] SVC_EXEC_OpenLibrary namePtr=0x%08X ver=%u\n", regs.a1,
                        regs.d1);
            ret = svc_openlibrary(regs.a1, regs.d1);
            break;

        case SVC_XVS_RECOG_BOOT:
            print_trace("[TRAP] SVC_XVS_RECOG_BOOT buf=0x%08X len=%u\n", regs.a0,
                        regs.d1);
            ret = xvs_recognize_bootblock(regs.a0, regs.d1);
            break;

        case SVC_XFD_SCAN_HOOK:
            print_trace("[TRAP] SVC_XFD_SCAN_HOOK hook=0x%08X\n", regs.a0);
            ret = xfd_handle_scan_hook(regs.a0);
            break;

        default:
            print_trace("[TRAP] Unknown SVC 0x%X (A0=%08X A1=%08X D1=%08X D2=%08X)\n",
                        regs.d0, regs.a0, regs.a1, regs.d1, regs.d2);
            ret = 0;
            break;
    }

    m68k_set_reg(M68K_REG_D0, (uint32_t)ret);
    print_trace("[TRAP] return D0=0x%08X (%d)\n", (uint32_t)ret, ret);
    return 1;
}
