#include "host_platform.h"
#include "bridge_utils.h"
#include "lvo_registry.h"
#include "m68k.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

#include <stdio.h>

uint32_t g_last_added_library_base = 0;
#include <string.h>

enum
{
    EXECBASE_OFF_THIS_TASK = 0x114u,
    PROCESS_SIZE = 512u,
    CLI_SIZE = 128u,
    PROCESS_OFF_SEGLIST = 128u,
    PROCESS_OFF_TASKNUM = 140u,
    PROCESS_OFF_CURRENTDIR = 152u,
    PROCESS_OFF_CIS = 156u,
    PROCESS_OFF_COS = 160u,
    PROCESS_OFF_CLI = 172u,
    PROCESS_OFF_ARGUMENTS = 204u,
    CLI_OFF_SETNAME = 4u,
    CLI_OFF_COMMANDNAME = 16u,
    CLI_OFF_PROMPT = 24u,
    CLI_OFF_STANDARDINPUT = 28u,
    CLI_OFF_CURRENTINPUT = 32u,
    CLI_OFF_COMMANDFILE = 36u,
    CLI_OFF_INTERACTIVE = 40u,
    CLI_OFF_BACKGROUND = 44u,
    CLI_OFF_CURRENTOUTPUT = 48u,
    CLI_OFF_DEFAULTSTACK = 52u,
    CLI_OFF_STANDARDOUTPUT = 56u,
    CLI_OFF_MODULE = 60u,
    TASK_OFF_PRI = 9u,
    TASK_OFF_SIGALLOC = 18u,
    TASK_OFF_SIGRECVD = 26u,
    TASK_OFF_SPREG = 54u,
    TASK_OFF_SPLOWER = 58u,
    TASK_OFF_SPUPPER = 62u,
    STACKSWAP_OFF_LOWER = 0u,
    STACKSWAP_OFF_UPPER = 4u,
    STACKSWAP_OFF_POINTER = 8u,
    STACKSWAP_SIZE = 12u
};

int exec_prepare_exe_process(void) {
    uint32_t task_addr;
    uint32_t cli_addr;
    uint32_t cmd_bstr_addr;
    uint32_t stdin_bptr;
    uint32_t stdout_bptr;
    uint32_t current_sp;
    uint32_t task_stack_lower;
    uint32_t task_stack_upper;
    uint32_t task_stack_pointer;
    size_t   name_len;
    uint32_t name_len_capped;

    task_addr = m68k_mem_rd32be_at(EXEC_FAKE_BASE + EXECBASE_OFF_THIS_TASK);
    if (!ptr_in_ram_range(task_addr, PROCESS_SIZE)) {
        task_addr = (uint32_t)svc_allocmem(PROCESS_SIZE, 0x10001u);
        if (!ptr_in_ram_range(task_addr, PROCESS_SIZE))
            return 0;
        memset(&g_ram[task_addr], 0, PROCESS_SIZE);
    }

    current_sp = m68k_get_reg(NULL, M68K_REG_A7);
    task_stack_lower = m68k_mem_rd32be_at(task_addr + TASK_OFF_SPLOWER);
    task_stack_upper = m68k_mem_rd32be_at(task_addr + TASK_OFF_SPUPPER);
    task_stack_pointer = m68k_mem_rd32be_at(task_addr + TASK_OFF_SPREG);
    if (task_stack_lower >= task_stack_upper ||
        task_stack_pointer < task_stack_lower ||
        task_stack_pointer > task_stack_upper ||
        !ptr_in_ram_range(task_stack_lower,
                          task_stack_upper - task_stack_lower)) {
        if (current_sp < EXEC_CALL_SP_XVS - BRIDGE_NESTED_STACK_STRIDE ||
            current_sp > EXEC_CALL_SP_OTHER) {
            current_sp = EXEC_CALL_SP_OTHER;
        }
        m68k_mem_wr32be_at(task_addr + TASK_OFF_SPLOWER,
                           EXEC_CALL_SP_XVS - BRIDGE_NESTED_STACK_STRIDE);
        m68k_mem_wr32be_at(task_addr + TASK_OFF_SPUPPER, EXEC_CALL_SP_OTHER);
        m68k_mem_wr32be_at(task_addr + TASK_OFF_SPREG, current_sp);
    }

    cli_addr = m68k_mem_rd32be_at(task_addr + PROCESS_OFF_CLI) << 2;
    if (!ptr_in_ram_range(cli_addr, CLI_SIZE)) {
        cli_addr = (uint32_t)svc_allocmem(CLI_SIZE, 0x10001u);
        if (!ptr_in_ram_range(cli_addr, CLI_SIZE))
            return 0;
        memset(&g_ram[cli_addr], 0, CLI_SIZE);
    }

    name_len = strlen(g_exe_command_name);
    name_len_capped = name_len > 255u ? 255u : (uint32_t)name_len;
    cmd_bstr_addr = m68k_mem_rd32be_at(cli_addr + CLI_OFF_COMMANDNAME) << 2;
    if (!ptr_in_ram_range(cmd_bstr_addr, name_len_capped + 2u)) {
        cmd_bstr_addr =
            (uint32_t)svc_allocmem(name_len_capped + 2u, 0x10001u);
        if (!ptr_in_ram_range(cmd_bstr_addr, name_len_capped + 2u))
            return 0;
    }
    g_ram[cmd_bstr_addr] = (uint8_t)name_len_capped;
    if (name_len_capped > 0u) {
        memcpy(&g_ram[cmd_bstr_addr + 1u], g_exe_command_name, name_len_capped);
    }
    g_ram[cmd_bstr_addr + 1u + name_len_capped] = 0;

    stdin_bptr = dos_get_stdin_bptr_68k();
    stdout_bptr = dos_get_stdout_bptr_68k();

    m68k_mem_wr32be_at(task_addr + PROCESS_OFF_SEGLIST, g_xvs_seglist_bptr);
    m68k_mem_wr32be_at(task_addr + PROCESS_OFF_TASKNUM, 1u);
    m68k_mem_wr32be_at(task_addr + PROCESS_OFF_CURRENTDIR,
                       dos_get_current_dir_bptr_68k());
    m68k_mem_wr32be_at(task_addr + PROCESS_OFF_CIS, stdin_bptr);
    m68k_mem_wr32be_at(task_addr + PROCESS_OFF_COS, stdout_bptr);
    m68k_mem_wr32be_at(task_addr + PROCESS_OFF_CLI, cli_addr >> 2);
    m68k_mem_wr32be_at(task_addr + PROCESS_OFF_ARGUMENTS, g_exe_cli_arg_ptr);

    m68k_mem_wr32be_at(cli_addr + CLI_OFF_SETNAME, cmd_bstr_addr >> 2);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_COMMANDNAME, cmd_bstr_addr >> 2);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_PROMPT, 0u);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_STANDARDINPUT, stdin_bptr);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_CURRENTINPUT, stdin_bptr);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_COMMANDFILE, cmd_bstr_addr >> 2);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_INTERACTIVE, 1u);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_BACKGROUND, 0u);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_CURRENTOUTPUT, stdout_bptr);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_DEFAULTSTACK, g_exe_stack_size / 4u);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_STANDARDOUTPUT, stdout_bptr);
    m68k_mem_wr32be_at(cli_addr + CLI_OFF_MODULE, g_xvs_seglist_bptr);

    m68k_mem_wr32be_at(EXEC_FAKE_BASE + EXECBASE_OFF_THIS_TASK, task_addr);
    return 1;
}

