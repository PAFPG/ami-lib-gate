#include "flow_output_utils.h"
#include "flow_library_summary.h"
#include "flow_path_utils.h"
#include "shim_api.h"

#include <stdio.h>
#include <string.h>
#include "host_platform.h"

static void print_usage(void) {
    flow_print_usage_banner(stderr);
    fprintf(stderr, "usage: ami-lib-gate idm\n\n");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "Idm flow: identify files via Idm.library.\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- List available file types :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "  ami-lib-gate idm list\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Scan input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "  ami-lib-gate idm scan ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  --recursive      scan wildcard and directory matches recursively\n");
    fprintf(stderr, "  --progress [sec] show periodic wildcard batch progress\n\n");
    fprintf(stderr, "  Idm.library requires 68020 or newer; the Idm flow uses 68020 by default.\n\n");
    flow_print_common_usage_options(stderr);
    flow_print_missing_libraries(stderr, "idm");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Exit codes :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  0=success, 1=runtime/identification error, 2=invalid arguments\n");
}

static int run_idm_list(void) {
    static idm_type_info_t types[IDM_MAX_TYPES];
    size_t                 type_count = 0;
    size_t                 index;
    uint16_t               version = 0;
    uint16_t               revision = 0;

    if (!idm_get_type_list(types, IDM_MAX_TYPES, &type_count)) {
        fprintf(stderr, "[idm] type list call failed\n");
        return 1;
    }
    (void)m68k_lib_get_version_from_base(g_idm_base, &version, &revision);

    printf("Idm.library %u.%u: %u file types\n", (unsigned)version,
           (unsigned)revision, (unsigned)type_count);
    flow_table_print_border_rule(
        "+------+----------------------------------------------------------------+");
    flow_table_print_border_pipe();
    printf(" %4s ", "ID");
    flow_table_print_border_pipe();
    printf(" %-64s ", "Description");
    flow_table_print_border_pipe();
    putchar('\n');
    flow_table_print_border_rule(
        "+------+----------------------------------------------------------------+");

    for (index = 0; index < type_count; index++) {
        flow_table_print_border_pipe();
        putchar(' ');
        fputs(flow_color_code(FLOW_CLR_GRAY), stdout);
        flow_print_table_cell_right_u(types[index].index, 4);
        fputs(flow_color_code(FLOW_CLR_RESET), stdout);
        putchar(' ');
        flow_table_print_border_pipe();
        putchar(' ');
        flow_print_table_cell_left_colored(types[index].description, 64,
                                           flow_table_name_color());
        putchar(' ');
        flow_table_print_border_pipe();
        putchar('\n');
    }

    flow_table_print_border_rule(
        "+------+----------------------------------------------------------------+");
    printf("Total: %u file types\n", (unsigned)type_count);
    return 0;
}

static void print_idm_result(const char*         input_path,
                             const idm_result_t* result) {
    if (!result)
        return;
    if (result->result_code == 0) {
        flow_print_named_result_line(
            input_path, 1, result->description[0] ? result->description : NULL,
            NULL, NULL, 0, NULL, NULL, NULL, NULL);
    } else if (result->result_code == 1) {
        flow_print_named_result_line(
            input_path, 0, NULL, NULL,
            result->description[0] ? result->description : "unknown file type",
            0, NULL, NULL, NULL, NULL);
    } else {
        flow_print_named_result_line(
            input_path, 0, NULL, NULL,
            result->description[0] ? result->description : "identification failed",
            0, NULL, NULL, NULL, NULL);
    }
}

static int run_idm_single(const char* input_path) {
    idm_result_t result;

    if (!idm_identify_from_buffer(input_path, &result)) {
        fprintf(stderr, "[idm] identification call failed: %s\n", input_path);
        return 1;
    }
    print_idm_result(input_path, &result);
    return result.result_code < 0 ? 1 : 0;
}

typedef struct
{
    unsigned               identified;
    int                    any_error;
    flow_batch_progress_t* progress;
} idm_wildcard_ctx_t;

static int run_idm_wildcard_cb(const char* full_path, void* user_ctx) {
    idm_wildcard_ctx_t* ctx = (idm_wildcard_ctx_t*)user_ctx;
    int                 rc = run_idm_single(full_path);

    if (ctx) {
        if (rc == 0)
            ctx->identified++;
        else
            ctx->any_error = 1;
        flow_batch_progress_advance(ctx->progress, ctx->identified);
    }
    return 0;
}

