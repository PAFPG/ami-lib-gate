#include "bridge_utils.h"
#include "lvo_registry.h"
#include "m68k.h"
#include "shim_api.h"

#include <stdio.h>
#include <string.h>

extern uint8_t* g_ram;
int32_t         svc_allocmem(uint32_t size, uint32_t flags);
int32_t         svc_openlibrary(uint32_t name_68k, uint32_t ver);

#define XVS_LVO_SELFTEST (-30)
#define XVS_LVO_ALLOC_OBJECT (-48)
#define XVS_LVO_FREE_OBJECT (-54)
#define XVS_LVO_CHECK_SECTOR (-84)
#define XVS_LVO_REPAIR_SECTOR (-90)
#define XVS_LVO_CHECK_FILE (-96)
#define XVS_LVO_REPAIR_FILE (-102)
#define XVS_LVO_OPEN (-6)
#define XVS_LVO_INSTALL_BOOTBLOCK (-72)
#define XVS_LVO_CREATE_VIRUS_LIST (-36)
#define XVS_LVO_FREE_VIRUS_LIST (-42)
#define XVSOBJ_BOOTINFO 1
#define XVSOBJ_SECTORINFO 2
#define XVSOBJ_FILEINFO 3
#define XVS_REQUIRED_VERSION 33

static int          g_xvs_base_locked = 0;
static int          inject_jsr_via_lvo(int32_t lvo);
static int          is_runtime_base_candidate(uint32_t base);
static void         xvs_free_cached_object(uint32_t* in_out_addr);
static int          xvs_cached_object_is_valid(uint32_t addr, uint32_t size);
xvs_boot_report_t   g_last_boot_report;
xvs_sector_report_t g_last_sector_report;
xvs_file_report_t   g_last_file_report;
static uint32_t     g_last_bootinfo_addr = 0;
static uint32_t     g_last_sectorinfo_addr = 0;
static uint32_t     g_last_fileinfo_addr = 0;

static void xvs_free_cached_object(uint32_t* in_out_addr) {
    uint32_t addr;
    if (!in_out_addr)
        return;
    addr = *in_out_addr;
    if (addr == 0)
        return;
    if (!g_xvs_base_locked || !is_runtime_base_candidate(g_xvs_base)) {
        *in_out_addr = 0;
        return;
    }
    m68k_set_reg(M68K_REG_A6, g_xvs_base);
    m68k_set_reg(M68K_REG_A1, addr);
    m68k_set_reg(M68K_REG_D0, 0);
    (void)inject_jsr_via_lvo(XVS_LVO_FREE_OBJECT);
    *in_out_addr = 0;
}

static int xvs_cached_object_is_valid(uint32_t addr, uint32_t size) {
    return m68k_is_heap_address(addr) && (addr & 1u) == 0 &&
           ptr_in_ram_range(addr, size);
}

void xvs_clear_last_boot_report(void) {
    memset(&g_last_boot_report, 0, sizeof(g_last_boot_report));
}

void xvs_clear_last_sector_report(void) {
    memset(&g_last_sector_report, 0, sizeof(g_last_sector_report));
}

void xvs_clear_last_file_report(void) {
    memset(&g_last_file_report, 0, sizeof(g_last_file_report));
}

static int xvs_get_ver_from_base(uint32_t base, uint16_t* out_ver,
                                 uint16_t* out_rev) {
    const uint32_t RESIDENT_VERSION_OFF = 11;
    uint16_t       ver = 0;
    uint16_t       rev = 0;

    if (base == 0) {
        return 0;
    }

    if (!m68k_lib_get_version_from_base(base, &ver, &rev)) {
        return 0;
    }

    if (ver == 0 || ver > 99) {
        if (g_xvs_resident_addr &&
            (g_xvs_resident_addr + RESIDENT_VERSION_OFF) < RAM_SIZE) {
            ver = g_ram[g_xvs_resident_addr + RESIDENT_VERSION_OFF];
            rev = 0;
            print_trace(
                "[XVS][WARN] library base version looked invalid, fallback "
                "to Resident rt_Version=%u\n",
                (unsigned)ver);
        }
    }

    if (out_ver)
        *out_ver = ver;
    if (out_rev)
        *out_rev = rev;
    return 1;
}

static int is_lvo_stub_opcode(uint8_t op0, uint8_t op1) {
    if (op0 == 0x4E && (op1 == 0xF9 || op1 == 0xFA || op1 == 0xB9 || op1 == 0xBA))
        return 1;
    if (op0 == 0x60 || op0 == 0x61)
        return 1;
    return 0;
}

