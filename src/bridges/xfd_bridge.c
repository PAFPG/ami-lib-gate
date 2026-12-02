#include "bridge_utils.h"
#include "m68k.h"
#include "shim_api.h"

#include <stdlib.h>
#include <string.h>

int32_t svc_openlibrary(uint32_t name_68k, uint32_t ver);
int32_t svc_allocmem(uint32_t size, uint32_t flags);
int32_t svc_freemem(uint32_t addr);

uint32_t                   g_xfdmaster_base = 0;
static xfd_buffer_result_t g_last_xfd_buffer_result;
static uint32_t            g_xfd_func_table = 0;
static uint32_t            g_xfd_vector_slot = 0;
static int32_t             g_xfd_recog_lvo = XFD_LVO_RECOG_BUFFER;
static uint32_t            g_xfd_decrunch_max_cycles =
    BRIDGE_MAX_CYCLES_XFD_DECRUNCH_DEFAULT;
static int                      g_xfd_decrunch_budget_exhausted = 0;
static char                     g_xfd_active_password[128];
static xfd_scan_hook_callback_t g_xfd_scan_hook_cb = NULL;
static void*                    g_xfd_scan_hook_user_ctx = NULL;
static uint32_t                 g_xfd_scan_hook_total_bytes = 0;

enum
{
    XFD_PASSWORD_BUF_ADDR = 0x00017E00u
};

enum
{
    XFDM_MIN_BUFFER_SIZE_OFF_0 = 0x32,
    XFDM_MIN_BUFFER_SIZE_OFF_1 = 0x34,
    XFDM_MIN_BUFFER_SIZE_OFF_2 = 0x30,
    XFD_DEFAULT_MIN_BUFFER_SIZE = 4096
};

enum
{
    XFDBI_SourceBuffer = 0,
    XFDBI_SourceBufLen = 4,
    XFDBI_Slave = 8,
    XFDBI_PackerName = 12,
    XFDBI_PackerFlags = 16,
    XFDBI_Error = 18,
    XFDBI_TargetBuffer = 20,
    XFDBI_TargetBufMemType = 24,
    XFDBI_TargetBufLen = 28,
    XFDBI_TargetBufSaveLen = 32,
    XFDBI_DecrAddress = 36,
    XFDBI_JmpAddress = 40,
    XFDBI_Special = 44,
    XFDBI_Flags = 48,
    XFDBI_Reserved0 = 50,
    XFDBI_MinTargetLen = 52,
    XFDBI_FinalTargetLen = 56,
    XFDBI_UserTargetBuf = 60,
    XFDBI_UserTargetBufLen = 64,
    XFDBI_MinSourceLen = 68,
    XFDBI_SIZE = 72
};

enum
{
    XFDSI_SegList = 0,
    XFDSI_Slave = 4,
    XFDSI_PackerName = 8,
    XFDSI_PackerFlags = 12,
    XFDSI_Error = 14,
    XFDSI_Special = 16,
    XFDSI_RelMode = 20,
    XFDSI_Flags = 22,
    XFDSI_SIZE = 24
};

enum
{
    XFDLI_Buffer = 0,
    XFDLI_BufLen = 4,
    XFDLI_LinkerName = 8,
    XFDLI_Unlink = 12,
    XFDLI_Reserved = 16,
    XFDLI_Error = 18,
    XFDLI_Hunk1 = 20,
    XFDLI_Hunk2 = 24,
    XFDLI_Amount1 = 28,
    XFDLI_Amount2 = 32,
    XFDLI_Save1 = 36,
    XFDLI_Save2 = 40,
    XFDLI_SaveLen1 = 44,
    XFDLI_SaveLen2 = 48,
    XFDLI_SIZE = 52
};

enum
{
    XFDSN_Next = 0,
    XFDSN_Save = 4,
    XFDSN_SaveLen = 8,
    XFDSN_PackerName = 12,
    XFDSN_PackerFlags = 16,
    XFDSN_SIZE = 18
};

enum
{
    XFDSH_Entry = 0,
    XFDSH_Data = 4,
    XFDSH_ToDo = 8,
    XFDSH_ScanNode = 12,
    XFDSH_SIZE = 16
};

enum
{
    XFDFF_RECOGEXTERN = 1u << 0,
    XFDFF_USERTARGET = 1u << 3,
    XFDFF_MASTERALLOC = 1u << 4
};

enum
{
    XFDPFF_PASSWORD = 1u << 4,
    XFDPFF_RELMODE = 1u << 5,
    XFDPFF_KEY16 = 1u << 6,
    XFDPFF_KEY32 = 1u << 7
};

enum
{
    XFDREL_DEFAULT = 0u,
    XFDREL_FORCECHIP = 1u,
    XFDREL_FORCEFAST = 2u
};

void xfd_set_password(const char* password) {
    size_t i = 0;
    g_xfd_active_password[0] = 0;
    if (!password || !password[0])
        return;
    while (password[i] && i + 1 < sizeof(g_xfd_active_password)) {
        g_xfd_active_password[i] = password[i];
        i++;
    }
    g_xfd_active_password[i] = 0;
}

enum
{
    XFDS_PackerName = 8
};

static int call_xfd_lvo_ex(int32_t lvo, uint32_t d0, uint32_t d1, uint32_t a0,
                           uint32_t a1, uint32_t a2, uint32_t* out_d0);

static int call_xfd_lvo(int32_t lvo, uint32_t d0, uint32_t d1, uint32_t a0,
                        uint32_t a1, uint32_t* out_d0) {
    return call_xfd_lvo_ex(lvo, d0, d1, a0, a1, 0, out_d0);
}

static int call_xfd_lvo_ex(int32_t lvo, uint32_t d0, uint32_t d1, uint32_t a0,
                           uint32_t a1, uint32_t a2, uint32_t* out_d0) {
    uint32_t          exec_at = EXEC_TRAMPOLINE_XFD_LVO;
    uint8_t*          p = &g_ram[exec_at];
    bridge_ctrl_ctx_t saved;
    bridge_stop_ctx_t outer_stop;
    int16_t           disp = (int16_t)lvo;
    uint32_t          pc_hist[16];
    uint32_t          hist_count = 0;
    uint32_t          hist_pos = 0;
    unsigned          max_steps =
        (lvo == -6) ? BRIDGE_MAX_STEPS_XFD_OPEN : BRIDGE_MAX_STEPS_XFD_DEFAULT;
    unsigned cycles_per_step = (lvo == -6) ? BRIDGE_CYCLES_PER_STEP_FAST
                                           : BRIDGE_CYCLES_PER_STEP_DEFAULT;
    unsigned step = 0;
    unsigned idle_steps = 0;
    uint32_t activity_epoch;
    int      budget_exhausted = 0;

    if (lvo == XFD_LVO_DECRUNCH_BUFFER) {
        cycles_per_step = BRIDGE_CYCLES_PER_STEP_XFD_DECRUNCH;
        max_steps =
            bridge_steps_from_cycles(g_xfd_decrunch_max_cycles, cycles_per_step);
    } else if (lvo == XFD_LVO_SCAN_DATA) {
        uint64_t step_factor = (a2 != 0u) ? 1024u : 64u;
        uint64_t max_cap = (a2 != 0u)
                               ? (uint64_t)BRIDGE_MAX_STEPS_XAD_UNARC_HARD_CAP
                               : (uint64_t)BRIDGE_MAX_STEPS_XAD_UNARC_IDLE;
        uint64_t scaled_steps = (uint64_t)d0 * step_factor;
        unsigned cycle_budget_steps =
            bridge_steps_from_cycles(g_xfd_decrunch_max_cycles, cycles_per_step);
        if (scaled_steps > max_cap) {
            scaled_steps = max_cap;
        }
        max_steps = (unsigned)scaled_steps;
        if (max_steps < cycle_budget_steps) {
            max_steps = cycle_budget_steps;
        }
        if (max_steps < BRIDGE_MAX_STEPS_XFD_DEFAULT) {
            max_steps = BRIDGE_MAX_STEPS_XFD_DEFAULT;
        }
    }
    if (g_no_max_cycles)
        max_steps = 0u;

    p[0] = 0x4E;
    p[1] = 0xAE;
    p[2] = (disp >> 8) & 0xFF;
    p[3] = disp & 0xFF;
    bridge_write_stop_marker(p, 4u);
    bridge_save_stop_ctx(&outer_stop);
    g_exec_stop_pc = exec_at + 4;

    g_exec_stop_hits = 0;
    g_exec_stop_last_hit_pc = 0;

    bridge_save_ctrl_ctx(&saved);

    m68k_set_reg(M68K_REG_D0, d0);
    m68k_set_reg(M68K_REG_D1, d1);
    m68k_set_reg(M68K_REG_A0, a0);
    m68k_set_reg(M68K_REG_A1, a1);
    m68k_set_reg(M68K_REG_A2, a2);
    m68k_set_reg(M68K_REG_A6, g_xfdmaster_base);
    if (!bridge_set_call_context_for_call(EXEC_CALL_SP_OTHER, outer_stop.pc,
                                          NULL)) {
        bridge_restore_ctrl_ctx(&saved);
        bridge_restore_stop_ctx(&outer_stop);
        return 0;
    }
    m68k_set_reg(M68K_REG_PC, exec_at);
    activity_epoch = bridge_get_activity_epoch();

    memset(pc_hist, 0, sizeof(pc_hist));

    for (step = 0; max_steps == 0u || idle_steps < max_steps;
         step++, idle_steps++) {
        uint32_t pc;
        m68k_execute(cycles_per_step);
        pc = m68k_get_reg(NULL, M68K_REG_PC);
        if (bridge_activity_changed(&activity_epoch))
            idle_steps = 0;
        pc_hist[hist_pos] = pc;
        hist_pos = (hist_pos + 1u) & 15u;
        if (hist_count < 16u)
            hist_count++;

        if (bridge_stop_marker_hit(exec_at + 4u)) {
            break;
        }
        if (pc == 0 || pc >= RAM_SIZE) {
            break;
        }
    }

    if (out_d0)
        *out_d0 = m68k_get_reg(NULL, M68K_REG_D0);
    bridge_restore_ctrl_ctx(&saved);

    if (max_steps > 0u && !bridge_stop_marker_hit(exec_at + 4u) &&
        idle_steps >= max_steps) {
        budget_exhausted = 1;
    }
    if (lvo == XFD_LVO_DECRUNCH_BUFFER) {
        g_xfd_decrunch_budget_exhausted = budget_exhausted;
    }

    {
        int returned = bridge_stop_marker_hit(exec_at + 4u);
        if (!returned) {
            uint32_t i;
            print_trace(
                "[XFD][WARN] LVO %d did not return to stop marker (PC=0x%08X "
                "D0=0x%08X lastPC=0x%08X prevPC=0x%08X)\n",
                lvo, m68k_get_reg(NULL, M68K_REG_PC),
                m68k_get_reg(NULL, M68K_REG_D0), g_last_exec_pc,
                g_prev_exec_pc);
            if (hist_count) {
                print_trace("[XFD][WARN] LVO %d recent PC endpoints:", lvo);
                for (i = 0; i < hist_count; i++) {
                    uint32_t idx = (hist_pos + 16u - hist_count + i) & 15u;
                    print_trace(" %08X", pc_hist[idx]);
                }
                print_trace("\n");
            }
            if ((lvo == -6 || lvo == XFD_LVO_DECRUNCH_BUFFER ||
                 lvo == XFD_LVO_SCAN_DATA) &&
                g_prev_exec_pc >= 8 && g_prev_exec_pc < RAM_SIZE) {
                uint32_t    around = g_prev_exec_pc - 8;
                unsigned    j;
                const char* fail_tag = (lvo == XFD_LVO_DECRUNCH_BUFFER)
                                           ? "decrunch-fail"
                                       : (lvo == XFD_LVO_SCAN_DATA) ? "scan-fail"
                                                                    : "open-fail";
                print_trace("[XFD][WARN] %s bytes @0x%08X:", fail_tag, around);
                for (j = 0; j < 16 && (around + j) < RAM_SIZE; j++) {
                    print_trace(" %02X", g_ram[around + j]);
                }
                print_trace("\n");
            }
        }
        bridge_restore_stop_ctx(&outer_stop);
        return returned;
    }
}