int run_idm_flow(int argc, char** argv) {
    const char* command = NULL;
    const char* input_path = NULL;
    char        input_pattern[MAX_PATH * 2];
    const char* effective_input = NULL;
    int         input_is_wildcard = 0;
    int         recursive = 0;
    int         color_enabled = flow_auto_detect_color_enabled();
    int         progress_enabled = 0;
    double      progress_interval_seconds = 5.0;
    uint32_t    max_cycles = g_max_cycles_override;
    int         list_enabled = 0;
    int         argi;

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();

    for (argi = 1; argi < argc; argi++) {
        int runtime_option_rc =
            flow_try_handle_runtime_option(argc, argv, &argi, "idm");
        int         common_option_rc;
        const char* arg = argv[argi];

        if (runtime_option_rc < 0)
            return 2;
        if (runtime_option_rc > 0)
            continue;

        common_option_rc = flow_try_handle_common_flow_option(
            argc, argv, &argi, "idm", &color_enabled, &max_cycles);
        if (common_option_rc < 0)
            return 2;
        if (common_option_rc > 0) {
            flow_set_color_enabled(color_enabled);
            flow_enable_ansi_colors();
            continue;
        }

        arg = argv[argi];
        if (strcmp(arg, "--recursive") == 0) {
            recursive = 1;
            continue;
        }
        {
            int progress_option_rc = flow_try_handle_progress_option(
                argc, argv, &argi, "idm", &progress_enabled,
                &progress_interval_seconds);
            if (progress_option_rc < 0)
                return 2;
            if (progress_option_rc > 0)
                continue;
        }
        if (arg[0] == '-') {
            print_usage();
            return 2;
        }
        if (!command) {
            command = arg;
        } else if (!input_path) {
            input_path = arg;
        } else {
            print_usage();
            return 2;
        }
    }

    if (!command) {
        print_usage();
        return 2;
    }

    if (strcmp(command, "list") == 0) {
        list_enabled = 1;
        if (input_path) {
            print_usage();
            return 2;
        }
    } else if (strcmp(command, "scan") == 0) {
        if (!input_path) {
            print_usage();
            return 2;
        }
    } else {
        print_usage();
        return 2;
    }

    if (recursive && list_enabled) {
        fprintf(stderr, "[idm] --recursive is supported only with scan command\n");
        return 2;
    }
    if (progress_enabled && list_enabled) {
        fprintf(stderr, "[idm] --progress is supported only with scan command\n");
        return 2;
    }

    if (!list_enabled &&
        !flow_prepare_input_pattern(input_path, input_pattern,
                                    sizeof(input_pattern), &input_is_wildcard)) {
        fprintf(stderr, "[idm] invalid input path: %s\n", input_path);
        return 2;
    }
    if (!list_enabled)
        effective_input = input_pattern;
    g_max_cycles_override = max_cycles;

    if (strcmp(m68k_get_cpu_name(), "68000") == 0 &&
        !m68k_set_cpu_name("68020")) {
        fprintf(stderr, "[idm] failed to select required CPU model 68020\n");
        return 1;
    }

    if (!m68k_embed_init()) {
        fprintf(stderr, "[idm] m68k init failed\n");
        return 1;
    }
    if (!idm_init_library()) {
        fprintf(stderr, "[idm] Idm.library init failed\n");
        return 1;
    }

    if (list_enabled)
        return run_idm_list();

    if (!input_is_wildcard)
        return run_idm_single(effective_input);

    {
        idm_wildcard_ctx_t    ctx;
        flow_batch_progress_t progress;
        int                   matched = 0;

        memset(&ctx, 0, sizeof(ctx));
        memset(&progress, 0, sizeof(progress));
        ctx.progress = progress_enabled ? &progress : NULL;
        if (progress_enabled &&
            flow_batch_progress_prepare_for_wildcard(
                &progress, "idm", "files", "identified", effective_input,
                recursive, progress_interval_seconds, 0u) < 0) {
            fprintf(stderr, "[idm] wildcard matched no files: %s\n",
                    effective_input);
            return 1;
        }
        if (flow_expand_wildcard_matches_ex(effective_input, run_idm_wildcard_cb,
                                            &ctx, &matched, recursive) != 0 ||
            matched == 0) {
            fprintf(stderr, "[idm] wildcard matched no files: %s\n",
                    effective_input);
            return 1;
        }
        if (progress_enabled)
            flow_batch_progress_finish(&progress, ctx.identified);
        return ctx.any_error ? 1 : 0;
    }
}