#include "host_platform.h"
#include "bridge_utils.h"
#include "m68k.h"
#include "shim_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t*           g_ram = NULL;
uint32_t           g_m68k_ram_size_bytes = RAM_SIZE_DEFAULT_BYTES;
static uint32_t    g_m68k_host_ram_size_bytes = RAM_SIZE_DEFAULT_BYTES;
static unsigned    g_m68k_cpu_type = M68K_CPU_TYPE_68000;
static const char* g_m68k_cpu_name = "68000";

typedef struct
{
    const char* name;
    unsigned    cpu_type;
} m68k_cpu_option_t;

static const m68k_cpu_option_t g_m68k_cpu_options[] = {
  {"68000", M68K_CPU_TYPE_68000},
  {"68020", M68K_CPU_TYPE_68020},
  {"68030", M68K_CPU_TYPE_68030},
  {"68040", M68K_CPU_TYPE_68040},
};

extern uint32_t g_exec_stop_pc;
extern uint32_t g_exec_stop_hits;
extern void     m68k_instruction_hook(unsigned int pc);

static const m68k_cpu_option_t* m68k_find_cpu_option(const char* cpu_name) {
    size_t i;
    if (!cpu_name || !cpu_name[0])
        return NULL;
    for (i = 0; i < sizeof(g_m68k_cpu_options) / sizeof(g_m68k_cpu_options[0]);
         i++) {
        if (_stricmp(cpu_name, g_m68k_cpu_options[i].name) == 0)
            return &g_m68k_cpu_options[i];
    }
    return NULL;
}

static uint32_t m68k_ram_size_max_mb_for_cpu_type(unsigned cpu_type) {
    if (cpu_type == M68K_CPU_TYPE_68000 || cpu_type == M68K_CPU_TYPE_68010)
        return RAM_SIZE_MAX_MB_68000_68010;
    return RAM_SIZE_MAX_MB_68020_PLUS;
}

static uint16_t m68k_attn_flags_for_cpu_type(unsigned cpu_type) {
    switch (cpu_type) {
        case M68K_CPU_TYPE_68010:
            return 0x0001u;
        case M68K_CPU_TYPE_68020:
            return 0x0003u;
        case M68K_CPU_TYPE_68030:
            return 0x0007u;
        case M68K_CPU_TYPE_68040:
            return 0x000Fu;
        default:
            return 0x0000u;
    }
}

static int m68k_ram_size_megabytes_fits_cpu(unsigned cpu_type,
                                            uint32_t mem_mb) {
    uint32_t max_mb = m68k_ram_size_max_mb_for_cpu_type(cpu_type);
    return (mem_mb >= RAM_SIZE_MIN_MB && mem_mb <= max_mb) ? 1 : 0;
}

uint32_t m68k_get_ram_size_bytes(void) { return g_m68k_ram_size_bytes; }

uint32_t m68k_get_ram_size_megabytes(void) {
    return g_m68k_ram_size_bytes / (1024u * 1024u);
}

void m68k_get_ram_size_limits_megabytes(uint32_t* out_min_mb,
                                        uint32_t* out_max_mb) {
    if (out_min_mb)
        *out_min_mb = RAM_SIZE_MIN_MB;
    if (out_max_mb)
        *out_max_mb = m68k_ram_size_max_mb_for_cpu_type(g_m68k_cpu_type);
}

int m68k_parse_ram_size_megabytes(const char* text, uint32_t* out_mem_mb) {
    char*         endp = NULL;
    unsigned long parsed = 0ul;

    if (out_mem_mb)
        *out_mem_mb = 0u;
    if (!text || !text[0] || !out_mem_mb)
        return 0;

    parsed = strtoul(text, &endp, 10);
    if (!endp || *endp != '\0')
        return 0;
    if (parsed < RAM_SIZE_MIN_MB || parsed > RAM_SIZE_MAX_MB)
        return 0;

    *out_mem_mb = (uint32_t)parsed;
    return 1;
}

int m68k_set_ram_size_megabytes(uint32_t mem_mb) {
    uint32_t mem_bytes;
    if (!m68k_ram_size_megabytes_fits_cpu(g_m68k_cpu_type, mem_mb))
        return 0;
    mem_bytes = mem_mb * 1024u * 1024u;
    if (g_ram && g_m68k_ram_size_bytes != mem_bytes)
        return 0;
    g_m68k_ram_size_bytes = mem_bytes;
    return 1;
}

const char* m68k_get_cpu_name(void) { return g_m68k_cpu_name; }

int m68k_set_cpu_name(const char* cpu_name) {
    uint32_t                 current_mem_mb = m68k_get_ram_size_megabytes();
    const m68k_cpu_option_t* opt = m68k_find_cpu_option(cpu_name);
    if (!opt)
        return 0;
    if (!m68k_ram_size_megabytes_fits_cpu(opt->cpu_type, current_mem_mb))
        return 0;
    if (g_ram && g_m68k_cpu_type != opt->cpu_type)
        return 0;
    g_m68k_cpu_type = opt->cpu_type;
    g_m68k_cpu_name = opt->name;
    return 1;
}