void xfd_set_decrunch_max_cycles(uint32_t max_cycles) {
    if (max_cycles == 0u) {
        g_xfd_decrunch_max_cycles = BRIDGE_MAX_CYCLES_XFD_DECRUNCH_DEFAULT;
        return;
    }
    g_xfd_decrunch_max_cycles = max_cycles;
}

uint32_t xfd_get_decrunch_max_cycles(void) { return g_xfd_decrunch_max_cycles; }

int xfd_was_decrunch_budget_exhausted(void) {
    return g_xfd_decrunch_budget_exhausted ? 1 : 0;
}

static int is_runtime_base_candidate(uint32_t base) {
    if (base == 0 || (base & 1u) != 0 || base >= RAM_SIZE)
        return 0;
    if (base >= g_hunk_load_start && base < g_hunk_load_end)
        return 1;
    if (m68k_is_heap_address(base))
        return 1;
    return 0;
}

static uint32_t read_packer_name_from_slave(uint32_t buffer_info_addr) {
    uint32_t slave_ptr;
    uint32_t slave_name_ptr;
    if (buffer_info_addr == 0 || (buffer_info_addr + XFDBI_Slave + 3) >= RAM_SIZE)
        return 0;
    slave_ptr = m68k_mem_rd32be_at(buffer_info_addr + XFDBI_Slave);
    if (slave_ptr == 0 || (slave_ptr + XFDS_PackerName + 3) >= RAM_SIZE)
        return 0;
    slave_name_ptr = m68k_mem_rd32be_at(slave_ptr + XFDS_PackerName);
    if (slave_name_ptr == 0 || slave_name_ptr >= RAM_SIZE)
        return 0;
    return slave_name_ptr;
}

static uint32_t
read_packer_name_from_segment_slave(uint32_t segment_info_addr) {
    uint32_t slave_ptr;
    uint32_t slave_name_ptr;
    if (segment_info_addr == 0 ||
        (segment_info_addr + XFDSI_Slave + 3) >= RAM_SIZE)
        return 0;
    slave_ptr = m68k_mem_rd32be_at(segment_info_addr + XFDSI_Slave);
    if (slave_ptr == 0 || (slave_ptr + XFDS_PackerName + 3) >= RAM_SIZE)
        return 0;
    slave_name_ptr = m68k_mem_rd32be_at(slave_ptr + XFDS_PackerName);
    if (slave_name_ptr == 0 || slave_name_ptr >= RAM_SIZE)
        return 0;
    return slave_name_ptr;
}

static uint32_t xfd_alloc_bufferinfo(int* out_is_object_alloc) {
    uint32_t ret_d0 = 0;
    uint32_t addr = 0;

    if (out_is_object_alloc)
        *out_is_object_alloc = 0;

    if (call_xfd_lvo(XFD_LVO_ALLOC_OBJECT, XFDOBJ_BUFFERINFO, 0, 0, 0, &ret_d0) &&
        ret_d0 != 0 && (ret_d0 + XFDBI_SIZE) < RAM_SIZE) {
        if (out_is_object_alloc)
            *out_is_object_alloc = 1;
        return ret_d0;
    }

    addr = (uint32_t)svc_allocmem(XFDBI_SIZE, 0x10001);
    if (addr && (addr + XFDBI_SIZE) < RAM_SIZE) {
        return addr;
    }

    if (addr) {
        svc_freemem(addr);
    }
    return 0;
}

static void xfd_free_bufferinfo(uint32_t addr, int is_object_alloc) {
    uint32_t ret_d0 = 0;
    if (addr == 0)
        return;

    if (is_object_alloc) {
        if (!call_xfd_lvo(XFD_LVO_FREE_OBJECT, 0, 0, 0, addr, &ret_d0)) {
            svc_freemem(addr);
        }
        return;
    }

    svc_freemem(addr);
}

static uint32_t xfd_alloc_segmentinfo(int* out_is_object_alloc) {
    uint32_t ret_d0 = 0;
    uint32_t addr = 0;

    if (out_is_object_alloc)
        *out_is_object_alloc = 0;

    if (call_xfd_lvo(XFD_LVO_ALLOC_OBJECT, XFDOBJ_SEGMENTINFO, 0, 0, 0,
                     &ret_d0) &&
        ret_d0 != 0 && (ret_d0 + XFDSI_SIZE) < RAM_SIZE) {
        if (out_is_object_alloc)
            *out_is_object_alloc = 1;
        return ret_d0;
    }

    addr = (uint32_t)svc_allocmem(XFDSI_SIZE, 0x10001);
    if (addr && (addr + XFDSI_SIZE) < RAM_SIZE) {
        return addr;
    }

    if (addr) {
        svc_freemem(addr);
    }
    return 0;
}

static void xfd_free_segmentinfo(uint32_t addr, int is_object_alloc) {
    uint32_t ret_d0 = 0;
    if (addr == 0)
        return;

    if (is_object_alloc) {
        if (!call_xfd_lvo(XFD_LVO_FREE_OBJECT, 0, 0, 0, addr, &ret_d0)) {
            svc_freemem(addr);
        }
        return;
    }

    svc_freemem(addr);
}

static uint32_t xfd_alloc_linkerinfo(int* out_is_object_alloc) {
    uint32_t ret_d0 = 0;
    uint32_t addr = 0;

    if (out_is_object_alloc)
        *out_is_object_alloc = 0;

    if (call_xfd_lvo(XFD_LVO_ALLOC_OBJECT, XFDOBJ_LINKERINFO, 0, 0, 0, &ret_d0) &&
        ret_d0 != 0 && (ret_d0 + XFDLI_SIZE) < RAM_SIZE) {
        if (out_is_object_alloc)
            *out_is_object_alloc = 1;
        return ret_d0;
    }

    addr = (uint32_t)svc_allocmem(XFDLI_SIZE, 0x10001);
    if (addr && (addr + XFDLI_SIZE) < RAM_SIZE) {
        return addr;
    }

    if (addr) {
        svc_freemem(addr);
    }
    return 0;
}

static void xfd_free_linkerinfo(uint32_t addr, int is_object_alloc) {
    uint32_t ret_d0 = 0;
    if (addr == 0)
        return;

    if (is_object_alloc) {
        if (!call_xfd_lvo(XFD_LVO_FREE_OBJECT, 0, 0, 0, addr, &ret_d0)) {
            svc_freemem(addr);
        }
        return;
    }

    svc_freemem(addr);
}

static void xfd_free_scan_list(uint32_t scan_list_addr) {
    uint32_t ret_d0 = 0;

    if (scan_list_addr == 0)
        return;

    (void)call_xfd_lvo(XFD_LVO_FREE_SCAN_LIST, 0, 0, 0, scan_list_addr, &ret_d0);
}

