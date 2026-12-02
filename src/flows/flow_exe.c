#include "host_platform.h"
#include "bridge_utils.h"
#include "flow_output_utils.h"
#include "flow_path_utils.h"
#include "shim_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXE_STARTUP_STACK_SIZE 4096u
#define EXE_STARTUP_STACK_MIN_SIZE 4u
#define EXE_STARTUP_STACK_MAX_SIZE BRIDGE_NESTED_STACK_STRIDE
#define EXE_OLD_DOS_GUARD 0xFF01DD05u
#define EXE_DOS_BASE_STARTUP EXEC_FAKE_BASE

int32_t svc_allocmem(uint32_t size, uint32_t flags);

uint32_t g_exe_cli_arg_ptr = 0;
uint32_t g_exe_cli_arg_len = 0;
uint32_t g_exe_stack_size = EXE_STARTUP_STACK_SIZE;
char     g_exe_command_name[64] = "";

static int parse_exe_stack_size(const char* text, uint32_t* out_size) {
    if (!flow_parse_u32_value(text, out_size, 0))
        return 0;
    return *out_size >= EXE_STARTUP_STACK_MIN_SIZE &&
           *out_size <= EXE_STARTUP_STACK_MAX_SIZE && (*out_size % 4u) == 0u;
}

static void print_usage(void) {
    flow_print_usage_banner(stderr);
    fprintf(stderr, "usage: ami-lib-gate exe\n\n");
    fprintf(stderr,
            "EXE flow: run an Amiga executable in the emulated environment.\n\n");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Run Amiga executable :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate exe ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<amiga_executable_path_in_amiga_dir>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, " [-- <arg1 arg2 ...>]\n\n");

    fprintf(stderr, "  executable arguments are passed after '--'\n");
    fprintf(stderr,
            "  --stack BYTES          set the guest CLI stack size (4..65536, "
            "default: 4096)\n");
    fprintf(stderr,
            "  guest exit code (D0) is printed, but ami_lib_gate exit code "
            "reports runner status\n\n");
    flow_print_common_usage_options(stderr);
    fprintf(stderr,
            "  exit codes: 0=runner success, 1=runner/runtime failure, "
            "2=invalid arguments\n");
}

static const char* exe_exit_code_text(int32_t code) {
    if (code == 0)
        return "OK";
    if (code == 5)
        return "WARN";
    if (code == 10)
        return "ERROR";
    if (code == 20)
        return "FAIL";
    return "CUSTOM";
}

static void extract_command_name(const char* input_path, char* out,
                                 size_t out_size) {
    const char* base;
    const char* colon;
    size_t      i = 0;

    if (!out || out_size == 0)
        return;
    out[0] = 0;
    if (!input_path || !input_path[0])
        return;

    base = flow_path_basename_ptr(input_path);
    if (!base || !base[0])
        base = input_path;

    colon = strchr(base, ':');
    if (colon && colon[1]) {
        base = colon + 1;
    }

    while (base[i] && base[i] != ':' && i + 1 < out_size) {
        out[i] = base[i];
        i++;
    }
    out[i] = 0;

    if (out[0] == 0) {
        snprintf(out, out_size, "command");
    }
}

