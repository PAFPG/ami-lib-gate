#include "bridge_utils.h"
#include "flow_path_utils.h"
#include "m68k.h"
#include "shim_api.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define XPK_BRIDGE_ERR_CALL_FAILED (-1000)

int32_t         svc_openlibrary(uint32_t name_68k, uint32_t ver);
int32_t         svc_allocmem(uint32_t size, uint32_t flags);
int32_t         svc_freemem(uint32_t addr);
extern uint32_t g_last_added_library_base;

#define XPKERR_SMALLBUF (-10)
#define XPKERR_NOTPACKED (-23)
#define XPKTYPE_UNPACKED 0u

uint32_t        g_xpkmaster_base = 0;
static uint32_t g_xpk_last_ret_d1 = 0;
static char     g_xpk_last_error_text[96];
static char     g_xpk_active_password[128];
static int      g_xpk_password_request_seen = 0;

static int call_xpk_lvo(int32_t lvo, uint32_t d0, uint32_t d1, uint32_t a0,
                        uint32_t a1, uint32_t* out_d0);

static void xpk_clear_last_error_text(void) { g_xpk_last_error_text[0] = 0; }

static void xpk_set_last_error_text(const char* text) {
    size_t i = 0;

    g_xpk_last_error_text[0] = 0;
    if (!text || !text[0])
        return;

    while (text[i] && i + 1 < sizeof(g_xpk_last_error_text)) {
        g_xpk_last_error_text[i] = text[i];
        i++;
    }
    g_xpk_last_error_text[i] = 0;
}

static int xpk_write_path(uint32_t addr, const char* path,
                          int32_t* out_error_code) {
    if (write_68k_cstr_limited(addr, 256u, path))
        return 1;

    if (out_error_code)
        *out_error_code = -16;
    xpk_set_last_error_text("Amiga path exceeds 255 bytes");
    return 0;
}

static void xpk_capture_fault_text(int32_t fault_code) {
    uint32_t err_header_ptr = 0x00017040u;
    uint32_t err_text_ptr = 0x00017050u;
    uint32_t fault_ret = 0xFFFFFFFFu;
    char     err_text[96];

    xpk_clear_last_error_text();

    if (fault_code == XPKERR_OK)
        return;
    if (fault_code == XPK_BRIDGE_ERR_CALL_FAILED) {
        xpk_set_last_error_text(
            "bridge call failed before xpkmaster returned a fault string");
        return;
    }
    if (fault_code == -1) {
        xpk_set_last_error_text("xpkmaster.library is not available");
        return;
    }
    if (!g_xpkmaster_base || !ptr_in_ram_range(err_header_ptr, 8u) ||
        !ptr_in_ram_range(err_text_ptr, 80u)) {
        return;
    }

    memset(&g_ram[err_header_ptr], 0, 8u);
    memset(&g_ram[err_text_ptr], 0, 80u);
    (void)write_68k_cstr_limited(err_header_ptr, 8u, "xpk");
    if (!call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u, err_header_ptr,
                      err_text_ptr, &fault_ret)) {
        return;
    }
    read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
    if (err_text[0])
        xpk_set_last_error_text(err_text);
}

void xpk_set_password(const char* password) {
    size_t i = 0;
    g_xpk_active_password[0] = 0;
    if (!password || !password[0])
        return;
    while (password[i] && i + 1 < sizeof(g_xpk_active_password)) {
        g_xpk_active_password[i] = password[i];
        i++;
    }
    g_xpk_active_password[i] = 0;
}

void xpk_note_password_request(void) { g_xpk_password_request_seen = 1; }

static int xpk_read_host_file_size_u32(const char* path, uint32_t* out_size) {
    FILE* f = 0;
    long  end_pos = 0;

    if (out_size)
        *out_size = 0u;
    if (!path || !path[0] || !out_size)
        return 0;

    f = fopen(path, "rb");
    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    end_pos = ftell(f);
    fclose(f);

    if (end_pos < 0 || (unsigned long)end_pos > 0xFFFFFFFFul) {
        return 0;
    }

    *out_size = (uint32_t)(unsigned long)end_pos;
    return 1;
}

int xpk_get_last_error_text(char* out, size_t out_size) {
    size_t i = 0;
    if (!out || out_size == 0)
        return 0;
    out[0] = 0;
    while (i + 1 < out_size && g_xpk_last_error_text[i]) {
        out[i] = g_xpk_last_error_text[i];
        i++;
    }
    out[i] = 0;
    return out[0] ? 1 : 0;
}

static int call_abs_with_regs_ex(uint32_t target, uint32_t d0, uint32_t d1,
                                 uint32_t a0, uint32_t a1, uint32_t a6,
                                 uint32_t* out_d0, uint32_t* out_a0) {
    return bridge_call_abs_with_regs_ex(EXEC_TRAMPOLINE_ABS_CALL,
                                        EXEC_CALL_SP_OTHER, 200000u, 128u, target,
                                        d0, d1, a0, a1, a6, out_d0, out_a0);
}