static void xfd_free_object(uint32_t object_addr) {
    uint32_t ret_d0 = 0;

    if (object_addr == 0u)
        return;

    if (!call_xfd_lvo(XFD_LVO_FREE_OBJECT, 0, 0, 0, object_addr, &ret_d0)) {
        svc_freemem(object_addr);
    }
}

static int xfd_prepare_scan_hook_stub(void) {
    uint8_t* p = NULL;

    if (!ptr_in_ram_range(XFD_SCAN_HOOK_STUB_ADDR, 4u)) {
        return 0;
    }

    p = &g_ram[XFD_SCAN_HOOK_STUB_ADDR];
    p[0] = 0x4E;
    p[1] = 0x71;
    p[2] = 0x4E;
    p[3] = 0x75;
    return 1;
}

int xfd_handle_scan_hook(uint32_t hook_ptr_68k) {
    xfd_scan_hook_event_t event;
    uint32_t              remaining_bytes;
    uint32_t              node_ptr;

    if (g_xfd_scan_hook_cb == NULL) {
        return 1;
    }
    if (!ptr_in_ram_range(hook_ptr_68k, XFDSH_SIZE)) {
        return 1;
    }

    memset(&event, 0, sizeof(event));
    remaining_bytes = m68k_mem_rd32be_at(hook_ptr_68k + XFDSH_ToDo);
    node_ptr = m68k_mem_rd32be_at(hook_ptr_68k + XFDSH_ScanNode);

    event.total_bytes = g_xfd_scan_hook_total_bytes;
    event.remaining_bytes = remaining_bytes;

    if (node_ptr != 0u && node_ptr + XFDSN_SIZE <= RAM_SIZE) {
        uint32_t data_ptr = m68k_mem_rd32be_at(node_ptr + XFDSN_Save);
        uint32_t data_len = m68k_mem_rd32be_at(node_ptr + XFDSN_SaveLen);
        uint32_t packer_name_ptr = m68k_mem_rd32be_at(node_ptr + XFDSN_PackerName);
        uint16_t packer_flags = m68k_mem_rd16be_at(node_ptr + XFDSN_PackerFlags);

        event.latest_match_valid = 1;
        event.latest_match.node_ptr_68k = node_ptr;
        event.latest_match.data_ptr_68k = data_ptr;
        event.latest_match.data_len = data_len;
        event.latest_match.packer_flags = packer_flags;
        read_68k_cstr_safe(packer_name_ptr, event.latest_match.packer_name,
                           sizeof(event.latest_match.packer_name));
        if (event.latest_match.packer_name[0] == 0) {
            strcpy(event.latest_match.packer_name, "<none>");
        }
    }

    return g_xfd_scan_hook_cb(&event, g_xfd_scan_hook_user_ctx) ? 1 : 0;
}

static void xfd_release_masteralloc_target(uint32_t buf_info_addr) {
    uint16_t flags;
    uint32_t target_ptr;

    if (buf_info_addr == 0 || (buf_info_addr + XFDBI_SIZE) >= RAM_SIZE)
        return;

    flags = m68k_mem_rd16be_at(buf_info_addr + XFDBI_Flags);
    if ((flags & (uint16_t)XFDFF_MASTERALLOC) == 0u)
        return;

    target_ptr = m68k_mem_rd32be_at(buf_info_addr + XFDBI_TargetBuffer);
    if (target_ptr != 0u) {
        svc_freemem(target_ptr);
        m68k_mem_wr32be_at(buf_info_addr + XFDBI_TargetBuffer, 0u);
    }
}

static int xfd_prepare_special_input(uint16_t  recog_packer_flags,
                                     int16_t   max_special_len,
                                     uint32_t* out_special_ptr) {
    char*         parse_end = NULL;
    unsigned long parsed_key = 0ul;
    size_t        password_len;
    size_t        password_copy_len;

    if (out_special_ptr)
        *out_special_ptr = 0u;

    if ((recog_packer_flags & (XFDPFF_PASSWORD | XFDPFF_KEY16 | XFDPFF_KEY32)) ==
            0u ||
        !g_xfd_active_password[0])
        return 1;
    if (!ptr_in_ram_range(XFD_PASSWORD_BUF_ADDR, 128u))
        return 0;

    memset(&g_ram[XFD_PASSWORD_BUF_ADDR], 0, 128u);
    if ((recog_packer_flags & XFDPFF_KEY32) != 0u) {
        parsed_key = strtoul(g_xfd_active_password, &parse_end, 0);
        if (parse_end && *parse_end == 0) {
            m68k_mem_wr32be_ptr(&g_ram[XFD_PASSWORD_BUF_ADDR], (uint32_t)parsed_key);
            if (out_special_ptr)
                *out_special_ptr = XFD_PASSWORD_BUF_ADDR;
            return 1;
        }
    }

    if ((recog_packer_flags & XFDPFF_KEY16) != 0u) {
        parsed_key = strtoul(g_xfd_active_password, &parse_end, 0);
        if (parse_end && *parse_end == 0 && parsed_key <= 0xFFFFul) {
            m68k_mem_wr16be_ptr(&g_ram[XFD_PASSWORD_BUF_ADDR], (uint16_t)parsed_key);
            if (out_special_ptr)
                *out_special_ptr = XFD_PASSWORD_BUF_ADDR;
            return 1;
        }
    }

    if ((recog_packer_flags & XFDPFF_PASSWORD) == 0u)
        return 1;

    password_len = strlen(g_xfd_active_password);
    password_copy_len = password_len;
    if (max_special_len >= 0) {
        size_t max_len = (size_t)(uint16_t)max_special_len;
        if (password_copy_len > max_len)
            password_copy_len = max_len;
    }
    if (password_copy_len > 127u)
        password_copy_len = 127u;
    if (password_copy_len > 0u) {
        memcpy(&g_ram[XFD_PASSWORD_BUF_ADDR], g_xfd_active_password,
               password_copy_len);
    }
    g_ram[XFD_PASSWORD_BUF_ADDR + password_copy_len] = 0;
    if (out_special_ptr)
        *out_special_ptr = XFD_PASSWORD_BUF_ADDR;
    return 1;
}

static void apply_simple_data_init(uint32_t lib_base, uint32_t data_tab) {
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
            uint16_t len;
            if (pos + 2 >= RAM_SIZE)
                break;
            off = g_ram[pos++];
            len = m68k_mem_rd16be_at(pos);
            pos += 2;
            if ((lib_base + off) < RAM_SIZE) {
                uint32_t max_len = RAM_SIZE - (lib_base + off);
                if (len > max_len)
                    len = (uint16_t)max_len;
                memset(&g_ram[lib_base + off], 0, len);
            }
            continue;
        }

        break;
    }
}

static int call_abs_with_regs_ex(uint32_t target, uint32_t d0, uint32_t d1,
                                 uint32_t a0, uint32_t a1, uint32_t a6,
                                 uint32_t* out_d0, uint32_t* out_a0) {
    int returned = bridge_call_abs_with_regs_ex(0x000004E0u, EXEC_CALL_SP_OTHER,
                                                200000u, 128u, target, d0, d1, a0,
                                                a1, a6, out_d0, out_a0);
    if (!returned) {
        print_trace(
            "[XFD][WARN] ABS call 0x%08X did not return to stop marker "
            "(PC=0x%08X D0=0x%08X)\n",
            target, m68k_get_reg(NULL, M68K_REG_PC),
            m68k_get_reg(NULL, M68K_REG_D0));
    }
    return returned;
}

void xfd_clear_last_buffer_report(void) {
    memset(&g_last_xfd_buffer_result, 0, sizeof(g_last_xfd_buffer_result));
}

uint32_t xfd_get_min_buffer_size(void) {
    static const uint32_t candidates[] = {XFDM_MIN_BUFFER_SIZE_OFF_0,
                                          XFDM_MIN_BUFFER_SIZE_OFF_1,
                                          XFDM_MIN_BUFFER_SIZE_OFF_2};
    uint32_t              i;

    if (!g_xfdmaster_base && !xfd_init_library()) {
        return XFD_DEFAULT_MIN_BUFFER_SIZE;
    }

    for (i = 0; i < (sizeof(candidates) / sizeof(candidates[0])); i++) {
        uint32_t off = candidates[i];
        uint32_t value;
        if (g_xfdmaster_base + off + 3 >= RAM_SIZE) {
            continue;
        }
        value = m68k_mem_rd32be_at(g_xfdmaster_base + off);
        if (value >= 64 && value <= (1024 * 1024)) {
            return value;
        }
    }

    return XFD_DEFAULT_MIN_BUFFER_SIZE;
}

