#include "lvo_registry.h"
#include "m68k.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

#include <stdio.h>

typedef int (*trap_vector_handler_t)(int32_t lvo, uint32_t pc,
                                     const trap_regs_t* regs);

typedef struct
{
    uint32_t              base;
    const char*           short_name;
    const char*           library_name;
    trap_vector_handler_t handler;
} trap_vector_library_t;

static const trap_vector_library_t g_vector_libraries[] = {
  {EXEC_FAKE_BASE, "exec", "exec.library", trap_handle_exec_vector},
  {GRAPHICS_FAKE_BASE, "graphics", "graphics.library",
   trap_handle_graphics_vector},
  {TIMER_FAKE_BASE, "timer", "timer.device", trap_handle_timer_vector},
  {INTUITION_FAKE_BASE, "intuition", "intuition.library",
   trap_handle_intuition_vector},
  {DOS_FAKE_BASE, "dos", "dos.library", trap_handle_dos_vector},
  {UTILITY_FAKE_BASE, "utility", "utility.library",
   trap_handle_utility_vector},
  {LOCALE_FAKE_BASE, "locale", "locale.library", trap_handle_locale_vector},
};

static int is_pc_in_vector_window(uint32_t pc, uint32_t base) {
    return (pc <= base && pc >= (base - 4096));
}

static const trap_vector_library_t* vector_library_for_base(uint32_t base) {
    unsigned i;
    for (i = 0; i < (sizeof(g_vector_libraries) / sizeof(g_vector_libraries[0]));
         i++) {
        if (g_vector_libraries[i].base == base) {
            return &g_vector_libraries[i];
        }
    }
    return NULL;
}

static const trap_vector_library_t* vector_library_for_pc(uint32_t pc) {
    unsigned i;
    for (i = 0; i < (sizeof(g_vector_libraries) / sizeof(g_vector_libraries[0]));
         i++) {
        if (is_pc_in_vector_window(pc, g_vector_libraries[i].base)) {
            return &g_vector_libraries[i];
        }
    }
    return NULL;
}

static const char* library_name_for_base(uint32_t base) {
    const trap_vector_library_t* lib = vector_library_for_base(base);
    if (lib) {
        return lib->library_name;
    }
    return "unknown.library";
}

static const char* caller_name_for_pc(uint32_t pc) {
    const trap_vector_library_t* lib = vector_library_for_pc(pc);
    if (lib) {
        return lib->library_name;
    }
    if (pc >= g_hunk_load_start && pc < g_hunk_load_end) {
        if (g_active_flow_name[0]) {
            return g_active_flow_name;
        }
        return "hunk-code";
    }
    return "68k-code";
}

int trap_try_handle_vector_dispatch(uint32_t pc) {
    unsigned i;

    for (i = 0; i < (sizeof(g_vector_libraries) / sizeof(g_vector_libraries[0]));
         i++) {
        const trap_vector_library_t* lib = &g_vector_libraries[i];
        trap_regs_t                  regs;
        int32_t                      lvo;
        uint32_t                     ret_pc = 0;
        const char*                  target_library;
        const char*                  target_function;
        const char*                  requester;
        const char*                  shown_function;

        if (!is_pc_in_vector_window(pc, lib->base)) {
            continue;
        }

        trap_read_regs(&regs);
        lvo = (int32_t)pc - (int32_t)lib->base;

        if ((regs.a7 + 3) < RAM_SIZE) {
            ret_pc = m68k_mem_rd32be_at(regs.a7);
        }

        target_library = library_name_for_base(lib->base);
        target_function = lvo_registry_lookup(target_library, lvo);
        shown_function = target_function ? target_function : "<missing-lvo>";
        requester = caller_name_for_pc(ret_pc);

        if (!(lib->base == EXEC_FAKE_BASE && (lvo == -198 || lvo == -210))) {
            print_trace(
                "[CALL] %s -> %s @ %s (A0=%08X A1=%08X A2=%08X A3=%08X "
                "A7=%08X RET=%08X D0=%08X D1=%08X D2=%08X D3=%08X)\n",
                requester, target_library, shown_function, regs.a0, regs.a1,
                regs.a2, regs.a3, regs.a7, ret_pc, regs.d0, regs.d1,
                regs.d2, regs.d3);
        }

        if (lib->handler(lvo, pc, &regs)) {
            m68k_end_timeslice();
            return 1;
        }

        if (g_ignore_missing_lvo) {
            print_trace(
                "[EXECVEC:%s][WARN] unimplemented LVO %d (%s) -> "
                "passthrough D0=0x%08X\n",
                lib->short_name, lvo, shown_function, regs.d0);
            trap_emulate_vector_return(pc, regs.d0);
            m68k_end_timeslice();
            return 1;
        }

        fprintf(stderr,
                "[emulation] error: unimplemented LVO %s/%s (%d), requested by "
                "%s\n",
                target_library, shown_function, lvo, requester);
        g_unimplemented_lvo_hit = 1;
        m68k_set_reg(M68K_REG_PC, 0);
        m68k_end_timeslice();
        return 1;
    }

    return 0;
}