static int rawdofmt_read_cstr(uint32_t ptr, char* out, size_t out_size) {
    if (!out || out_size == 0)
        return 0;
    out[0] = 0;
    if (ptr == 0 || ptr >= RAM_SIZE)
        return 0;
    read_68k_cstr_safe(ptr, out, out_size);
    return out[0] ? 1 : 0;
}

static uint32_t exec_open_tagged_library(uint32_t tag) {
    static const char* const k_tagged_names[] = {
      "graphics.library", "layers.library", "intuition.library",
      "dos.library", "icon.library", "expansion.library",
      "utility.library", "keymap.library", "gadtools.library",
      "workbench.library"};
    static uint32_t k_name_ptrs[10] = {0};
    const char*     name;
    uint32_t        slot;
    uint32_t        ptr;
    uint32_t        len;

    if (tag < 1u || tag > 10u) {
        print_trace("[EXECVEC] TaggedOpenLibrary(tag=%u) -> 0 (unknown tag)\n",
                    (unsigned)tag);
        return 0;
    }

    slot = tag - 1u;
    name = k_tagged_names[slot];
    ptr = k_name_ptrs[slot];
    if (ptr == 0) {
        len = (uint32_t)strlen(name) + 1u;
        ptr = (uint32_t)svc_allocmem(len, 0x10001u);
        if (ptr == 0 || !ptr_in_ram_range(ptr, len)) {
            print_trace(
                "[EXECVEC] TaggedOpenLibrary(tag=%u name='%s') alloc failed\n",
                (unsigned)tag, name);
            return 0;
        }
        if (!write_68k_cstr_limited(ptr, len, name)) {
            print_trace(
                "[EXECVEC] TaggedOpenLibrary(tag=%u name='%s') write failed\n",
                (unsigned)tag, name);
            return 0;
        }
        k_name_ptrs[slot] = ptr;
    }

    print_trace("[EXECVEC] TaggedOpenLibrary(tag=%u name='%s')\n", (unsigned)tag,
                name);
    return (uint32_t)svc_openlibrary(ptr, 0u);
}

typedef struct
{
    uint32_t dst;
    uint32_t written;
} rawdofmt_output_t;

static void rawdofmt_write_char(rawdofmt_output_t* output, char c) {
    if (!output || output->dst >= RAM_SIZE ||
        output->written >= RAM_SIZE - output->dst - 1u)
        return;

    g_ram[output->dst + output->written] = (uint8_t)c;
    output->written++;
}

static void rawdofmt_write_text(rawdofmt_output_t* output, const char* text) {
    size_t i;
    if (!text)
        return;
    for (i = 0; text[i]; i++) {
        rawdofmt_write_char(output, text[i]);
    }
}

static void rawdofmt_write_padded_text(rawdofmt_output_t* output,
                                       const char* text, size_t text_len,
                                       int width, int left_justify,
                                       int zero_pad) {
    int  padding = width - (int)text_len;
    char pad = zero_pad ? '0' : ' ';
    int  i;

    if (!text)
        return;
    if (!left_justify) {
        for (i = 0; i < padding; i++)
            rawdofmt_write_char(output, pad);
    }
    for (i = 0; i < (int)text_len; i++)
        rawdofmt_write_char(output, text[i]);
    if (left_justify) {
        for (i = 0; i < padding; i++)
            rawdofmt_write_char(output, ' ');
    }
}

static void rawdofmt_value_to_text(uint32_t value, int base, int signed_mode,
                                   char* out, size_t out_size) {
    if (!out || out_size == 0)
        return;
    if (signed_mode) {
        snprintf(out, out_size, "%ld", (long)(int32_t)value);
        return;
    }
    if (base == 16) {
        snprintf(out, out_size, "%lX", (unsigned long)value);
    } else {
        snprintf(out, out_size, "%lu", (unsigned long)value);
    }
}

static void rawdofmt_fourcc(uint32_t value, char out[8]) {
    uint32_t i;
    uint32_t n = 0;
    if (!out)
        return;
    for (i = 0; i < 4; i++) {
        uint8_t c = (uint8_t)((value >> (24u - (i * 8u))) & 0xFFu);
        if (c == 0)
            break;
        if (c < 32u || c > 126u)
            break;
        out[n++] = (char)c;
    }
    out[n] = 0;
}