int xfd_init_library(void) {
    uint32_t loaded_base;
    uint32_t rt_d0 = 0;
    uint32_t rt_a0 = 0;
    uint32_t init_addr;
    uint32_t data_size;
    uint32_t func_table;
    uint32_t init_func;
    uint32_t alloc_addr;

    if (g_xfdmaster_base) {
        return 1;
    }

    loaded_base = load_hunk_library_into_68k("amiga/libs/xfdmaster.library");
    if (!loaded_base) {
        uint32_t load_status = hunk_get_last_load_status();
        uint32_t name_ptr = write_68k_cstr_limited(
            HOST_SCRATCH_XFD_LIB_NAME, HOST_SCRATCH_LIB_NAME_CAPACITY,
            "xfdmaster.library");
        int32_t lib = svc_openlibrary(name_ptr, 39);
        if (lib <= 0) {
            print_trace("[XFD] xfdmaster load failed status=%s\n",
                        hunk_get_last_load_status_text());
            return 0;
        }
        if (load_status == HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED) {
            print_trace(
                "[XFD] fallback OpenLibrary used after unsupported hunk format\n");
        }
        g_xfdmaster_base = (uint32_t)lib;
        print_trace("[XFD] xfdmaster fallback base=0x%08X\n", g_xfdmaster_base);
        return 1;
    }

    if (!(g_xvs_rt_init_addr && g_xvs_rt_init_addr < RAM_SIZE) ||
        g_xvs_seglist_bptr == 0) {
        g_xfdmaster_base = loaded_base;
        print_trace("[XFD] xfdmaster loaded without rt_Init, using base=0x%08X\n",
                    g_xfdmaster_base);
        return 1;
    }

    if ((g_xvs_resident_flags & 0x80) != 0) {
        init_addr = g_xvs_rt_init_addr;
        int      installed_vectors = 0;
        uint32_t data_tab = 0;
        if (init_addr + 15 >= RAM_SIZE) {
            g_xfdmaster_base = loaded_base;
            return 1;
        }

        data_size = m68k_mem_rd32be_at(init_addr + 0);
        func_table = m68k_mem_rd32be_at(init_addr + 4);
        data_tab = m68k_mem_rd32be_at(init_addr + 8);
        init_func = m68k_mem_rd32be_at(init_addr + 12);
        g_xfd_func_table = func_table;

        if (data_size < 256)
            data_size = 256;
        alloc_addr = (uint32_t)svc_allocmem(data_size + 512, 0x10001);
        if (alloc_addr) {
            g_xfdmaster_base = alloc_addr + 256;
        } else {
            g_xfdmaster_base = loaded_base;
        }

        apply_simple_data_init(g_xfdmaster_base, data_tab);
        installed_vectors = bridge_install_autoinit_vectors(
            g_xfdmaster_base, func_table, 1, 96, 0, 4);
        g_xfd_vector_slot = 1;
        print_trace(
            "[XFD] AUTOINIT detected: dataSize=%u funcTab=0x%08X "
            "initFunc=0x%08X libBase=0x%08X\n",
            data_size, func_table, init_func, g_xfdmaster_base);
        print_trace("[XFD] AUTOINIT vectors installed: %d\n", installed_vectors);

        if (init_func && init_func < RAM_SIZE) {
            call_abs_with_regs_ex(init_func, g_xfdmaster_base, 0, g_xvs_seglist_bptr,
                                  0, EXEC_FAKE_BASE, &rt_d0, &rt_a0);
            print_trace(
                "[XFD] AUTOINIT init_func returned D0=0x%08X A0=0x%08X (base "
                "kept at 0x%08X)\n",
                rt_d0, rt_a0, g_xfdmaster_base);
        }

        print_trace("[XFD] xfdmaster.library ready, base=0x%08X (autoinit)\n",
                    g_xfdmaster_base);
        return 1;
    }

    call_abs_with_regs_ex(g_xvs_rt_init_addr, 0, 0, g_xvs_seglist_bptr, 0,
                          EXEC_FAKE_BASE, &rt_d0, &rt_a0);

    if (is_runtime_base_candidate(rt_d0)) {
        g_xfdmaster_base = rt_d0;
    } else if (is_runtime_base_candidate(rt_a0)) {
        g_xfdmaster_base = rt_a0;
    } else {
        g_xfdmaster_base = loaded_base;
    }

    print_trace("[XFD] xfdmaster.library ready, base=0x%08X\n", g_xfdmaster_base);
    return 1;
}

static int xfd_recog_buffer_with_lvo(const xfd_buffer_io_t* io,
                                     xfd_buffer_result_t*   out,
                                     int32_t recog_lvo, const char* trace_tag) {
    uint32_t buf_info_addr = 0;
    int      buf_info_is_object_alloc = 0;
    uint32_t ret_d0 = 0;
    uint32_t packer_name_ptr;

    if (!io || !out) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    if (!g_xfdmaster_base && !xfd_init_library()) {
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<init-failed>");
        g_last_xfd_buffer_result = *out;
        return 0;
    }
    if (io->source_ptr_68k == 0 || io->source_len == 0) {
        out->error_code = XFDERR_NOSOURCE;
        strcpy(out->packer_name, "<invalid-input>");
        g_last_xfd_buffer_result = *out;
        return 0;
    }

    buf_info_addr = xfd_alloc_bufferinfo(&buf_info_is_object_alloc);
    if (buf_info_addr == 0) {
        out->error_code = XFDERR_NOMEMORY;
        strcpy(out->packer_name, "<alloc-failed>");
        g_last_xfd_buffer_result = *out;
        return 0;
    }

    if (buf_info_addr + XFDBI_SIZE >= RAM_SIZE) {
        out->error_code = XFDERR_NOMEMORY;
        strcpy(out->packer_name, "<bufferinfo-out-of-range>");
        g_last_xfd_buffer_result = *out;
        xfd_free_bufferinfo(buf_info_addr, buf_info_is_object_alloc);
        return 0;
    }

    m68k_mem_wr32be_at(buf_info_addr + XFDBI_SourceBuffer, io->source_ptr_68k);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_SourceBufLen, io->source_len);
    m68k_mem_wr16be_at(buf_info_addr + XFDBI_PackerFlags, 0);
    m68k_mem_wr16be_at(buf_info_addr + XFDBI_Error, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_TargetBuffer, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_TargetBufMemType, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_TargetBufLen, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_TargetBufSaveLen, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_DecrAddress, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_JmpAddress, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_Special, 0);
    m68k_mem_wr16be_at(buf_info_addr + XFDBI_Flags, (uint16_t)XFDFF_RECOGEXTERN);
    m68k_mem_wr16be_at(buf_info_addr + XFDBI_Reserved0, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_MinTargetLen, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_FinalTargetLen, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_UserTargetBuf, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_UserTargetBufLen, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_MinSourceLen, 0);

    if (!call_xfd_lvo(recog_lvo, 0, 0, buf_info_addr, 0, &ret_d0)) {
        out->recognized = 0;
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<call-failed>");
        g_last_xfd_buffer_result = *out;
        xfd_free_bufferinfo(buf_info_addr, buf_info_is_object_alloc);
        return 0;
    }

    memset(out, 0, sizeof(*out));
    out->valid = 1;
    out->recognized = ret_d0 ? 1 : 0;
    out->error_code = m68k_mem_rd16be_at(buf_info_addr + XFDBI_Error);
    out->packer_flags = m68k_mem_rd16be_at(buf_info_addr + XFDBI_PackerFlags);
    out->target_len = m68k_mem_rd32be_at(buf_info_addr + XFDBI_TargetBufLen);
    out->final_len = m68k_mem_rd32be_at(buf_info_addr + XFDBI_FinalTargetLen);
    out->decr_address = m68k_mem_rd32be_at(buf_info_addr + XFDBI_DecrAddress);
    out->jump_address = m68k_mem_rd32be_at(buf_info_addr + XFDBI_JmpAddress);
    packer_name_ptr = m68k_mem_rd32be_at(buf_info_addr + XFDBI_PackerName);
    print_trace("[XFD] recog names: xfdbi_PackerName=0x%08X xfdbi_Slave=0x%08X\n",
                packer_name_ptr, m68k_mem_rd32be_at(buf_info_addr + XFDBI_Slave));
    if (packer_name_ptr == 0) {
        packer_name_ptr = read_packer_name_from_slave(buf_info_addr);
        print_trace("[XFD] recog names fallback slave->PackerName=0x%08X\n",
                    packer_name_ptr);
    }

    read_68k_cstr_safe(packer_name_ptr, out->packer_name,
                       sizeof(out->packer_name));
    if (out->packer_name[0] == 0) {
        strcpy(out->packer_name, "<none>");
    }

    g_last_xfd_buffer_result = *out;
    print_trace("[XFD] %s: src=0x%08X len=%u recog=%u err=%u name='%s'\n",
                trace_tag ? trace_tag : "xfd_recog_buffer", io->source_ptr_68k,
                io->source_len, out->recognized, out->error_code,
                out->packer_name);

    xfd_free_bufferinfo(buf_info_addr, buf_info_is_object_alloc);
    return out->recognized ? 1 : 0;
}

int xfd_recog_buffer(const xfd_buffer_io_t* io, xfd_buffer_result_t* out) {
    return xfd_recog_buffer_with_lvo(io, out, g_xfd_recog_lvo,
                                     "xfd_recog_buffer");
}