int m68k_embed_init(void) {
    uint32_t ram_size_mb = m68k_get_ram_size_megabytes();
    uint32_t ram_max_mb = m68k_ram_size_max_mb_for_cpu_type(g_m68k_cpu_type);
    uint32_t ram_size = m68k_get_ram_size_bytes();
    uint32_t host_ram_size = ram_size;
    enum
    {
        LIB_VERSION_OFF = 0x14u,
        LIB_REVISION_OFF = 0x16u
    };
    if (!m68k_ram_size_megabytes_fits_cpu(g_m68k_cpu_type, ram_size_mb)) {
        print_trace(
            "[M68K] Invalid RAM size=%u MB for CPU %s (expected %u..%u MB)\n",
            (unsigned)ram_size_mb, g_m68k_cpu_name, (unsigned)RAM_SIZE_MIN_MB,
            (unsigned)ram_max_mb);
        fprintf(stderr,
                "[M68K] Invalid RAM size=%u MB for CPU %s (expected %u..%u MB)\n",
                (unsigned)ram_size_mb, g_m68k_cpu_name, (unsigned)RAM_SIZE_MIN_MB,
                (unsigned)ram_max_mb);
        return 0;
    }
    if (host_ram_size < RAM_SIZE_DEFAULT_BYTES)
        host_ram_size = RAM_SIZE_DEFAULT_BYTES;

    if (!g_ram) {
        print_trace("[M68K] Allocating RAM: emu=%u bytes, host=%u bytes\n",
                    (unsigned)ram_size, (unsigned)host_ram_size);
        g_ram = (uint8_t*)malloc(host_ram_size);
        if (!g_ram) {
            print_trace("[M68K] RAM allocation failed\n");
            fprintf(stderr, "[M68K] RAM allocation failed\n");
            return 0;
        }
        g_m68k_host_ram_size_bytes = host_ram_size;
        print_trace("[M68K] RAM allocated at host=%p\n", (void*)g_ram);
    }
    memset(g_ram, 0, g_m68k_host_ram_size_bytes);
    shim_heap_full_reset();

    /* SSP, PC */
    m68k_mem_wr32be_ptr(&g_ram[VEC_BASE + 0x00], 0x00080000); /* initial SSP */
    m68k_mem_wr32be_ptr(&g_ram[VEC_BASE + 0x04], BOOTSTRAP_PC);

    /* Wektor TRAP #15 (nr 47 → 0xBC) */
    m68k_mem_wr32be_ptr(&g_ram[VEC_BASE + 0xBC], TRAP15_HANDLER);
    print_trace("[M68K] Vector table: SSP=0x%08X PC=0x%08X TRAP15=0x%08X\n",
                0x00080000u, BOOTSTRAP_PC, TRAP15_HANDLER);

    /* Mini handler TRAP15: ILLEGAL; RTS */
    g_ram[TRAP15_HANDLER + 0] = 0x4A;
    g_ram[TRAP15_HANDLER + 1] = 0xFC; /* ILLEGAL */
    g_ram[TRAP15_HANDLER + 2] = 0x4E;
    g_ram[TRAP15_HANDLER + 3] = 0x75; /* RTS */

    /* Bootstrap: RTS (na MVP sterujemy z hosta) */
    g_ram[BOOTSTRAP_PC + 0] = 0x4E;
    g_ram[BOOTSTRAP_PC + 1] = 0x75;

    /* Fake library vectors: wypełnij LVO sloty instrukcją ILLEGAL do
     * przechwycenia w hooku */
    {
        uint32_t fake_bases[7] = {EXEC_FAKE_BASE, GRAPHICS_FAKE_BASE,
                                  TIMER_FAKE_BASE, INTUITION_FAKE_BASE,
                                  DOS_FAKE_BASE, UTILITY_FAKE_BASE,
                                  LOCALE_FAKE_BASE};
        for (unsigned b = 0; b < 7; b++) {
            for (uint32_t lvo = 6; lvo <= 4096; lvo += 6) {
                uint32_t addr = fake_bases[b] - lvo;
                g_ram[addr + 0] = 0x4A;
                g_ram[addr + 1] = 0xFC;
                g_ram[addr + 2] = 0x4E;
                g_ram[addr + 3] = 0x75;
            }
        }
    }
    /* Minimalny ExecBase layout wymagany przez xvs rt_Init */
    m68k_mem_wr16be_ptr(&g_ram[EXEC_FAKE_BASE + LIB_VERSION_OFF],
                        39); /* Idm.library requires OS 3.0 / Exec 39 */
    m68k_mem_wr16be_ptr(&g_ram[EXEC_FAKE_BASE + LIB_REVISION_OFF],
                        0); /* LibNode.lib_Revision */
    m68k_mem_wr16be_ptr(&g_ram[EXEC_FAKE_BASE + 0x128],
                        m68k_attn_flags_for_cpu_type(g_m68k_cpu_type));

    /* Minimal Library headers for fake shared libraries used by xadmaster */
    m68k_mem_wr16be_ptr(&g_ram[DOS_FAKE_BASE + LIB_VERSION_OFF], 39);
    m68k_mem_wr16be_ptr(&g_ram[DOS_FAKE_BASE + LIB_REVISION_OFF], 0);
    m68k_mem_wr16be_ptr(&g_ram[UTILITY_FAKE_BASE + LIB_VERSION_OFF], 39);
    m68k_mem_wr16be_ptr(&g_ram[UTILITY_FAKE_BASE + LIB_REVISION_OFF], 0);
    m68k_mem_wr16be_ptr(&g_ram[INTUITION_FAKE_BASE + LIB_VERSION_OFF], 39);
    m68k_mem_wr16be_ptr(&g_ram[INTUITION_FAKE_BASE + LIB_REVISION_OFF], 0);
    m68k_mem_wr16be_ptr(&g_ram[LOCALE_FAKE_BASE + LIB_VERSION_OFF], 39);
    m68k_mem_wr16be_ptr(&g_ram[LOCALE_FAKE_BASE + LIB_REVISION_OFF], 0);

    print_trace("[M68K] Fake ExecBase ready at 0x%08X (LVO trap table)\n",
                EXEC_FAKE_BASE);
    print_trace("[M68K] Fake intuition.library base at 0x%08X\n",
                INTUITION_FAKE_BASE);
    print_trace("[M68K] Fake dos.library base at 0x%08X\n", DOS_FAKE_BASE);
    print_trace("[M68K] Fake utility.library base at 0x%08X\n",
                UTILITY_FAKE_BASE);

    m68k_init();
    m68k_set_instr_hook_callback(m68k_instruction_hook);
    m68k_set_cpu_type(g_m68k_cpu_type);
    m68k_pulse_reset();
    /* W działającym AmigaOS dword pod 0x00000004 to SysBase (ExecBase).
       U nas reset też czyta stąd PC, więc po resecie podmieniamy to na fake
       ExecBase i przywracamy PC ręcznie na bootstrap. */
    m68k_mem_wr32be_ptr(&g_ram[VEC_BASE + 0x04], EXEC_FAKE_BASE);
    m68k_set_reg(M68K_REG_PC, BOOTSTRAP_PC);
    print_trace("[M68K] SysBase set at 0x00000004 -> 0x%08X\n", EXEC_FAKE_BASE);
    print_trace("[M68K] CPU initialized and reset (%s), RAM=%u MB\n",
                g_m68k_cpu_name, (unsigned)m68k_get_ram_size_megabytes());
    return 1;
}