static uint32_t exec_emulate_rawdofmt(const trap_regs_t* regs) {
    char              fmt[BRIDGE_FORMAT_BUFFER_SIZE];
    uint32_t          data_ptr;
    uint32_t          i = 0;
    uint32_t          arg_index = 0;
    rawdofmt_output_t output;

    if (!regs)
        return 0;
    if (regs->a0 == 0 || regs->a0 >= RAM_SIZE)
        return regs->d0;

    read_68k_cstr_safe(regs->a0, fmt, sizeof(fmt));
    if (strncmp(fmt, "compressors/xpk", 15) != 0 &&
        g_exe_command_name[0] == 0)
        return regs->d0;
    data_ptr = regs->a1;
    output.dst = regs->a3;
    output.written = 0;
    if (output.dst >= RAM_SIZE)
        return regs->d0;

    while (fmt[i] != 0) {
        if (fmt[i] != '%') {
            rawdofmt_write_char(&output, fmt[i]);
            i++;
            continue;
        }

        i++;
        if (fmt[i] == '%') {
            rawdofmt_write_char(&output, '%');
            i++;
            continue;
        }

        {
            int  left_justify = 0;
            int  zero_pad = 0;
            int  width = 0;
            int  precision = -1;
            int  pvalue = 0;
            char spec;

            while (fmt[i] == '-' || fmt[i] == '+' || fmt[i] == ' ' ||
                   fmt[i] == '#' || fmt[i] == '0') {
                if (fmt[i] == '-')
                    left_justify = 1;
                if (fmt[i] == '0')
                    zero_pad = 1;
                i++;
            }
            while (fmt[i] >= '0' && fmt[i] <= '9') {
                width = (width * 10) + (fmt[i] - '0');
                i++;
            }
            if (fmt[i] == '.') {
                i++;
                while (fmt[i] >= '0' && fmt[i] <= '9') {
                    pvalue = (pvalue * 10) + (fmt[i] - '0');
                    i++;
                }
                precision = pvalue;
            }
            while (fmt[i] == 'l' || fmt[i] == 'h')
                i++;

            spec = fmt[i];
            if (spec == 0)
                break;

            {
                uint32_t arg = 0;
                char     tmp[64];

                if (data_ptr && (data_ptr + (arg_index * 4u) + 3u) < RAM_SIZE) {
                    arg = m68k_mem_rd32be_at(data_ptr + (arg_index * 4u));
                }

                if (spec == 's') {
                    char        s_buf[BRIDGE_FORMAT_BUFFER_SIZE];
                    char        fourcc[8];
                    char        reg_fourcc[8];
                    size_t      slen = 0;
                    const char* src;

                    if (!rawdofmt_read_cstr(arg, s_buf, sizeof(s_buf))) {
                        rawdofmt_fourcc(arg, fourcc);
                        if (fourcc[0] == 0 && arg_index == 0) {
                            rawdofmt_fourcc(regs->d0, reg_fourcc);
                            src = reg_fourcc[0] ? reg_fourcc : fourcc;
                        } else {
                            src = fourcc;
                        }
                    } else {
                        src = s_buf;
                    }
                    while (src[slen])
                        slen++;
                    if (precision >= 0 && (size_t)precision < slen)
                        slen = (size_t)precision;
                    rawdofmt_write_padded_text(&output, src, slen, width,
                                               left_justify, 0);
                    arg_index++;
                } else if (spec == 'd' || spec == 'i') {
                    rawdofmt_value_to_text(arg, 10, 1, tmp, sizeof(tmp));
                    rawdofmt_write_padded_text(&output, tmp, strlen(tmp), width,
                                               left_justify, zero_pad);
                    arg_index++;
                } else if (spec == 'u') {
                    rawdofmt_value_to_text(arg, 10, 0, tmp, sizeof(tmp));
                    rawdofmt_write_padded_text(&output, tmp, strlen(tmp), width,
                                               left_justify, zero_pad);
                    arg_index++;
                } else if (spec == 'x' || spec == 'X') {
                    rawdofmt_value_to_text(arg, 16, 0, tmp, sizeof(tmp));
                    rawdofmt_write_padded_text(&output, tmp, strlen(tmp), width,
                                               left_justify, zero_pad);
                    arg_index++;
                } else if (spec == 'c') {
                    rawdofmt_write_char(&output, (char)(arg & 0xFFu));
                    arg_index++;
                } else {
                    rawdofmt_write_char(&output, '%');
                    rawdofmt_write_char(&output, spec);
                }
                i++;
            }
        }
    }

    if (output.dst + output.written < RAM_SIZE)
        g_ram[output.dst + output.written] = 0;

    return regs->d0;
}

static void exec_list_add_head(uint32_t list, uint32_t node) {
    uint32_t head;
    if (!list || !node)
        return;
    if ((list + 11) >= RAM_SIZE || (node + 7) >= RAM_SIZE)
        return;

    head = m68k_mem_rd32be_at(list + 0);
    if (head == 0)
        head = list + 4;

    m68k_mem_wr32be_at(node + 4, list);
    m68k_mem_wr32be_at(node + 0, head);
    if ((head + 7) < RAM_SIZE) {
        m68k_mem_wr32be_at(head + 4, node);
    }
    m68k_mem_wr32be_at(list + 0, node);

    if (m68k_mem_rd32be_at(list + 8) == list) {
        m68k_mem_wr32be_at(list + 8, node);
    }
}

static void exec_list_add_tail(uint32_t list, uint32_t node) {
    uint32_t tail_pred;
    if (!list || !node)
        return;
    if ((list + 11) >= RAM_SIZE || (node + 7) >= RAM_SIZE)
        return;

    tail_pred = m68k_mem_rd32be_at(list + 8);
    if (tail_pred == 0)
        tail_pred = list;

    m68k_mem_wr32be_at(node + 0, list + 4);
    m68k_mem_wr32be_at(node + 4, tail_pred);
    if ((tail_pred + 3) < RAM_SIZE) {
        m68k_mem_wr32be_at(tail_pred + 0, node);
    }
    m68k_mem_wr32be_at(list + 8, node);
}

static void exec_list_remove(uint32_t node) {
    uint32_t succ;
    uint32_t pred;
    if (!node || (node + 7) >= RAM_SIZE)
        return;

    succ = m68k_mem_rd32be_at(node + 0);
    pred = m68k_mem_rd32be_at(node + 4);

    if (pred && (pred + 3) < RAM_SIZE) {
        m68k_mem_wr32be_at(pred + 0, succ);
    }
    if (succ && (succ + 7) < RAM_SIZE) {
        m68k_mem_wr32be_at(succ + 4, pred);
    }

    m68k_mem_wr32be_at(node + 0, 0);
    m68k_mem_wr32be_at(node + 4, 0);
}

typedef struct exec_semaphore_entry_s
{
    uint32_t sem_addr;
    char     name[96];
} exec_semaphore_entry_t;

static exec_semaphore_entry_t g_exec_semaphores[16];

static uint32_t g_exec_startup_msg_addr = 0;
static uint32_t g_exec_startup_pkt_addr = 0;
static uint8_t  g_exec_startup_msg_delivered = 0;