int xfd_recog_segment(uint32_t seglist_bptr, xfd_segment_result_t* out) {
    uint32_t segment_info_addr = 0;
    int      segment_info_is_object_alloc = 0;
    uint32_t ret_d0 = 0;
    uint32_t packer_name_ptr = 0;

    if (!out)
        return 0;

    memset(out, 0, sizeof(*out));
    if (!g_xfdmaster_base && !xfd_init_library()) {
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<init-failed>");
        return 0;
    }
    if (seglist_bptr == 0u) {
        out->error_code = XFDERR_NOSOURCE;
        strcpy(out->packer_name, "<invalid-seglist>");
        return 0;
    }

    segment_info_addr = xfd_alloc_segmentinfo(&segment_info_is_object_alloc);
    if (segment_info_addr == 0 || (segment_info_addr + XFDSI_SIZE) >= RAM_SIZE) {
        out->error_code = XFDERR_NOMEMORY;
        strcpy(out->packer_name, "<segmentinfo-alloc-failed>");
        if (segment_info_addr)
            xfd_free_segmentinfo(segment_info_addr, segment_info_is_object_alloc);
        return 0;
    }

    m68k_mem_wr32be_at(segment_info_addr + XFDSI_SegList, seglist_bptr);
    m68k_mem_wr32be_at(segment_info_addr + XFDSI_Slave, 0);
    m68k_mem_wr32be_at(segment_info_addr + XFDSI_PackerName, 0);
    m68k_mem_wr16be_at(segment_info_addr + XFDSI_PackerFlags, 0);
    m68k_mem_wr16be_at(segment_info_addr + XFDSI_Error, 0);
    m68k_mem_wr32be_at(segment_info_addr + XFDSI_Special, 0);
    m68k_mem_wr16be_at(segment_info_addr + XFDSI_RelMode, 0);
    m68k_mem_wr16be_at(segment_info_addr + XFDSI_Flags,
                       (uint16_t)XFDFF_RECOGEXTERN);

    if (!call_xfd_lvo(XFD_LVO_RECOG_SEGMENT, 0, 0, segment_info_addr, 0,
                      &ret_d0)) {
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<call-failed>");
        xfd_free_segmentinfo(segment_info_addr, segment_info_is_object_alloc);
        return 0;
    }

    out->valid = 1;
    out->recognized = ret_d0 ? 1 : 0;
    out->error_code = m68k_mem_rd16be_at(segment_info_addr + XFDSI_Error);
    out->packer_flags = m68k_mem_rd16be_at(segment_info_addr + XFDSI_PackerFlags);
    out->seglist_bptr = m68k_mem_rd32be_at(segment_info_addr + XFDSI_SegList);

    packer_name_ptr = m68k_mem_rd32be_at(segment_info_addr + XFDSI_PackerName);
    if (packer_name_ptr == 0)
        packer_name_ptr = read_packer_name_from_segment_slave(segment_info_addr);
    read_68k_cstr_safe(packer_name_ptr, out->packer_name,
                       sizeof(out->packer_name));
    if (out->packer_name[0] == 0)
        strcpy(out->packer_name, "<none>");

    print_trace(
        "[XFD] xfd_recog_segment: seglist=0x%08X recog=%u err=%u name='%s'\n",
        seglist_bptr, out->recognized, out->error_code, out->packer_name);

    xfd_free_segmentinfo(segment_info_addr, segment_info_is_object_alloc);
    return out->recognized ? 1 : 0;
}

int xfd_decrunch_segment(uint32_t seglist_bptr, xfd_segment_result_t* out) {
    uint32_t segment_info_addr = 0;
    int      segment_info_is_object_alloc = 0;
    uint32_t ret_d0 = 0;
    uint32_t packer_name_ptr = 0;
    uint32_t special_ptr = 0;
    uint16_t packer_flags = 0;
    int16_t  max_special_len = 0;
    int      decrunch_returned = 0;

    if (!out)
        return 0;

    memset(out, 0, sizeof(*out));
    if (!g_xfdmaster_base && !xfd_init_library()) {
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<init-failed>");
        return 0;
    }
    if (seglist_bptr == 0u) {
        out->error_code = XFDERR_NOSOURCE;
        strcpy(out->packer_name, "<invalid-seglist>");
        return 0;
    }

    segment_info_addr = xfd_alloc_segmentinfo(&segment_info_is_object_alloc);
    if (segment_info_addr == 0 || (segment_info_addr + XFDSI_SIZE) >= RAM_SIZE) {
        out->error_code = XFDERR_NOMEMORY;
        strcpy(out->packer_name, "<segmentinfo-alloc-failed>");
        if (segment_info_addr)
            xfd_free_segmentinfo(segment_info_addr, segment_info_is_object_alloc);
        return 0;
    }

    m68k_mem_wr32be_at(segment_info_addr + XFDSI_SegList, seglist_bptr);
    m68k_mem_wr32be_at(segment_info_addr + XFDSI_Slave, 0);
    m68k_mem_wr32be_at(segment_info_addr + XFDSI_PackerName, 0);
    m68k_mem_wr16be_at(segment_info_addr + XFDSI_PackerFlags, 0);
    m68k_mem_wr16be_at(segment_info_addr + XFDSI_Error, 0);
    m68k_mem_wr32be_at(segment_info_addr + XFDSI_Special, 0);
    m68k_mem_wr16be_at(segment_info_addr + XFDSI_RelMode, 0);
    m68k_mem_wr16be_at(segment_info_addr + XFDSI_Flags,
                       (uint16_t)(XFDFF_RECOGEXTERN | XFDFF_MASTERALLOC));

    if (!call_xfd_lvo(XFD_LVO_RECOG_SEGMENT, 0, 0, segment_info_addr, 0,
                      &ret_d0)) {
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<call-failed>");
        xfd_free_segmentinfo(segment_info_addr, segment_info_is_object_alloc);
        return 0;
    }

    out->valid = 1;
    out->recognized = ret_d0 ? 1 : 0;
    out->error_code = m68k_mem_rd16be_at(segment_info_addr + XFDSI_Error);
    out->packer_flags = m68k_mem_rd16be_at(segment_info_addr + XFDSI_PackerFlags);
    out->seglist_bptr = m68k_mem_rd32be_at(segment_info_addr + XFDSI_SegList);
    packer_name_ptr = m68k_mem_rd32be_at(segment_info_addr + XFDSI_PackerName);
    if (packer_name_ptr == 0)
        packer_name_ptr = read_packer_name_from_segment_slave(segment_info_addr);
    read_68k_cstr_safe(packer_name_ptr, out->packer_name,
                       sizeof(out->packer_name));
    if (out->packer_name[0] == 0)
        strcpy(out->packer_name, "<none>");

    if (!ret_d0) {
        xfd_free_segmentinfo(segment_info_addr, segment_info_is_object_alloc);
        return 0;
    }

    packer_flags = m68k_mem_rd16be_at(segment_info_addr + XFDSI_PackerFlags);
    max_special_len =
        (int16_t)m68k_mem_rd16be_at(segment_info_addr + XFDSI_Error);
    if (!xfd_prepare_special_input(packer_flags, max_special_len, &special_ptr)) {
        out->error_code = XFDERR_NOMEMORY;
        strcpy(out->packer_name, "<password-buffer-out-of-range>");
        xfd_free_segmentinfo(segment_info_addr, segment_info_is_object_alloc);
        return 0;
    }

    m68k_mem_wr32be_at(segment_info_addr + XFDSI_Special, special_ptr);
    if ((packer_flags & XFDPFF_RELMODE) != 0u) {
        m68k_mem_wr16be_at(segment_info_addr + XFDSI_RelMode,
                           (uint16_t)XFDREL_FORCEFAST);
    } else {
        m68k_mem_wr16be_at(segment_info_addr + XFDSI_RelMode,
                           (uint16_t)XFDREL_DEFAULT);
    }
    print_trace(
        "[XFD] decrunch-segment pre-call: seglist=0x%08X flags=0x%04X "
        "relmode=%u special=0x%08X slave=0x%08X\n",
        m68k_mem_rd32be_at(segment_info_addr + XFDSI_SegList),
        packer_flags,
        (unsigned)m68k_mem_rd16be_at(segment_info_addr + XFDSI_RelMode),
        special_ptr, m68k_mem_rd32be_at(segment_info_addr + XFDSI_Slave));
    if (ptr_in_ram_range(m68k_mem_rd32be_at(segment_info_addr + XFDSI_Slave),
                         40u)) {
        uint32_t slave_addr = m68k_mem_rd32be_at(segment_info_addr + XFDSI_Slave);
        print_trace(
            "[XFD] decrunch-segment slave detail: slave=0x%08X "
            "recogSeg=0x%08X decrSeg=0x%08X name=0x%08X "
            "flags=0x%04X slaveId=0x%04X\n",
            slave_addr, m68k_mem_rd32be_at(slave_addr + 24u),
            m68k_mem_rd32be_at(slave_addr + 28u),
            m68k_mem_rd32be_at(slave_addr + 8u),
            m68k_mem_rd16be_at(slave_addr + 12u),
            m68k_mem_rd16be_at(slave_addr + 32u));
    }
    decrunch_returned = call_xfd_lvo(XFD_LVO_DECRUNCH_SEGMENT, 0, 0,
                                     segment_info_addr, 0, &ret_d0);

    out->valid = 1;
    out->recognized = 1;
    out->error_code = m68k_mem_rd16be_at(segment_info_addr + XFDSI_Error);
    out->packer_flags = m68k_mem_rd16be_at(segment_info_addr + XFDSI_PackerFlags);
    out->seglist_bptr = m68k_mem_rd32be_at(segment_info_addr + XFDSI_SegList);
    packer_name_ptr = m68k_mem_rd32be_at(segment_info_addr + XFDSI_PackerName);
    if (packer_name_ptr == 0)
        packer_name_ptr = read_packer_name_from_segment_slave(segment_info_addr);
    read_68k_cstr_safe(packer_name_ptr, out->packer_name,
                       sizeof(out->packer_name));
    if (out->packer_name[0] == 0)
        strcpy(out->packer_name, "<none>");

    print_trace(
        "[XFD] xfd_decrunch_segment: seglist=0x%08X returned=%d "
        "D0=0x%08X err=%u newSegList=0x%08X name='%s'\n",
        seglist_bptr, decrunch_returned, ret_d0, out->error_code,
        out->seglist_bptr, out->packer_name);

    xfd_free_segmentinfo(segment_info_addr, segment_info_is_object_alloc);
    return (decrunch_returned && ret_d0 && out->error_code == XFDERR_OK &&
            out->seglist_bptr != 0u)
               ? 1
               : 0;
}

