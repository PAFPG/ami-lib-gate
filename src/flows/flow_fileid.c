#include "flow_output_utils.h"
#include "flow_library_summary.h"
#include "flow_path_utils.h"
#include "shim_api.h"

#include <stdio.h>
#include <string.h>
#include "host_platform.h"

static void print_usage(void) {
    flow_print_usage_banner(stderr);
    fprintf(stderr, "usage: ami-lib-gate fileid\n\n");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "FileID flow: identify files via FileID.library.\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- List available file types :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "  ami-lib-gate fileid list\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Scan input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "  ami-lib-gate fileid scan ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  --host-read      reads file on host system (faster)\n");
    fprintf(stderr, "  --recursive      scan wildcard and directory matches recursively\n");
    fprintf(stderr, "  --progress [sec] show periodic wildcard batch progress\n\n");
    flow_print_common_usage_options(stderr);
    flow_print_missing_libraries(stderr, "fileid");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Exit codes :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  0=success, 1=runtime/identification error, 2=invalid arguments\n");
}

static int run_fileid_list(void) {
    int32_t  high_id;
    int32_t  id;
    unsigned listed_count = 0;
    char     description[FILEID_DESCRIPTION_SIZE];

    if (!fileid_get_high_id(&high_id) || high_id < 0) {
        fprintf(stderr, "[fileid] FIGetHighID call failed\n");
        return 1;
    }

    printf("FileID.library: file types 0..%ld\n", (long)high_id);
    flow_table_print_border_pipe();
    printf(" %5s ", "ID");
    flow_table_print_border_pipe();
    printf(" %-35s ", "Description");
    flow_table_print_border_pipe();
    putchar('\n');
    flow_table_print_border_rule("|-------|-------------------------------------|");

    for (id = 0; id <= high_id; id++) {
        if (!fileid_get_id_string(id, description, sizeof(description))) {
            fprintf(stderr, "[fileid] FIGetIDString call failed for ID %ld\n",
                    (long)id);
            return 1;
        }
        if (!description[0])
            continue;

        flow_table_print_border_pipe();
        putchar(' ');
        fputs(flow_color_code(FLOW_CLR_GRAY), stdout);
        flow_print_table_cell_right_u((unsigned)id, 5);
        fputs(flow_color_code(FLOW_CLR_RESET), stdout);
        putchar(' ');
        flow_table_print_border_pipe();
        putchar(' ');
        flow_print_table_cell_left_colored(description, 35,
                                           flow_table_name_color());
        putchar(' ');
        flow_table_print_border_pipe();
        putchar('\n');
        listed_count++;
    }

    flow_table_print_border_rule("|-------|-------------------------------------|");
    printf("Total: %u file types\n", listed_count);
    return 0;
}

static void print_fileid_result(const char*            input_path,
                                const fileid_result_t* result) {
    if (!result)
        return;
    if (result->result_code == 0) {
        flow_print_named_result_line(
            input_path, 1, result->description[0] ? result->description : NULL,
            NULL, NULL, 0, NULL, NULL, NULL, NULL);
    } else {
        flow_print_named_result_line(
            input_path, 0, NULL, NULL,
            result->description[0] ? result->description : "identification failed",
            0, NULL, NULL, NULL, NULL);
    }
}

static int run_fileid_single(const char* input_path, int buffer_enabled) {
    fileid_result_t result;
    int             identified;

    identified = buffer_enabled
                     ? fileid_identify_from_buffer(input_path, &result)
                     : fileid_identify_from_name(input_path, &result);
    if (!identified) {
        fprintf(stderr, "[fileid] identification call failed: %s\n", input_path);
        return 1;
    }
    print_fileid_result(input_path, &result);
    return result.result_code < 0 ? 1 : 0;
}

typedef struct
{
    unsigned               identified;
    int                    any_error;
    int                    buffer_enabled;
    flow_batch_progress_t* progress;
} fileid_wildcard_ctx_t;

static int run_fileid_wildcard_cb(const char* full_path, void* user_ctx) {
    fileid_wildcard_ctx_t* ctx = (fileid_wildcard_ctx_t*)user_ctx;
    int                    rc = run_fileid_single(full_path, ctx ? ctx->buffer_enabled : 0);

    if (ctx) {
        if (rc == 0)
            ctx->identified++;
        else
            ctx->any_error = 1;
        flow_batch_progress_advance(ctx->progress, ctx->identified);
    }
    return 0;
}

int run_fileid_flow(int argc, char** argv) {
    const char* command = NULL;
    const char* input_path = NULL;
    char        input_pattern[MAX_PATH * 2];
    const char* effective_input = NULL;
    int         input_is_wildcard = 0;
    int         recursive = 0;
    int         buffer_enabled = 0;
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
            flow_try_handle_runtime_option(argc, argv, &argi, "fileid");
        int         common_option_rc;
        const char* arg = argv[argi];

        if (runtime_option_rc < 0)
            return 2;
        if (runtime_option_rc > 0)
            continue;

        common_option_rc = flow_try_handle_common_flow_option(
            argc, argv, &argi, "fileid", &color_enabled, &max_cycles);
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
        if (strcmp(arg, "--host-read") == 0) {
            buffer_enabled = 1;
            continue;
        }
        {
            int progress_option_rc = flow_try_handle_progress_option(
                argc, argv, &argi, "fileid", &progress_enabled,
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
        fprintf(stderr, "[fileid] --recursive is supported only with scan command\n");
        return 2;
    }
    if (progress_enabled && list_enabled) {
        fprintf(stderr, "[fileid] --progress is supported only with scan command\n");
        return 2;
    }
    if (buffer_enabled && list_enabled) {
        fprintf(stderr, "[fileid] --host-read is supported only with scan command\n");
        return 2;
    }

    if (!list_enabled &&
        !flow_prepare_input_pattern(input_path, input_pattern,
                                    sizeof(input_pattern), &input_is_wildcard)) {
        fprintf(stderr, "[fileid] invalid input path: %s\n", input_path);
        return 2;
    }
    if (!list_enabled)
        effective_input = input_pattern;
    g_max_cycles_override = max_cycles;

    if (!m68k_embed_init()) {
        fprintf(stderr, "[fileid] m68k init failed\n");
        return 1;
    }
    if (!fileid_init_library()) {
        fprintf(stderr, "[fileid] FileID.library init failed\n");
        return 1;
    }

    if (list_enabled)
        return run_fileid_list();

    if (!input_is_wildcard)
        return run_fileid_single(effective_input, buffer_enabled);

    {
        fileid_wildcard_ctx_t ctx;
        flow_batch_progress_t progress;
        int                   matched = 0;

        memset(&ctx, 0, sizeof(ctx));
        memset(&progress, 0, sizeof(progress));
        ctx.buffer_enabled = buffer_enabled;
        ctx.progress = progress_enabled ? &progress : NULL;
        if (progress_enabled &&
            flow_batch_progress_prepare_for_wildcard(
                &progress, "fileid", "files", "identified", effective_input,
                recursive, progress_interval_seconds, 0u) < 0) {
            fprintf(stderr, "[fileid] wildcard matched no files: %s\n",
                    effective_input);
            return 1;
        }
        if (flow_expand_wildcard_matches_ex(effective_input,
                                            run_fileid_wildcard_cb, &ctx, &matched,
                                            recursive) != 0 ||
            matched == 0) {
            fprintf(stderr, "[fileid] wildcard matched no files: %s\n",
                    effective_input);
            return 1;
        }
        if (progress_enabled)
            flow_batch_progress_finish(&progress, ctx.identified);
        return ctx.any_error ? 1 : 0;
    }
}