static void exec_prepare_startup_message(void) {
    enum
    {
        MSG_SIZE = 20u,
        PKT_SIZE = 48u,
        SP_SIZE = MSG_SIZE + PKT_SIZE,
        MSG_OFF_LN_NAME = 10u,
        MSG_OFF_REPLYPORT = 14u,
        MSG_OFF_LENGTH = 18u,
        PKT_OFF_TYPE = 8u,
        PKT_OFF_ARG1 = 20u,
        PKT_OFF_ARG2 = 24u,
        PKT_OFF_ARG3 = 28u
    };

    if (g_exec_startup_msg_addr != 0 && g_exec_startup_pkt_addr != 0) {
        return;
    }

    g_exec_startup_msg_addr = (uint32_t)svc_allocmem(SP_SIZE, 0x10001u);
    if (g_exec_startup_msg_addr == 0 ||
        !ptr_in_ram_range(g_exec_startup_msg_addr, SP_SIZE)) {
        g_exec_startup_msg_addr = 0;
        g_exec_startup_pkt_addr = 0;
        return;
    }

    g_exec_startup_pkt_addr = g_exec_startup_msg_addr + MSG_SIZE;
    g_exec_startup_msg_delivered = 0;

    memset(&g_ram[g_exec_startup_msg_addr], 0, SP_SIZE);

    m68k_mem_wr32be_at(g_exec_startup_msg_addr + MSG_OFF_LN_NAME,
                       g_exec_startup_pkt_addr);
    m68k_mem_wr32be_at(g_exec_startup_msg_addr + MSG_OFF_REPLYPORT, 0);
    m68k_mem_wr16be_at(g_exec_startup_msg_addr + MSG_OFF_LENGTH,
                       (uint16_t)SP_SIZE);

    m68k_mem_wr32be_at(g_exec_startup_pkt_addr + 0u, g_exec_startup_msg_addr);
    m68k_mem_wr32be_at(g_exec_startup_pkt_addr + 4u, 0);
    m68k_mem_wr32be_at(g_exec_startup_pkt_addr + PKT_OFF_TYPE, 1);
    m68k_mem_wr32be_at(g_exec_startup_pkt_addr + 12u, 0);
    m68k_mem_wr32be_at(g_exec_startup_pkt_addr + 16u, 0);
    m68k_mem_wr32be_at(g_exec_startup_pkt_addr + PKT_OFF_ARG1, g_exe_cli_arg_ptr);
    m68k_mem_wr32be_at(g_exec_startup_pkt_addr + PKT_OFF_ARG2, g_exe_cli_arg_len);
    m68k_mem_wr32be_at(g_exec_startup_pkt_addr + PKT_OFF_ARG3, g_exe_cli_arg_ptr);
}

void exec_prepare_exe_startup_packet(void) { exec_prepare_startup_message(); }

uint32_t exec_get_exe_startup_packet_addr(void) {
    exec_prepare_startup_message();
    return g_exec_startup_pkt_addr;
}

uint32_t exec_get_exe_startup_packet_bptr(void) {
    exec_prepare_startup_message();
    return g_exec_startup_pkt_addr ? (g_exec_startup_pkt_addr >> 2) : 0;
}
static uint32_t g_exec_xpkprefs_sem = 0;
static int      exec_register_semaphore(uint32_t sem_addr);

static uint32_t exec_ensure_xpkprefs_semaphore(void) {
    uint32_t    sem_addr;
    uint32_t    name_addr;
    const char* name = "XpkMasterPrefs";
    uint32_t    i = 0;

    if (g_exec_xpkprefs_sem) {
        return g_exec_xpkprefs_sem;
    }

    sem_addr = (uint32_t)svc_allocmem(256u, 0x10001u);
    name_addr = (uint32_t)svc_allocmem(64u, 0x10001u);
    if (!sem_addr || !name_addr || (sem_addr + 31u) >= RAM_SIZE ||
        (name_addr + 31u) >= RAM_SIZE) {
        return 0;
    }

    while (name[i] && (name_addr + i) < RAM_SIZE) {
        g_ram[name_addr + i] = (uint8_t)name[i];
        i++;
    }
    if ((name_addr + i) < RAM_SIZE) {
        g_ram[name_addr + i] = 0;
    }

    m68k_mem_wr32be_at(sem_addr + 10u, name_addr);
    exec_register_semaphore(sem_addr);
    g_exec_xpkprefs_sem = sem_addr;
    return sem_addr;
}

static int exec_register_semaphore(uint32_t sem_addr) {
    uint32_t name_ptr;
    char     name[96];
    int      i;
    if (sem_addr == 0 || (sem_addr + 13u) >= RAM_SIZE)
        return 0;

    name_ptr = m68k_mem_rd32be_at(sem_addr + 10u);
    read_68k_cstr_safe(name_ptr, name, sizeof(name));

    for (i = 0;
         i < (int)(sizeof(g_exec_semaphores) / sizeof(g_exec_semaphores[0]));
         i++) {
        if (g_exec_semaphores[i].sem_addr == sem_addr) {
            strncpy(g_exec_semaphores[i].name, name,
                    sizeof(g_exec_semaphores[i].name) - 1u);
            g_exec_semaphores[i].name[sizeof(g_exec_semaphores[i].name) - 1u] = 0;
            return 1;
        }
    }

    for (i = 0;
         i < (int)(sizeof(g_exec_semaphores) / sizeof(g_exec_semaphores[0]));
         i++) {
        if (g_exec_semaphores[i].sem_addr == 0) {
            g_exec_semaphores[i].sem_addr = sem_addr;
            strncpy(g_exec_semaphores[i].name, name,
                    sizeof(g_exec_semaphores[i].name) - 1u);
            g_exec_semaphores[i].name[sizeof(g_exec_semaphores[i].name) - 1u] = 0;
            return 1;
        }
    }
    return 0;
}

static uint32_t exec_find_semaphore_by_name(uint32_t name_ptr) {
    char name[96];
    int  i;
    if (name_ptr == 0)
        return 0;
    read_68k_cstr_safe(name_ptr, name, sizeof(name));
    if (name[0] == 0)
        return 0;

    if (strstr(name, "XpkMasterPrefs") != 0) {
        uint32_t sem = exec_ensure_xpkprefs_semaphore();
        if (sem)
            return sem;
    }

    for (i = 0;
         i < (int)(sizeof(g_exec_semaphores) / sizeof(g_exec_semaphores[0]));
         i++) {
        if (g_exec_semaphores[i].sem_addr &&
            strcmp(g_exec_semaphores[i].name, name) == 0) {
            return g_exec_semaphores[i].sem_addr;
        }
    }
    return 0;
}

static void exec_unregister_semaphore(uint32_t sem_addr) {
    int i;
    for (i = 0;
         i < (int)(sizeof(g_exec_semaphores) / sizeof(g_exec_semaphores[0]));
         i++) {
        if (g_exec_semaphores[i].sem_addr == sem_addr) {
            g_exec_semaphores[i].sem_addr = 0;
            g_exec_semaphores[i].name[0] = 0;
            return;
        }
    }
}

static void exec_copy_mem_common(const trap_regs_t* regs, const char* op_name) {
    uint32_t src;
    uint32_t dst;
    uint32_t len;
    if (!regs)
        return;

    src = regs->a0;
    dst = regs->a1;
    len = regs->d0;
    /* src/dst/len are guest registers: "src + len <= RAM_SIZE" wraps for a large
       len and would let memmove run past g_ram. ptr_in_ram_range does the
       subtraction the safe way round. */
    if (len && ptr_in_ram_range(src, len) && ptr_in_ram_range(dst, len)) {
        memmove(&g_ram[dst], &g_ram[src], len);
    } else if (len) {
        print_trace(
            "[EXECVEC][WARN] %s out of range src=0x%08X dst=0x%08X len=%u\n",
            op_name, src, dst, len);
    }
}