static int call_abs_with_stack3_ex(uint32_t target, uint32_t arg0,
                                   uint32_t arg1, uint32_t arg2, uint32_t d0,
                                   uint32_t a0, uint32_t a6, uint32_t* out_d0,
                                   uint32_t* out_a0) {
    return bridge_call_abs_with_stack3_ex(
        EXEC_TRAMPOLINE_XPK_LVO, EXEC_CALL_SP_OTHER, 200000u, 128u, target, arg0,
        arg1, arg2, d0, a0, a6, out_d0, out_a0);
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

static int is_plausible_libbase(uint32_t base) {
    if (base == 0 || (base & 1u))
        return 0;
    if (base >= RAM_SIZE)
        return 0;
    if (base + 31u >= RAM_SIZE)
        return 0;
    return 1;
}

static int is_xpk_init_base_candidate(uint32_t base) {
    if (!is_plausible_libbase(base))
        return 0;
    return base != EXEC_FAKE_BASE && base != GRAPHICS_FAKE_BASE &&
           base != INTUITION_FAKE_BASE && base != DOS_FAKE_BASE &&
           base != UTILITY_FAKE_BASE && base != LOCALE_FAKE_BASE &&
           base != LOCALE_OBJECT_FAKE_BASE;
}

static int call_xpk_lvo(int32_t lvo, uint32_t d0, uint32_t d1, uint32_t a0,
                        uint32_t a1, uint32_t* out_d0) {
    uint32_t          exec_at = 0x00000560;
    uint8_t*          p = &g_ram[exec_at];
    bridge_ctrl_ctx_t saved;
    bridge_stop_ctx_t outer_stop;
    int16_t           disp = (int16_t)lvo;
    unsigned          cycles_per_step = BRIDGE_CYCLES_PER_STEP_DEFAULT;
    unsigned          max_steps = BRIDGE_MAX_STEPS_XPK_LVO;
    unsigned          step;
    unsigned          idle_steps;
    uint32_t          activity_epoch;

    max_steps = bridge_steps_from_override_or_steps(g_max_cycles_override,
                                                    max_steps, cycles_per_step);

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
    m68k_set_reg(M68K_REG_A6, g_xpkmaster_base);
    if (!bridge_set_call_context_for_call(EXEC_CALL_SP_OTHER, outer_stop.pc,
                                          NULL)) {
        bridge_restore_ctrl_ctx(&saved);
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
        if (bridge_stop_marker_hit(exec_at + 4u))
            break;
        if (pc == 0 || pc >= RAM_SIZE)
            break;
    }

    if (out_d0)
        *out_d0 = m68k_get_reg(NULL, M68K_REG_D0);
    g_xpk_last_ret_d1 = m68k_get_reg(NULL, M68K_REG_D1);
    bridge_restore_ctrl_ctx(&saved);

    {
        int returned = bridge_stop_marker_hit(exec_at + 4u);
        if (!returned) {
            print_trace(
                "[XPK][WARN] LVO %d did not return (PC=0x%08X D0=0x%08X A6=0x%08X "
                "A7=0x%08X lastPC=0x%08X prevPC=0x%08X)\n",
                lvo, m68k_get_reg(NULL, M68K_REG_PC),
                m68k_get_reg(NULL, M68K_REG_D0), m68k_get_reg(NULL, M68K_REG_A6),
                m68k_get_reg(NULL, M68K_REG_A7), g_last_exec_pc, g_prev_exec_pc);
        }
        bridge_restore_stop_ctx(&outer_stop);
        return returned;
    }
}

static void xpk_release_object(uint32_t object_type, uint32_t object_ptr,
                               int is_object_alloc) {
    uint32_t ret_d0 = 0;
    if (object_ptr == 0u)
        return;

    if (is_object_alloc) {
        if (!call_xpk_lvo(XPK_LVO_FREE_OBJECT, object_type, 0, object_ptr, 0,
                          &ret_d0)) {
            svc_freemem(object_ptr);
        }
        return;
    }

    svc_freemem(object_ptr);
}

static int xpk_prepare_progress_hook(uint32_t* out_hook_addr) {
    uint32_t progress_hook_addr = XPK_PROGRESS_HOOK_ADDR;
    uint32_t callhookpkt_vector =
        (uint32_t)((int32_t)UTILITY_FAKE_BASE + (int32_t)(-102));

    if (!ptr_in_ram_range(progress_hook_addr, 20u)) {
        return 0;
    }

    memset(&g_ram[progress_hook_addr], 0, 20u);
    m68k_mem_wr32be_at(progress_hook_addr + 8u, callhookpkt_vector);

    if (out_hook_addr)
        *out_hook_addr = progress_hook_addr;
    return 1;
}

int xpk_init_library(void) {
    uint32_t loaded_base;
    uint32_t rt_d0 = 0;
    uint32_t rt_a0 = 0;
    uint32_t rt2_d0 = 0;
    uint32_t rt2_a0 = 0;

    if (g_xpkmaster_base) {
        return 1;
    }

    if (m68k_get_usable_memory_limit() <= (HEAP_BASE + HEAP_SIZE)) {
        loaded_base = load_hunk_library_into_68k_exec_alloc(
            "amiga/libs/xpkmaster.library");
    } else {
        loaded_base = load_hunk_library_into_68k("amiga/libs/xpkmaster.library");
    }
    if (!loaded_base) {
        uint32_t load_status = hunk_get_last_load_status();
        uint32_t name_ptr = write_68k_cstr_limited(
            HOST_SCRATCH_XPK_LIB_NAME, HOST_SCRATCH_LIB_NAME_CAPACITY,
            "xpkmaster.library");
        int32_t lib = svc_openlibrary(name_ptr, 4);
        if (lib <= 0) {
            print_trace("[XPK] xpkmaster load failed status=%s\n",
                        hunk_get_last_load_status_text());
            return 0;
        }
        if (load_status == HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED) {
            print_trace(
                "[XPK] fallback OpenLibrary used after unsupported hunk format\n");
        }
        g_xpkmaster_base = (uint32_t)lib;
        return 1;
    }

    if (!(g_xvs_rt_init_addr && g_xvs_rt_init_addr < RAM_SIZE) ||
        g_xvs_seglist_bptr == 0) {
        g_xpkmaster_base = loaded_base;
        return 1;
    }

    if ((g_xvs_resident_flags & 0x80) != 0) {
        uint32_t init_addr = g_xvs_rt_init_addr;
        uint32_t data_size;
        uint32_t func_table;
        uint32_t data_tab;
        uint32_t init_func;
        uint32_t alloc_addr;
        uint32_t neg_reserve = LIB_NEG_RESERVE;
        int      installed_vectors = 0;
        int      init_ok = 0;

        if (init_addr + 15 >= RAM_SIZE) {
            g_xpkmaster_base = loaded_base;
            return 1;
        }

        data_size = m68k_mem_rd32be_at(init_addr + 0);
        func_table = m68k_mem_rd32be_at(init_addr + 4);
        data_tab = m68k_mem_rd32be_at(init_addr + 8);
        init_func = m68k_mem_rd32be_at(init_addr + 12);

        if (data_size < 256)
            data_size = 256;
        alloc_addr = (uint32_t)svc_allocmem(data_size + neg_reserve + 64u, 0x10001);
        if (alloc_addr) {
            g_xpkmaster_base = alloc_addr + neg_reserve;
        } else {
            g_xpkmaster_base = loaded_base;
        }

        bridge_apply_simple_data_init(g_xpkmaster_base, data_tab);
        installed_vectors = bridge_install_autoinit_vectors(
            g_xpkmaster_base, func_table, 1, 128, 0, 0);
        if (ptr_in_ram_range(g_xpkmaster_base + 18, 2)) {
            uint16_t neg_size = (uint16_t)((installed_vectors + 1) * 6u);
            if (neg_size < 0x24u)
                neg_size = 0x24u;
            if (neg_size > neg_reserve)
                neg_size = (uint16_t)neg_reserve;
            m68k_mem_wr16be_at(g_xpkmaster_base + 16, neg_size);
            m68k_mem_wr16be_at(g_xpkmaster_base + 18, (uint16_t)data_size);
        }

        if (init_func && init_func < RAM_SIZE) {
            g_last_added_library_base = 0;
            call_abs_with_stack3_ex(
                init_func, g_xpkmaster_base, g_xvs_seglist_bptr, EXEC_FAKE_BASE,
                g_xpkmaster_base, g_xvs_seglist_bptr, EXEC_FAKE_BASE, &rt_d0, &rt_a0);

            if (!is_plausible_libbase(rt_d0)) {
                call_abs_with_stack3_ex(init_func, g_xpkmaster_base,
                                        (g_xvs_seglist_bptr << 2), EXEC_FAKE_BASE,
                                        g_xpkmaster_base, (g_xvs_seglist_bptr << 2),
                                        EXEC_FAKE_BASE, &rt2_d0, &rt2_a0);
                if (is_plausible_libbase(rt2_d0)) {
                    rt_d0 = rt2_d0;
                    rt_a0 = rt2_a0;
                }
            }

            if (is_xpk_init_base_candidate(g_last_added_library_base)) {
                g_xpkmaster_base = g_last_added_library_base;
                init_ok = 1;
            } else if (is_xpk_init_base_candidate(rt_d0)) {
                g_xpkmaster_base = rt_d0;
                init_ok = 1;
            } else if (is_xpk_init_base_candidate(rt_a0)) {
                g_xpkmaster_base = rt_a0;
                init_ok = 1;
            }
        }

        if (!init_ok) {
            print_trace(
                "[XPK][WARN] AUTOINIT did not return plausible base "
                "(D0=0x%08X A0=0x%08X), fallback to loaded base 0x%08X\n",
                rt_d0, rt_a0, loaded_base);
            g_xpkmaster_base = loaded_base;
        }

        return 1;
    }

    call_abs_with_regs_ex(g_xvs_rt_init_addr, 0, 0, g_xvs_seglist_bptr, 0,
                          EXEC_FAKE_BASE, &rt_d0, &rt_a0);

    if (is_runtime_base_candidate(rt_d0)) {
        g_xpkmaster_base = rt_d0;
    } else if (is_runtime_base_candidate(rt_a0)) {
        g_xpkmaster_base = rt_a0;
    } else {
        g_xpkmaster_base = loaded_base;
    }

    return 1;
}

static void copy_packer_name(char* out, const uint8_t* src) {
    unsigned i;
    if (!out)
        return;
    out[0] = 0;
    if (!src)
        return;

    for (i = 0; i < 6; i++) {
        uint8_t c = src[i];
        if (c == 0)
            break;
        out[i] = (char)c;
    }
    out[i] = 0;
}

static void copy_fixed_text(char* out, size_t out_size, const uint8_t* src,
                            size_t src_len) {
    size_t i;
    size_t n = 0;
    if (!out || out_size == 0)
        return;
    out[0] = 0;
    if (!src || src_len == 0)
        return;

    for (i = 0; i < src_len && (n + 1) < out_size; i++) {
        uint8_t c = src[i];
        if (c == 0)
            break;
        out[n++] = (char)c;
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t'))
        n--;
    out[n] = 0;
}

static void copy_68k_cstr(char* out, size_t out_size, uint32_t ptr) {
    size_t n = 0;
    if (!out || out_size == 0)
        return;
    out[0] = 0;
    if (!ptr_in_ram_range(ptr, 1))
        return;

    while ((n + 1) < out_size && ptr < RAM_SIZE) {
        uint8_t c = g_ram[ptr++];
        if (c == 0)
            break;
        out[n++] = (char)c;
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t'))
        n--;
    out[n] = 0;
}

static void xpk_try_fill_sublib_texts(const char* packer_name, char* long_name,
                                      size_t long_name_size, char* description,
                                      size_t description_size) {
    char     sublib_path[64];
    uint32_t path_ptr;
    int32_t  base32;
    uint32_t sublib_base;
    uint32_t vec_addr;
    uint32_t entry;
    uint32_t info_ptr = 0;
    uint32_t xi_name_ptr;
    uint32_t xi_long_ptr;
    uint32_t xi_desc_ptr;
    size_t   i = 0;

    if (!packer_name || !packer_name[0])
        return;
    if ((long_name && long_name[0]) && (description && description[0]))
        return;

    memcpy(sublib_path, "compressors/xpk", 15);
    while (i < 6 && packer_name[i] && (15 + i + 9) < sizeof(sublib_path)) {
        sublib_path[15 + i] = packer_name[i];
        i++;
    }
    memcpy(&sublib_path[15 + i], ".library", 9);

    path_ptr = write_68k_cstr_limited(HOST_SCRATCH_XPK_SUBLIB_PATH,
                                      HOST_SCRATCH_XPK_SUBLIB_PATH_CAPACITY,
                                      sublib_path);
    if (!ptr_in_ram_range(path_ptr, 8))
        return;

    base32 = svc_openlibrary(path_ptr, 0);
    if (base32 <= 0)
        return;
    sublib_base = (uint32_t)base32;

    if (sublib_base < 30u)
        return;
    vec_addr = sublib_base - 30u;
    if (!ptr_in_ram_range(vec_addr, 6))
        return;
    if (g_ram[vec_addr + 0] != 0x4E || g_ram[vec_addr + 1] != 0xF9)
        return;

    entry = m68k_mem_rd32be_at(vec_addr + 2);
    if (!ptr_in_ram_range(entry, 2))
        return;

    if (!call_abs_with_regs_ex(entry, 0, 0, 0, 0, sublib_base, &info_ptr, 0))
        return;
    if (!ptr_in_ram_range(info_ptr, 28))
        return;

    xi_name_ptr = m68k_mem_rd32be_at(info_ptr + 8u);
    xi_long_ptr = m68k_mem_rd32be_at(info_ptr + 12u);
    xi_desc_ptr = m68k_mem_rd32be_at(info_ptr + 16u);
    print_trace("[XPK] sublib '%s' XpkInfo: flags=0x%08X max_in=%u def_in=%u\n",
                packer_name ? packer_name : "?",
                (unsigned)m68k_mem_rd32be_at(info_ptr + 24u),
                (unsigned)m68k_mem_rd32be_at(info_ptr + 28u),
                (unsigned)m68k_mem_rd32be_at(info_ptr + 36u));

    if (long_name && long_name_size > 0 && long_name[0] == 0) {
        copy_68k_cstr(long_name, long_name_size, xi_long_ptr);
        if (long_name[0] == 0) {
            copy_68k_cstr(long_name, long_name_size, xi_name_ptr);
        }
    }

    if (description && description_size > 0 && description[0] == 0) {
        copy_68k_cstr(description, description_size, xi_desc_ptr);
    }
}

int xpk_query_packers(xpk_query_result_t* out) {
    uint32_t tags_ptr = 0x00017000u;
    uint32_t list_ptr = 0;
    uint32_t ret_d0 = 0xFFFFFFFFu;
    uint32_t count;
    uint32_t i;
    int      list_is_object_alloc = 0;
    int      ok = 0;

    if (!out)
        return 0;
    memset(out, 0, sizeof(*out));
    out->valid = 1;
    xpk_clear_last_error_text();

    if (!xpk_init_library()) {
        out->error_code = -1;
        xpk_capture_fault_text(out->error_code);
        return 0;
    }

    if (!call_xpk_lvo(XPK_LVO_ALLOC_OBJECT, XPKOBJ_PACKERLIST, 0, 0, 0,
                      &list_ptr) ||
        !ptr_in_ram_range(list_ptr, 4 + (XPK_MAX_PACKERS * 6u))) {
        list_ptr = (uint32_t)svc_allocmem(4 + (XPK_MAX_PACKERS * 6u), 0x10001u);
        if (!ptr_in_ram_range(list_ptr, 4 + (XPK_MAX_PACKERS * 6u))) {
            out->error_code = -7;
            return 0;
        }
        list_is_object_alloc = 0;
    } else {
        list_is_object_alloc = 1;
    }

    memset(&g_ram[list_ptr], 0, 4 + (XPK_MAX_PACKERS * 6u));

    if (!ptr_in_ram_range(tags_ptr, 24)) {
        out->error_code = -16;
        goto cleanup;
    }

    m68k_mem_wr32be_at(tags_ptr + 0, XPK_PackersQuery);
    m68k_mem_wr32be_at(tags_ptr + 4, list_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8, XPK_Preferences);
    m68k_mem_wr32be_at(tags_ptr + 12, 0);
    m68k_mem_wr32be_at(tags_ptr + 16, 0);
    m68k_mem_wr32be_at(tags_ptr + 20, 0);

    if (!call_xpk_lvo(XPK_LVO_QUERY, 0, 0, tags_ptr, 0, &ret_d0)) {
        out->error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        xpk_capture_fault_text(out->error_code);
        goto cleanup;
    }

    out->error_code = (int32_t)ret_d0;
    if ((int32_t)ret_d0 != XPKERR_OK) {
        xpk_capture_fault_text(out->error_code);
        goto cleanup;
    }

    count = m68k_mem_rd32be_at(list_ptr + 0);
    if (count > XPK_MAX_PACKERS)
        count = XPK_MAX_PACKERS;
    out->packer_count = count;

    for (i = 0; i < count; i++) {
        copy_packer_name(out->packer_names[i], &g_ram[list_ptr + 4 + (i * 6u)]);
    }

    ok = 1;

cleanup:
    xpk_release_object(XPKOBJ_PACKERLIST, list_ptr, list_is_object_alloc);
    return ok;
}

int xpk_query_packer_info(const char* packer_name, xpk_packer_info_t* out) {
    uint32_t tags_ptr = 0x00017100u;
    uint32_t info_ptr = 0;
    uint32_t name_ptr = 0x00017200u;
    uint32_t ret_d0 = 0xFFFFFFFFu;
    int      query_ok = 0;
    int      info_is_object_alloc = 0;
    int      ok = 0;
    size_t   i;

    if (!out)
        return 0;
    memset(out, 0, sizeof(*out));
    out->valid = 1;
    xpk_clear_last_error_text();

    if (!packer_name || !packer_name[0]) {
        out->error_code = -16;
        return 0;
    }

    if (!xpk_init_library()) {
        out->error_code = -1;
        xpk_capture_fault_text(out->error_code);
        return 0;
    }

    if (!call_xpk_lvo(XPK_LVO_ALLOC_OBJECT, 1u, 0, 0, 0, &info_ptr) ||
        !ptr_in_ram_range(info_ptr, 160u)) {
        info_ptr = (uint32_t)svc_allocmem(160u, 0x10001u);
        if (!ptr_in_ram_range(info_ptr, 160u)) {
            out->error_code = -7;
            return 0;
        }
        info_is_object_alloc = 0;
    } else {
        info_is_object_alloc = 1;
    }
    memset(&g_ram[info_ptr], 0, 160u);

    if (!ptr_in_ram_range(name_ptr, 8u) || !ptr_in_ram_range(tags_ptr, 40u)) {
        out->error_code = -16;
        goto cleanup;
    }

    memset(&g_ram[name_ptr], 0, 8u);
    for (i = 0; i < 6u && packer_name[i]; i++) {
        g_ram[name_ptr + (uint32_t)i] = (uint8_t)packer_name[i];
    }

    m68k_mem_wr32be_at(tags_ptr + 0, XPK_PackerQuery);
    m68k_mem_wr32be_at(tags_ptr + 4, info_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8, XPK_PackMethod);
    m68k_mem_wr32be_at(tags_ptr + 12, name_ptr);
    m68k_mem_wr32be_at(tags_ptr + 16, XPK_PackMode);
    m68k_mem_wr32be_at(tags_ptr + 20, 0);
    m68k_mem_wr32be_at(tags_ptr + 24, XPK_Preferences);
    m68k_mem_wr32be_at(tags_ptr + 28, 0);
    m68k_mem_wr32be_at(tags_ptr + 32, 0);
    m68k_mem_wr32be_at(tags_ptr + 36, 0);

    if (call_xpk_lvo(XPK_LVO_QUERY, 0, 0, tags_ptr, 0, &ret_d0)) {
        out->error_code = (int32_t)ret_d0;
        print_trace("[XPK] PackerQuery '%s' raw ret_d0=%d\n",
                    packer_name ? packer_name : "?", (int)(int32_t)ret_d0);
        if ((int32_t)ret_d0 == XPKERR_OK) {
            query_ok = 1;
            copy_fixed_text(out->packer_name, sizeof(out->packer_name),
                            &g_ram[info_ptr + 0], 24u);
            copy_fixed_text(out->long_name, sizeof(out->long_name),
                            &g_ram[info_ptr + 24], 32u);
            copy_fixed_text(out->description, sizeof(out->description),
                            &g_ram[info_ptr + 56], 80u);
            out->flags = m68k_mem_rd32be_at(info_ptr + 136u);
            out->max_chunk = m68k_mem_rd32be_at(info_ptr + 140u);
            out->def_chunk = m68k_mem_rd32be_at(info_ptr + 144u);
            out->def_mode = m68k_mem_rd16be_at(info_ptr + 148u);
            print_trace(
                "[XPK] PackerQuery '%s': flags=0x%08X max_chunk=%u "
                "def_chunk=%u def_mode=%u\n",
                packer_name ? packer_name : "?", (unsigned)out->flags,
                (unsigned)out->max_chunk, (unsigned)out->def_chunk,
                (unsigned)out->def_mode);
        } else {
            xpk_capture_fault_text(out->error_code);
        }
    } else {
        out->error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        xpk_capture_fault_text(out->error_code);
    }

    xpk_try_fill_sublib_texts(packer_name, out->long_name, sizeof(out->long_name),
                              out->description, sizeof(out->description));

    if (!out->packer_name[0]) {
        copy_fixed_text(out->packer_name, sizeof(out->packer_name),
                        &g_ram[name_ptr], 6u);
    }

    if (query_ok || out->long_name[0] || out->description[0]) {
        ok = 1;
        goto cleanup;
    }

cleanup:
    xpk_release_object(1u, info_ptr, info_is_object_alloc);
    return ok;
}

int xpk_query_mode_info(const char* packer_name, uint32_t mode,
                        xpk_mode_info_t* out) {
    uint32_t tags_ptr = 0x00017300u;
    uint32_t mode_ptr = 0;
    uint32_t name_ptr = 0x00017400u;
    uint32_t ret_d0 = 0xFFFFFFFFu;
    int      mode_is_object_alloc = 0;
    int      ok = 0;
    size_t   i;

    if (!out)
        return 0;
    memset(out, 0, sizeof(*out));
    out->valid = 1;
    xpk_clear_last_error_text();

    if (!packer_name || !packer_name[0]) {
        out->error_code = -16;
        return 0;
    }

    if (!xpk_init_library()) {
        out->error_code = -1;
        xpk_capture_fault_text(out->error_code);
        return 0;
    }

    if (!call_xpk_lvo(XPK_LVO_ALLOC_OBJECT, 2u, 0, 0, 0, &mode_ptr) ||
        !ptr_in_ram_range(mode_ptr, 80u)) {
        mode_ptr = (uint32_t)svc_allocmem(80u, 0x10001u);
        if (!ptr_in_ram_range(mode_ptr, 80u)) {
            out->error_code = -7;
            return 0;
        }
        mode_is_object_alloc = 0;
    } else {
        mode_is_object_alloc = 1;
    }
    memset(&g_ram[mode_ptr], 0, 80u);

    if (!ptr_in_ram_range(name_ptr, 8u) || !ptr_in_ram_range(tags_ptr, 40u)) {
        out->error_code = -16;
        goto cleanup;
    }

    memset(&g_ram[name_ptr], 0, 8u);
    for (i = 0; i < 6u && packer_name[i]; i++) {
        g_ram[name_ptr + (uint32_t)i] = (uint8_t)packer_name[i];
    }

    m68k_mem_wr32be_at(tags_ptr + 0, XPK_ModeQuery);
    m68k_mem_wr32be_at(tags_ptr + 4, mode_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8, XPK_PackMethod);
    m68k_mem_wr32be_at(tags_ptr + 12, name_ptr);
    m68k_mem_wr32be_at(tags_ptr + 16, XPK_PackMode);
    m68k_mem_wr32be_at(tags_ptr + 20, mode);
    m68k_mem_wr32be_at(tags_ptr + 24, XPK_Preferences);
    m68k_mem_wr32be_at(tags_ptr + 28, 0);
    m68k_mem_wr32be_at(tags_ptr + 32, 0);
    m68k_mem_wr32be_at(tags_ptr + 36, 0);

    if (!call_xpk_lvo(XPK_LVO_QUERY, 0, 0, tags_ptr, 0, &ret_d0)) {
        out->error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        xpk_capture_fault_text(out->error_code);
        goto cleanup;
    }

    out->error_code = (int32_t)ret_d0;
    if ((int32_t)ret_d0 != XPKERR_OK) {
        xpk_capture_fault_text(out->error_code);
        goto cleanup;
    }

    out->upto = m68k_mem_rd32be_at(mode_ptr + 4u);
    out->flags = m68k_mem_rd32be_at(mode_ptr + 8u);
    out->pack_memory = m68k_mem_rd32be_at(mode_ptr + 12u);
    out->unpack_memory = m68k_mem_rd32be_at(mode_ptr + 16u);
    out->pack_speed = m68k_mem_rd32be_at(mode_ptr + 20u);
    out->unpack_speed = m68k_mem_rd32be_at(mode_ptr + 24u);
    out->ratio_tenths_percent = m68k_mem_rd16be_at(mode_ptr + 28u);
    out->chunk_size_kb = m68k_mem_rd16be_at(mode_ptr + 30u);
    copy_fixed_text(out->description, sizeof(out->description),
                    &g_ram[mode_ptr + 32u], 10u);

    ok = 1;

cleanup:
    xpk_release_object(2u, mode_ptr, mode_is_object_alloc);
    return ok;
}

static void fill_xpk_file_info_from_fib(uint32_t         fib_ptr,
                                        xpk_file_info_t* out) {
    if (!out || !ptr_in_ram_range(fib_ptr, 96u))
        return;
    out->type = m68k_mem_rd32be_at(fib_ptr + 0u);
    out->unpacked_len = m68k_mem_rd32be_at(fib_ptr + 4u);
    out->packed_len = m68k_mem_rd32be_at(fib_ptr + 8u);
    out->next_chunk_len = m68k_mem_rd32be_at(fib_ptr + 12u);
    out->unpacked_cur = m68k_mem_rd32be_at(fib_ptr + 16u);
    out->packed_cur = m68k_mem_rd32be_at(fib_ptr + 20u);
    out->packer_id = m68k_mem_rd32be_at(fib_ptr + 24u);
    copy_fixed_text(out->packer_name, sizeof(out->packer_name),
                    &g_ram[fib_ptr + 28u], 6u);
    out->sub_version = m68k_mem_rd16be_at(fib_ptr + 34u);
    out->master_version = m68k_mem_rd16be_at(fib_ptr + 36u);
    out->flags = m68k_mem_rd32be_at(fib_ptr + 38u);
    out->ratio_tenths_percent = (int32_t)m68k_mem_rd32be_at(fib_ptr + 58u);
}

static int xpk_pack_buffer_via_open_write_close(
    uint32_t in_ptr, uint32_t in_len, const char* method, uint32_t pack_mode,
    uint32_t out_ptr, uint32_t out_capacity, uint32_t* out_len,
    int32_t* out_error_code) {
    uint32_t tags_ptr = 0x00017900u;
    uint32_t method_ptr = 0x00017980u;
    uint32_t out_len_ptr = 0x00017988u;
    uint32_t fib_handle_ptr = 0x0001798Cu;
    uint32_t err_header_ptr = 0x00017990u;
    uint32_t err_text_ptr = 0x000179A0u;
    uint32_t password_ptr = 0x00017A00u;
    uint32_t open_d0 = 0xFFFFFFFFu;
    uint32_t write_d0 = 0xFFFFFFFFu;
    uint32_t close_d0 = 0xFFFFFFFFu;
    uint32_t fib_handle = 0u;
    uint32_t remaining = in_len;
    uint32_t cursor = in_ptr;
    uint32_t chunk_size_kb = (in_len + 1023u) / 1024u;
    char     err_text[96];
    size_t   i;

    if (chunk_size_kb == 0u)
        chunk_size_kb = 1u;

    if (out_len)
        *out_len = 0u;
    if (out_error_code)
        *out_error_code = -16;

    if (!ptr_in_ram_range(tags_ptr, 80u) || !ptr_in_ram_range(method_ptr, 8u) ||
        !ptr_in_ram_range(out_len_ptr, 4u) ||
        !ptr_in_ram_range(fib_handle_ptr, 4u) ||
        !ptr_in_ram_range(err_header_ptr, 8u) ||
        !ptr_in_ram_range(err_text_ptr, 80u)) {
        return 0;
    }
    if (g_xpk_active_password[0] && !ptr_in_ram_range(password_ptr, 128u)) {
        return 0;
    }

    memset(&g_ram[method_ptr], 0, 8u);
    memset(&g_ram[tags_ptr], 0, 80u);
    for (i = 0; i < 6u && method[i]; i++) {
        g_ram[method_ptr + (uint32_t)i] = (uint8_t)method[i];
    }
    m68k_mem_wr32be_at(out_len_ptr, 0u);
    m68k_mem_wr32be_at(fib_handle_ptr, 0u);
    memset(&g_ram[err_header_ptr], 0, 8u);
    (void)write_68k_cstr_limited(err_header_ptr, 8u, "xpk");
    memset(&g_ram[err_text_ptr], 0, 80u);
    if (g_xpk_active_password[0]) {
        memset(&g_ram[password_ptr], 0, 128u);
        (void)write_68k_cstr_limited(password_ptr, 128u,
                                     g_xpk_active_password);
    }

    m68k_mem_wr32be_at(tags_ptr + 0u, XPK_OutBuf);
    m68k_mem_wr32be_at(tags_ptr + 4u, out_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8u, XPK_OutBufLen);
    m68k_mem_wr32be_at(tags_ptr + 12u, out_capacity);
    m68k_mem_wr32be_at(tags_ptr + 16u, XPK_GetOutLen);
    m68k_mem_wr32be_at(tags_ptr + 20u, out_len_ptr);
    m68k_mem_wr32be_at(tags_ptr + 24u, XPK_PackMethod);
    m68k_mem_wr32be_at(tags_ptr + 28u, method_ptr);
    m68k_mem_wr32be_at(tags_ptr + 32u, XPK_ChunkSize);
    m68k_mem_wr32be_at(tags_ptr + 36u, chunk_size_kb);
    m68k_mem_wr32be_at(tags_ptr + 40u, XPK_InLen);
    m68k_mem_wr32be_at(tags_ptr + 44u, in_len);
    m68k_mem_wr32be_at(tags_ptr + 48u, XPK_GetError);
    m68k_mem_wr32be_at(tags_ptr + 52u, err_text_ptr);
    (void)pack_mode;
    if (g_xpk_active_password[0]) {
        m68k_mem_wr32be_at(tags_ptr + 56u, XPK_Password);
        m68k_mem_wr32be_at(tags_ptr + 60u, password_ptr);
        m68k_mem_wr32be_at(tags_ptr + 64u, 0u);
        m68k_mem_wr32be_at(tags_ptr + 68u, 0u);
    } else {
        m68k_mem_wr32be_at(tags_ptr + 56u, 0u);
        m68k_mem_wr32be_at(tags_ptr + 60u, 0u);
    }

    if (!call_xpk_lvo(XPK_LVO_OPEN, 0, 0, fib_handle_ptr, tags_ptr, &open_d0)) {
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }
    if ((int32_t)open_d0 != XPKERR_OK) {
        if (out_error_code)
            *out_error_code = (int32_t)open_d0;
        return 0;
    }

    fib_handle = m68k_mem_rd32be_at(fib_handle_ptr);
    if (!ptr_in_ram_range(fib_handle, 96u)) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    while (remaining > 0u) {
        uint32_t next_len = m68k_mem_rd32be_at(fib_handle + 12u);
        uint32_t write_len;
        int      write_ok = 0;
        unsigned retry_count = 0u;
        if (next_len == 0u || next_len > remaining) {
            next_len = remaining;
        }
        write_len = next_len;

        while (!write_ok) {
            if (++retry_count > 256u) {
                if (out_error_code)
                    *out_error_code = -16;
                (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
                return 0;
            }
            if (!call_xpk_lvo(XPK_LVO_WRITE, write_len, 0, fib_handle, cursor,
                              &write_d0)) {
                if (out_error_code)
                    *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
                (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
                return 0;
            }
            if ((int32_t)write_d0 == XPKERR_OK) {
                write_ok = 1;
                break;
            }
            if ((int32_t)write_d0 == -16) {
                uint32_t suggested_next = m68k_mem_rd32be_at(fib_handle + 12u);
                uint32_t suggested_len = g_xpk_last_ret_d1;
                if (suggested_next > 0u && suggested_next != write_len &&
                    suggested_next <= remaining) {
                    write_len = suggested_next;
                    continue;
                }
                if (suggested_len > 0u && suggested_len != write_len &&
                    suggested_len <= remaining) {
                    write_len = suggested_len;
                    continue;
                }
            }
            if (out_error_code)
                *out_error_code = (int32_t)write_d0;
            (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
            return 0;
        }

        cursor += write_len;
        remaining -= write_len;
    }

    if (!call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0)) {
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }
    if ((int32_t)close_d0 != XPKERR_OK) {
        if (out_error_code)
            *out_error_code = (int32_t)close_d0;
        return 0;
    }

    if (out_len)
        *out_len = m68k_mem_rd32be_at(out_len_ptr);
    if (!out_len || *out_len == 0u) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }
    if (*out_len > out_capacity) {
        if (out_error_code)
            *out_error_code = -10;
        return 0;
    }

    read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
    if (err_text[0]) {
        memcpy(g_xpk_last_error_text, err_text, sizeof(g_xpk_last_error_text));
        g_xpk_last_error_text[sizeof(g_xpk_last_error_text) - 1] = 0;
    }

    return 1;
}

static int xpk_pack_file_via_open_write_close(const char* amiga_input_path,
                                              const char* amiga_output_path,
                                              const char* method,
                                              uint32_t    pack_mode,
                                              int32_t*    out_error_code) {
    uint32_t tags_ptr = 0x00017900u;
    uint32_t method_ptr = 0x00017980u;
    uint32_t out_name_ptr = 0x00017990u;
    uint32_t fib_handle_ptr = 0x00017B90u;
    uint32_t err_header_ptr = 0x00017B94u;
    uint32_t err_text_ptr = 0x00017BA0u;
    uint32_t password_ptr = 0x00017C00u;
    uint32_t open_d0 = 0xFFFFFFFFu;
    uint32_t write_d0 = 0xFFFFFFFFu;
    uint32_t close_d0 = 0xFFFFFFFFu;
    uint32_t fib_handle = 0u;
    uint32_t input_len = 0u;
    uint32_t chunk_68k_ptr = 0u;
    uint32_t chunk_capacity = 0u;
    uint32_t remaining = 0u;
    uint32_t chunk_size_kb = 0u;
    char     err_text[96];
    char     input_host_path[1024];
    char     output_host_path[1024];
    FILE*    input_file = NULL;
    size_t   i;

    if (out_error_code)
        *out_error_code = -16;

    if (!amiga_input_path || !amiga_input_path[0] || !amiga_output_path ||
        !amiga_output_path[0] || !method || !method[0]) {
        return 0;
    }

    if (!ptr_in_ram_range(tags_ptr, 96u) || !ptr_in_ram_range(method_ptr, 8u) ||
        !ptr_in_ram_range(out_name_ptr, 256u) ||
        !ptr_in_ram_range(fib_handle_ptr, 4u) ||
        !ptr_in_ram_range(err_header_ptr, 8u) ||
        !ptr_in_ram_range(err_text_ptr, 80u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }
    if (g_xpk_active_password[0] && !ptr_in_ram_range(password_ptr, 128u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    memset(&g_ram[out_name_ptr], 0, 256u);
    if (!xpk_write_path(out_name_ptr, amiga_output_path, out_error_code))
        return 0;

    flow_amiga_to_host_path(amiga_input_path, input_host_path,
                            sizeof(input_host_path));
    flow_amiga_to_host_path(amiga_output_path, output_host_path,
                            sizeof(output_host_path));
    if (!xpk_read_host_file_size_u32(input_host_path, &input_len) ||
        input_len == 0u) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }
    chunk_size_kb = (input_len + 1023u) / 1024u;
    if (chunk_size_kb == 0u)
        chunk_size_kb = 1u;

    if (!ensure_parent_directories_host(output_host_path)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    input_file = fopen(input_host_path, "rb");
    if (!input_file) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    memset(&g_ram[method_ptr], 0, 8u);
    memset(&g_ram[tags_ptr], 0, 96u);
    for (i = 0; i < 6u && method[i]; i++) {
        g_ram[method_ptr + (uint32_t)i] = (uint8_t)method[i];
    }
    m68k_mem_wr32be_at(fib_handle_ptr, 0u);
    memset(&g_ram[err_header_ptr], 0, 8u);
    (void)write_68k_cstr_limited(err_header_ptr, 8u, "xpk");
    memset(&g_ram[err_text_ptr], 0, 80u);
    if (g_xpk_active_password[0]) {
        memset(&g_ram[password_ptr], 0, 128u);
        (void)write_68k_cstr_limited(password_ptr, 128u,
                                     g_xpk_active_password);
    }

    m68k_mem_wr32be_at(tags_ptr + 0u, XPK_OutName);
    m68k_mem_wr32be_at(tags_ptr + 4u, out_name_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8u, XPK_PackMethod);
    m68k_mem_wr32be_at(tags_ptr + 12u, method_ptr);
    m68k_mem_wr32be_at(tags_ptr + 16u, XPK_ChunkSize);
    m68k_mem_wr32be_at(tags_ptr + 20u, chunk_size_kb);
    m68k_mem_wr32be_at(tags_ptr + 24u, XPK_InLen);
    m68k_mem_wr32be_at(tags_ptr + 28u, input_len);
    m68k_mem_wr32be_at(tags_ptr + 32u, XPK_GetError);
    m68k_mem_wr32be_at(tags_ptr + 36u, err_text_ptr);
    (void)pack_mode;
    if (g_xpk_active_password[0]) {
        m68k_mem_wr32be_at(tags_ptr + 40u, XPK_Password);
        m68k_mem_wr32be_at(tags_ptr + 44u, password_ptr);
        m68k_mem_wr32be_at(tags_ptr + 48u, 0u);
        m68k_mem_wr32be_at(tags_ptr + 52u, 0u);
    } else {
        m68k_mem_wr32be_at(tags_ptr + 40u, 0u);
        m68k_mem_wr32be_at(tags_ptr + 44u, 0u);
    }

    if (!call_xpk_lvo(XPK_LVO_OPEN, 0, 0, fib_handle_ptr, tags_ptr, &open_d0)) {
        print_trace("[XPK][stream-pack] XpkOpen call failed\n");
        fclose(input_file);
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }
    if ((int32_t)open_d0 != XPKERR_OK) {
        print_trace("[XPK][stream-pack] XpkOpen returned err=%ld\n",
                    (long)(int32_t)open_d0);
        fclose(input_file);
        if (out_error_code)
            *out_error_code = (int32_t)open_d0;
        return 0;
    }

    fib_handle = m68k_mem_rd32be_at(fib_handle_ptr);
    if (!ptr_in_ram_range(fib_handle, 96u) && ptr_in_ram_range(open_d0, 96u)) {
        fib_handle = open_d0;
    }
    if (!ptr_in_ram_range(fib_handle, 96u)) {
        print_trace(
            "[XPK][stream-pack] invalid fib handle ptr=0x%08X open_d0=0x%08X\n",
            fib_handle, open_d0);
        fclose(input_file);
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    remaining = input_len;
    while (remaining > 0u) {
        uint32_t base_len = m68k_mem_rd32be_at(fib_handle + 12u);
        uint32_t write_len;
        long     loop_start_pos;

        if (base_len == 0u || base_len > remaining) {
            base_len = remaining;
        }
        print_trace("[XPK][stream-pack] write loop remaining=%u next_nlen=%u\n",
                    (unsigned)remaining, (unsigned)base_len);
        if (base_len == 0u) {
            break;
        }

        loop_start_pos = ftell(input_file);
        if (loop_start_pos < 0) {
            fclose(input_file);
            (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
            if (chunk_68k_ptr)
                (void)svc_freemem(chunk_68k_ptr);
            if (out_error_code)
                *out_error_code = -16;
            return 0;
        }

        write_len = base_len;
        {
            unsigned retry_count = 0u;
            for (;;) {
                size_t read_len;

                if (++retry_count > 256u) {
                    fclose(input_file);
                    (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
                    if (chunk_68k_ptr)
                        (void)svc_freemem(chunk_68k_ptr);
                    if (out_error_code)
                        *out_error_code = -16;
                    return 0;
                }

                if (chunk_capacity < write_len) {
                    if (chunk_68k_ptr) {
                        (void)svc_freemem(chunk_68k_ptr);
                        chunk_68k_ptr = 0u;
                        chunk_capacity = 0u;
                    }
                    chunk_68k_ptr = (uint32_t)svc_allocmem(write_len + 16u, 0x10001u);
                    if (!chunk_68k_ptr || !ptr_in_ram_range(chunk_68k_ptr, write_len)) {
                        fclose(input_file);
                        (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
                        if (out_error_code)
                            *out_error_code = -16;
                        return 0;
                    }
                    chunk_capacity = write_len;
                }

                if (fseek(input_file, loop_start_pos, SEEK_SET) != 0) {
                    fclose(input_file);
                    (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
                    if (chunk_68k_ptr)
                        (void)svc_freemem(chunk_68k_ptr);
                    if (out_error_code)
                        *out_error_code = -16;
                    return 0;
                }

                read_len = fread(&g_ram[chunk_68k_ptr], 1u, write_len, input_file);
                if (read_len != write_len) {
                    fclose(input_file);
                    (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
                    if (chunk_68k_ptr)
                        (void)svc_freemem(chunk_68k_ptr);
                    if (out_error_code)
                        *out_error_code = -16;
                    return 0;
                }

                if (!call_xpk_lvo(XPK_LVO_WRITE, write_len, 0, fib_handle,
                                  chunk_68k_ptr, &write_d0)) {
                    fclose(input_file);
                    (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
                    if (chunk_68k_ptr)
                        (void)svc_freemem(chunk_68k_ptr);
                    if (out_error_code)
                        *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
                    return 0;
                }

                if ((int32_t)write_d0 == XPKERR_OK) {
                    print_trace("[XPK][stream-pack] XpkWrite ok len=%u\n",
                                (unsigned)write_len);
                    if (fseek(input_file, loop_start_pos + (long)write_len, SEEK_SET) !=
                        0) {
                        fclose(input_file);
                        (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
                        if (chunk_68k_ptr)
                            (void)svc_freemem(chunk_68k_ptr);
                        if (out_error_code)
                            *out_error_code = -16;
                        return 0;
                    }
                    remaining -= write_len;
                    break;
                }

                if ((int32_t)write_d0 == -16) {
                    uint32_t suggested_next = m68k_mem_rd32be_at(fib_handle + 12u);
                    uint32_t suggested_len = g_xpk_last_ret_d1;
                    print_trace(
                        "[XPK][stream-pack] XpkWrite badparams len=%u "
                        "suggested_nlen=%u d1=0x%08X\n",
                        (unsigned)write_len, (unsigned)suggested_next,
                        (unsigned)suggested_len);
                    if (suggested_next > 0u && suggested_next != write_len &&
                        suggested_next <= remaining) {
                        write_len = suggested_next;
                        continue;
                    }
                    if (suggested_len > 0u && suggested_len != write_len &&
                        suggested_len <= remaining) {
                        write_len = suggested_len;
                        continue;
                    }
                }

                fclose(input_file);
                (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
                print_trace("[XPK][stream-pack] XpkWrite failed err=%ld len=%u\n",
                            (long)(int32_t)write_d0, (unsigned)write_len);
                if (chunk_68k_ptr)
                    (void)svc_freemem(chunk_68k_ptr);
                if (out_error_code)
                    *out_error_code = (int32_t)write_d0;
                return 0;
            }
        }
    }

    fclose(input_file);
    if (chunk_68k_ptr)
        (void)svc_freemem(chunk_68k_ptr);

    if (!call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0)) {
        print_trace("[XPK][stream-pack] XpkClose call failed\n");
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }
    if ((int32_t)close_d0 != XPKERR_OK) {
        print_trace("[XPK][stream-pack] XpkClose returned err=%ld\n",
                    (long)(int32_t)close_d0);
        if (out_error_code)
            *out_error_code = (int32_t)close_d0;
        return 0;
    }

    read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
    if (err_text[0]) {
        memcpy(g_xpk_last_error_text, err_text, sizeof(g_xpk_last_error_text));
        g_xpk_last_error_text[sizeof(g_xpk_last_error_text) - 1] = 0;
    }

    if (out_error_code)
        *out_error_code = XPKERR_OK;
    return 1;
}

int xpk_pack_buffer_stream(uint32_t in_ptr, uint32_t in_len, const char* method,
                           uint32_t pack_mode, uint32_t out_ptr,
                           uint32_t out_capacity, uint32_t* out_len,
                           int32_t* out_error_code) {
    return xpk_pack_buffer_via_open_write_close(in_ptr, in_len, method, pack_mode,
                                                out_ptr, out_capacity, out_len,
                                                out_error_code);
}

int xpk_pack_file_stream(const char* amiga_input_path,
                         const char* amiga_output_path, const char* method,
                         uint32_t pack_mode, int32_t* out_error_code) {
    return xpk_pack_file_via_open_write_close(amiga_input_path, amiga_output_path,
                                              method, pack_mode, out_error_code);
}

static int xpk_unpack_file_via_open_read_close(const char* amiga_input_path,
                                               const char* amiga_output_path,
                                               int32_t*    out_error_code) {
    uint32_t tags_ptr = 0x00018100u;
    uint32_t in_name_ptr = 0x00018200u;
    uint32_t fib_handle_ptr = 0x00018300u;
    uint32_t err_header_ptr = 0x00018304u;
    uint32_t err_text_ptr = 0x00018310u;
    uint32_t password_ptr = 0x00018370u;
    uint32_t open_d0 = 0xFFFFFFFFu;
    uint32_t read_d0 = 0xFFFFFFFFu;
    uint32_t close_d0 = 0xFFFFFFFFu;
    uint32_t fib_handle = 0u;
    uint32_t chunk_68k_ptr = 0u;
    uint32_t chunk_capacity = 0u;
    uint32_t output_len = 0u;
    uint32_t remaining = 0u;
    char     err_text[96];
    char     output_host_path[1024];
    FILE*    output_file = NULL;

    g_xpk_last_error_text[0] = 0;
    if (out_error_code)
        *out_error_code = -16;

    if (!amiga_input_path || !amiga_input_path[0] || !amiga_output_path ||
        !amiga_output_path[0]) {
        return 0;
    }

    if (!ptr_in_ram_range(tags_ptr, 80u) ||
        !ptr_in_ram_range(in_name_ptr, 256u) ||
        !ptr_in_ram_range(fib_handle_ptr, 4u) ||
        !ptr_in_ram_range(err_header_ptr, 8u) ||
        !ptr_in_ram_range(err_text_ptr, 80u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }
    if (g_xpk_active_password[0] && !ptr_in_ram_range(password_ptr, 128u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    memset(&g_ram[in_name_ptr], 0, 256u);
    if (!xpk_write_path(in_name_ptr, amiga_input_path, out_error_code))
        return 0;

    flow_amiga_to_host_path(amiga_output_path, output_host_path,
                            sizeof(output_host_path));
    if (!ensure_parent_directories_host(output_host_path)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    output_file = fopen(output_host_path, "wb");
    if (!output_file) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    memset(&g_ram[tags_ptr], 0, 80u);
    m68k_mem_wr32be_at(fib_handle_ptr, 0u);
    memset(&g_ram[err_header_ptr], 0, 8u);
    (void)write_68k_cstr_limited(err_header_ptr, 8u, "xpk");
    memset(&g_ram[err_text_ptr], 0, 80u);
    if (g_xpk_active_password[0]) {
        memset(&g_ram[password_ptr], 0, 128u);
        (void)write_68k_cstr_limited(password_ptr, 128u,
                                     g_xpk_active_password);
    }

    m68k_mem_wr32be_at(tags_ptr + 0u, XPK_InName);
    m68k_mem_wr32be_at(tags_ptr + 4u, in_name_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8u, XPK_Preferences);
    m68k_mem_wr32be_at(tags_ptr + 12u, 0u);
    m68k_mem_wr32be_at(tags_ptr + 16u, XPK_GetError);
    m68k_mem_wr32be_at(tags_ptr + 20u, err_text_ptr);
    if (g_xpk_active_password[0]) {
        m68k_mem_wr32be_at(tags_ptr + 24u, XPK_Password);
        m68k_mem_wr32be_at(tags_ptr + 28u, password_ptr);
        m68k_mem_wr32be_at(tags_ptr + 32u, 0u);
        m68k_mem_wr32be_at(tags_ptr + 36u, 0u);
    } else {
        m68k_mem_wr32be_at(tags_ptr + 24u, 0u);
        m68k_mem_wr32be_at(tags_ptr + 28u, 0u);
    }

    if (!call_xpk_lvo(XPK_LVO_OPEN, 0, 0, fib_handle_ptr, tags_ptr, &open_d0)) {
        fclose(output_file);
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }
    fib_handle = m68k_mem_rd32be_at(fib_handle_ptr);
    if (!ptr_in_ram_range(fib_handle, 96u) && ptr_in_ram_range(open_d0, 96u)) {
        fib_handle = open_d0;
    }
    if ((int32_t)open_d0 != XPKERR_OK && !ptr_in_ram_range(fib_handle, 96u)) {
        fclose(output_file);
        if (out_error_code)
            *out_error_code = (int32_t)open_d0;
        return 0;
    }
    if (!ptr_in_ram_range(fib_handle, 96u)) {
        fclose(output_file);
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    output_len = m68k_mem_rd32be_at(fib_handle + 4u);
    if (output_len == 0u) {
        fclose(output_file);
        (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    remaining = output_len;
    while (remaining > 0u) {
        uint32_t next_len = m68k_mem_rd32be_at(fib_handle + 12u);
        uint32_t produced_len;

        if (next_len == 0u || next_len > remaining) {
            next_len = remaining;
        }
        if (next_len == 0u) {
            break;
        }

        if (chunk_capacity < next_len) {
            if (chunk_68k_ptr) {
                (void)svc_freemem(chunk_68k_ptr);
                chunk_68k_ptr = 0u;
                chunk_capacity = 0u;
            }
            chunk_68k_ptr = (uint32_t)svc_allocmem(next_len + 16u, 0x10001u);
            if (!chunk_68k_ptr || !ptr_in_ram_range(chunk_68k_ptr, next_len)) {
                fclose(output_file);
                (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
                if (out_error_code)
                    *out_error_code = -16;
                return 0;
            }
            chunk_capacity = next_len;
        }

        if (!call_xpk_lvo(XPK_LVO_READ, next_len, 0, fib_handle, chunk_68k_ptr,
                          &read_d0)) {
            fclose(output_file);
            (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
            if (chunk_68k_ptr)
                (void)svc_freemem(chunk_68k_ptr);
            if (out_error_code)
                *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
            return 0;
        }
        if ((int32_t)read_d0 < 0) {
            fclose(output_file);
            (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
            if (chunk_68k_ptr)
                (void)svc_freemem(chunk_68k_ptr);
            if (out_error_code)
                *out_error_code = (int32_t)read_d0;
            return 0;
        }
        produced_len = read_d0;
        if (produced_len == 0u || produced_len > next_len ||
            produced_len > remaining) {
            fclose(output_file);
            (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
            if (chunk_68k_ptr)
                (void)svc_freemem(chunk_68k_ptr);
            if (out_error_code)
                *out_error_code = -16;
            return 0;
        }

        if (fwrite(&g_ram[chunk_68k_ptr], 1u, produced_len, output_file) !=
            produced_len) {
            fclose(output_file);
            (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
            if (chunk_68k_ptr)
                (void)svc_freemem(chunk_68k_ptr);
            if (out_error_code)
                *out_error_code = -16;
            return 0;
        }

        remaining -= produced_len;
    }

    fclose(output_file);
    if (chunk_68k_ptr)
        (void)svc_freemem(chunk_68k_ptr);

    if (!call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0)) {
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }
    if ((int32_t)close_d0 != XPKERR_OK) {
        if (out_error_code)
            *out_error_code = (int32_t)close_d0;
        return 0;
    }

    read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
    if (err_text[0]) {
        memcpy(g_xpk_last_error_text, err_text, sizeof(g_xpk_last_error_text));
        g_xpk_last_error_text[sizeof(g_xpk_last_error_text) - 1] = 0;
    }

    if (out_error_code)
        *out_error_code = XPKERR_OK;
    return 1;
}

int xpk_unpack_file_stream(const char* amiga_input_path,
                           const char* amiga_output_path,
                           int32_t*    out_error_code) {
    return xpk_unpack_file_via_open_read_close(amiga_input_path,
                                               amiga_output_path, out_error_code);
}

int xpk_examine_file(const char* amiga_input_path, xpk_file_info_t* out) {
    uint32_t fib_ptr = 0x00017500u;
    uint32_t tags_ptr = 0x00017580u;
    uint32_t name_ptr = 0x000175C0u;
    uint32_t fib_handle_ptr = 0x00017640u;
    uint32_t password_ptr = 0x00017680u;
    uint32_t ret_d0 = 0xFFFFFFFFu;
    uint32_t open_d0 = 0xFFFFFFFFu;
    uint32_t close_d0 = 0xFFFFFFFFu;
    uint32_t fib_handle = 0;
    int32_t  examine_code = -33;
    int      have_meaningful_info = 0;
    size_t   i;

    if (!out)
        return 0;
    memset(out, 0, sizeof(*out));
    out->valid = 1;

    if (!amiga_input_path || !amiga_input_path[0]) {
        out->error_code = -16;
        return 0;
    }

    if (!ptr_in_ram_range(fib_ptr, 96u) || !ptr_in_ram_range(tags_ptr, 32u) ||
        !ptr_in_ram_range(name_ptr, 128u) ||
        !ptr_in_ram_range(fib_handle_ptr, 4u)) {
        out->error_code = -7;
        return 0;
    }

    if (g_xpk_active_password[0] && !ptr_in_ram_range(password_ptr, 128u)) {
        out->error_code = -7;
        return 0;
    }

    if (!xpk_init_library()) {
        out->error_code = -1;
        return 0;
    }

    memset(&g_ram[fib_ptr], 0, 96u);
    memset(&g_ram[name_ptr], 0, 128u);
    if (g_xpk_active_password[0]) {
        memset(&g_ram[password_ptr], 0, 128u);
        (void)write_68k_cstr_limited(password_ptr, 128u,
                                     g_xpk_active_password);
    }
    for (i = 0; i < 127u && amiga_input_path[i]; i++) {
        g_ram[name_ptr + (uint32_t)i] = (uint8_t)amiga_input_path[i];
    }

    m68k_mem_wr32be_at(tags_ptr + 0u, XPK_InName);
    m68k_mem_wr32be_at(tags_ptr + 4u, name_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8u, XPK_Preferences);
    m68k_mem_wr32be_at(tags_ptr + 12u, 0u);
    if (g_xpk_active_password[0]) {
        m68k_mem_wr32be_at(tags_ptr + 16u, XPK_Password);
        m68k_mem_wr32be_at(tags_ptr + 20u, password_ptr);
        m68k_mem_wr32be_at(tags_ptr + 24u, 0u);
        m68k_mem_wr32be_at(tags_ptr + 28u, 0u);
    } else {
        m68k_mem_wr32be_at(tags_ptr + 16u, 0u);
        m68k_mem_wr32be_at(tags_ptr + 20u, 0u);
    }

    if (!call_xpk_lvo(XPK_LVO_EXAMINE, 0, 0, fib_ptr, tags_ptr, &ret_d0)) {
        out->error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }

    examine_code = (int32_t)ret_d0;
    out->error_code = examine_code;

    fill_xpk_file_info_from_fib(fib_ptr, out);
    have_meaningful_info =
        (out->type != 0u || out->packed_len != 0u || out->unpacked_len != 0u ||
         out->packer_id != 0u || out->packer_name[0]);
    if (have_meaningful_info) {
        out->error_code = XPKERR_OK;
        return 1;
    }

    m68k_mem_wr32be_at(fib_handle_ptr, 0u);
    if (call_xpk_lvo(XPK_LVO_OPEN, 0, 0, fib_handle_ptr, tags_ptr, &open_d0)) {
        out->error_code = (int32_t)open_d0;
        if ((int32_t)open_d0 == XPKERR_OK || (int32_t)open_d0 > 0) {
            fib_handle = m68k_mem_rd32be_at(fib_handle_ptr);
            if (!ptr_in_ram_range(fib_handle, 96u) &&
                ptr_in_ram_range(open_d0, 96u)) {
                fib_handle = open_d0;
            }
            if (ptr_in_ram_range(fib_handle, 96u)) {
                fill_xpk_file_info_from_fib(fib_handle, out);
                have_meaningful_info = (out->type != 0u || out->packed_len != 0u ||
                                        out->unpacked_len != 0u ||
                                        out->packer_id != 0u || out->packer_name[0]);
            }
            if (ptr_in_ram_range(fib_handle, 96u)) {
                (void)call_xpk_lvo(XPK_LVO_CLOSE, 0, 0, fib_handle, 0, &close_d0);
            }
        }
    }

    if (have_meaningful_info) {
        out->error_code = XPKERR_OK;
        return 1;
    }

    out->error_code = (int32_t)open_d0;
    if (out->error_code == 0 || out->error_code == (int32_t)0xFFFFFFFFu) {
        out->error_code = examine_code;
    }
    return 0;
}

int xpk_pack_buffer(uint32_t in_ptr, uint32_t in_len, const char* source_name,
                    const char* method, uint32_t pack_mode, uint32_t out_ptr,
                    uint32_t out_capacity, uint32_t* out_len,
                    int32_t* out_error_code) {
    uint32_t tags_ptr = 0x00017600u;
    uint32_t method_ptr = 0x00017700u;
    uint32_t name_ptr = 0x00017780u;
    uint32_t out_len_ptr = 0x00017720u;
    uint32_t out_buf_ptr_ptr = 0x00017724u;
    uint32_t out_buf_len_ptr = 0x00017728u;
    uint32_t err_header_ptr = 0x00017730u;
    uint32_t err_text_ptr = 0x00017910u;
    uint32_t password_ptr = 0x00017890u;
    uint32_t ret_d0 = 0xFFFFFFFFu;
    uint32_t fault_ret = 0;
    uint32_t packed_ptr = 0;
    uint32_t packed_buf_len = 0;
    uint32_t progress_hook_addr = 0;
    int      has_progress_hook = 0;
    char     err_text[96];

    g_xpk_last_error_text[0] = 0;
    size_t i;

    if (out_len)
        *out_len = 0;
    if (out_error_code)
        *out_error_code = -16;

    if (!method || !method[0]) {
        return 0;
    }

    if (pack_mode > 100u) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    if (in_len == 0 || !ptr_in_ram_range(in_ptr, in_len)) {
        return 0;
    }

    if (out_capacity == 0 || !ptr_in_ram_range(out_ptr, out_capacity)) {
        return 0;
    }

    if (!ptr_in_ram_range(tags_ptr, 120u) || !ptr_in_ram_range(method_ptr, 8u) ||
        !ptr_in_ram_range(name_ptr, 256u) || !ptr_in_ram_range(out_len_ptr, 4u) ||
        !ptr_in_ram_range(out_buf_ptr_ptr, 4u) ||
        !ptr_in_ram_range(out_buf_len_ptr, 4u) ||
        !ptr_in_ram_range(err_header_ptr, 8u) ||
        !ptr_in_ram_range(err_text_ptr, 80u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }
    if (g_xpk_active_password[0] && !ptr_in_ram_range(password_ptr, 128u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    if (!xpk_init_library()) {
        if (out_error_code)
            *out_error_code = -1;
        return 0;
    }

    memset(&g_ram[method_ptr], 0, 8u);
    memset(&g_ram[tags_ptr], 0, 96u);
    for (i = 0; i < 6u && method[i]; i++) {
        g_ram[method_ptr + (uint32_t)i] = (uint8_t)method[i];
    }
    memset(&g_ram[name_ptr], 0, 256u);
    if (source_name && source_name[0]) {
        if (!write_68k_cstr_limited(name_ptr, 256u, source_name)) {
            if (out_error_code)
                *out_error_code = -16;
            return 0;
        }
    }
    xpk_progress_set_file_hint(source_name);
    if (g_xpk_active_password[0]) {
        memset(&g_ram[password_ptr], 0, 128u);
        if (!write_68k_cstr_limited(password_ptr, 128u,
                                    g_xpk_active_password)) {
            if (out_error_code)
                *out_error_code = -16;
            return 0;
        }
    }

    m68k_mem_wr32be_at(out_len_ptr, 0u);
    m68k_mem_wr32be_at(out_buf_ptr_ptr, 0u);
    m68k_mem_wr32be_at(out_buf_len_ptr, 0u);
    memset(&g_ram[err_header_ptr], 0, 8u);
    if (!write_68k_cstr_limited(err_header_ptr, 8u, "xpk")) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }
    memset(&g_ram[err_text_ptr], 0, 80u);

    has_progress_hook = xpk_prepare_progress_hook(&progress_hook_addr);

    m68k_mem_wr32be_at(tags_ptr + 0, XPK_InBuf);
    m68k_mem_wr32be_at(tags_ptr + 4, in_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8, XPK_InLen);
    m68k_mem_wr32be_at(tags_ptr + 12, in_len);
    m68k_mem_wr32be_at(tags_ptr + 16, XPK_OutBuf);
    m68k_mem_wr32be_at(tags_ptr + 20, out_ptr);
    m68k_mem_wr32be_at(tags_ptr + 24, XPK_OutBufLen);
    m68k_mem_wr32be_at(tags_ptr + 28, out_capacity);
    m68k_mem_wr32be_at(tags_ptr + 32, XPK_GetOutLen);
    m68k_mem_wr32be_at(tags_ptr + 36, out_len_ptr);
    m68k_mem_wr32be_at(tags_ptr + 40, XPK_PackMethod);
    m68k_mem_wr32be_at(tags_ptr + 44, method_ptr);
    m68k_mem_wr32be_at(tags_ptr + 48, XPK_Preferences);
    m68k_mem_wr32be_at(tags_ptr + 52, 0u);
    m68k_mem_wr32be_at(tags_ptr + 56, XPK_PackMode);
    m68k_mem_wr32be_at(tags_ptr + 60, pack_mode);
    m68k_mem_wr32be_at(tags_ptr + 64, XPK_GetError);
    m68k_mem_wr32be_at(tags_ptr + 68, err_text_ptr);
    if (source_name && source_name[0]) {
        m68k_mem_wr32be_at(tags_ptr + 72, XPK_FileName);
        m68k_mem_wr32be_at(tags_ptr + 76, name_ptr);
        if (has_progress_hook) {
            m68k_mem_wr32be_at(tags_ptr + 80, XPK_ChunkHook);
            m68k_mem_wr32be_at(tags_ptr + 84, progress_hook_addr);
            m68k_mem_wr32be_at(tags_ptr + 88, XPK_ChunkReport);
            m68k_mem_wr32be_at(tags_ptr + 92, 1u);
            if (g_xpk_active_password[0]) {
                m68k_mem_wr32be_at(tags_ptr + 96, XPK_Password);
                m68k_mem_wr32be_at(tags_ptr + 100, password_ptr);
                m68k_mem_wr32be_at(tags_ptr + 104, 0u);
                m68k_mem_wr32be_at(tags_ptr + 108, 0u);
            } else {
                m68k_mem_wr32be_at(tags_ptr + 96, 0u);
                m68k_mem_wr32be_at(tags_ptr + 100, 0u);
            }
        } else {
            if (g_xpk_active_password[0]) {
                m68k_mem_wr32be_at(tags_ptr + 80, XPK_Password);
                m68k_mem_wr32be_at(tags_ptr + 84, password_ptr);
                m68k_mem_wr32be_at(tags_ptr + 88, 0u);
                m68k_mem_wr32be_at(tags_ptr + 92, 0u);
            } else {
                m68k_mem_wr32be_at(tags_ptr + 80, 0u);
                m68k_mem_wr32be_at(tags_ptr + 84, 0u);
            }
        }
    } else {
        if (has_progress_hook) {
            m68k_mem_wr32be_at(tags_ptr + 72, XPK_ChunkHook);
            m68k_mem_wr32be_at(tags_ptr + 76, progress_hook_addr);
            m68k_mem_wr32be_at(tags_ptr + 80, XPK_ChunkReport);
            m68k_mem_wr32be_at(tags_ptr + 84, 1u);
            if (g_xpk_active_password[0]) {
                m68k_mem_wr32be_at(tags_ptr + 88, XPK_Password);
                m68k_mem_wr32be_at(tags_ptr + 92, password_ptr);
                m68k_mem_wr32be_at(tags_ptr + 96, 0u);
                m68k_mem_wr32be_at(tags_ptr + 100, 0u);
            } else {
                m68k_mem_wr32be_at(tags_ptr + 88, 0u);
                m68k_mem_wr32be_at(tags_ptr + 92, 0u);
            }
        } else {
            if (g_xpk_active_password[0]) {
                m68k_mem_wr32be_at(tags_ptr + 72, XPK_Password);
                m68k_mem_wr32be_at(tags_ptr + 76, password_ptr);
                m68k_mem_wr32be_at(tags_ptr + 80, 0u);
                m68k_mem_wr32be_at(tags_ptr + 84, 0u);
            } else {
                m68k_mem_wr32be_at(tags_ptr + 72, 0u);
                m68k_mem_wr32be_at(tags_ptr + 76, 0u);
            }
        }
    }

    if (!call_xpk_lvo(XPK_LVO_PACK, 0, 0, tags_ptr, 0, &ret_d0)) {
        xpk_progress_set_file_hint(NULL);
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }

    if ((int32_t)ret_d0 == XPKERR_SMALLBUF || (int32_t)ret_d0 == -16) {
        m68k_mem_wr32be_at(out_len_ptr, 0u);
        m68k_mem_wr32be_at(out_buf_ptr_ptr, 0u);
        m68k_mem_wr32be_at(out_buf_len_ptr, 0u);

        m68k_mem_wr32be_at(tags_ptr + 0, XPK_InBuf);
        m68k_mem_wr32be_at(tags_ptr + 4, in_ptr);
        m68k_mem_wr32be_at(tags_ptr + 8, XPK_InLen);
        m68k_mem_wr32be_at(tags_ptr + 12, in_len);
        m68k_mem_wr32be_at(tags_ptr + 16, XPK_GetOutBuf);
        m68k_mem_wr32be_at(tags_ptr + 20, out_buf_ptr_ptr);
        m68k_mem_wr32be_at(tags_ptr + 24, XPK_GetOutBufLen);
        m68k_mem_wr32be_at(tags_ptr + 28, out_buf_len_ptr);
        m68k_mem_wr32be_at(tags_ptr + 32, XPK_GetOutLen);
        m68k_mem_wr32be_at(tags_ptr + 36, out_len_ptr);
        m68k_mem_wr32be_at(tags_ptr + 40, XPK_PackMethod);
        m68k_mem_wr32be_at(tags_ptr + 44, method_ptr);
        m68k_mem_wr32be_at(tags_ptr + 48, XPK_Preferences);
        m68k_mem_wr32be_at(tags_ptr + 52, 0u);
        m68k_mem_wr32be_at(tags_ptr + 56, XPK_PackMode);
        m68k_mem_wr32be_at(tags_ptr + 60, pack_mode);
        m68k_mem_wr32be_at(tags_ptr + 64, XPK_GetError);
        m68k_mem_wr32be_at(tags_ptr + 68, err_text_ptr);
        if (source_name && source_name[0]) {
            m68k_mem_wr32be_at(tags_ptr + 72, XPK_FileName);
            m68k_mem_wr32be_at(tags_ptr + 76, name_ptr);
            if (has_progress_hook) {
                m68k_mem_wr32be_at(tags_ptr + 80, XPK_ChunkHook);
                m68k_mem_wr32be_at(tags_ptr + 84, progress_hook_addr);
                m68k_mem_wr32be_at(tags_ptr + 88, XPK_ChunkReport);
                m68k_mem_wr32be_at(tags_ptr + 92, 1u);
                if (g_xpk_active_password[0]) {
                    m68k_mem_wr32be_at(tags_ptr + 96, XPK_Password);
                    m68k_mem_wr32be_at(tags_ptr + 100, password_ptr);
                    m68k_mem_wr32be_at(tags_ptr + 104, 0u);
                    m68k_mem_wr32be_at(tags_ptr + 108, 0u);
                } else {
                    m68k_mem_wr32be_at(tags_ptr + 96, 0u);
                    m68k_mem_wr32be_at(tags_ptr + 100, 0u);
                }
            } else {
                if (g_xpk_active_password[0]) {
                    m68k_mem_wr32be_at(tags_ptr + 80, XPK_Password);
                    m68k_mem_wr32be_at(tags_ptr + 84, password_ptr);
                    m68k_mem_wr32be_at(tags_ptr + 88, 0u);
                    m68k_mem_wr32be_at(tags_ptr + 92, 0u);
                } else {
                    m68k_mem_wr32be_at(tags_ptr + 80, 0u);
                    m68k_mem_wr32be_at(tags_ptr + 84, 0u);
                }
            }
        } else {
            if (has_progress_hook) {
                m68k_mem_wr32be_at(tags_ptr + 72, XPK_ChunkHook);
                m68k_mem_wr32be_at(tags_ptr + 76, progress_hook_addr);
                m68k_mem_wr32be_at(tags_ptr + 80, XPK_ChunkReport);
                m68k_mem_wr32be_at(tags_ptr + 84, 1u);
                if (g_xpk_active_password[0]) {
                    m68k_mem_wr32be_at(tags_ptr + 88, XPK_Password);
                    m68k_mem_wr32be_at(tags_ptr + 92, password_ptr);
                    m68k_mem_wr32be_at(tags_ptr + 96, 0u);
                    m68k_mem_wr32be_at(tags_ptr + 100, 0u);
                } else {
                    m68k_mem_wr32be_at(tags_ptr + 88, 0u);
                    m68k_mem_wr32be_at(tags_ptr + 92, 0u);
                }
            } else {
                if (g_xpk_active_password[0]) {
                    m68k_mem_wr32be_at(tags_ptr + 72, XPK_Password);
                    m68k_mem_wr32be_at(tags_ptr + 76, password_ptr);
                    m68k_mem_wr32be_at(tags_ptr + 80, 0u);
                    m68k_mem_wr32be_at(tags_ptr + 84, 0u);
                } else {
                    m68k_mem_wr32be_at(tags_ptr + 72, 0u);
                    m68k_mem_wr32be_at(tags_ptr + 76, 0u);
                }
            }
        }

        if (!call_xpk_lvo(XPK_LVO_PACK, 0, 0, tags_ptr, 0, &ret_d0)) {
            xpk_progress_set_file_hint(NULL);
            if (out_error_code)
                *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
            return 0;
        }
    }

    xpk_progress_set_file_hint(NULL);

    if (out_error_code)
        *out_error_code = (int32_t)ret_d0;
    if ((int32_t)ret_d0 != XPKERR_OK) {
        if (is_runtime_base_candidate(ret_d0)) {
            print_trace(
                "[XPK] XpkPack returned runtime-base-like value 0x%08X, "
                "retrying via XpkOpen/XpkWrite/XpkClose\n",
                ret_d0);
            if (xpk_pack_buffer_via_open_write_close(in_ptr, in_len, method,
                                                     pack_mode, out_ptr, out_capacity,
                                                     out_len, out_error_code)) {
                return 1;
            }
        }
        print_trace("[XPK] XpkPack failed ret_d0=%ld ret_d1=0x%08X\n",
                    (long)(int32_t)ret_d0, g_xpk_last_ret_d1);
        read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
        if (!err_text[0]) {
            int     fault_ok;
            int32_t fault_code = (int32_t)ret_d0;
            memset(&g_ram[err_text_ptr], 0, 80u);
            fault_ok = call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u,
                                    err_header_ptr, err_text_ptr, &fault_ret);
            read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
            if (!err_text[0] && g_xpk_last_ret_d1 != 0 &&
                (int32_t)g_xpk_last_ret_d1 != fault_code) {
                fault_code = (int32_t)g_xpk_last_ret_d1;
                memset(&g_ram[err_text_ptr], 0, 80u);
                fault_ok = call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u,
                                        err_header_ptr, err_text_ptr, &fault_ret);
                read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
            }
            print_trace("[XPK] XpkFault(pack) ok=%d d0=%ld text='%s'\n", fault_ok,
                        (long)(int32_t)fault_ret, err_text);
        }
        if (err_text[0]) {
            memcpy(g_xpk_last_error_text, err_text, sizeof(g_xpk_last_error_text));
            g_xpk_last_error_text[sizeof(g_xpk_last_error_text) - 1] = 0;
            print_trace("[XPK] XpkPack error text: %s\n", err_text);
        }
        return 0;
    }

    if (out_len) {
        *out_len = m68k_mem_rd32be_at(out_len_ptr);
    }

    if (!out_len || *out_len == 0u) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    packed_ptr = m68k_mem_rd32be_at(out_buf_ptr_ptr);
    packed_buf_len = m68k_mem_rd32be_at(out_buf_len_ptr);

    /* *out_len is reported by xpkmaster, so the capacity checks have to happen
       BEFORE the copy into the caller's buffer - ptr_in_ram_range alone only
       proves the span is inside g_ram, not that it fits out_capacity. */
    if (packed_buf_len && *out_len > packed_buf_len) {
        if (out_error_code)
            *out_error_code = -10;
        return 0;
    }

    if (*out_len > out_capacity) {
        if (out_error_code)
            *out_error_code = -10;
        return 0;
    }

    if (packed_ptr && packed_ptr != out_ptr) {
        if (!ptr_in_ram_range(packed_ptr, *out_len) ||
            !ptr_in_ram_range(out_ptr, *out_len)) {
            if (out_error_code)
                *out_error_code = -16;
            return 0;
        }
        memcpy(&g_ram[out_ptr], &g_ram[packed_ptr], *out_len);
        svc_freemem(packed_ptr);
    }

    if (!ptr_in_ram_range(out_ptr, *out_len)) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    return 1;
}

int xpk_pack_file(const char* amiga_input_path, const char* amiga_output_path,
                  const char* method, uint32_t pack_mode,
                  int32_t* out_error_code) {
    uint32_t tags_ptr = 0x00017600u;
    uint32_t method_ptr = 0x00017700u;
    uint32_t in_name_ptr = 0x00017740u;
    uint32_t out_name_ptr = 0x00017840u;
    uint32_t err_header_ptr = 0x00017940u;
    uint32_t err_text_ptr = 0x00017950u;
    uint32_t password_ptr = 0x000179A0u;
    uint32_t progress_hook_addr = 0;
    uint32_t ret_d0 = 0xFFFFFFFFu;
    uint32_t fault_ret = 0;
    int      has_progress_hook = 0;
    char     err_text[96];
    size_t   i;

    g_xpk_last_error_text[0] = 0;
    if (out_error_code)
        *out_error_code = -16;

    if (!amiga_input_path || !amiga_input_path[0] || !amiga_output_path ||
        !amiga_output_path[0] || !method || !method[0]) {
        return 0;
    }

    if (pack_mode > 100u) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    if (!ptr_in_ram_range(tags_ptr, 96u) || !ptr_in_ram_range(method_ptr, 8u) ||
        !ptr_in_ram_range(in_name_ptr, 256u) ||
        !ptr_in_ram_range(out_name_ptr, 256u) ||
        !ptr_in_ram_range(err_header_ptr, 8u) ||
        !ptr_in_ram_range(err_text_ptr, 80u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }
    if (g_xpk_active_password[0] && !ptr_in_ram_range(password_ptr, 128u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    if (!xpk_init_library()) {
        if (out_error_code)
            *out_error_code = -1;
        return 0;
    }

    memset(&g_ram[method_ptr], 0, 8u);
    for (i = 0; i < 6u && method[i]; i++) {
        g_ram[method_ptr + (uint32_t)i] = (uint8_t)method[i];
    }

    memset(&g_ram[in_name_ptr], 0, 256u);
    memset(&g_ram[out_name_ptr], 0, 256u);
    if (!xpk_write_path(in_name_ptr, amiga_input_path, out_error_code) ||
        !xpk_write_path(out_name_ptr, amiga_output_path, out_error_code)) {
        return 0;
    }
    if (g_xpk_active_password[0]) {
        memset(&g_ram[password_ptr], 0, 128u);
        (void)write_68k_cstr_limited(password_ptr, 128u,
                                     g_xpk_active_password);
    }

    memset(&g_ram[err_header_ptr], 0, 8u);
    (void)write_68k_cstr_limited(err_header_ptr, 8u, "xpk");
    memset(&g_ram[err_text_ptr], 0, 80u);

    has_progress_hook = xpk_prepare_progress_hook(&progress_hook_addr);

    m68k_mem_wr32be_at(tags_ptr + 0, XPK_InName);
    m68k_mem_wr32be_at(tags_ptr + 4, in_name_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8, XPK_OutName);
    m68k_mem_wr32be_at(tags_ptr + 12, out_name_ptr);
    m68k_mem_wr32be_at(tags_ptr + 16, XPK_PackMethod);
    m68k_mem_wr32be_at(tags_ptr + 20, method_ptr);
    m68k_mem_wr32be_at(tags_ptr + 24, XPK_Preferences);
    m68k_mem_wr32be_at(tags_ptr + 28, 0u);
    m68k_mem_wr32be_at(tags_ptr + 32, XPK_PackMode);
    m68k_mem_wr32be_at(tags_ptr + 36, pack_mode);
    m68k_mem_wr32be_at(tags_ptr + 40, XPK_GetError);
    m68k_mem_wr32be_at(tags_ptr + 44, err_text_ptr);
    if (has_progress_hook) {
        m68k_mem_wr32be_at(tags_ptr + 48, XPK_ChunkHook);
        m68k_mem_wr32be_at(tags_ptr + 52, progress_hook_addr);
        m68k_mem_wr32be_at(tags_ptr + 56, XPK_ChunkReport);
        m68k_mem_wr32be_at(tags_ptr + 60, 1u);
        if (g_xpk_active_password[0]) {
            m68k_mem_wr32be_at(tags_ptr + 64, XPK_Password);
            m68k_mem_wr32be_at(tags_ptr + 68, password_ptr);
            m68k_mem_wr32be_at(tags_ptr + 72, 0u);
            m68k_mem_wr32be_at(tags_ptr + 76, 0u);
        } else {
            m68k_mem_wr32be_at(tags_ptr + 64, 0u);
            m68k_mem_wr32be_at(tags_ptr + 68, 0u);
        }
    } else {
        if (g_xpk_active_password[0]) {
            m68k_mem_wr32be_at(tags_ptr + 48, XPK_Password);
            m68k_mem_wr32be_at(tags_ptr + 52, password_ptr);
            m68k_mem_wr32be_at(tags_ptr + 56, 0u);
            m68k_mem_wr32be_at(tags_ptr + 60, 0u);
        } else {
            m68k_mem_wr32be_at(tags_ptr + 48, 0u);
            m68k_mem_wr32be_at(tags_ptr + 52, 0u);
        }
    }

    if (!call_xpk_lvo(XPK_LVO_PACK, 0, 0, tags_ptr, 0, &ret_d0)) {
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }

    if (out_error_code)
        *out_error_code = (int32_t)ret_d0;
    if ((int32_t)ret_d0 != XPKERR_OK) {
        if (is_runtime_base_candidate(ret_d0)) {
            print_trace(
                "[XPK] XpkPack(file) returned runtime-base-like value "
                "0x%08X, retrying via XpkOpen/XpkWrite/XpkClose\n",
                ret_d0);
            if (xpk_pack_file_via_open_write_close(amiga_input_path,
                                                   amiga_output_path, method,
                                                   pack_mode, out_error_code)) {
                return 1;
            }
        }
        print_trace("[XPK] XpkPack(file) failed ret_d0=%ld ret_d1=0x%08X\n",
                    (long)(int32_t)ret_d0, g_xpk_last_ret_d1);
        read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
        if (!err_text[0]) {
            int     fault_ok;
            int32_t fault_code = (int32_t)ret_d0;
            memset(&g_ram[err_text_ptr], 0, 80u);
            fault_ok = call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u,
                                    err_header_ptr, err_text_ptr, &fault_ret);
            read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
            if (!err_text[0] && g_xpk_last_ret_d1 != 0 &&
                (int32_t)g_xpk_last_ret_d1 != fault_code) {
                fault_code = (int32_t)g_xpk_last_ret_d1;
                memset(&g_ram[err_text_ptr], 0, 80u);
                fault_ok = call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u,
                                        err_header_ptr, err_text_ptr, &fault_ret);
                read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
            }
            print_trace("[XPK] XpkFault(pack-file) ok=%d d0=%ld text='%s'\n",
                        fault_ok, (long)(int32_t)fault_ret, err_text);
        }
        if (err_text[0]) {
            memcpy(g_xpk_last_error_text, err_text, sizeof(g_xpk_last_error_text));
            g_xpk_last_error_text[sizeof(g_xpk_last_error_text) - 1] = 0;
            print_trace("[XPK] XpkPack(file) error text: %s\n", err_text);
        }
        return 0;
    }

    return 1;
}

int xpk_pack_named_input_buffer(const char* amiga_input_path,
                                const char* method, uint32_t pack_mode,
                                uint32_t out_ptr, uint32_t out_capacity,
                                uint32_t* out_len, int32_t* out_error_code) {
    uint32_t tags_ptr = 0x00017A00u;
    uint32_t method_ptr = 0x00017B00u;
    uint32_t in_name_ptr = 0x00017B10u;
    uint32_t out_len_ptr = 0x00017C10u;
    uint32_t out_buf_ptr_ptr = 0x00017C14u;
    uint32_t out_buf_len_ptr = 0x00017C18u;
    uint32_t err_header_ptr = 0x00017C20u;
    uint32_t err_text_ptr = 0x00017C30u;
    uint32_t password_ptr = 0x00017C90u;
    uint32_t progress_hook_addr = 0;
    uint32_t ret_d0 = 0xFFFFFFFFu;
    uint32_t fault_ret = 0;
    uint32_t packed_ptr = 0;
    uint32_t packed_buf_len = 0;
    int      has_progress_hook = 0;
    char     err_text[96];
    size_t   i;

    g_xpk_last_error_text[0] = 0;
    if (out_len)
        *out_len = 0;
    if (out_error_code)
        *out_error_code = -16;

    if (!amiga_input_path || !amiga_input_path[0] || !method || !method[0]) {
        return 0;
    }

    if (pack_mode > 100u) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    if (out_capacity == 0 || !ptr_in_ram_range(out_ptr, out_capacity)) {
        return 0;
    }

    if (!ptr_in_ram_range(tags_ptr, 120u) || !ptr_in_ram_range(method_ptr, 8u) ||
        !ptr_in_ram_range(in_name_ptr, 256u) ||
        !ptr_in_ram_range(out_len_ptr, 4u) ||
        !ptr_in_ram_range(out_buf_ptr_ptr, 4u) ||
        !ptr_in_ram_range(out_buf_len_ptr, 4u) ||
        !ptr_in_ram_range(err_header_ptr, 8u) ||
        !ptr_in_ram_range(err_text_ptr, 80u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }
    if (g_xpk_active_password[0] && !ptr_in_ram_range(password_ptr, 128u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    if (!xpk_init_library()) {
        if (out_error_code)
            *out_error_code = -1;
        return 0;
    }

    memset(&g_ram[method_ptr], 0, 8u);
    for (i = 0; i < 6u && method[i]; i++) {
        g_ram[method_ptr + (uint32_t)i] = (uint8_t)method[i];
    }

    memset(&g_ram[in_name_ptr], 0, 256u);
    if (!xpk_write_path(in_name_ptr, amiga_input_path, out_error_code))
        return 0;
    if (g_xpk_active_password[0]) {
        memset(&g_ram[password_ptr], 0, 128u);
        (void)write_68k_cstr_limited(password_ptr, 128u,
                                     g_xpk_active_password);
    }

    m68k_mem_wr32be_at(out_len_ptr, 0u);
    m68k_mem_wr32be_at(out_buf_ptr_ptr, 0u);
    m68k_mem_wr32be_at(out_buf_len_ptr, 0u);
    memset(&g_ram[err_header_ptr], 0, 8u);
    (void)write_68k_cstr_limited(err_header_ptr, 8u, "xpk");
    memset(&g_ram[err_text_ptr], 0, 80u);

    has_progress_hook = xpk_prepare_progress_hook(&progress_hook_addr);

    m68k_mem_wr32be_at(tags_ptr + 0, XPK_InName);
    m68k_mem_wr32be_at(tags_ptr + 4, in_name_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8, XPK_OutBuf);
    m68k_mem_wr32be_at(tags_ptr + 12, out_ptr);
    m68k_mem_wr32be_at(tags_ptr + 16, XPK_OutBufLen);
    m68k_mem_wr32be_at(tags_ptr + 20, out_capacity);
    m68k_mem_wr32be_at(tags_ptr + 24, XPK_GetOutLen);
    m68k_mem_wr32be_at(tags_ptr + 28, out_len_ptr);
    m68k_mem_wr32be_at(tags_ptr + 32, XPK_PackMethod);
    m68k_mem_wr32be_at(tags_ptr + 36, method_ptr);
    m68k_mem_wr32be_at(tags_ptr + 40, XPK_Preferences);
    m68k_mem_wr32be_at(tags_ptr + 44, 0u);
    m68k_mem_wr32be_at(tags_ptr + 48, XPK_PackMode);
    m68k_mem_wr32be_at(tags_ptr + 52, pack_mode);
    m68k_mem_wr32be_at(tags_ptr + 56, XPK_GetError);
    m68k_mem_wr32be_at(tags_ptr + 60, err_text_ptr);
    if (has_progress_hook) {
        m68k_mem_wr32be_at(tags_ptr + 64, XPK_ChunkHook);
        m68k_mem_wr32be_at(tags_ptr + 68, progress_hook_addr);
        m68k_mem_wr32be_at(tags_ptr + 72, XPK_ChunkReport);
        m68k_mem_wr32be_at(tags_ptr + 76, 1u);
        if (g_xpk_active_password[0]) {
            m68k_mem_wr32be_at(tags_ptr + 80, XPK_Password);
            m68k_mem_wr32be_at(tags_ptr + 84, password_ptr);
            m68k_mem_wr32be_at(tags_ptr + 88, 0u);
            m68k_mem_wr32be_at(tags_ptr + 92, 0u);
        } else {
            m68k_mem_wr32be_at(tags_ptr + 80, 0u);
            m68k_mem_wr32be_at(tags_ptr + 84, 0u);
        }
    } else {
        if (g_xpk_active_password[0]) {
            m68k_mem_wr32be_at(tags_ptr + 64, XPK_Password);
            m68k_mem_wr32be_at(tags_ptr + 68, password_ptr);
            m68k_mem_wr32be_at(tags_ptr + 72, 0u);
            m68k_mem_wr32be_at(tags_ptr + 76, 0u);
        } else {
            m68k_mem_wr32be_at(tags_ptr + 64, 0u);
            m68k_mem_wr32be_at(tags_ptr + 68, 0u);
        }
    }

    if (!call_xpk_lvo(XPK_LVO_PACK, 0, 0, tags_ptr, 0, &ret_d0)) {
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }

    if ((int32_t)ret_d0 == XPKERR_SMALLBUF || (int32_t)ret_d0 == -16) {
        m68k_mem_wr32be_at(out_len_ptr, 0u);
        m68k_mem_wr32be_at(out_buf_ptr_ptr, 0u);
        m68k_mem_wr32be_at(out_buf_len_ptr, 0u);

        m68k_mem_wr32be_at(tags_ptr + 0, XPK_InName);
        m68k_mem_wr32be_at(tags_ptr + 4, in_name_ptr);
        m68k_mem_wr32be_at(tags_ptr + 8, XPK_GetOutBuf);
        m68k_mem_wr32be_at(tags_ptr + 12, out_buf_ptr_ptr);
        m68k_mem_wr32be_at(tags_ptr + 16, XPK_GetOutBufLen);
        m68k_mem_wr32be_at(tags_ptr + 20, out_buf_len_ptr);
        m68k_mem_wr32be_at(tags_ptr + 24, XPK_GetOutLen);
        m68k_mem_wr32be_at(tags_ptr + 28, out_len_ptr);
        m68k_mem_wr32be_at(tags_ptr + 32, XPK_PackMethod);
        m68k_mem_wr32be_at(tags_ptr + 36, method_ptr);
        m68k_mem_wr32be_at(tags_ptr + 40, XPK_Preferences);
        m68k_mem_wr32be_at(tags_ptr + 44, 0u);
        m68k_mem_wr32be_at(tags_ptr + 48, XPK_PackMode);
        m68k_mem_wr32be_at(tags_ptr + 52, pack_mode);
        m68k_mem_wr32be_at(tags_ptr + 56, XPK_GetError);
        m68k_mem_wr32be_at(tags_ptr + 60, err_text_ptr);
        if (has_progress_hook) {
            m68k_mem_wr32be_at(tags_ptr + 64, XPK_ChunkHook);
            m68k_mem_wr32be_at(tags_ptr + 68, progress_hook_addr);
            m68k_mem_wr32be_at(tags_ptr + 72, XPK_ChunkReport);
            m68k_mem_wr32be_at(tags_ptr + 76, 1u);
            if (g_xpk_active_password[0]) {
                m68k_mem_wr32be_at(tags_ptr + 80, XPK_Password);
                m68k_mem_wr32be_at(tags_ptr + 84, password_ptr);
                m68k_mem_wr32be_at(tags_ptr + 88, 0u);
                m68k_mem_wr32be_at(tags_ptr + 92, 0u);
            } else {
                m68k_mem_wr32be_at(tags_ptr + 80, 0u);
                m68k_mem_wr32be_at(tags_ptr + 84, 0u);
            }
        } else {
            if (g_xpk_active_password[0]) {
                m68k_mem_wr32be_at(tags_ptr + 64, XPK_Password);
                m68k_mem_wr32be_at(tags_ptr + 68, password_ptr);
                m68k_mem_wr32be_at(tags_ptr + 72, 0u);
                m68k_mem_wr32be_at(tags_ptr + 76, 0u);
            } else {
                m68k_mem_wr32be_at(tags_ptr + 64, 0u);
                m68k_mem_wr32be_at(tags_ptr + 68, 0u);
            }
        }

        if (!call_xpk_lvo(XPK_LVO_PACK, 0, 0, tags_ptr, 0, &ret_d0)) {
            if (out_error_code)
                *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
            return 0;
        }
    }

    if (out_error_code)
        *out_error_code = (int32_t)ret_d0;
    if ((int32_t)ret_d0 != XPKERR_OK) {
        print_trace("[XPK] XpkPack(named-input) failed ret_d0=%ld ret_d1=0x%08X\n",
                    (long)(int32_t)ret_d0, g_xpk_last_ret_d1);
        read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
        if (!err_text[0]) {
            int     fault_ok;
            int32_t fault_code = (int32_t)ret_d0;
            memset(&g_ram[err_text_ptr], 0, 80u);
            fault_ok = call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u,
                                    err_header_ptr, err_text_ptr, &fault_ret);
            read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
            if (!err_text[0] && g_xpk_last_ret_d1 != 0 &&
                (int32_t)g_xpk_last_ret_d1 != fault_code) {
                fault_code = (int32_t)g_xpk_last_ret_d1;
                memset(&g_ram[err_text_ptr], 0, 80u);
                fault_ok = call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u,
                                        err_header_ptr, err_text_ptr, &fault_ret);
                read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
            }
            print_trace("[XPK] XpkFault(pack-named-input) ok=%d d0=%ld text='%s'\n",
                        fault_ok, (long)(int32_t)fault_ret, err_text);
        }
        if (err_text[0]) {
            memcpy(g_xpk_last_error_text, err_text, sizeof(g_xpk_last_error_text));
            g_xpk_last_error_text[sizeof(g_xpk_last_error_text) - 1] = 0;
            print_trace("[XPK] XpkPack(named-input) error text: %s\n", err_text);
        }
        return 0;
    }

    if (out_len) {
        *out_len = m68k_mem_rd32be_at(out_len_ptr);
    }

    if (!out_len || *out_len == 0u) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    packed_ptr = m68k_mem_rd32be_at(out_buf_ptr_ptr);
    packed_buf_len = m68k_mem_rd32be_at(out_buf_len_ptr);

    /* *out_len is reported by xpkmaster, so the capacity checks have to happen
       BEFORE the copy into the caller's buffer - ptr_in_ram_range alone only
       proves the span is inside g_ram, not that it fits out_capacity. */
    if (packed_buf_len && *out_len > packed_buf_len) {
        if (out_error_code)
            *out_error_code = -10;
        return 0;
    }

    if (*out_len > out_capacity) {
        if (out_error_code)
            *out_error_code = -10;
        return 0;
    }

    if (packed_ptr && packed_ptr != out_ptr) {
        if (!ptr_in_ram_range(packed_ptr, *out_len) ||
            !ptr_in_ram_range(out_ptr, *out_len)) {
            if (out_error_code)
                *out_error_code = -16;
            return 0;
        }
        memcpy(&g_ram[out_ptr], &g_ram[packed_ptr], *out_len);
        svc_freemem(packed_ptr);
    }

    if (!ptr_in_ram_range(out_ptr, *out_len)) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    return 1;
}

int xpk_unpack_file(const char* amiga_input_path, const char* amiga_output_path,
                    int32_t* out_error_code) {
    uint32_t tags_ptr = 0x00017D00u;
    uint32_t in_name_ptr = 0x00017E00u;
    uint32_t out_name_ptr = 0x00017F00u;
    uint32_t err_header_ptr = 0x00018000u;
    uint32_t err_text_ptr = 0x00018010u;
    uint32_t password_ptr = 0x00018070u;
    uint32_t input_len = 0u;
    uint32_t progress_hook_addr = 0;
    uint32_t ret_d0 = 0xFFFFFFFFu;
    uint32_t fault_ret = 0;
    int      has_progress_hook = 0;
    char     err_text[96];

    g_xpk_last_error_text[0] = 0;
    if (out_error_code)
        *out_error_code = -16;

    if (!amiga_input_path || !amiga_input_path[0] || !amiga_output_path ||
        !amiga_output_path[0]) {
        return 0;
    }

    if (!xpk_read_host_file_size_u32(amiga_input_path, &input_len) ||
        input_len == 0u) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    if (!ptr_in_ram_range(tags_ptr, 96u) ||
        !ptr_in_ram_range(in_name_ptr, 256u) ||
        !ptr_in_ram_range(out_name_ptr, 256u) ||
        !ptr_in_ram_range(err_header_ptr, 8u) ||
        !ptr_in_ram_range(err_text_ptr, 80u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    if (g_xpk_active_password[0] && !ptr_in_ram_range(password_ptr, 128u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    if (!xpk_init_library()) {
        if (out_error_code)
            *out_error_code = -1;
        return 0;
    }

    memset(&g_ram[in_name_ptr], 0, 256u);
    memset(&g_ram[out_name_ptr], 0, 256u);
    if (!xpk_write_path(in_name_ptr, amiga_input_path, out_error_code) ||
        !xpk_write_path(out_name_ptr, amiga_output_path, out_error_code)) {
        return 0;
    }
    xpk_progress_set_file_hint(amiga_input_path);

    memset(&g_ram[err_header_ptr], 0, 8u);
    (void)write_68k_cstr_limited(err_header_ptr, 8u, "xpk");
    memset(&g_ram[err_text_ptr], 0, 80u);
    if (g_xpk_active_password[0]) {
        memset(&g_ram[password_ptr], 0, 128u);
        (void)write_68k_cstr_limited(password_ptr, 128u,
                                     g_xpk_active_password);
    }

    has_progress_hook = xpk_prepare_progress_hook(&progress_hook_addr);

    m68k_mem_wr32be_at(tags_ptr + 0, XPK_InName);
    m68k_mem_wr32be_at(tags_ptr + 4, in_name_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8, XPK_InLen);
    m68k_mem_wr32be_at(tags_ptr + 12, input_len);
    m68k_mem_wr32be_at(tags_ptr + 16, XPK_OutName);
    m68k_mem_wr32be_at(tags_ptr + 20, out_name_ptr);
    m68k_mem_wr32be_at(tags_ptr + 24, XPK_Preferences);
    m68k_mem_wr32be_at(tags_ptr + 28, 0u);
    m68k_mem_wr32be_at(tags_ptr + 32, XPK_GetError);
    m68k_mem_wr32be_at(tags_ptr + 36, err_text_ptr);
    if (g_xpk_active_password[0]) {
        m68k_mem_wr32be_at(tags_ptr + 40, XPK_Password);
        m68k_mem_wr32be_at(tags_ptr + 44, password_ptr);
        if (has_progress_hook) {
            m68k_mem_wr32be_at(tags_ptr + 48, XPK_ChunkHook);
            m68k_mem_wr32be_at(tags_ptr + 52, progress_hook_addr);
            m68k_mem_wr32be_at(tags_ptr + 56, XPK_ChunkReport);
            m68k_mem_wr32be_at(tags_ptr + 60, 1u);
            m68k_mem_wr32be_at(tags_ptr + 64, 0u);
            m68k_mem_wr32be_at(tags_ptr + 68, 0u);
        } else {
            m68k_mem_wr32be_at(tags_ptr + 48, 0u);
            m68k_mem_wr32be_at(tags_ptr + 52, 0u);
        }
    } else {
        if (has_progress_hook) {
            m68k_mem_wr32be_at(tags_ptr + 40, XPK_ChunkHook);
            m68k_mem_wr32be_at(tags_ptr + 44, progress_hook_addr);
            m68k_mem_wr32be_at(tags_ptr + 48, XPK_ChunkReport);
            m68k_mem_wr32be_at(tags_ptr + 52, 1u);
            m68k_mem_wr32be_at(tags_ptr + 56, 0u);
            m68k_mem_wr32be_at(tags_ptr + 60, 0u);
        } else {
            m68k_mem_wr32be_at(tags_ptr + 40, 0u);
            m68k_mem_wr32be_at(tags_ptr + 44, 0u);
        }
    }

    if (!call_xpk_lvo(XPK_LVO_UNPACK, 0, 0, tags_ptr, 0, &ret_d0)) {
        xpk_progress_set_file_hint(NULL);
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }

    xpk_progress_set_file_hint(NULL);

    if (out_error_code)
        *out_error_code = (int32_t)ret_d0;
    if ((int32_t)ret_d0 != XPKERR_OK) {
        if (is_runtime_base_candidate(ret_d0)) {
            print_trace(
                "[XPK] XpkUnpack(file) returned runtime-base-like value "
                "0x%08X, retrying via XpkOpen/XpkRead/XpkClose\n",
                ret_d0);
            if (xpk_unpack_file_via_open_read_close(
                    amiga_input_path, amiga_output_path, out_error_code)) {
                return 1;
            }
        }
        print_trace("[XPK] XpkUnpack(file) failed ret_d0=%ld ret_d1=0x%08X\n",
                    (long)(int32_t)ret_d0, g_xpk_last_ret_d1);
        read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
        if (!err_text[0]) {
            int     fault_ok;
            int32_t fault_code = (int32_t)ret_d0;
            memset(&g_ram[err_text_ptr], 0, 80u);
            fault_ok = call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u,
                                    err_header_ptr, err_text_ptr, &fault_ret);
            read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
            if (!err_text[0] && g_xpk_last_ret_d1 != 0 &&
                (int32_t)g_xpk_last_ret_d1 != fault_code) {
                fault_code = (int32_t)g_xpk_last_ret_d1;
                memset(&g_ram[err_text_ptr], 0, 80u);
                fault_ok = call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u,
                                        err_header_ptr, err_text_ptr, &fault_ret);
                read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
            }
            print_trace("[XPK] XpkFault(unpack-file) ok=%d d0=%ld text='%s'\n",
                        fault_ok, (long)(int32_t)fault_ret, err_text);
        }
        if (err_text[0]) {
            memcpy(g_xpk_last_error_text, err_text, sizeof(g_xpk_last_error_text));
            g_xpk_last_error_text[sizeof(g_xpk_last_error_text) - 1] = 0;
            print_trace("[XPK] XpkUnpack(file) error text: %s\n", err_text);
        }
        return 0;
    }

    return 1;
}

int xpk_unpack_buffer(uint32_t in_ptr, uint32_t in_len, uint32_t out_ptr,
                      uint32_t out_capacity, uint32_t* out_len,
                      int32_t* out_error_code) {
    uint32_t tags_ptr = 0x00017800u;
    uint32_t out_len_ptr = 0x00017880u;
    uint32_t out_buf_ptr_ptr = 0x00017884u;
    uint32_t out_buf_len_ptr = 0x00017888u;
    uint32_t err_header_ptr = 0x00017890u;
    uint32_t err_text_ptr = 0x000178A0u;
    uint32_t password_ptr = 0x000178F0u;
    uint32_t progress_hook_addr = 0;
    uint32_t ret_d0 = 0xFFFFFFFFu;
    uint32_t fault_ret = 0;
    uint32_t unpacked_ptr = 0;
    uint32_t unpacked_buf_len = 0;
    int      has_progress_hook = 0;
    int      examine_needs_password = 0;
    char     err_text[96];

    g_xpk_last_error_text[0] = 0;
    g_xpk_password_request_seen = 0;

    if (out_len)
        *out_len = 0;
    if (out_error_code)
        *out_error_code = -16;

    if (in_len == 0 || !ptr_in_ram_range(in_ptr, in_len)) {
        return 0;
    }

    if (out_capacity == 0 || !ptr_in_ram_range(out_ptr, out_capacity)) {
        return 0;
    }

    if (!ptr_in_ram_range(tags_ptr, 96u) || !ptr_in_ram_range(out_len_ptr, 4u) ||
        !ptr_in_ram_range(out_buf_ptr_ptr, 4u) ||
        !ptr_in_ram_range(out_buf_len_ptr, 4u) ||
        !ptr_in_ram_range(err_header_ptr, 8u) ||
        !ptr_in_ram_range(err_text_ptr, 80u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    if (g_xpk_active_password[0] && !ptr_in_ram_range(password_ptr, 128u)) {
        if (out_error_code)
            *out_error_code = -7;
        return 0;
    }

    if (!xpk_init_library()) {
        if (out_error_code)
            *out_error_code = -1;
        return 0;
    }

    /* XpkExamine: determine uncompressed size and confirm packed format */
    {
        uint32_t ex_fib_ptr = 0x00017900u;
        uint32_t ex_tags_ptr = 0x00017980u;
        uint32_t ex_d0 = 0xFFFFFFFFu;
        if (ptr_in_ram_range(ex_fib_ptr, 128u) &&
            ptr_in_ram_range(ex_tags_ptr, 24u)) {
            memset(&g_ram[ex_fib_ptr], 0, 128u);
            m68k_mem_wr32be_at(ex_tags_ptr + 0, XPK_InBuf);
            m68k_mem_wr32be_at(ex_tags_ptr + 4, in_ptr);
            m68k_mem_wr32be_at(ex_tags_ptr + 8, XPK_InLen);
            m68k_mem_wr32be_at(ex_tags_ptr + 12, in_len);
            if (g_xpk_active_password[0]) {
                memset(&g_ram[password_ptr], 0, 128u);
                (void)write_68k_cstr_limited(password_ptr, 128u,
                                             g_xpk_active_password);
                m68k_mem_wr32be_at(ex_tags_ptr + 16, XPK_Password);
                m68k_mem_wr32be_at(ex_tags_ptr + 20, password_ptr);
            } else {
                m68k_mem_wr32be_at(ex_tags_ptr + 16, 0u);
                m68k_mem_wr32be_at(ex_tags_ptr + 20, 0u);
            }
            if (call_xpk_lvo(XPK_LVO_EXAMINE, 0, 0, ex_fib_ptr, ex_tags_ptr,
                             &ex_d0)) {
                if ((int32_t)ex_d0 == XPKERR_OK) {
                    uint32_t ex_type = m68k_mem_rd32be_at(ex_fib_ptr + 0u);
                    uint32_t ex_ulen = m68k_mem_rd32be_at(ex_fib_ptr + 4u);
                    uint32_t ex_clen = m68k_mem_rd32be_at(ex_fib_ptr + 8u);
                    uint32_t ex_flags = m68k_mem_rd32be_at(ex_fib_ptr + 40u);
                    examine_needs_password =
                        (ex_flags & XPKIF_NEEDPASSWD) != 0u;
                    print_trace(
                        "[XPK] XpkExamine ok: type=%u ulen=%u clen=%u flags=0x%08X\n",
                        (unsigned)ex_type, (unsigned)ex_ulen, (unsigned)ex_clen,
                        (unsigned)ex_flags);
                    if (ex_ulen > 0u && ex_ulen + 256u > ex_ulen) {
                        uint32_t needed = ex_ulen + 256u; /* XPK_MARGIN = 256 */
                        if (needed < out_capacity)
                            out_capacity = needed;
                    }
                } else {
                    print_trace("[XPK] XpkExamine failed: err=%d\n", (int)(int32_t)ex_d0);
                }
            }
        }
    }

    m68k_mem_wr32be_at(out_len_ptr, 0u);
    m68k_mem_wr32be_at(out_buf_ptr_ptr, 0u);
    m68k_mem_wr32be_at(out_buf_len_ptr, 0u);
    memset(&g_ram[err_header_ptr], 0, 8u);
    (void)write_68k_cstr_limited(err_header_ptr, 8u, "xpk");
    memset(&g_ram[err_text_ptr], 0, 80u);
    if (g_xpk_active_password[0]) {
        memset(&g_ram[password_ptr], 0, 128u);
        (void)write_68k_cstr_limited(password_ptr, 128u,
                                     g_xpk_active_password);
    }

    has_progress_hook = xpk_prepare_progress_hook(&progress_hook_addr);

    m68k_mem_wr32be_at(tags_ptr + 0, XPK_InBuf);
    m68k_mem_wr32be_at(tags_ptr + 4, in_ptr);
    m68k_mem_wr32be_at(tags_ptr + 8, XPK_InLen);
    m68k_mem_wr32be_at(tags_ptr + 12, in_len);
    m68k_mem_wr32be_at(tags_ptr + 16, XPK_OutBuf);
    m68k_mem_wr32be_at(tags_ptr + 20, out_ptr);
    m68k_mem_wr32be_at(tags_ptr + 24, XPK_OutBufLen);
    m68k_mem_wr32be_at(tags_ptr + 28, out_capacity);
    m68k_mem_wr32be_at(tags_ptr + 32, XPK_GetOutLen);
    m68k_mem_wr32be_at(tags_ptr + 36, out_len_ptr);
    m68k_mem_wr32be_at(tags_ptr + 40, XPK_GetError);
    m68k_mem_wr32be_at(tags_ptr + 44, err_text_ptr);
    if (g_xpk_active_password[0]) {
        m68k_mem_wr32be_at(tags_ptr + 48, XPK_Password);
        m68k_mem_wr32be_at(tags_ptr + 52, password_ptr);
        if (has_progress_hook) {
            m68k_mem_wr32be_at(tags_ptr + 56, XPK_ChunkHook);
            m68k_mem_wr32be_at(tags_ptr + 60, progress_hook_addr);
            m68k_mem_wr32be_at(tags_ptr + 64, XPK_ChunkReport);
            m68k_mem_wr32be_at(tags_ptr + 68, 1u);
            m68k_mem_wr32be_at(tags_ptr + 72, 0u);
            m68k_mem_wr32be_at(tags_ptr + 76, 0u);
        } else {
            m68k_mem_wr32be_at(tags_ptr + 56, 0u);
            m68k_mem_wr32be_at(tags_ptr + 60, 0u);
        }
    } else {
        if (has_progress_hook) {
            m68k_mem_wr32be_at(tags_ptr + 48, XPK_ChunkHook);
            m68k_mem_wr32be_at(tags_ptr + 52, progress_hook_addr);
            m68k_mem_wr32be_at(tags_ptr + 56, XPK_ChunkReport);
            m68k_mem_wr32be_at(tags_ptr + 60, 1u);
            m68k_mem_wr32be_at(tags_ptr + 64, XPK_PassRequest);
            m68k_mem_wr32be_at(tags_ptr + 68, 1u);
            m68k_mem_wr32be_at(tags_ptr + 72, 0u);
            m68k_mem_wr32be_at(tags_ptr + 76, 0u);
        } else {
            m68k_mem_wr32be_at(tags_ptr + 48, XPK_PassRequest);
            m68k_mem_wr32be_at(tags_ptr + 52, 1u);
            m68k_mem_wr32be_at(tags_ptr + 56, 0u);
            m68k_mem_wr32be_at(tags_ptr + 60, 0u);
        }
    }

    if (!call_xpk_lvo(XPK_LVO_UNPACK, 0, 0, tags_ptr, 0, &ret_d0)) {
        if (out_error_code)
            *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
        return 0;
    }

    if ((int32_t)ret_d0 != XPKERR_OK) {
        m68k_mem_wr32be_at(out_len_ptr, 0u);
        m68k_mem_wr32be_at(out_buf_ptr_ptr, 0u);
        m68k_mem_wr32be_at(out_buf_len_ptr, 0u);

        m68k_mem_wr32be_at(tags_ptr + 0, XPK_InBuf);
        m68k_mem_wr32be_at(tags_ptr + 4, in_ptr);
        m68k_mem_wr32be_at(tags_ptr + 8, XPK_InLen);
        m68k_mem_wr32be_at(tags_ptr + 12, in_len);
        m68k_mem_wr32be_at(tags_ptr + 16, XPK_GetOutBuf);
        m68k_mem_wr32be_at(tags_ptr + 20, out_buf_ptr_ptr);
        m68k_mem_wr32be_at(tags_ptr + 24, XPK_GetOutBufLen);
        m68k_mem_wr32be_at(tags_ptr + 28, out_buf_len_ptr);
        m68k_mem_wr32be_at(tags_ptr + 32, XPK_GetOutLen);
        m68k_mem_wr32be_at(tags_ptr + 36, out_len_ptr);
        m68k_mem_wr32be_at(tags_ptr + 40, XPK_GetError);
        m68k_mem_wr32be_at(tags_ptr + 44, err_text_ptr);
        if (g_xpk_active_password[0]) {
            m68k_mem_wr32be_at(tags_ptr + 48, XPK_Password);
            m68k_mem_wr32be_at(tags_ptr + 52, password_ptr);
            if (has_progress_hook) {
                m68k_mem_wr32be_at(tags_ptr + 56, XPK_ChunkHook);
                m68k_mem_wr32be_at(tags_ptr + 60, progress_hook_addr);
                m68k_mem_wr32be_at(tags_ptr + 64, XPK_ChunkReport);
                m68k_mem_wr32be_at(tags_ptr + 68, 1u);
                m68k_mem_wr32be_at(tags_ptr + 72, 0u);
                m68k_mem_wr32be_at(tags_ptr + 76, 0u);
            } else {
                m68k_mem_wr32be_at(tags_ptr + 56, 0u);
                m68k_mem_wr32be_at(tags_ptr + 60, 0u);
            }
        } else {
            if (has_progress_hook) {
                m68k_mem_wr32be_at(tags_ptr + 48, XPK_ChunkHook);
                m68k_mem_wr32be_at(tags_ptr + 52, progress_hook_addr);
                m68k_mem_wr32be_at(tags_ptr + 56, XPK_ChunkReport);
                m68k_mem_wr32be_at(tags_ptr + 60, 1u);
                m68k_mem_wr32be_at(tags_ptr + 64, XPK_PassRequest);
                m68k_mem_wr32be_at(tags_ptr + 68, 1u);
                m68k_mem_wr32be_at(tags_ptr + 72, 0u);
                m68k_mem_wr32be_at(tags_ptr + 76, 0u);
            } else {
                m68k_mem_wr32be_at(tags_ptr + 48, XPK_PassRequest);
                m68k_mem_wr32be_at(tags_ptr + 52, 1u);
                m68k_mem_wr32be_at(tags_ptr + 56, 0u);
                m68k_mem_wr32be_at(tags_ptr + 60, 0u);
            }
        }

        if (!call_xpk_lvo(XPK_LVO_UNPACK, 0, 0, tags_ptr, 0, &ret_d0)) {
            if (out_error_code)
                *out_error_code = XPK_BRIDGE_ERR_CALL_FAILED;
            return 0;
        }
    }

    if (!g_xpk_active_password[0] &&
        ((examine_needs_password && (int32_t)ret_d0 != XPKERR_OK) ||
         (g_xpk_password_request_seen && (int32_t)ret_d0 == XPKERR_OK))) {
        ret_d0 = (uint32_t)-13;
    }

    if (out_error_code)
        *out_error_code = (int32_t)ret_d0;
    if ((int32_t)ret_d0 != XPKERR_OK) {
        print_trace("[XPK] XpkUnpack failed ret_d0=%ld ret_d1=0x%08X\n",
                    (long)(int32_t)ret_d0, g_xpk_last_ret_d1);
        read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
        if (!err_text[0]) {
            int     fault_ok;
            int32_t fault_code = (int32_t)ret_d0;
            memset(&g_ram[err_text_ptr], 0, 80u);
            fault_ok = call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u,
                                    err_header_ptr, err_text_ptr, &fault_ret);
            read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
            if (!err_text[0] && g_xpk_last_ret_d1 != 0 &&
                (int32_t)g_xpk_last_ret_d1 != fault_code) {
                fault_code = (int32_t)g_xpk_last_ret_d1;
                memset(&g_ram[err_text_ptr], 0, 80u);
                fault_ok = call_xpk_lvo(XPK_LVO_FAULT, (uint32_t)fault_code, 80u,
                                        err_header_ptr, err_text_ptr, &fault_ret);
                read_68k_cstr_safe(err_text_ptr, err_text, sizeof(err_text));
            }
            print_trace("[XPK] XpkFault(unpack) ok=%d d0=%ld text='%s'\n", fault_ok,
                        (long)(int32_t)fault_ret, err_text);
        }
        if (err_text[0]) {
            memcpy(g_xpk_last_error_text, err_text, sizeof(g_xpk_last_error_text));
            g_xpk_last_error_text[sizeof(g_xpk_last_error_text) - 1] = 0;
            print_trace("[XPK] XpkUnpack error text: %s\n", err_text);
        }
        return 0;
    }

    if (out_len) {
        *out_len = m68k_mem_rd32be_at(out_len_ptr);
    }

    if (!out_len || *out_len == 0u) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    unpacked_ptr = m68k_mem_rd32be_at(out_buf_ptr_ptr);
    unpacked_buf_len = m68k_mem_rd32be_at(out_buf_len_ptr);

    /* *out_len is reported by xpkmaster and is influenced by the archive, so the
       capacity checks have to happen BEFORE the copy into the caller's buffer -
       ptr_in_ram_range alone only proves the span is inside g_ram, not that it
       fits out_capacity. */
    if (unpacked_buf_len && *out_len > unpacked_buf_len) {
        if (out_error_code)
            *out_error_code = -10;
        return 0;
    }

    if (*out_len > out_capacity) {
        if (out_error_code)
            *out_error_code = -10;
        return 0;
    }

    if (unpacked_ptr && unpacked_ptr != out_ptr) {
        if (!ptr_in_ram_range(unpacked_ptr, *out_len) ||
            !ptr_in_ram_range(out_ptr, *out_len)) {
            if (out_error_code)
                *out_error_code = -16;
            return 0;
        }
        memcpy(&g_ram[out_ptr], &g_ram[unpacked_ptr], *out_len);
        svc_freemem(unpacked_ptr);
    }

    if (!ptr_in_ram_range(out_ptr, *out_len)) {
        if (out_error_code)
            *out_error_code = -16;
        return 0;
    }

    return 1;
}