int run_exe_flow(int argc, char** argv) {
    const char* exe_path = NULL;
    char        host_path[1024];
    char        host_dir[1024];
    char        cli_args[1024];
    uint32_t    loaded_base;
    uint32_t    seglist_bptr;
    uint32_t    seglist_addr;
    uint32_t    entry_addr;
    uint32_t    cli_arg_len = 0;
    uint32_t    cli_arg_ptr = 0;
    uint32_t    cli_arg_bstr = 0;
    uint32_t    startup_d0 = 0;
    uint32_t    startup_d1 = 0;
    uint32_t    startup_d2 = 0;
    uint32_t    startup_a0 = 0;
    uint32_t    startup_a1 = 0;
    uint32_t    startup_a2 = 0;
    uint32_t    startup_a5 = 0;
    uint32_t    startup_a6 = EXE_DOS_BASE_STARTUP;
    uint32_t    out_d0 = 0;
    uint32_t    out_a0 = 0;
    uint32_t    max_cycles = g_max_cycles_override;
    uint32_t    stack_size = EXE_STARTUP_STACK_SIZE;
    unsigned    max_steps = BRIDGE_MAX_STEPS_EXE_DEFAULT;
    int         color_enabled = flow_auto_detect_color_enabled();
    int         argi;
    int         cli_tail_mode = 0;
    int         output_initialized = 0;
    int         budget_exhausted = 0;
    int         timed_out = 0;

    cli_args[0] = 0;

    for (argi = 1; argi < argc; argi++) {
        const char* arg = argv[argi];
        if (cli_tail_mode) {
            size_t cur = strlen(cli_args);
            size_t rem = (cur < sizeof(cli_args)) ? (sizeof(cli_args) - cur) : 0;
            if (rem > 1u) {
                if (cur > 0) {
                    (void)snprintf(cli_args + cur, rem, " %s", arg);
                } else {
                    (void)snprintf(cli_args + cur, rem, "%s", arg);
                }
            }
            continue;
        }

        if (strcmp(arg, "--") == 0) {
            cli_tail_mode = 1;
            continue;
        }

        if (strcmp(arg, "--stack") == 0) {
            if ((argi + 1) >= argc) {
                fprintf(stderr, "[exe] missing --stack value\n");
                return 2;
            }
            if (!parse_exe_stack_size(argv[argi + 1], &stack_size)) {
                fprintf(stderr,
                        "[exe] invalid --stack value: %s (expected 4..65536 "
                        "bytes, multiple of 4)\n",
                        argv[argi + 1]);
                return 2;
            }
            argi += 1;
            continue;
        }

        {
            int runtime_option_rc =
                flow_try_handle_runtime_option(argc, argv, &argi, "exe");
            int common_option_rc;
            if (runtime_option_rc < 0) {
                return 2;
            }
            if (runtime_option_rc > 0) {
                continue;
            }
            common_option_rc = flow_try_handle_common_flow_option(
                argc, argv, &argi, "exe", &color_enabled, &max_cycles);
            if (common_option_rc < 0) {
                return 2;
            }
            if (common_option_rc > 0) {
                continue;
            }
            arg = argv[argi];
        }

        if (arg[0] == '-' && arg[1] == '-') {
            print_usage();
            return 2;
        }
        if (exe_path != NULL) {
            print_usage();
            return 2;
        }
        exe_path = arg;
    }

    if (!exe_path) {
        print_usage();
        return 2;
    }

    if (max_cycles == 0u && !g_no_max_cycles)
        max_cycles = BRIDGE_MAX_CYCLES_DEFAULT;

    extract_command_name(exe_path, g_exe_command_name,
                         sizeof(g_exe_command_name));
    g_exe_stack_size = stack_size;

    g_max_cycles_override = max_cycles;

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();
    output_initialized = 1;

    max_steps = bridge_steps_from_override_or_steps(
        g_max_cycles_override, max_steps, BRIDGE_CYCLES_PER_STEP_EXE);

    if (!m68k_embed_init()) {
        fprintf(stderr, "[exe] m68k init failed\n");
        if (output_initialized)
            flow_force_ansi_reset_now();
        return 1;
    }

    dos_set_cli_args(cli_args);
    cli_arg_ptr = dos_get_cli_args_ptr_68k(&cli_arg_len);
    g_exe_cli_arg_ptr = cli_arg_ptr;
    g_exe_cli_arg_len = cli_arg_len;
    if (cli_arg_ptr != 0 && cli_arg_len > 0) {
        uint32_t copy_len = cli_arg_len;
        if (copy_len > 0u && g_ram[cli_arg_ptr + copy_len - 1u] == '\n') {
            copy_len--;
        }
        if (copy_len > 255u)
            copy_len = 255u;
        cli_arg_bstr = (uint32_t)svc_allocmem(copy_len + 2u, 0x10001u);
        if (cli_arg_bstr != 0 && ptr_in_ram_range(cli_arg_bstr, copy_len + 2u)) {
            g_ram[cli_arg_bstr] = (uint8_t)copy_len;
            if (copy_len > 0u) {
                memcpy(&g_ram[cli_arg_bstr + 1u], &g_ram[cli_arg_ptr], copy_len);
            }
            g_ram[cli_arg_bstr + 1u + copy_len] = 0;
        } else {
            cli_arg_bstr = 0;
        }

        startup_d0 = copy_len + 1u;
        startup_d1 = 0;
        startup_d2 = stack_size;
        startup_a0 = cli_arg_ptr;
        startup_a1 = 0;
        startup_a2 = EXE_OLD_DOS_GUARD;
        startup_a5 = EXE_OLD_DOS_GUARD;
        startup_a6 = EXE_DOS_BASE_STARTUP;
    }

    if (ptr_in_ram_range(EXEC_CALL_SP_OTHER, 4u)) {
        m68k_mem_wr32be_at(EXEC_CALL_SP_OTHER, stack_size);
    }

    flow_resolve_exe_host_path(exe_path, host_path, sizeof(host_path));
    flow_path_dir_prefix(host_path, host_dir, sizeof(host_dir));
    if (!dos_set_current_dir_host_path(host_dir)) {
        fprintf(stderr, "[exe] failed to set current directory: %s\n", host_dir);
        if (output_initialized)
            flow_force_ansi_reset_now();
        return 1;
    }
    loaded_base = load_hunk_library_into_68k(host_path);
    seglist_bptr = g_xvs_seglist_bptr;
    if (loaded_base == 0 || seglist_bptr == 0) {
        fprintf(stderr, "[exe] load failed: %s (status=%s)\n", host_path,
                hunk_get_last_load_status_text());
        if (output_initialized)
            flow_force_ansi_reset_now();
        return 1;
    }

    seglist_addr = (seglist_bptr << 2);
    entry_addr = seglist_addr + 4u;
    if (!ptr_in_ram_range(entry_addr, 2)) {
        fprintf(stderr, "[exe] invalid entrypoint: 0x%08X\n", (unsigned)entry_addr);
        if (output_initialized)
            flow_force_ansi_reset_now();
        return 1;
    }

    if (!exec_prepare_exe_process()) {
        fprintf(stderr, "[exe] failed to prepare CLI process\n");
        if (output_initialized)
            flow_force_ansi_reset_now();
        return 1;
    }

    dos_finish_stdout_line();
    if (g_verbose_enabled) {
        printf("EXE run\n");
        printf("- input: %s\n", exe_path);
        printf("- cli_args: %s\n", cli_args[0] ? cli_args : "<none>");
        printf("- startup_d0: %u\n", (unsigned)startup_d0);
        printf("- startup_d1: 0x%08X\n", (unsigned)startup_d1);
        printf("- startup_d2: 0x%08X\n", (unsigned)startup_d2);
        printf("- startup_a0: 0x%08X\n", (unsigned)startup_a0);
        printf("- startup_a1: 0x%08X\n", (unsigned)startup_a1);
        printf("- startup_a2: 0x%08X\n", (unsigned)startup_a2);
        printf("- startup_a5: 0x%08X\n", (unsigned)startup_a5);
        printf("- startup_a6: 0x%08X\n", (unsigned)startup_a6);
        printf("- host_path: %s\n", host_path);
        printf("- load_base: 0x%08X\n", (unsigned)loaded_base);
        printf("- seglist_bptr: 0x%08X\n", (unsigned)seglist_bptr);
        printf("- entrypoint: 0x%08X\n", (unsigned)entry_addr);
    }

    if (!bridge_call_abs_with_regs_ex2(
            EXEC_TRAMPOLINE_ABS_CALL, EXEC_CALL_SP_OTHER, max_steps,
            BRIDGE_CYCLES_PER_STEP_EXE, entry_addr, startup_d0, startup_d1,
            startup_d2, startup_a0, startup_a1, startup_a2, startup_a5,
            startup_a6, &out_d0, &out_a0, BRIDGE_TIMEOUT_MS_EXE_DEFAULT,
            &budget_exhausted, &timed_out)) {
        dos_finish_stdout_line();
        if (g_unimplemented_lvo_hit) {
            /* The dispatcher already emitted the actionable error. */
        } else if (timed_out) {
            fprintf(stderr,
                    "[exe] execution timed out after %u seconds "
                    "(last_pc=0x%08X prev_pc=0x%08X)\n",
                    BRIDGE_TIMEOUT_MS_EXE_DEFAULT / 1000u,
                    (unsigned)g_last_exec_pc, (unsigned)g_prev_exec_pc);
        } else if (budget_exhausted) {
            unsigned long long cycle_budget =
                (unsigned long long)max_steps * BRIDGE_CYCLES_PER_STEP_EXE;
            fprintf(stderr,
                    "[exe] execution cycle budget exhausted after approximately "
                    "%llu cycles (last_pc=0x%08X prev_pc=0x%08X)\n",
                    cycle_budget, (unsigned)g_last_exec_pc,
                    (unsigned)g_prev_exec_pc);
            fprintf(stderr,
                    "[exe] retry with a larger limit, for example: "
                    "--max-cycles 1G\n");
        } else {
            fprintf(stderr,
                    "[exe] program did not return (last_pc=0x%08X "
                    "prev_pc=0x%08X)\n",
                    (unsigned)g_last_exec_pc, (unsigned)g_prev_exec_pc);
        }
        if (output_initialized)
            flow_force_ansi_reset_now();
        return 1;
    }

    dos_finish_stdout_line();

    if (g_verbose_enabled) {
        printf("- return_d0: 0x%08X\n", (unsigned)out_d0);
        printf("- return_a0: 0x%08X\n", (unsigned)out_a0);
        printf("- exit_code: %d (%s)\n", (int32_t)out_d0,
               exe_exit_code_text((int32_t)out_d0));
    } else {
        printf("%s : exit_code=%d (%s)\n", exe_path, (int32_t)out_d0,
               exe_exit_code_text((int32_t)out_d0));
    }

    if (output_initialized)
        flow_force_ansi_reset_now();
    return 0;
}