static void exec_copy_mem_quick_common(const trap_regs_t* regs) {
    uint32_t src;
    uint32_t dst;
    uint32_t len;
    if (!regs)
        return;

    src = regs->a0;
    dst = regs->a1;
    len = regs->d0;
    if (len && ptr_in_ram_range(src, len) && ptr_in_ram_range(dst, len)) {
        memmove(&g_ram[dst], &g_ram[src], len);
    } else if (len) {
        print_trace(
            "[EXECVEC][WARN] CopyMemQuick out of range src=0x%08X "
            "dst=0x%08X len=%u\n",
            src, dst, len);
    }
}

typedef struct
{
    uint32_t thunk_addr;
    uint32_t library_base;
    int32_t  lvo;
} exec_setfunction_thunk_t;

enum
{
    EXEC_SETFUNCTION_MAX_THUNKS = 128
};

static exec_setfunction_thunk_t
                g_exec_setfunction_thunks[EXEC_SETFUNCTION_MAX_THUNKS];
static uint32_t g_exec_setfunction_thunk_count = 0;

void exec_reset_setfunction_state(void) {
    memset(g_exec_setfunction_thunks, 0, sizeof(g_exec_setfunction_thunks));
    g_exec_setfunction_thunk_count = 0;
}

static int exec_get_vector_target(uint32_t vector_pc, uint32_t* out_target) {
    uint8_t op0;
    uint8_t op1;

    if (!out_target || !ptr_in_ram_range(vector_pc, 6u))
        return 0;

    op0 = g_ram[vector_pc + 0u];
    op1 = g_ram[vector_pc + 1u];
    if (op0 == 0x4Eu && op1 == 0xF9u) {
        uint32_t target = m68k_mem_rd32be_at(vector_pc + 2u);
        if (target < RAM_SIZE && (target & 1u) == 0u) {
            *out_target = target;
            return 1;
        }
        return 0;
    }

    if (op0 == 0x4Eu && op1 == 0xFAu) {
        int16_t displacement = (int16_t)m68k_mem_rd16be_at(vector_pc + 2u);
        int32_t target = (int32_t)vector_pc + 2 + (int32_t)displacement;
        if (target >= 0 && (uint32_t)target < RAM_SIZE &&
            (((uint32_t)target & 1u) == 0u)) {
            *out_target = (uint32_t)target;
            return 1;
        }
    }

    return 0;
}

static uint32_t exec_get_or_create_original_thunk(uint32_t library_base,
                                                  int32_t  lvo) {
    uint32_t i;
    uint32_t thunk_addr;

    for (i = 0; i < g_exec_setfunction_thunk_count; i++) {
        if (g_exec_setfunction_thunks[i].library_base == library_base &&
            g_exec_setfunction_thunks[i].lvo == lvo) {
            return g_exec_setfunction_thunks[i].thunk_addr;
        }
    }

    if (g_exec_setfunction_thunk_count >= EXEC_SETFUNCTION_MAX_THUNKS)
        return 0;

    thunk_addr = EXEC_SETFUNCTION_THUNK_BASE +
                 (g_exec_setfunction_thunk_count * 8u);
    if (!ptr_in_ram_range(thunk_addr, 4u) ||
        thunk_addr + 8u > EXEC_SETFUNCTION_THUNK_BASE +
                              EXEC_SETFUNCTION_THUNK_SIZE) {
        return 0;
    }

    g_ram[thunk_addr + 0u] = 0x4Au;
    g_ram[thunk_addr + 1u] = 0xFCu;
    g_ram[thunk_addr + 2u] = 0x4Eu;
    g_ram[thunk_addr + 3u] = 0x75u;
    g_exec_setfunction_thunks[g_exec_setfunction_thunk_count].thunk_addr =
        thunk_addr;
    g_exec_setfunction_thunks[g_exec_setfunction_thunk_count].library_base =
        library_base;
    g_exec_setfunction_thunks[g_exec_setfunction_thunk_count].lvo = lvo;
    g_exec_setfunction_thunk_count++;
    return thunk_addr;
}

static int exec_dispatch_replaced_vector(int32_t lvo, uint32_t pc) {
    uint32_t vector_pc;
    uint32_t target;

    if (lvo > -6 || lvo < -4096 || (lvo % 6) != 0)
        return 0;
    vector_pc = EXEC_FAKE_BASE - (uint32_t)(-lvo);
    if (pc != vector_pc || !exec_get_vector_target(vector_pc, &target) ||
        target == vector_pc) {
        return 0;
    }

    print_trace("[EXECVEC] replaced vector lvo=%d target=0x%08X\n", lvo,
                target);
    m68k_set_reg(M68K_REG_PC, target);
    return 1;
}

int trap_try_handle_exec_setfunction_thunk(uint32_t pc) {
    uint32_t i;

    for (i = 0; i < g_exec_setfunction_thunk_count; i++) {
        if (g_exec_setfunction_thunks[i].thunk_addr == pc) {
            trap_regs_t regs;
            trap_read_regs(&regs);
            print_trace("[EXECVEC] original SetFunction thunk lvo=%d\n",
                        g_exec_setfunction_thunks[i].lvo);
            return trap_handle_exec_vector(g_exec_setfunction_thunks[i].lvo, pc,
                                           &regs);
        }
    }
    return 0;
}