int xfd_recog_linker(const xfd_buffer_io_t* io, xfd_buffer_result_t* out) {
    uint32_t linker_info_addr = 0;
    int      linker_info_is_object_alloc = 0;
    uint32_t ret_d0 = 0;
    uint32_t linker_name_ptr = 0;

    if (!io || !out) {
        return 0;
    }

    memset(out, 0, sizeof(*out));
    if (!g_xfdmaster_base && !xfd_init_library()) {
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<init-failed>");
        g_last_xfd_buffer_result = *out;
        return 0;
    }
    if (io->source_ptr_68k == 0 || io->source_len == 0 ||
        io->source_ptr_68k + io->source_len >= RAM_SIZE) {
        out->error_code = XFDERR_NOSOURCE;
        strcpy(out->packer_name, "<invalid-input>");
        g_last_xfd_buffer_result = *out;
        return 0;
    }

    linker_info_addr = xfd_alloc_linkerinfo(&linker_info_is_object_alloc);
    if (linker_info_addr == 0 || (linker_info_addr + XFDLI_SIZE) >= RAM_SIZE) {
        out->error_code = XFDERR_NOMEMORY;
        strcpy(out->packer_name, "<linkerinfo-alloc-failed>");
        g_last_xfd_buffer_result = *out;
        if (linker_info_addr)
            xfd_free_linkerinfo(linker_info_addr, linker_info_is_object_alloc);
        return 0;
    }

    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Buffer, io->source_ptr_68k);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_BufLen, io->source_len);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_LinkerName, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Unlink, 0);
    m68k_mem_wr16be_at(linker_info_addr + XFDLI_Reserved, 0);
    m68k_mem_wr16be_at(linker_info_addr + XFDLI_Error, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Hunk1, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Hunk2, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Amount1, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Amount2, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Save1, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Save2, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_SaveLen1, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_SaveLen2, 0);

    if (!call_xfd_lvo(XFD_LVO_RECOG_LINKER, 0, 0, linker_info_addr, 0, &ret_d0)) {
        out->recognized = 0;
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<call-failed>");
        g_last_xfd_buffer_result = *out;
        xfd_free_linkerinfo(linker_info_addr, linker_info_is_object_alloc);
        return 0;
    }

    out->valid = 1;
    out->recognized = ret_d0 ? 1 : 0;
    out->error_code = m68k_mem_rd16be_at(linker_info_addr + XFDLI_Error);
    linker_name_ptr = m68k_mem_rd32be_at(linker_info_addr + XFDLI_LinkerName);
    read_68k_cstr_safe(linker_name_ptr, out->packer_name,
                       sizeof(out->packer_name));
    if (out->packer_name[0] == 0) {
        strcpy(out->packer_name, "<none>");
    }

    g_last_xfd_buffer_result = *out;
    print_trace(
        "[XFD] xfd_recog_linker: src=0x%08X len=%u recog=%u err=%u name='%s'\n",
        io->source_ptr_68k, io->source_len, out->recognized, out->error_code,
        out->packer_name);

    xfd_free_linkerinfo(linker_info_addr, linker_info_is_object_alloc);
    return out->recognized ? 1 : 0;
}

static int xfd_expand_buffer_with_lvo(const xfd_buffer_io_t* io,
                                      xfd_buffer_result_t*   out,
                                      int32_t recog_lvo, int32_t expand_lvo,
                                      int         allow_special,
                                      const char* trace_tag) {
    uint32_t buf_info_addr = 0;
    int      buf_info_is_object_alloc = 0;
    uint32_t ret_d0 = 0;
    int      decrunch_returned = 0;
    uint32_t packer_name_ptr = 0;
    uint32_t target_ptr = 0;
    uint32_t target_save_len = 0;
    uint32_t target_alloc_len = 0;
    uint32_t source_ptr = 0;
    uint32_t source_len = 0;
    uint32_t mem_flags = 0;
    uint16_t recog_packer_flags = 0;
    int16_t  max_special_len = 0;
    uint32_t special_ptr = 0;

    if (!io || !out) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    g_xfd_decrunch_budget_exhausted = 0;
    if (!g_xfdmaster_base && !xfd_init_library()) {
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<init-failed>");
        g_last_xfd_buffer_result = *out;
        return 0;
    }

    source_ptr = io->source_ptr_68k;
    source_len = io->source_len;
    mem_flags = io->mem_flags ? io->mem_flags : 0x00010001u;

    if (source_ptr == 0 || source_len == 0 ||
        source_ptr + source_len >= RAM_SIZE) {
        out->error_code = XFDERR_NOSOURCE;
        strcpy(out->packer_name, "<invalid-input>");
        g_last_xfd_buffer_result = *out;
        return 0;
    }

    buf_info_addr = xfd_alloc_bufferinfo(&buf_info_is_object_alloc);
    if (buf_info_addr == 0 || (buf_info_addr + XFDBI_SIZE) >= RAM_SIZE) {
        out->error_code = XFDERR_NOMEMORY;
        strcpy(out->packer_name, "<bufferinfo-alloc-failed>");
        g_last_xfd_buffer_result = *out;
        if (buf_info_addr)
            xfd_free_bufferinfo(buf_info_addr, buf_info_is_object_alloc);
        return 0;
    }

    m68k_mem_wr32be_at(buf_info_addr + XFDBI_SourceBuffer, source_ptr);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_SourceBufLen, source_len);
    m68k_mem_wr16be_at(buf_info_addr + XFDBI_PackerFlags, 0);
    m68k_mem_wr16be_at(buf_info_addr + XFDBI_Error, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_PackerName, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_TargetBuffer, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_TargetBufMemType, mem_flags);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_TargetBufLen, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_TargetBufSaveLen, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_DecrAddress, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_JmpAddress, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_Special, 0);
    m68k_mem_wr16be_at(buf_info_addr + XFDBI_Flags, (uint16_t)XFDFF_RECOGEXTERN);
    m68k_mem_wr16be_at(buf_info_addr + XFDBI_Reserved0, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_MinTargetLen, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_FinalTargetLen, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_UserTargetBuf, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_UserTargetBufLen, 0);
    m68k_mem_wr32be_at(buf_info_addr + XFDBI_MinSourceLen, 0);

    if (!call_xfd_lvo(recog_lvo, 0, 0, buf_info_addr, 0, &ret_d0)) {
        out->recognized = 0;
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<call-failed>");
        g_last_xfd_buffer_result = *out;
        xfd_free_bufferinfo(buf_info_addr, buf_info_is_object_alloc);
        return 0;
    }

    if (!ret_d0) {
        out->valid = 1;
        out->recognized = 0;
        out->error_code = m68k_mem_rd16be_at(buf_info_addr + XFDBI_Error);
        packer_name_ptr = m68k_mem_rd32be_at(buf_info_addr + XFDBI_PackerName);
        read_68k_cstr_safe(packer_name_ptr, out->packer_name,
                           sizeof(out->packer_name));
        if (out->packer_name[0] == 0)
            strcpy(out->packer_name, "<none>");
        g_last_xfd_buffer_result = *out;
        xfd_free_bufferinfo(buf_info_addr, buf_info_is_object_alloc);
        return 0;
    }

    recog_packer_flags = m68k_mem_rd16be_at(buf_info_addr + XFDBI_PackerFlags);
    max_special_len = (int16_t)m68k_mem_rd16be_at(buf_info_addr + XFDBI_Error);
    if (allow_special && !xfd_prepare_special_input(
                             recog_packer_flags, max_special_len, &special_ptr)) {
        out->valid = 1;
        out->recognized = 1;
        out->error_code = XFDERR_NOMEMORY;
        strcpy(out->packer_name, "<password-buffer-out-of-range>");
        g_last_xfd_buffer_result = *out;
        xfd_release_masteralloc_target(buf_info_addr);
        xfd_free_bufferinfo(buf_info_addr, buf_info_is_object_alloc);
        return 0;
    }

    m68k_mem_wr32be_at(buf_info_addr + XFDBI_Special, special_ptr);

    decrunch_returned = call_xfd_lvo(expand_lvo, 0, 0, buf_info_addr, 0, &ret_d0);
    print_trace(
        "[XFD] %s call result: returned=%d D0=0x%08X err=%u tgt=0x%08X "
        "saveLen=%u tgtLen=%u flags=0x%04X\n",
        trace_tag ? trace_tag : "xfd_expand_buffer", decrunch_returned,
        ret_d0, (unsigned)m68k_mem_rd16be_at(buf_info_addr + XFDBI_Error),
        m68k_mem_rd32be_at(buf_info_addr + XFDBI_TargetBuffer),
        m68k_mem_rd32be_at(buf_info_addr + XFDBI_TargetBufSaveLen),
        m68k_mem_rd32be_at(buf_info_addr + XFDBI_TargetBufLen),
        (unsigned)m68k_mem_rd16be_at(buf_info_addr + XFDBI_PackerFlags));

    out->valid = 1;
    out->recognized = 1;
    out->error_code = m68k_mem_rd16be_at(buf_info_addr + XFDBI_Error);
    out->packer_flags = m68k_mem_rd16be_at(buf_info_addr + XFDBI_PackerFlags);
    out->target_len = m68k_mem_rd32be_at(buf_info_addr + XFDBI_TargetBufSaveLen);
    out->final_len = m68k_mem_rd32be_at(buf_info_addr + XFDBI_FinalTargetLen);
    out->decr_address = m68k_mem_rd32be_at(buf_info_addr + XFDBI_DecrAddress);
    out->jump_address = m68k_mem_rd32be_at(buf_info_addr + XFDBI_JmpAddress);

    packer_name_ptr = m68k_mem_rd32be_at(buf_info_addr + XFDBI_PackerName);
    if (packer_name_ptr == 0)
        packer_name_ptr = read_packer_name_from_slave(buf_info_addr);
    read_68k_cstr_safe(packer_name_ptr, out->packer_name,
                       sizeof(out->packer_name));
    if (out->packer_name[0] == 0)
        strcpy(out->packer_name, "<none>");

    target_ptr = m68k_mem_rd32be_at(buf_info_addr + XFDBI_TargetBuffer);
    target_save_len = m68k_mem_rd32be_at(buf_info_addr + XFDBI_TargetBufSaveLen);
    target_alloc_len = m68k_mem_rd32be_at(buf_info_addr + XFDBI_TargetBufLen);
    if (out->target_len == 0 && target_alloc_len != 0) {
        out->target_len = target_alloc_len;
    }

    if ((!decrunch_returned || !ret_d0) &&
        !(out->error_code == XFDERR_OK && target_ptr != 0 &&
          out->target_len > 0)) {
        g_last_xfd_buffer_result = *out;
        xfd_release_masteralloc_target(buf_info_addr);
        xfd_free_bufferinfo(buf_info_addr, buf_info_is_object_alloc);
        return 0;
    }

    if (io->target_ptr_68k && io->target_len && target_ptr && out->target_len) {
        if ((target_ptr + out->target_len) < RAM_SIZE &&
            (io->target_ptr_68k + out->target_len) < RAM_SIZE &&
            out->target_len <= io->target_len) {
            memcpy(&g_ram[io->target_ptr_68k], &g_ram[target_ptr], out->target_len);
        } else {
            out->error_code = XFDERR_NOMEMORY;
            xfd_release_masteralloc_target(buf_info_addr);
            xfd_free_bufferinfo(buf_info_addr, buf_info_is_object_alloc);
            g_last_xfd_buffer_result = *out;
            return 0;
        }
    }

    g_last_xfd_buffer_result = *out;
    print_trace("[XFD] %s: src=0x%08X len=%u outLen=%u err=%u name='%s'\n",
                trace_tag ? trace_tag : "xfd_expand_buffer", source_ptr,
                source_len, out->target_len, out->error_code, out->packer_name);

    xfd_release_masteralloc_target(buf_info_addr);
    xfd_free_bufferinfo(buf_info_addr, buf_info_is_object_alloc);
    return (out->error_code == XFDERR_OK && out->target_len > 0) ? 1 : 0;
}