void m68k_embed_shutdown(void) {
    if (g_ram) {
        print_trace("[M68K] Freeing RAM at host=%p\n", (void*)g_ram);
        free(g_ram);
        g_ram = NULL;
        g_m68k_host_ram_size_bytes = RAM_SIZE_DEFAULT_BYTES;
    }
}

/* Prosta pętla wykonania do stop-markera ustawianego przez hook. */
void run_until_stop_marker(void) {
    const unsigned cycles_per_step = BRIDGE_CYCLES_PER_STEP_EXE;
    unsigned       max_steps = BRIDGE_MAX_STEPS_RUN_UNTIL_MARKER_DEFAULT;
    uint32_t       activity_epoch;
    uint32_t       pc_before = m68k_get_reg(NULL, M68K_REG_PC);
    uint32_t       expected_marker = g_exec_stop_pc;
    print_trace("[M68K] run_until_rts: start PC=0x%08X\n", pc_before);
    max_steps = bridge_steps_from_override_or_steps(g_max_cycles_override,
                                                    max_steps, cycles_per_step);
    activity_epoch = bridge_get_activity_epoch();
    /* Wykonuj paczki cykli aż do markera stop z hooka albo do limitu
     * bezpieczeństwa. */
    for (unsigned step = 0, idle_steps = 0;
         max_steps == 0u || idle_steps < max_steps; step++, idle_steps++) {
        m68k_execute(cycles_per_step); /* krok paczkami */
        if (bridge_activity_changed(&activity_epoch))
            idle_steps = 0;
        if (bridge_stop_marker_hit(expected_marker)) {
            print_trace("[M68K] run_until_rts: stop marker reached after %u steps\n",
                        step + 1);
            break;
        }
        if (max_steps > 0u && idle_steps + 1u == max_steps) {
            print_trace(
                "[M68K] run_until_rts: timeout waiting for stop marker (pc=0x%08X)\n",
                m68k_get_reg(NULL, M68K_REG_PC));
        }
    }
    print_trace("[M68K] run_until_rts: end   PC=0x%08X D0=0x%08X\n",
                m68k_get_reg(NULL, M68K_REG_PC), m68k_get_reg(NULL, M68K_REG_D0));
}

void run_until_rts(void) { run_until_stop_marker(); }