static const char* xvs_selftest_description(uint32_t code) {
    if (code == 0)
        return "selftest FAILED";
    if (code == 1)
        return "selftest OK";
    return "selftest returned non-zero vendor-specific status (compatibility "
           "mode: treated as OK)";
}

static int is_valid_xvs_base(uint32_t base) {
    if ((base & 1u) != 0)
        return 0;
    if (base < 128 || base >= RAM_SIZE)
        return 0;

    {
        int score = 0;
        int offs[3] = {XVS_LVO_OPEN, XVS_LVO_SELFTEST, XVS_LVO_RECOG_BOOT};
        for (unsigned i = 0; i < 3; i++) {
            uint32_t p = (uint32_t)((int32_t)base + offs[i]);
            if (p + 1 < RAM_SIZE) {
                if (is_lvo_stub_opcode(g_ram[p], g_ram[p + 1]))
                    score++;
            }
        }
        return score >= 2;
    }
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

static int call_abs_with_regs_ex(uint32_t target, uint32_t d0, uint32_t d1,
                                 uint32_t a0, uint32_t a1, uint32_t a6,
                                 uint32_t* out_d0, uint32_t* out_a0,
                                 uint32_t* out_a1) {
    uint32_t          exec_at = EXEC_TRAMPOLINE_XVS_LVO;
    uint8_t*          p = &g_ram[exec_at];
    bridge_ctrl_ctx_t saved;
    bridge_stop_ctx_t outer_stop;

    p[0] = 0x4E;
    p[1] = 0xB9; /* JSR abs.l */
    m68k_mem_wr32be_ptr(&p[2], target);
    bridge_write_stop_marker(p, 6u); /* Hook stop marker */

    bridge_save_stop_ctx(&outer_stop);
    g_exec_stop_hits = 0;
    g_exec_stop_last_hit_pc = 0;
    g_exec_stop_pc = exec_at + 6;

    bridge_save_ctrl_ctx(&saved);

    m68k_set_reg(M68K_REG_D0, d0);
    m68k_set_reg(M68K_REG_D1, d1);
    m68k_set_reg(M68K_REG_A0, a0);
    m68k_set_reg(M68K_REG_A1, a1);
    m68k_set_reg(M68K_REG_A6, a6);
    if (!bridge_set_call_context_for_call(EXEC_CALL_SP_XVS, outer_stop.pc,
                                          NULL)) {
        bridge_restore_ctrl_ctx(&saved);
        bridge_restore_stop_ctx(&outer_stop);
        return 0;
    }
    m68k_set_reg(M68K_REG_PC, exec_at);

    print_trace(
        "[XVS] call_abs target=0x%08X D0=0x%08X D1=0x%08X A0=0x%08X "
        "A1=0x%08X A6=0x%08X SP=0x%08X stop=0x%08X\n",
        target, d0, d1, a0, a1, a6, EXEC_CALL_SP_XVS, g_exec_stop_pc);

    run_until_rts();

    if (out_d0)
        *out_d0 = m68k_get_reg(NULL, M68K_REG_D0);
    if (out_a0)
        *out_a0 = m68k_get_reg(NULL, M68K_REG_A0);
    if (out_a1)
        *out_a1 = m68k_get_reg(NULL, M68K_REG_A1);
    bridge_restore_ctrl_ctx(&saved);
    {
        uint32_t returned = (uint32_t)bridge_stop_marker_hit(exec_at + 6u);
        uint32_t pc = m68k_get_reg(NULL, M68K_REG_PC);
        print_trace("[XVS] call_abs done returned=%u PC=0x%08X D0=0x%08X\n",
                    returned ? 1u : 0u, pc, m68k_get_reg(NULL, M68K_REG_D0));
        bridge_restore_stop_ctx(&outer_stop);
        return returned ? 1 : 0;
    }
}

int xvs_init_library(void) {
    uint32_t name_ptr;
    int32_t  open_ret;
    uint32_t rt_d0 = 0;
    uint32_t rt_a0 = 0;
    uint32_t rt_a1 = 0;
    int      rt_returned;
    int      selftest_returned;
    uint32_t selftest_d0;
    uint16_t ver = 0, rev = 0;

    g_last_bootinfo_addr = 0;
    g_last_sectorinfo_addr = 0;
    g_last_fileinfo_addr = 0;

    print_trace(
        "[XVS] init begin: resident=0x%08X rt_Init=0x%08X flags=0x%02X "
        "load=[0x%08X..0x%08X)\n",
        g_xvs_resident_addr, g_xvs_rt_init_addr, g_xvs_resident_flags,
        g_hunk_load_start, g_hunk_load_end);

    name_ptr = write_68k_cstr_limited(HOST_SCRATCH_LIB_NAME,
                                      HOST_SCRATCH_LIB_NAME_CAPACITY,
                                      "xvs.library");
    open_ret = svc_openlibrary(name_ptr, 33);
    if (open_ret <= 0) {
        print_trace(
            "[XVS] init failed: OpenLibrary('xvs.library',33) returned 0\n");
        return 0;
    }

    if (xvs_get_ver_from_base((uint32_t)open_ret, &ver, &rev)) {
        print_trace("[XVS] xvs_get_ver style read: ver=%u rev=%u (base=0x%08X)\n",
                    (unsigned)ver, (unsigned)rev, (uint32_t)open_ret);
        if (ver < 33) {
            print_trace(
                "[XVS] init failed: xvs.library version too old (need >=33)\n");
            return 0;
        }
    } else {
        print_trace(
            "[XVS][WARN] could not read xvs library version from base=0x%08X\n",
            (uint32_t)open_ret);
    }

    if (!(g_xvs_rt_init_addr && g_xvs_rt_init_addr < RAM_SIZE)) {
        print_trace("[XVS] init failed: missing or invalid rt_Init pointer\n");
        return 0;
    }

    if (g_xvs_seglist_bptr == 0) {
        print_trace("[XVS] init failed: missing seglist BPTR from loader\n");
        return 0;
    }

    rt_returned =
        call_abs_with_regs_ex(g_xvs_rt_init_addr, 0, 0, g_xvs_seglist_bptr, 0,
                              EXEC_FAKE_BASE, &rt_d0, &rt_a0, &rt_a1);
    print_trace(
        "[XVS] rt_Init deterministic call returned=%d D0=0x%08X "
        "A0=0x%08X A1=0x%08X\n",
        rt_returned, rt_d0, rt_a0, rt_a1);

    if (!rt_returned) {
        print_trace("[XVS] init failed: rt_Init did not return to sentinel\n");
        return 0;
    }

    if (is_runtime_base_candidate(rt_d0)) {
        g_xvs_base = rt_d0;
    } else if (is_runtime_base_candidate(rt_a0)) {
        g_xvs_base = rt_a0;
    } else {
        print_trace(
            "[XVS] init failed: rt_Init did not provide runtime base "
            "candidate (D0=0x%08X A0=0x%08X "
            "load=[0x%08X..0x%08X) heap=[0x%08X..0x%08X))\n",
            rt_d0, rt_a0, g_hunk_load_start, g_hunk_load_end, HEAP_BASE,
            (HEAP_BASE + HEAP_SIZE));
        return 0;
    }

    g_xvs_base_locked = 1;
    print_trace(
        "[XVS] init open success: open_ret=0x%08X runtime base=0x%08X "
        "(validated=%d)\n",
        (uint32_t)open_ret, g_xvs_base, is_valid_xvs_base(g_xvs_base));

    m68k_set_reg(M68K_REG_A6, g_xvs_base);
    m68k_set_reg(M68K_REG_D0, 0);
    selftest_returned = inject_jsr_via_lvo(XVS_LVO_SELFTEST);
    selftest_d0 = m68k_get_reg(NULL, M68K_REG_D0);
    print_trace("[XVS] init selftest returned=%d D0=0x%08X (%s)\n",
                selftest_returned, selftest_d0,
                xvs_selftest_description(selftest_d0));

    if (selftest_d0 == 0) {
        print_trace("[XVS] init failed: xvsSelfTest() indicates failure\n");
        g_xvs_base_locked = 0;
        return 0;
    }

    if (!selftest_returned) {
        print_trace("[XVS] init failed: selftest did not return to sentinel\n");
        g_xvs_base_locked = 0;
        return 0;
    }

    return 1;
}

/* Prosta wstawka JSR -LVO(A6); RTS – generujemy w RAM i skaczemy tam */
static int inject_jsr_via_lvo(int32_t lvo) {
    /* Bufor tymczasowy na kod (np. @0x00000480) */
    uint32_t          exec_at = 0x00000480;
    bridge_ctrl_ctx_t saved;
    bridge_stop_ctx_t outer_stop;
    const char*       lvo_name = lvo_registry_lookup("xvs.library", lvo);
    if (!lvo_name)
        lvo_name = "xvs<unknown>";
    print_trace("[XVS-CALL] %s lvo=%d enter A6=0x%08X D0=0x%08X A0=0x%08X\n",
                lvo_name, (int32_t)lvo, m68k_get_reg(NULL, M68K_REG_A6),
                m68k_get_reg(NULL, M68K_REG_D0), m68k_get_reg(NULL, M68K_REG_A0));

    /* 0x486E xxxx : pea   (-lvo,a6)  -- 68000 nie ma 'LEA -disp(A6),Ax'
       bezpośrednio 0x4E6E xxxx : jsr   (-lvo,a6) 0x4E75      : rts Uwaga: można
       użyć trybu 'jsr (d16, A6)' bez PEA: opkod 0x4EAE d16
     */
    uint8_t* p = &g_ram[exec_at];
    /* JSR (d16,A6) – opcode 0x4EAE, d16 = LVO (signed), np. -66 */
    int16_t disp = (int16_t)lvo;
    p[0] = 0x4E;
    p[1] = 0xAE;
    p[2] = (disp >> 8) & 0xFF;
    p[3] = disp & 0xFF;
    bridge_write_stop_marker(p, 4u); /* Hook stop marker */
    print_trace(
        "[XVS] trampoline bytes: %02X %02X %02X %02X %02X %02X (disp=%d)\n", p[0],
        p[1], p[2], p[3], p[4], p[5], (int)disp);
    print_trace("[XVS] expected target address: A6 + (%d)\n", (int)disp);
    {
        uint32_t a6 = m68k_get_reg(NULL, M68K_REG_A6);
        uint32_t target = (uint32_t)((int32_t)a6 + (int32_t)disp);
        print_trace("[XVS] computed target: 0x%08X (A6=0x%08X)\n", target, a6);
        if (g_hunk_load_start && g_hunk_load_end &&
            (target < g_hunk_load_start || target >= g_hunk_load_end)) {
            print_trace(
                "[XVS][WARN] target 0x%08X is OUTSIDE loaded xvs range "
                "[0x%08X..0x%08X)\n",
                target, g_hunk_load_start, g_hunk_load_end);
        }
    }

    bridge_save_stop_ctx(&outer_stop);
    g_exec_stop_hits = 0;
    g_exec_stop_last_hit_pc = 0;
    g_exec_stop_pc = exec_at + 4;
    print_trace("[XVS] stop marker PC=0x%08X\n", g_exec_stop_pc);

    bridge_save_ctrl_ctx(&saved);
    if (!bridge_set_call_context_for_call(EXEC_CALL_SP_XVS, outer_stop.pc,
                                          NULL)) {
        bridge_restore_ctrl_ctx(&saved);
        bridge_restore_stop_ctx(&outer_stop);
        return 0;
    }
    m68k_set_reg(M68K_REG_PC, exec_at);
    /* wykonujemy do RTS */
    run_until_rts();

    bridge_restore_ctrl_ctx(&saved);

    {
        int      returned = bridge_stop_marker_hit(exec_at + 4u);
        uint32_t ret_d0 = m68k_get_reg(NULL, M68K_REG_D0);
        print_trace("[XVS-CALL] %s lvo=%d return returned=%d D0=0x%08X\n", lvo_name,
                    (int32_t)lvo, returned, ret_d0);
        if (!returned) {
            print_trace(
                "[XVS][WARN] no return to stop marker for LVO=%d (PC=0x%08X)\n",
                (int)lvo, m68k_get_reg(NULL, M68K_REG_PC));
        }
        bridge_restore_stop_ctx(&outer_stop);
        return returned;
    }
}

int xvs_recognize_bootblock(uint32_t buf_68k, uint32_t len) {
    xvs_clear_last_boot_report();

    if (XVS_LVO_RECOG_BOOT == 0) {
        print_trace(
            "[XVS] Uzupełnij XVS_LVO_RECOG_BOOT w shim_api.h (z pliku lvo)\n");
        return 0;
    }

    if (!g_xvs_base_locked) {
        print_trace(
            "[XVS][STRICT] refusing recognize_bootblock without strict "
            "initialized base\n");
        return 0;
    }

    {
        if (!is_runtime_base_candidate(g_xvs_base)) {
            print_trace("[XVS][STRICT] locked base invalid (base=0x%08X), aborting\n",
                        g_xvs_base);
            return 0;
        }
        print_trace("[XVS] using locked library base: 0x%08X\n", g_xvs_base);
    }

    print_trace(
        "[XVS] recognize_bootblock: buf=0x%08X len=%u xvs_base=0x%08X lvo=%d\n",
        buf_68k, len, g_xvs_base, (int32_t)XVS_LVO_RECOG_BOOT);

    /* xvsCheckBootblock(a0): A0 musi wskazywać na xvsBootInfo, nie na surowy
     * bootblock */
    {
        uint32_t bootinfo_addr = g_last_bootinfo_addr;

        if (!xvs_cached_object_is_valid(bootinfo_addr, 16)) {
            m68k_set_reg(M68K_REG_A6, g_xvs_base);
            m68k_set_reg(M68K_REG_D0, XVSOBJ_BOOTINFO);
            print_trace(
                "[XVS] calling xvsAllocObject(XVSOBJ_BOOTINFO=%u) via LVO=%d\n",
                XVSOBJ_BOOTINFO, (int)XVS_LVO_ALLOC_OBJECT);
            {
                int      alloc_returned = inject_jsr_via_lvo(XVS_LVO_ALLOC_OBJECT);
                uint32_t obj = m68k_get_reg(NULL, M68K_REG_D0);
                print_trace("[XVS] xvsAllocObject returned D0=0x%08X\n", obj);
                if (alloc_returned && m68k_is_heap_address(obj) && (obj & 1u) == 0) {
                    bootinfo_addr = obj;
                    g_last_bootinfo_addr = obj;
                } else {
                    print_trace("[XVS][STRICT] xvsAllocObject failed, aborting\n");
                    return 0;
                }
            }
        }

        uint8_t* bi = &g_ram[bootinfo_addr];
        m68k_mem_wr32be_ptr(&bi[0], buf_68k); /* xvsbi_Bootblock */
        m68k_mem_wr32be_ptr(&bi[4], 0);       /* xvsbi_Name (out) */
        bi[8] = 0;                            /* xvsbi_BootType (out) */
        bi[9] = 0;                            /* xvsbi_DosType (out) */
        bi[10] = 0;                           /* xvsbi_ChkSumFlag (out) */
        bi[11] = 0;                           /* reserved */
        print_trace("[XVS] bootinfo @0x%08X bootblock=0x%08X\n", bootinfo_addr,
                    buf_68k);

        /* Rejestry wg prototypu: A0=bootinfo, A6=baza libu */
        m68k_set_reg(M68K_REG_A6, g_xvs_base);
        m68k_set_reg(M68K_REG_A0, bootinfo_addr);
        m68k_set_reg(M68K_REG_D0, len);
        print_trace("[XVS] registers set: A6=0x%08X A0=0x%08X D0=%u\n", g_xvs_base,
                    bootinfo_addr, len);

        m68k_set_reg(M68K_REG_A6, g_xvs_base);
        m68k_set_reg(M68K_REG_A0, bootinfo_addr);

        inject_jsr_via_lvo(XVS_LVO_RECOG_BOOT);

        {
            uint32_t name_ptr = (bi[4] << 24) | (bi[5] << 16) | (bi[6] << 8) | bi[7];
            g_last_boot_report.valid = 1;
            g_last_boot_report.result_code = (int32_t)m68k_get_reg(NULL, M68K_REG_D0);
            g_last_boot_report.boot_type = bi[8];
            g_last_boot_report.dos_type = bi[9];
            g_last_boot_report.checksum_ok = (uint8_t)(bi[10] ? 1 : 0);
            g_last_boot_report.name_ptr = name_ptr;
            read_68k_cstr_safe(name_ptr, g_last_boot_report.name,
                               sizeof(g_last_boot_report.name));
            print_trace(
                "[XVS] bootinfo out: type=%u dostype=%u cksum=%u name_ptr=0x%08X\n",
                bi[8], bi[9], bi[10], name_ptr);
        }
    }
    /* Wynik w D0 */
    {
        int32_t rc = (int32_t)m68k_get_reg(NULL, M68K_REG_D0);
        print_trace("[XVS] recognize_bootblock result D0=0x%08X (%d)\n",
                    (uint32_t)rc, rc);
        return rc;
    }
}

int xvs_check_sector(uint32_t sector_buf_68k, uint32_t sector_key) {
    uint32_t sectorinfo_addr = g_last_sectorinfo_addr;
    xvs_clear_last_sector_report();

    if (!g_xvs_base_locked) {
        print_trace(
            "[XVS][STRICT] refusing check_sector without strict "
            "initialized base\n");
        return 0;
    }

    if (!is_runtime_base_candidate(g_xvs_base)) {
        print_trace(
            "[XVS][STRICT] locked base invalid for check_sector "
            "(base=0x%08X), aborting\n",
            g_xvs_base);
        return 0;
    }

    if (!xvs_cached_object_is_valid(sectorinfo_addr, 14)) {
        m68k_set_reg(M68K_REG_A6, g_xvs_base);
        m68k_set_reg(M68K_REG_D0, XVSOBJ_SECTORINFO);
        if (!inject_jsr_via_lvo(XVS_LVO_ALLOC_OBJECT)) {
            print_trace(
                "[XVS][STRICT] xvsAllocObject(XVSOBJ_SECTORINFO) call failed\n");
            return 0;
        }

        {
            uint32_t obj = m68k_get_reg(NULL, M68K_REG_D0);
            if (m68k_is_heap_address(obj) && (obj & 1u) == 0) {
                sectorinfo_addr = obj;
                g_last_sectorinfo_addr = sectorinfo_addr;
            } else {
                print_trace(
                    "[XVS][STRICT] xvsAllocObject(XVSOBJ_SECTORINFO) returned "
                    "invalid ptr=0x%08X\n",
                    obj);
                return 0;
            }
        }
    }

    {
        uint8_t* si = &g_ram[sectorinfo_addr];
        m68k_mem_wr32be_ptr(&si[0], sector_buf_68k); /* xvssi_Sector */
        m68k_mem_wr32be_ptr(&si[4], sector_key);     /* xvssi_Key */
        m68k_mem_wr32be_ptr(&si[8], 0);              /* xvssi_Name (out) */
        si[12] = 0;                                  /* xvssi_SectorType (out) */
        si[13] = 0;                                  /* xvssi_InternalType (out/private) */

        m68k_set_reg(M68K_REG_A6, g_xvs_base);
        m68k_set_reg(M68K_REG_A0, sectorinfo_addr);
        m68k_set_reg(M68K_REG_D0, 0);
        inject_jsr_via_lvo(XVS_LVO_CHECK_SECTOR);

        {
            uint32_t name_ptr =
                (si[8] << 24) | (si[9] << 16) | (si[10] << 8) | si[11];
            int32_t rc = (int32_t)m68k_get_reg(NULL, M68K_REG_D0);
            g_last_sector_report.valid = 1;
            g_last_sector_report.result_code = rc;
            g_last_sector_report.sector_key = sector_key;
            g_last_sector_report.sector_type = si[12];
            g_last_sector_report.name_ptr = name_ptr;
            read_68k_cstr_safe(name_ptr, g_last_sector_report.name,
                               sizeof(g_last_sector_report.name));
            return rc;
        }
    }
}

int xvs_check_file(uint32_t file_buf_68k, uint32_t file_len) {
    uint32_t fileinfo_addr = g_last_fileinfo_addr;
    xvs_clear_last_file_report();

    if (!g_xvs_base_locked) {
        print_trace(
            "[XVS][STRICT] refusing check_file without strict initialized base\n");
        return 0;
    }

    if (!is_runtime_base_candidate(g_xvs_base)) {
        print_trace(
            "[XVS][STRICT] locked base invalid for check_file "
            "(base=0x%08X), aborting\n",
            g_xvs_base);
        return 0;
    }

    if (!xvs_cached_object_is_valid(fileinfo_addr, 24)) {
        m68k_set_reg(M68K_REG_A6, g_xvs_base);
        m68k_set_reg(M68K_REG_D0, XVSOBJ_FILEINFO);
        if (!inject_jsr_via_lvo(XVS_LVO_ALLOC_OBJECT)) {
            print_trace(
                "[XVS][STRICT] xvsAllocObject(XVSOBJ_FILEINFO) call failed\n");
            return 0;
        }

        {
            uint32_t obj = m68k_get_reg(NULL, M68K_REG_D0);
            if (m68k_is_heap_address(obj) && (obj & 1u) == 0) {
                fileinfo_addr = obj;
                g_last_fileinfo_addr = fileinfo_addr;
            } else {
                print_trace(
                    "[XVS][STRICT] xvsAllocObject(XVSOBJ_FILEINFO) returned "
                    "invalid ptr=0x%08X\n",
                    obj);
                return 0;
            }
        }
    }

    {
        uint8_t* fi = &g_ram[fileinfo_addr];
        m68k_mem_wr32be_ptr(&fi[0], file_buf_68k); /* xvsfi_File */
        m68k_mem_wr32be_ptr(&fi[4], file_len);     /* xvsfi_FileLen */
        m68k_mem_wr32be_ptr(&fi[8], 0);            /* xvsfi_Name (out) */
        fi[12] = 0;                                /* xvsfi_FileType (out) */
        fi[13] = 0;                                /* xvsfi_ModifiedFlag (out) */
        fi[14] = 0;                                /* xvsfi_ErrorCode (out) */
        fi[15] = 0;                                /* xvsfi_InternalType (out/private) */
        m68k_mem_wr32be_ptr(&fi[16], 0);           /* xvsfi_Fixed (out) */
        m68k_mem_wr32be_ptr(&fi[20], 0);           /* xvsfi_FixedLen (out) */

        m68k_set_reg(M68K_REG_A6, g_xvs_base);
        m68k_set_reg(M68K_REG_A0, fileinfo_addr);
        m68k_set_reg(M68K_REG_D0, 0);
        inject_jsr_via_lvo(XVS_LVO_CHECK_FILE);

        {
            uint32_t name_ptr =
                (fi[8] << 24) | (fi[9] << 16) | (fi[10] << 8) | fi[11];
            uint32_t fixed_ptr =
                (fi[16] << 24) | (fi[17] << 16) | (fi[18] << 8) | fi[19];
            uint32_t fixed_len =
                (fi[20] << 24) | (fi[21] << 16) | (fi[22] << 8) | fi[23];
            int32_t rc = (int32_t)m68k_get_reg(NULL, M68K_REG_D0);
            g_last_file_report.valid = 1;
            g_last_file_report.result_code = rc;
            g_last_file_report.file_len = file_len;
            g_last_file_report.file_type = fi[12];
            g_last_file_report.modified_flag = fi[13] ? 1u : 0u;
            g_last_file_report.error_code = fi[14];
            g_last_file_report.name_ptr = name_ptr;
            g_last_file_report.fixed_ptr = fixed_ptr;
            g_last_file_report.fixed_len = fixed_len;
            read_68k_cstr_safe(name_ptr, g_last_file_report.name,
                               sizeof(g_last_file_report.name));
            return rc;
        }
    }
}

void xvs_install_bootblock(uint32_t bootblock_buf_68k, uint32_t boottype,
                           uint32_t dostype) {
    if (!g_xvs_base_locked || !is_runtime_base_candidate(g_xvs_base)) {
        return;
    }

    m68k_set_reg(M68K_REG_A6, g_xvs_base);
    m68k_set_reg(M68K_REG_A0, bootblock_buf_68k);
    m68k_set_reg(M68K_REG_D0, boottype);
    m68k_set_reg(M68K_REG_D1, dostype);
    inject_jsr_via_lvo(XVS_LVO_INSTALL_BOOTBLOCK);
}

int xvs_repair_sector(void) {
    if (!g_xvs_base_locked || !is_runtime_base_candidate(g_xvs_base)) {
        return 0;
    }
    if (g_last_sectorinfo_addr == 0) {
        return 0;
    }

    m68k_set_reg(M68K_REG_A6, g_xvs_base);
    m68k_set_reg(M68K_REG_A0, g_last_sectorinfo_addr);
    m68k_set_reg(M68K_REG_D0, 0);
    inject_jsr_via_lvo(XVS_LVO_REPAIR_SECTOR);
    {
        int repaired = m68k_get_reg(NULL, M68K_REG_D0) ? 1 : 0;
        xvs_free_cached_object(&g_last_sectorinfo_addr);
        return repaired;
    }
}

int xvs_repair_file(void) {
    if (!g_xvs_base_locked || !is_runtime_base_candidate(g_xvs_base)) {
        return 0;
    }
    if (g_last_fileinfo_addr == 0) {
        return 0;
    }

    {
        uint8_t* fi = &g_ram[g_last_fileinfo_addr];
        m68k_set_reg(M68K_REG_A6, g_xvs_base);
        m68k_set_reg(M68K_REG_A0, g_last_fileinfo_addr);
        m68k_set_reg(M68K_REG_D0, 0);
        inject_jsr_via_lvo(XVS_LVO_REPAIR_FILE);

        g_last_file_report.result_code = (int32_t)m68k_get_reg(NULL, M68K_REG_D0);
        g_last_file_report.file_type = fi[12];
        g_last_file_report.modified_flag = fi[13] ? 1u : 0u;
        g_last_file_report.error_code = fi[14];
        g_last_file_report.name_ptr =
            (fi[8] << 24) | (fi[9] << 16) | (fi[10] << 8) | fi[11];
        g_last_file_report.fixed_ptr =
            (fi[16] << 24) | (fi[17] << 16) | (fi[18] << 8) | fi[19];
        g_last_file_report.fixed_len =
            (fi[20] << 24) | (fi[21] << 16) | (fi[22] << 8) | fi[23];
        read_68k_cstr_safe(g_last_file_report.name_ptr, g_last_file_report.name,
                           sizeof(g_last_file_report.name));
        {
            int repaired = g_last_file_report.result_code ? 1 : 0;
            xvs_free_cached_object(&g_last_fileinfo_addr);
            return repaired;
        }
    }
}

void xvs_release_cached_objects(void) {
    xvs_free_cached_object(&g_last_bootinfo_addr);
    xvs_free_cached_object(&g_last_sectorinfo_addr);
    xvs_free_cached_object(&g_last_fileinfo_addr);
}

int xvs_get_library_version(uint16_t* out_ver, uint16_t* out_rev) {
    if (!g_xvs_base_locked || !is_runtime_base_candidate(g_xvs_base)) {
        return 0;
    }
    return xvs_get_ver_from_base(g_xvs_base, out_ver, out_rev);
}

uint32_t xvs_create_virus_list(uint32_t list_type) {
    uint32_t ret_d0;
    uint32_t ret_a0;
    if (!g_xvs_base_locked || !is_runtime_base_candidate(g_xvs_base)) {
        return 0;
    }

    m68k_set_reg(M68K_REG_A6, g_xvs_base);
    m68k_set_reg(M68K_REG_D0, list_type);
    m68k_set_reg(M68K_REG_A0, 0);
    if (!inject_jsr_via_lvo(XVS_LVO_CREATE_VIRUS_LIST)) {
        return 0;
    }

    ret_d0 = m68k_get_reg(NULL, M68K_REG_D0);
    ret_a0 = m68k_get_reg(NULL, M68K_REG_A0);

    if (ret_a0 && ret_a0 + 15 < RAM_SIZE &&
        g_ram[ret_a0 + 12] == (uint8_t)list_type) {
        uint32_t head_a0 = m68k_mem_rd32be_at(ret_a0 + 0);
        uint16_t cnt_a0 = m68k_mem_rd16be_at(ret_a0 + 14);
        if (head_a0 != (ret_a0 + 4) || cnt_a0 != 0) {
            return ret_a0;
        }
    }

    return ret_d0;
}

void xvs_free_virus_list(uint32_t virus_list_ptr) {
    if (!virus_list_ptr)
        return;
    if (!g_xvs_base_locked || !is_runtime_base_candidate(g_xvs_base)) {
        return;
    }

    m68k_set_reg(M68K_REG_A6, g_xvs_base);
    m68k_set_reg(M68K_REG_A1, virus_list_ptr);
    m68k_set_reg(M68K_REG_D0, 0);
    inject_jsr_via_lvo(XVS_LVO_FREE_VIRUS_LIST);
}

static int call_exec_lvo(int32_t lvo, uint32_t d0, uint32_t d1, uint32_t a0,
                         uint32_t a1, uint32_t* out_d0) {
    uint32_t          exec_at = 0x00000460;
    uint8_t*          p = &g_ram[exec_at];
    bridge_stop_ctx_t outer_stop;
    int16_t           disp = (int16_t)lvo;

    p[0] = 0x4E;
    p[1] = 0xAE;
    p[2] = (disp >> 8) & 0xFF;
    p[3] = disp & 0xFF;              /* JSR (d16,A6) */
    bridge_write_stop_marker(p, 4u); /* Hook stop marker */

    bridge_save_stop_ctx(&outer_stop);
    g_exec_stop_hits = 0;
    g_exec_stop_last_hit_pc = 0;
    g_exec_stop_pc = exec_at + 4;

    m68k_set_reg(M68K_REG_D0, d0);
    m68k_set_reg(M68K_REG_D1, d1);
    m68k_set_reg(M68K_REG_A0, a0);
    m68k_set_reg(M68K_REG_A1, a1);
    m68k_set_reg(M68K_REG_A6, EXEC_FAKE_BASE);
    if (!bridge_set_call_context_for_call(EXEC_CALL_SP_XVS, outer_stop.pc,
                                          NULL)) {
        bridge_restore_stop_ctx(&outer_stop);
        return 0;
    }
    m68k_set_reg(M68K_REG_PC, exec_at);

    print_trace(
        "[XVS] call_exec_lvo lvo=%d D0=0x%08X D1=0x%08X A0=0x%08X A1=0x%08X\n",
        (int)lvo, d0, d1, a0, a1);

    run_until_rts();

    if (out_d0)
        *out_d0 = m68k_get_reg(NULL, M68K_REG_D0);
    {
        int returned = bridge_stop_marker_hit(exec_at + 4u);
        print_trace("[XVS] call_exec_lvo done returned=%d D0=0x%08X PC=0x%08X\n",
                    returned, m68k_get_reg(NULL, M68K_REG_D0),
                    m68k_get_reg(NULL, M68K_REG_PC));
        bridge_restore_stop_ctx(&outer_stop);
        return returned;
    }
}