int xfd_decrunch_buffer(const xfd_buffer_io_t* io, xfd_buffer_result_t* out) {
    return xfd_expand_buffer_with_lvo(io, out, g_xfd_recog_lvo,
                                      XFD_LVO_DECRUNCH_BUFFER, 1,
                                      "xfd_decrunch_buffer");
}

int xfd_unlink_buffer(const xfd_buffer_io_t* io, xfd_buffer_result_t* out) {
    uint32_t linker_info_addr = 0;
    int      linker_info_is_object_alloc = 0;
    uint32_t ret_d0 = 0;
    int      unlink_returned = 0;
    uint32_t linker_name_ptr = 0;
    uint32_t save1_ptr = 0;
    uint32_t save2_ptr = 0;
    uint32_t save1_len = 0;
    uint32_t save2_len = 0;
    uint32_t chosen_ptr = 0;
    uint32_t chosen_len = 0;

    if (!io || !out) {
        return 0;
    }

    memset(out, 0, sizeof(*out));
    g_xfd_decrunch_budget_exhausted = 0;

    if (!g_xfdmaster_base && !xfd_init_library()) {
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<init-failed>");
        g_last_xfd_buffer_result = *out;
        return 0;
    }
    if (io->source_ptr_68k == 0 || io->source_len == 0 ||
        io->source_ptr_68k + io->source_len >= RAM_SIZE) {
        out->error_code = XFDERR_NOSOURCE;
        strcpy(out->packer_name, "<invalid-input>");
        g_last_xfd_buffer_result = *out;
        return 0;
    }

    linker_info_addr = xfd_alloc_linkerinfo(&linker_info_is_object_alloc);
    if (linker_info_addr == 0 || (linker_info_addr + XFDLI_SIZE) >= RAM_SIZE) {
        out->error_code = XFDERR_NOMEMORY;
        strcpy(out->packer_name, "<linkerinfo-alloc-failed>");
        g_last_xfd_buffer_result = *out;
        if (linker_info_addr)
            xfd_free_linkerinfo(linker_info_addr, linker_info_is_object_alloc);
        return 0;
    }

    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Buffer, io->source_ptr_68k);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_BufLen, io->source_len);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_LinkerName, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Unlink, 0);
    m68k_mem_wr16be_at(linker_info_addr + XFDLI_Reserved, 0);
    m68k_mem_wr16be_at(linker_info_addr + XFDLI_Error, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Hunk1, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Hunk2, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Amount1, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Amount2, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Save1, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_Save2, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_SaveLen1, 0);
    m68k_mem_wr32be_at(linker_info_addr + XFDLI_SaveLen2, 0);

    if (!call_xfd_lvo(XFD_LVO_RECOG_LINKER, 0, 0, linker_info_addr, 0, &ret_d0)) {
        out->recognized = 0;
        out->error_code = XFDERR_NOTSUPPORTED;
        strcpy(out->packer_name, "<call-failed>");
        g_last_xfd_buffer_result = *out;
        xfd_free_linkerinfo(linker_info_addr, linker_info_is_object_alloc);
        return 0;
    }

    out->valid = 1;
    out->recognized = ret_d0 ? 1 : 0;
    out->error_code = m68k_mem_rd16be_at(linker_info_addr + XFDLI_Error);
    linker_name_ptr = m68k_mem_rd32be_at(linker_info_addr + XFDLI_LinkerName);
    read_68k_cstr_safe(linker_name_ptr, out->packer_name,
                       sizeof(out->packer_name));
    if (out->packer_name[0] == 0) {
        strcpy(out->packer_name, "<none>");
    }

    if (!ret_d0) {
        g_last_xfd_buffer_result = *out;
        xfd_free_linkerinfo(linker_info_addr, linker_info_is_object_alloc);
        return 0;
    }

    unlink_returned =
        call_xfd_lvo(XFD_LVO_UNLINK, 0, 0, linker_info_addr, 0, &ret_d0);
    out->error_code = m68k_mem_rd16be_at(linker_info_addr + XFDLI_Error);
    save1_ptr = m68k_mem_rd32be_at(linker_info_addr + XFDLI_Save1);
    save2_ptr = m68k_mem_rd32be_at(linker_info_addr + XFDLI_Save2);
    save1_len = m68k_mem_rd32be_at(linker_info_addr + XFDLI_SaveLen1);
    save2_len = m68k_mem_rd32be_at(linker_info_addr + XFDLI_SaveLen2);

    out->unlink_part1_ptr_68k = save1_ptr;
    out->unlink_part1_len = save1_len;
    out->unlink_part2_ptr_68k = save2_ptr;
    out->unlink_part2_len = save2_len;

    chosen_ptr = save1_ptr;
    chosen_len = save1_len;
    if ((chosen_ptr == 0 || chosen_len == 0) && save2_ptr && save2_len) {
        chosen_ptr = save2_ptr;
        chosen_len = save2_len;
    }

    out->target_len = chosen_len;
    out->final_len = save1_len + save2_len;

    print_trace(
        "[XFD] xfd_unlink_buffer: returned=%d D0=0x%08X err=%u "
        "save1=0x%08X/%u save2=0x%08X/%u name='%s'\n",
        unlink_returned, ret_d0, out->error_code, save1_ptr, save1_len,
        save2_ptr, save2_len, out->packer_name);

    if ((!unlink_returned || !ret_d0) &&
        !(out->error_code == XFDERR_OK && chosen_ptr != 0 && chosen_len > 0)) {
        g_last_xfd_buffer_result = *out;
        xfd_free_linkerinfo(linker_info_addr, linker_info_is_object_alloc);
        return 0;
    }

    if (io->target_ptr_68k && io->target_len && chosen_ptr && chosen_len) {
        if ((chosen_ptr + chosen_len) < RAM_SIZE &&
            (io->target_ptr_68k + chosen_len) < RAM_SIZE &&
            chosen_len <= io->target_len) {
            memcpy(&g_ram[io->target_ptr_68k], &g_ram[chosen_ptr], chosen_len);
        } else {
            out->error_code = XFDERR_NOMEMORY;
            g_last_xfd_buffer_result = *out;
            xfd_free_linkerinfo(linker_info_addr, linker_info_is_object_alloc);
            return 0;
        }
    }

    g_last_xfd_buffer_result = *out;
    xfd_free_linkerinfo(linker_info_addr, linker_info_is_object_alloc);
    return (out->error_code == XFDERR_OK && out->target_len > 0) ? 1 : 0;
}

