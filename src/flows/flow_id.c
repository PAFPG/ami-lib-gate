#include "flow_output_utils.h"
#include "flow_library_summary.h"
#include "flow_path_utils.h"
#include "shim_api.h"

#include <stdio.h>
#include <string.h>
#include "host_platform.h"

int run_xpk_flow(int argc, char** argv);
int run_xad_flow(int argc, char** argv);
int run_xfd_flow(int argc, char** argv);
int run_fileid_flow(int argc, char** argv);
int run_idm_flow(int argc, char** argv);

typedef int (*id_flow_fn)(int argc, char** argv);

static void reset_id_probe_runtime(void) {
    idm_cleanup();
    fileid_cleanup();
    xvs_release_cached_objects();
    exec_close_all_tracked_libraries();
    dos_cleanup_runtime();
    m68k_embed_shutdown();

    g_xvs_base = 0;
    g_fileid_base = 0;
    g_idm_base = 0;
    g_xfdmaster_base = 0;
    g_xadmaster_base = 0;
    g_xpkmaster_base = 0;
}

static void print_usage(void) {
    flow_print_usage_banner(stderr);
    fprintf(stderr, "usage: ami-lib-gate id scan ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr,
            "Run Idm, FileID, XFD, XAD, and XPK recognition in sequence.\n\n");
    fprintf(stderr, "  --recursive      scan wildcard and directory matches recursively\n");
    fprintf(stderr, "  --progress [sec] show periodic wildcard batch progress\n\n");
    flow_print_common_usage_options(stderr);
    flow_print_missing_libraries(stderr, "id");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Exit codes :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  0=all probes completed, 1=probe failure, 2=invalid arguments\n");
}

static int run_id_probe(const char* label, id_flow_fn flow,
                        const char* input_path, int color_enabled,
                        const char* option1, const char* option2) {
    char* probe_argv[7];
    int   probe_argc = 4;

    if (!label || !flow || !input_path || !input_path[0])
        return 1;

    reset_id_probe_runtime();

    probe_argv[0] = (char*)label;
    probe_argv[1] = (char*)"scan";
    probe_argv[2] = (char*)input_path;
    probe_argv[3] = (char*)(color_enabled ? "--color" : "--no-color");
    if (option1)
        probe_argv[probe_argc++] = (char*)option1;
    if (option2)
        probe_argv[probe_argc++] = (char*)option2;
    probe_argv[probe_argc] = NULL;

    printf("%s: ", label);
    return flow(probe_argc, probe_argv);
}

static int run_id_scan_single(const char* input_path, int color_enabled) {
    int completed_probe = 0;

    if (run_id_probe("idm", run_idm_flow, input_path, color_enabled, NULL,
                     NULL) == 0)
        completed_probe = 1;
    if (run_id_probe("fileid", run_fileid_flow, input_path, color_enabled, NULL,
                     NULL) == 0)
        completed_probe = 1;
    if (run_id_probe("xfd", run_xfd_flow, input_path, color_enabled,
                     "--no-unarchive", "--no-undisk") == 0)
        completed_probe = 1;
    if (run_id_probe("xad", run_xad_flow, input_path, color_enabled, NULL,
                     NULL) == 0)
        completed_probe = 1;
    if (run_id_probe("xpk", run_xpk_flow, input_path, color_enabled, NULL,
                     NULL) == 0)
        completed_probe = 1;

    return completed_probe ? 0 : 1;
}

typedef struct
{
    unsigned               scanned_files;
    int                    any_error;
    int                    color_enabled;
    flow_batch_progress_t* progress;
} id_wildcard_ctx_t;

static int run_id_wildcard_cb(const char* full_path, void* user_ctx) {
    id_wildcard_ctx_t* ctx = (id_wildcard_ctx_t*)user_ctx;
    int                rc = run_id_scan_single(full_path, ctx ? ctx->color_enabled : 0);

    if (ctx) {
        ctx->scanned_files++;
        if (rc != 0)
            ctx->any_error = 1;
        flow_batch_progress_advance(ctx->progress, ctx->scanned_files);
    }
    return 0;
}

int run_id_flow(int argc, char** argv) {
    const char* command = NULL;
    const char* input_path = NULL;
    char        input_pattern[MAX_PATH * 2];
    const char* effective_input;
    int         input_is_wildcard = 0;
    int         color_enabled = flow_auto_detect_color_enabled();
    uint32_t    max_cycles = g_max_cycles_override;
    int         recursive = 0;
    int         progress_enabled = 0;
    double      progress_interval_seconds = 5.0;
    int         argi;
    int         result_path_enabled;

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();
    result_path_enabled = flow_is_result_path_enabled();

    for (argi = 1; argi < argc; argi++) {
        int runtime_option_rc =
            flow_try_handle_runtime_option(argc, argv, &argi, "id");
        int         common_option_rc;
        const char* arg = argv[argi];

        if (runtime_option_rc < 0)
            return 2;
        if (runtime_option_rc > 0)
            continue;

        common_option_rc = flow_try_handle_common_flow_option(
            argc, argv, &argi, "id", &color_enabled, &max_cycles);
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
                argc, argv, &argi, "id", &progress_enabled,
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

    if (!command || strcmp(command, "scan") != 0 || !input_path) {
        print_usage();
        return 2;
    }

    if (!flow_prepare_input_pattern(input_path, input_pattern,
                                    sizeof(input_pattern), &input_is_wildcard)) {
        fprintf(stderr, "[id] invalid input path: %s\n", input_path);
        return 2;
    }

    effective_input = input_pattern;
    g_max_cycles_override = max_cycles;
    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();
    flow_set_result_path_enabled(input_is_wildcard ? 1 : 0);

    if (!input_is_wildcard) {
        int rc = run_id_scan_single(effective_input, color_enabled);
        flow_set_result_path_enabled(result_path_enabled);
        return rc;
    }

    {
        id_wildcard_ctx_t     ctx;
        flow_batch_progress_t progress;
        int                   matched = 0;

        memset(&ctx, 0, sizeof(ctx));
        memset(&progress, 0, sizeof(progress));
        ctx.color_enabled = color_enabled;
        ctx.progress = progress_enabled ? &progress : NULL;
        if (progress_enabled &&
            flow_batch_progress_prepare_for_wildcard(
                &progress, "id", "files", "scanned", effective_input,
                recursive, progress_interval_seconds, 0u) < 0) {
            fprintf(stderr, "[id] wildcard matched no files: %s\n", effective_input);
            flow_set_result_path_enabled(result_path_enabled);
            return 1;
        }
        if (flow_expand_wildcard_matches_ex(effective_input, run_id_wildcard_cb,
                                            &ctx, &matched, recursive) != 0 ||
            matched == 0) {
            fprintf(stderr, "[id] wildcard matched no files: %s\n", effective_input);
            flow_set_result_path_enabled(result_path_enabled);
            return 1;
        }
        if (progress_enabled)
            flow_batch_progress_finish(&progress, ctx.scanned_files);
        flow_set_result_path_enabled(result_path_enabled);
        return ctx.any_error ? 1 : 0;
    }
}