int trap_handle_exec_vector(int32_t lvo, uint32_t pc, const trap_regs_t* regs) {
    if (!regs)
        return 0;
    if (exec_dispatch_replaced_vector(lvo, pc))
        return 1;

    switch (lvo) {
        case -1:    /* private LVO */
        case -4096: /* private LVO */
            trap_log_private_lvo_trace(lvo, pc, regs);
            print_trace("[EXECVEC] private LVO %d passthrough D0=0x%08X\n", lvo,
                        regs->d0);
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -132: /* Forbid */
        case -138: /* Permit */
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -732: /* StackSwap */
        {
            uint32_t swap_addr = regs->a0;
            uint32_t task_addr =
                m68k_mem_rd32be_at(EXEC_FAKE_BASE + EXECBASE_OFF_THIS_TASK);
            uint32_t new_lower;
            uint32_t new_upper;
            uint32_t new_sp;
            uint32_t old_sp;
            uint32_t return_pc;

            if (!ptr_in_ram_range(swap_addr, STACKSWAP_SIZE) ||
                !ptr_in_ram_range(task_addr, PROCESS_SIZE) ||
                !ptr_in_ram_range(regs->a7, 4u)) {
                print_trace(
                    "[EXECVEC][WARN] StackSwap invalid state struct=0x%08X "
                    "task=0x%08X sp=0x%08X\n",
                    swap_addr, task_addr, regs->a7);
                trap_emulate_vector_return(pc, regs->d0);
                return 1;
            }

            new_lower = m68k_mem_rd32be_at(swap_addr + STACKSWAP_OFF_LOWER);
            new_upper = m68k_mem_rd32be_at(swap_addr + STACKSWAP_OFF_UPPER);
            new_sp = m68k_mem_rd32be_at(swap_addr + STACKSWAP_OFF_POINTER);
            old_sp = regs->a7 + 4u;
            return_pc = m68k_mem_rd32be_at(regs->a7);
            if (new_lower >= new_upper || new_sp < new_lower || new_sp > new_upper ||
                !ptr_in_ram_range(new_sp - 4u, 4u)) {
                print_trace(
                    "[EXECVEC][WARN] StackSwap invalid new stack lower=0x%08X "
                    "upper=0x%08X sp=0x%08X\n",
                    new_lower, new_upper, new_sp);
                trap_emulate_vector_return(pc, regs->d0);
                return 1;
            }

            m68k_mem_wr32be_at(swap_addr + STACKSWAP_OFF_LOWER,
                               m68k_mem_rd32be_at(task_addr + TASK_OFF_SPLOWER));
            m68k_mem_wr32be_at(swap_addr + STACKSWAP_OFF_UPPER,
                               m68k_mem_rd32be_at(task_addr + TASK_OFF_SPUPPER));
            m68k_mem_wr32be_at(swap_addr + STACKSWAP_OFF_POINTER, old_sp);
            m68k_mem_wr32be_at(task_addr + TASK_OFF_SPLOWER, new_lower);
            m68k_mem_wr32be_at(task_addr + TASK_OFF_SPUPPER, new_upper);
            m68k_mem_wr32be_at(task_addr + TASK_OFF_SPREG, new_sp);
            m68k_mem_wr32be_at(new_sp - 4u, return_pc);
            m68k_set_reg(M68K_REG_A7, new_sp - 4u);
            print_trace("[EXECVEC] StackSwap oldSP=0x%08X newSP=0x%08X\n", old_sp,
                        new_sp);
            trap_emulate_vector_return(pc, regs->d0);
            return 1;
        }

        case -78: /* InitStruct */
        {
            uint32_t memory = regs->a1 ? regs->a1 : regs->a0;
            uint32_t size = regs->d0;
            print_trace("[EXECVEC] InitStruct(mem=0x%08X size=%u)\n", memory, size);
            if (size && ptr_in_ram_range(memory, size)) {
                memset(&g_ram[memory], 0, size);
            }
            trap_emulate_vector_return(pc, memory);
            return 1;
        }

        case -84: /* MakeLibrary */
        {
            uint32_t data_size = regs->d0;
            uint32_t alloc;
            uint32_t lib_base;
            if (data_size < 64)
                data_size = 256;
            alloc = (uint32_t)svc_allocmem(data_size + 256, 0x10001);
            lib_base = alloc ? (alloc + 256) : 0;
            print_trace("[EXECVEC] MakeLibrary(dataSize=%u) -> 0x%08X\n", data_size,
                        lib_base);
            if (lib_base && (lib_base + 4) < RAM_SIZE) {
                m68k_mem_wr32be_at(lib_base, EXEC_FAKE_BASE);
            }
            trap_emulate_vector_return(pc, lib_base);
            return 1;
        }

        case -102: /* InitResident */
        {
            uint32_t resident = regs->a1 ? regs->a1 : regs->a0;
            uint32_t seglist = regs->d1 ? regs->d1 : regs->d0;
            print_trace("[EXECVEC] InitResident(res=0x%08X seg=0x%08X)\n", resident,
                        seglist);
            if (resident == g_xvs_resident_addr) {
                trap_emulate_vector_return(pc, g_xvs_base);
            } else {
                trap_emulate_vector_return(pc, 0);
            }
            return 1;
        }

        case -96: /* FindResident */
        {
            char     name[128];
            uint32_t name_ptr = regs->a1 ? regs->a1 : regs->a0;
            read_68k_cstr_safe(name_ptr, name, sizeof(name));
            print_trace("[EXECVEC] FindResident('%s')\n", name);
            if (strcmp(name, "xvs.library") == 0) {
                trap_emulate_vector_return(pc, g_xvs_resident_addr);
            } else {
                /* No resident modules are emulated (incl. MorphOS): always 0. */
                trap_emulate_vector_return(pc, 0);
            }
            return 1;
        }

        case -552: /* OpenLibrary */
            trap_emulate_vector_return(pc,
                                       (uint32_t)svc_openlibrary(regs->a1, regs->d0));
            return 1;

        case -408: /* OldOpenLibrary */
            trap_emulate_vector_return(pc, (uint32_t)svc_openlibrary(regs->a1, 0));
            return 1;

        case -810: /* execPrivate13 / TaggedOpenLibrary */
            trap_emulate_vector_return(pc, exec_open_tagged_library(regs->d0));
            return 1;

        case -816: /* execPrivate14 (unknown) */
            print_trace("[EXECVEC] execPrivate14(tag=0x%08X) -> passthrough D0\n",
                        regs->d0);
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -498: /* OpenResource */
        {
            char     name[128];
            uint32_t name_ptr = regs->a1 ? regs->a1 : regs->a0;
            read_68k_cstr_safe(name_ptr, name, sizeof(name));
            print_trace("[EXECVEC] OpenResource('%s') -> 0 (stub)\n", name);
            trap_emulate_vector_return(pc, 0);
            return 1;
        }

        case -414: /* CloseLibrary */
        {
            uint32_t lib_base = regs->a1 ? regs->a1 : regs->a0;
            trap_emulate_vector_return(pc, (uint32_t)svc_closelibrary(lib_base));
            return 1;
        }

        case -396: /* AddLibrary */
        {
            uint32_t lib = regs->a1 ? regs->a1 : regs->a0;
            g_last_added_library_base = lib;
            print_trace("[EXECVEC] AddLibrary(lib=0x%08X)\n", lib);
            if (lib >= g_hunk_load_start && lib < g_hunk_load_end) {
                g_xvs_base = lib;
                print_trace("[EXECVEC] AddLibrary accepted xvs base=0x%08X\n",
                            g_xvs_base);
            }
            trap_emulate_vector_return(pc, 0);
            return 1;
        }

        case -420: /* SetFunction */
        {
            int32_t  offset = (int32_t)regs->a0;
            uint32_t library_base = regs->a1;
            uint32_t new_entry = regs->d0;
            uint32_t vector_pc;
            uint32_t old_entry;

            if (offset > -6 || offset < -4096 || (offset % 6) != 0 ||
                library_base < (uint32_t)(-offset)) {
                print_trace(
                    "[EXECVEC][WARN] SetFunction invalid library=0x%08X "
                    "offset=%d entry=0x%08X\n",
                    library_base, offset, new_entry);
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            vector_pc = library_base - (uint32_t)(-offset);
            if (!ptr_in_ram_range(vector_pc, 6u) || new_entry == 0u ||
                new_entry >= RAM_SIZE || (new_entry & 1u) != 0u) {
                print_trace(
                    "[EXECVEC][WARN] SetFunction out of range library=0x%08X "
                    "offset=%d entry=0x%08X\n",
                    library_base, offset, new_entry);
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            old_entry = vector_pc;
            if (!exec_get_vector_target(vector_pc, &old_entry) &&
                library_base == EXEC_FAKE_BASE) {
                old_entry = exec_get_or_create_original_thunk(library_base, offset);
                if (old_entry == 0u)
                    old_entry = vector_pc;
            }

            g_ram[vector_pc + 0u] = 0x4Eu;
            g_ram[vector_pc + 1u] = 0xF9u;
            m68k_mem_wr32be_at(vector_pc + 2u, new_entry);
            print_trace(
                "[EXECVEC] SetFunction(lib=0x%08X offset=%d) old=0x%08X "
                "new=0x%08X\n",
                library_base, offset, old_entry, new_entry);
            trap_emulate_vector_return(pc, old_entry);
            return 1;
        }

        case -198: /* AllocMem */
            trap_emulate_vector_return(pc, (uint32_t)svc_allocmem(regs->d0, regs->d1));
            return 1;

        case -210: /* FreeMem */
            trap_emulate_vector_return(pc, (uint32_t)svc_freemem(regs->a1));
            return 1;

        case -216: /* AvailMem */
            trap_emulate_vector_return(pc, exec_get_avail_mem(regs->d1));
            return 1;

        case -684: /* AllocVec */
            trap_emulate_vector_return(pc, (uint32_t)svc_allocmem(regs->d0, regs->d1));
            return 1;

        case -690: /* FreeVec */
        {
            uint32_t addr = regs->a1 ? regs->a1 : regs->a0;
            trap_emulate_vector_return(pc, (uint32_t)svc_freemem(addr));
            return 1;
        }

        case -696: /* CreatePrivatePool */
            trap_emulate_vector_return(
                pc, (uint32_t)svc_create_private_pool(regs->d0, regs->d1, regs->d2));
            return 1;

        case -702: /* DeletePrivatePool */
            trap_emulate_vector_return(pc, (uint32_t)svc_delete_private_pool(regs->a0));
            return 1;

        case -708: /* AllocPooled */
            trap_emulate_vector_return(pc,
                                       (uint32_t)svc_alloc_pooled(regs->a0, regs->d0));
            return 1;

        case -714: /* FreePooled */
            trap_emulate_vector_return(
                pc, (uint32_t)svc_free_pooled(regs->a0, regs->a1, regs->d0));
            return 1;

        case -240: /* AddHead */
            exec_list_add_head(regs->a0, regs->a1);
            trap_emulate_vector_return(pc, 0);
            return 1;

        case -246: /* AddTail */
            exec_list_add_tail(regs->a0, regs->a1);
            trap_emulate_vector_return(pc, 0);
            return 1;

        case -252: /* Remove */
        {
            uint32_t node = regs->a1 ? regs->a1 : regs->a0;
            exec_list_remove(node);
            trap_emulate_vector_return(pc, node);
            return 1;
        }

        case -276: /* FindName */
        {
            char     name[128];
            uint32_t name_ptr = regs->a1 ? regs->a1 : regs->a0;
            read_68k_cstr_safe(name_ptr, name, sizeof(name));
            if (strcmp(name, "dos.library") == 0) {
                trap_emulate_vector_return(pc, DOS_FAKE_BASE);
            } else if (strcmp(name, "utility.library") == 0) {
                trap_emulate_vector_return(pc, UTILITY_FAKE_BASE);
            } else if (strcmp(name, "exec.library") == 0) {
                trap_emulate_vector_return(pc, EXEC_FAKE_BASE);
            } else if (strcmp(name, "intuition.library") == 0) {
                trap_emulate_vector_return(pc, INTUITION_FAKE_BASE);
            } else if (strcmp(name, "xvs.library") == 0) {
                trap_emulate_vector_return(pc, g_xvs_base);
            } else {
                trap_emulate_vector_return(pc, regs->d0);
            }
            return 1;
        }

        case -294: /* FindTask */
        {
            if (regs->a1 == 0) {
                uint32_t task_addr;
                if (!exec_prepare_exe_process()) {
                    trap_emulate_vector_return(pc, 0);
                    return 1;
                }
                task_addr = m68k_mem_rd32be_at(EXEC_FAKE_BASE + EXECBASE_OFF_THIS_TASK);
                trap_emulate_vector_return(pc, task_addr);
            } else {
                trap_emulate_vector_return(pc, 0);
            }
            return 1;
        }

        case -300: /* SetTaskPri */
        {
            uint32_t task_addr = regs->a1;
            int8_t   old_priority = 0;

            if (ptr_in_ram_range(task_addr + TASK_OFF_PRI, 1u)) {
                old_priority = (int8_t)g_ram[task_addr + TASK_OFF_PRI];
                g_ram[task_addr + TASK_OFF_PRI] = (uint8_t)regs->d0;
            }
            trap_emulate_vector_return(pc, (uint32_t)(int32_t)old_priority);
            return 1;
        }

        case -306: /* SetSignal */
        {
            uint32_t task_addr =
                m68k_mem_rd32be_at(EXEC_FAKE_BASE + EXECBASE_OFF_THIS_TASK);
            uint32_t old_signals = 0;

            if (ptr_in_ram_range(task_addr + TASK_OFF_SIGRECVD, 4u)) {
                old_signals = m68k_mem_rd32be_at(task_addr + TASK_OFF_SIGRECVD);
                m68k_mem_wr32be_at(task_addr + TASK_OFF_SIGRECVD,
                                   (old_signals & ~regs->d1) | (regs->d0 & regs->d1));
            }
            trap_emulate_vector_return(pc, old_signals);
            return 1;
        }

        case -330: /* AllocSignal */
        {
            uint32_t task_addr =
                m68k_mem_rd32be_at(EXEC_FAKE_BASE + EXECBASE_OFF_THIS_TASK);
            uint32_t allocated_signals;
            uint32_t signal_mask;
            uint32_t signal_number = 0xFFFFFFFFu;
            unsigned candidate;

            if (!ptr_in_ram_range(task_addr + TASK_OFF_SIGALLOC, 4u)) {
                trap_emulate_vector_return(pc, 0xFFFFFFFFu);
                return 1;
            }

            allocated_signals =
                m68k_mem_rd32be_at(task_addr + TASK_OFF_SIGALLOC);
            if (regs->d0 == 0xFFFFFFFFu) {
                for (candidate = 0u; candidate < 32u; candidate++) {
                    signal_mask = 1u << candidate;
                    if ((allocated_signals & signal_mask) == 0u) {
                        signal_number = candidate;
                        break;
                    }
                }
            } else if (regs->d0 < 32u) {
                signal_mask = 1u << regs->d0;
                if ((allocated_signals & signal_mask) == 0u)
                    signal_number = regs->d0;
            }

            if (signal_number != 0xFFFFFFFFu) {
                allocated_signals |= 1u << signal_number;
                m68k_mem_wr32be_at(task_addr + TASK_OFF_SIGALLOC, allocated_signals);
            }
            trap_emulate_vector_return(pc, signal_number);
            return 1;
        }

        case -336: /* FreeSignal */
        {
            uint32_t task_addr =
                m68k_mem_rd32be_at(EXEC_FAKE_BASE + EXECBASE_OFF_THIS_TASK);

            if (regs->d0 < 32u &&
                ptr_in_ram_range(task_addr + TASK_OFF_SIGALLOC, 4u)) {
                uint32_t allocated_signals =
                    m68k_mem_rd32be_at(task_addr + TASK_OFF_SIGALLOC);
                m68k_mem_wr32be_at(task_addr + TASK_OFF_SIGALLOC,
                                   allocated_signals & ~(1u << regs->d0));
            }
            trap_emulate_vector_return(pc, regs->d0);
            return 1;
        }

        case -384: /* WaitPort */
            exec_prepare_startup_message();
            trap_emulate_vector_return(pc, regs->a0 ? regs->a0 : regs->d0);
            return 1;

        case -372: /* GetMsg */
            exec_prepare_startup_message();
            if (g_exec_startup_msg_addr != 0 && !g_exec_startup_msg_delivered) {
                g_exec_startup_msg_delivered = 1;
                trap_emulate_vector_return(pc, g_exec_startup_msg_addr);
            } else {
                trap_emulate_vector_return(pc, 0);
            }
            return 1;

        case -378: /* ReplyMsg */
            trap_emulate_vector_return(pc, 0);
            return 1;

        case -558: /* InitSemaphore */
        {
            uint32_t sem = regs->a1 ? regs->a1 : regs->a0;
            if (ptr_in_ram_range(sem, 32u)) {
                memset(&g_ram[sem], 0, 32u);
            }
            trap_emulate_vector_return(pc, regs->d0);
            return 1;
        }

        case -564: /* ObtainSemaphore */
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -570: /* ReleaseSemaphore */
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -576: /* AttemptSemaphore */
            trap_emulate_vector_return(pc, 1);
            return 1;

        case -582: /* ObtainSemaphoreList */
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -588: /* ReleaseSemaphoreList */
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -594: /* FindSemaphore */
        {
            uint32_t name_ptr = regs->a1 ? regs->a1 : regs->a0;
            uint32_t sem = exec_find_semaphore_by_name(name_ptr);
            trap_emulate_vector_return(pc, sem);
            return 1;
        }

        case -600: /* AddSemaphore */
        {
            uint32_t sem = regs->a1 ? regs->a1 : regs->a0;
            exec_register_semaphore(sem);
            trap_emulate_vector_return(pc, regs->d0);
            return 1;
        }

        case -606: /* RemSemaphore */
        {
            uint32_t sem = regs->a1 ? regs->a1 : regs->a0;
            exec_unregister_semaphore(sem);
            trap_emulate_vector_return(pc, regs->d0);
            return 1;
        }

        case -678: /* ObtainSemaphoreShared */
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -618: /* AddMemList */
            print_trace("[EXECVEC] AddMemList() -> no-op\n");
            trap_emulate_vector_return(pc, 0);
            return 1;

        case -624: /* CopyMem */
        {
            exec_copy_mem_common(regs, "CopyMem");
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

            case -522: /* RawDoFmt */
                trap_emulate_vector_return(pc, exec_emulate_rawdofmt(regs));
                return 1;
        }

        case -630: /* CopyMemQuick */
        {
            exec_copy_mem_quick_common(regs);
            trap_emulate_vector_return(pc, regs->d0);
            return 1;
        }

        case -642: /* CacheClearE */
            print_trace(
                "[EXECVEC] CacheClearE(addr=0x%08X len=%u flags=0x%08X) -> "
                "no-op (D0 preserved)\n",
                regs->a0, regs->d0, regs->d1);
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -636: /* CacheClearU */
            print_trace("[EXECVEC] CacheClearU() -> no-op\n");
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -444: /* OpenDevice */
        {
            char device_name[64];
            read_68k_cstr_safe(regs->a0, device_name, sizeof(device_name));
            if (_stricmp(device_name, "timer.device") == 0) {
                if (ptr_in_ram_range(regs->a1 + 20u, 4u)) {
                    m68k_mem_wr32be_at(regs->a1 + 20u, TIMER_FAKE_BASE);
                }
                print_trace(
                    "[EXECVEC] OpenDevice(name=0x%08X unit=%u io=0x%08X "
                    "flags=0x%08X) -> 0 (timer stub)\n",
                    regs->a0, (unsigned)regs->d0, regs->a1, regs->d1);
                trap_emulate_vector_return(pc, 0);
            } else {
                print_trace(
                    "[EXECVEC] OpenDevice('%s' name=0x%08X unit=%u "
                    "io=0x%08X flags=0x%08X) -> 1 (not implemented)\n",
                    device_name, regs->a0, (unsigned)regs->d0, regs->a1,
                    regs->d1);
                trap_emulate_vector_return(pc, 1);
            }
            return 1;
        }

        case -450: /* CloseDevice */
            print_trace("[EXECVEC] CloseDevice() -> 0 (device stub)\n");
            trap_emulate_vector_return(pc, 0);
            return 1;

        case -462: /* SendIO */
            print_trace("[EXECVEC] SendIO() -> no-op\n");
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        default:
            return 0;
    }
}
