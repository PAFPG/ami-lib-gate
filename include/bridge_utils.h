#ifndef BRIDGE_UTILS_H
#define BRIDGE_UTILS_H

#include <stdint.h>

typedef struct
{
    uint32_t usp;
    uint32_t isp;
    uint32_t msp;
    uint32_t a7;
    uint32_t a6;
    uint32_t sr;
} bridge_ctrl_ctx_t;

typedef struct
{
    uint32_t pc;
    uint32_t hits;
    uint32_t last_hit_pc;
} bridge_stop_ctx_t;

enum
{
    BRIDGE_CYCLES_PER_STEP_FAST = 1u,
    BRIDGE_CYCLES_PER_STEP_DEFAULT = 128u,
    BRIDGE_CYCLES_PER_STEP_XFD_DECRUNCH = 256u,
    BRIDGE_CYCLES_PER_STEP_EXE = 2000u
};

enum
{
    BRIDGE_FORMAT_BUFFER_SIZE = 4096u
};

enum
{
    BRIDGE_MAX_CYCLES_DEFAULT = 128000000u,
    BRIDGE_MAX_CYCLES_XFD_DECRUNCH_DEFAULT = 128000000u,
    BRIDGE_MAX_STEPS_XFD_OPEN = 200000u,
    BRIDGE_MAX_STEPS_XFD_DEFAULT = 8192u,
    BRIDGE_MAX_STEPS_XPK_LVO = 60000000u,
    BRIDGE_MAX_STEPS_FILEID = 2000000u,
    BRIDGE_MAX_STEPS_XAD_RECOG = 2000000u,
    BRIDGE_MAX_STEPS_XAD_DISKINFO = 2000000u,
    BRIDGE_MAX_STEPS_XAD_UNARC_IDLE = 60000000u,
    BRIDGE_MAX_STEPS_XAD_DEFAULT = 300000u,
    BRIDGE_MAX_STEPS_XAD_UNARC_HARD_CAP = 400000000u,
    BRIDGE_MAX_STEPS_EXE_DEFAULT = 4000u,
    BRIDGE_TIMEOUT_MS_EXE_DEFAULT = 30000u,
    BRIDGE_MAX_STEPS_RUN_UNTIL_MARKER_DEFAULT = 2000u
};

enum
{
    BRIDGE_STOP_MARKER_OP0_NOP = 0x4Eu,
    BRIDGE_STOP_MARKER_OP1_NOP = 0x71u,
    BRIDGE_STOP_MARKER_OP0_ILLEGAL = 0x4Au,
    BRIDGE_STOP_MARKER_OP1_ILLEGAL = 0xFCu
};

enum
{
    BRIDGE_NESTED_STACK_FIRST_TOP = 0x000C0000u,
    BRIDGE_NESTED_STACK_LOWEST_TOP = 0x00090000u,
    BRIDGE_NESTED_STACK_STRIDE = 0x00010000u
};

unsigned bridge_steps_from_cycles(uint32_t cycles_budget,
                                  unsigned cycles_per_step);
unsigned bridge_steps_from_override_or_steps(uint32_t override_cycles,
                                             unsigned default_steps,
                                             unsigned cycles_per_step);
unsigned bridge_steps_from_override_or_cycles(uint32_t override_cycles,
                                              uint32_t default_cycles,
                                              unsigned cycles_per_step);
uint32_t bridge_get_activity_epoch(void);
void     bridge_note_activity(void);
int      bridge_activity_changed(uint32_t* last_epoch);
int      bridge_resolve_call_sp(uint32_t requested_sp, uint32_t current_sp,
                                uint32_t outer_stop_pc, uint32_t* out_sp);
int      bridge_stack_bounds_for_sp(uint32_t sp, uint32_t* out_lower,
                                    uint32_t* out_upper);

void     bridge_set_call_context(uint32_t sp);
int      bridge_set_call_context_for_call(uint32_t  requested_sp,
                                          uint32_t  outer_stop_pc,
                                          uint32_t* out_effective_sp);
void     bridge_save_ctrl_ctx(bridge_ctrl_ctx_t* ctx);
void     bridge_restore_ctrl_ctx(const bridge_ctrl_ctx_t* ctx);
void     bridge_save_stop_ctx(bridge_stop_ctx_t* ctx);
void     bridge_restore_stop_ctx(const bridge_stop_ctx_t* ctx);
int      bridge_stop_marker_hit(uint32_t marker_pc);
int      bridge_install_autoinit_vectors(uint32_t lib_base, uint32_t func_table,
                                         uint32_t first_lvo_slot,
                                         uint32_t max_entries, uint32_t entry_bias,
                                         uint32_t resident_stub_count);
void     bridge_apply_simple_data_init(uint32_t lib_base, uint32_t data_tab);
int      bridge_call_abs_with_regs_ex(uint32_t exec_at, uint32_t call_sp,
                                      unsigned max_steps, unsigned cycles_per_step,
                                      uint32_t target, uint32_t d0, uint32_t d1,
                                      uint32_t a0, uint32_t a1, uint32_t a6,
                                      uint32_t* out_d0, uint32_t* out_a0);
int      bridge_call_abs_with_regs_d6(uint32_t exec_at, uint32_t call_sp,
                                      unsigned max_steps, unsigned cycles_per_step,
                                      uint32_t target, uint32_t d0, uint32_t d1,
                                      uint32_t d6, uint32_t a0, uint32_t a1,
                                      uint32_t a6, uint32_t* out_d0,
                                      uint32_t* out_a0);
int      bridge_call_abs_with_regs_ex2(uint32_t exec_at, uint32_t call_sp,
                                       unsigned max_steps, unsigned cycles_per_step,
                                       uint32_t target, uint32_t d0, uint32_t d1,
                                       uint32_t d2, uint32_t a0, uint32_t a1,
                                       uint32_t a2, uint32_t a5, uint32_t a6,
                                       uint32_t* out_d0, uint32_t* out_a0,
                                       uint32_t timeout_ms,
                                       int*     out_budget_exhausted,
                                       int*     out_timed_out);
int      bridge_call_abs_with_stack3_ex(uint32_t exec_at, uint32_t call_sp,
                                        unsigned max_steps, unsigned cycles_per_step,
                                        uint32_t target, uint32_t arg0,
                                        uint32_t arg1, uint32_t arg2, uint32_t d0,
                                        uint32_t a0, uint32_t a6, uint32_t* out_d0,
                                        uint32_t* out_a0);
uint32_t bridge_call_hook_pkt(uint32_t exec_at, uint32_t call_sp,
                              uint32_t entry, uint32_t hook, uint32_t object,
                              uint32_t message, unsigned max_steps,
                              unsigned cycles_per_step);
void     bridge_write_stop_marker(uint8_t* code, uint32_t marker_offset);

#endif