int xfd_scan_data(const xfd_buffer_io_t* io, uint16_t scan_flags,
                  xfd_scan_node_info_t* out_nodes, size_t capacity,
                  xfd_scan_data_result_t*  out_result,
                  xfd_scan_hook_callback_t hook_cb, void* hook_user_ctx) {
    uint32_t result_ptr_addr = 0;
    uint32_t ret_d0 = 0;
    uint32_t scan_list_addr = 0;
    uint32_t scan_hook_addr = 0;
    uint32_t node_ptr = 0;
    size_t   match_count = 0;
    int      ok = 0;
    unsigned guard = 0;

    if (!io || !out_result) {
        return 0;
    }

    memset(out_result, 0, sizeof(*out_result));

    if (!g_xfdmaster_base && !xfd_init_library()) {
        out_result->error_code = XFDERR_NOTSUPPORTED;
        return 0;
    }

    if (io->source_ptr_68k == 0 || io->source_len == 0 ||
        io->source_ptr_68k + io->source_len > RAM_SIZE) {
        out_result->error_code = XFDERR_NOSOURCE;
        return 0;
    }

    result_ptr_addr = (uint32_t)svc_allocmem(4u, 0x00010001u);
    if (result_ptr_addr == 0 || result_ptr_addr + 3u >= RAM_SIZE) {
        out_result->error_code = XFDERR_NOMEMORY;
        if (result_ptr_addr != 0) {
            svc_freemem(result_ptr_addr);
        }
        return 0;
    }

    g_xfd_scan_hook_cb = hook_cb;
    g_xfd_scan_hook_user_ctx = hook_user_ctx;
    g_xfd_scan_hook_total_bytes = io->source_len;

    if (hook_cb != NULL && xfd_prepare_scan_hook_stub() &&
        call_xfd_lvo(XFD_LVO_INIT_SCAN_HOOK, 0, 0, XFD_SCAN_HOOK_STUB_ADDR, 0,
                     &ret_d0) &&
        ret_d0 != 0u) {
        scan_hook_addr = ret_d0;
    }

    m68k_mem_wr32be_at(result_ptr_addr, 0u);
    if (!call_xfd_lvo_ex(XFD_LVO_SCAN_DATA, io->source_len, scan_flags,
                         io->source_ptr_68k, result_ptr_addr, scan_hook_addr,
                         &ret_d0)) {
        out_result->error_code = XFDERR_NOTSUPPORTED;
        if (scan_hook_addr != 0u) {
            xfd_free_object(scan_hook_addr);
        }
        g_xfd_scan_hook_cb = NULL;
        g_xfd_scan_hook_user_ctx = NULL;
        g_xfd_scan_hook_total_bytes = 0u;
        svc_freemem(result_ptr_addr);
        return 0;
    }

    out_result->valid = 1;
    out_result->error_code = (uint16_t)(ret_d0 & 0xFFFFu);
    scan_list_addr = m68k_mem_rd32be_at(result_ptr_addr);
    ok = (out_result->error_code == XFDERR_OK ||
          out_result->error_code == XFDERR_HOOKBREAK)
             ? 1
             : 0;

    if (ok) {
        node_ptr = scan_list_addr;
        while (node_ptr != 0 && guard++ < 65536u) {
            uint32_t next_ptr;
            uint32_t data_ptr;
            uint32_t data_len;
            uint32_t packer_name_ptr;
            uint16_t packer_flags;

            if (node_ptr + XFDSN_SIZE > RAM_SIZE) {
                break;
            }

            next_ptr = m68k_mem_rd32be_at(node_ptr + XFDSN_Next);
            data_ptr = m68k_mem_rd32be_at(node_ptr + XFDSN_Save);
            data_len = m68k_mem_rd32be_at(node_ptr + XFDSN_SaveLen);
            packer_name_ptr = m68k_mem_rd32be_at(node_ptr + XFDSN_PackerName);
            packer_flags = m68k_mem_rd16be_at(node_ptr + XFDSN_PackerFlags);

            if (out_nodes && match_count < capacity) {
                xfd_scan_node_info_t* node_info = &out_nodes[match_count];
                memset(node_info, 0, sizeof(*node_info));
                node_info->node_ptr_68k = node_ptr;
                node_info->data_ptr_68k = data_ptr;
                node_info->data_len = data_len;
                node_info->packer_flags = packer_flags;
                read_68k_cstr_safe(packer_name_ptr, node_info->packer_name,
                                   sizeof(node_info->packer_name));
                if (node_info->packer_name[0] == 0) {
                    strcpy(node_info->packer_name, "<none>");
                }
            } else if (out_nodes) {
                out_result->truncated = 1;
            }

            match_count++;

            if (next_ptr == node_ptr) {
                break;
            }
            node_ptr = next_ptr;
        }
    }

    out_result->match_count = (uint32_t)match_count;

    print_trace(
        "[XFD] xfd_scan_data: src=0x%08X len=%u flags=0x%04X err=%u "
        "matches=%u list=0x%08X\n",
        io->source_ptr_68k, io->source_len, (unsigned)scan_flags,
        (unsigned)out_result->error_code,
        (unsigned)out_result->match_count, scan_list_addr);

    if (scan_list_addr != 0 && ok) {
        xfd_free_scan_list(scan_list_addr);
    }
    if (scan_hook_addr != 0u) {
        xfd_free_object(scan_hook_addr);
    }
    g_xfd_scan_hook_cb = NULL;
    g_xfd_scan_hook_user_ctx = NULL;
    g_xfd_scan_hook_total_bytes = 0u;
    svc_freemem(result_ptr_addr);
    return ok;
}

int xfd_test_hunk_structure_new(uint32_t source_ptr_68k, uint32_t source_len,
                                uint16_t* out_error_code) {
    uint32_t ret_d0 = XFDERR_NOTSUPPORTED;
    uint16_t err_code = XFDERR_NOTSUPPORTED;

    if (out_error_code)
        *out_error_code = XFDERR_NOTSUPPORTED;

    if (!g_xfdmaster_base && !xfd_init_library()) {
        return 0;
    }
    if (source_ptr_68k == 0 || source_len == 0 ||
        source_ptr_68k + source_len >= RAM_SIZE) {
        if (out_error_code)
            *out_error_code = XFDERR_NOSOURCE;
        return 0;
    }

    if (!call_xfd_lvo(XFD_LVO_TEST_HUNK_STRUCTURE_NEW, source_len, 0,
                      source_ptr_68k, 0, &ret_d0)) {
        if (out_error_code)
            *out_error_code = XFDERR_NOTSUPPORTED;
        return 0;
    }

    err_code = (uint16_t)(ret_d0 & 0xFFFFu);
    if (out_error_code)
        *out_error_code = err_code;

    return (err_code == XFDERR_OK) ? 1 : 0;
}

int xfd_get_error_text(uint16_t err_code, char* out, size_t out_size) {
    const char* txt = "unknown";
    if (!out || out_size == 0) {
        return 0;
    }

    switch (err_code) {
        case XFDERR_OK:
            txt = "ok";
            break;
        case XFDERR_NOMEMORY:
            txt = "no memory";
            break;
        case XFDERR_NOSLAVE:
            txt = "no slave";
            break;
        case XFDERR_NOTSUPPORTED:
            txt = "not supported";
            break;
        case XFDERR_UNKNOWN:
            txt = "unknown format";
            break;
        case XFDERR_NOSOURCE:
            txt = "missing source";
            break;
        case XFDERR_WRONGPASSWORD:
            txt = "wrong password";
            break;
        case XFDERR_BADHUNK:
            txt = "bad hunk structure";
            break;
        case XFDERR_CORRUPTEDDATA:
            txt = "corrupted data";
            break;
        case XFDERR_MISSINGRESOURCE:
            txt = "missing resource";
            break;
        case XFDERR_WRONGKEY:
            txt = "wrong key";
            break;
        case XFDERR_BETTERCPU:
            txt = "better CPU required";
            break;
        case XFDERR_HOOKBREAK:
            txt = "hook break";
            break;
        case XFDERR_DOSERROR:
            txt = "dos error";
            break;
        case XFDERR_NOTARGET:
            txt = "no user target";
            break;
        case XFDERR_TARGETTOOSMALL:
            txt = "target too small";
            break;
        case XFDERR_TARGETNOTSUPPORTED:
            txt = "target not supported";
            break;
        case XFDERR_UNDEFINEDHUNK:
            txt = "undefined hunk type";
            break;
        case XFDERR_NOHUNKHEADER:
            txt = "file is not executable (missing hunk header)";
            break;
        case XFDERR_BADEXTTYPE:
            txt = "bad hunk extension type";
            break;
        case XFDERR_BUFFERTRUNCATED:
            txt = "truncated executable buffer";
            break;
        case XFDERR_WRONGHUNKAMOUNT:
            txt = "wrong amount of hunks";
            break;
        case XFDERR_NOOVERLAYS:
            txt = "overlays are not allowed";
            break;
        case XFDERR_UNSUPPORTEDHUNK:
            txt = "unsupported hunk type";
            break;
        case XFDERR_BADRELMODE:
            txt = "unknown relocation mode";
            break;
        default:
            break;
    }

    strncpy(out, txt, out_size - 1);
    out[out_size - 1] = 0;
    return 1;
}
