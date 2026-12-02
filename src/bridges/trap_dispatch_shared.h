#pragma once

#include <stdint.h>

typedef struct
{
    uint32_t a0;
    uint32_t a1;
    uint32_t a2;
    uint32_t a3;
    uint32_t a7;
    uint32_t d0;
    uint32_t d1;
    uint32_t d2;
    uint32_t d3;
} trap_regs_t;

extern uint32_t g_trap15_hits;
extern uint32_t g_exec_stop_pc;
extern uint32_t g_exec_stop_hits;
extern uint32_t g_exec_stop_last_hit_pc;
extern int      g_unimplemented_lvo_hit;
extern uint32_t g_last_added_library_base;

void trap_read_regs(trap_regs_t* regs);
void trap_emulate_vector_return(uint32_t vector_pc, uint32_t d0_ret);
void trap_log_private_lvo_trace(int32_t lvo, uint32_t pc,
                                const trap_regs_t* regs);
int  trap_try_handle_stop_marker(uint32_t pc);
int  trap_try_handle_xfd_scan_hook(uint32_t pc);

int trap_try_handle_vector_dispatch(uint32_t pc);
int trap_try_handle_exec_setfunction_thunk(uint32_t pc);
int trap_try_handle_svc_dispatch(uint32_t pc);

int      trap_handle_exec_vector(int32_t lvo, uint32_t pc, const trap_regs_t* regs);
int      trap_handle_graphics_vector(int32_t lvo, uint32_t pc,
                                     const trap_regs_t* regs);
int      trap_handle_timer_vector(int32_t lvo, uint32_t pc,
                                  const trap_regs_t* regs);
int      trap_handle_intuition_vector(int32_t lvo, uint32_t pc,
                                      const trap_regs_t* regs);
int      trap_handle_dos_vector(int32_t lvo, uint32_t pc, const trap_regs_t* regs);
int      trap_handle_utility_vector(int32_t lvo, uint32_t pc,
                                    const trap_regs_t* regs);
int      trap_handle_locale_vector(int32_t lvo, uint32_t pc,
                                   const trap_regs_t* regs);
uint32_t dos_open_host_output(const char* host_path);
int      dos_close_host_file(uint32_t bptr);

int32_t svc_allocmem(uint32_t size, uint32_t flags);
int32_t svc_freemem(uint32_t addr);
int32_t svc_create_private_pool(uint32_t mem_flags, uint32_t puddle_size,
                                uint32_t thresh_size);
int32_t svc_delete_private_pool(uint32_t pool_addr);
int32_t svc_alloc_pooled(uint32_t pool_addr, uint32_t size);
int32_t svc_free_pooled(uint32_t pool_addr, uint32_t addr, uint32_t size);
int32_t svc_openlibrary(uint32_t name_68k, uint32_t ver);
int     xfd_handle_scan_hook(uint32_t hook_ptr_68k);
int32_t svc_closelibrary(uint32_t lib_base);
int     xvs_recognize_bootblock(uint32_t buf_68k, uint32_t len);
