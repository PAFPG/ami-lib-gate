#include "flow_library_summary.h"
#include "flow_output_utils.h"
#include "shim_api.h"

#include <stdio.h>
#include <string.h>

int run_xvs_flow(int argc, char** argv);
int run_xfd_flow(int argc, char** argv);
int run_xad_flow(int argc, char** argv);
int run_xpk_flow(int argc, char** argv);
int run_fileid_flow(int argc, char** argv);
int run_id_flow(int argc, char** argv);
int run_idm_flow(int argc, char** argv);
int run_exe_flow(int argc, char** argv);
int run_helper_stdio_flow(void);
int xvs_get_available_virus_breakdown(unsigned* out_total, unsigned* out_boot,
                                      unsigned* out_data, unsigned* out_file,
                                      unsigned* out_link);
int xfd_get_available_slave_breakdown(unsigned* out_total,
                                      unsigned* out_internal,
                                      unsigned* out_external,
                                      unsigned* out_reloc, unsigned* out_addr,
                                      unsigned* out_data);

char g_active_flow_name[16] = "";

static void trim_line_end(char* text) {
    size_t len;
    if (!text || !text[0])
        return;
    len = strlen(text);
    while (len > 0) {
        char c = text[len - 1];
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') {
            text[len - 1] = 0;
            len--;
            continue;
        }
        break;
    }
}

static void flow_fprint_converted_line(FILE* out, const char* text) {
    char converted[2048];
    if (!out)
        return;
    flow_convert_text_for_console(text ? text : "", converted, sizeof(converted));
    fprintf(out, "%s\n", converted);
}

static void print_available_libraries(FILE* out) {
    const uint32_t     RESIDENT_IDSTRING_OFF = 18;
    uint16_t           xvs_ver = 0, xvs_rev = 0;
    uint16_t           xad_ver = 0, xad_rev = 0;
    uint16_t           xfd_ver = 0, xfd_rev = 0;
    uint16_t           xpk_ver = 0, xpk_rev = 0;
    uint16_t           fileid_ver = 0, fileid_rev = 0;
    uint16_t           idm_ver = 0, idm_rev = 0;
    uint32_t           xvs_resident_id_ptr = 0;
    char               xvs_identity[256];
    size_t             xad_clients = 0;
    size_t             i;
    xpk_query_result_t xpk_query;
    int                runtime_ready = 0;

    enum
    {
        MAIN_USAGE_MAX_XAD_CLIENTS = 1024
    };
    xad_client_info_t  xad_clients_buf[MAIN_USAGE_MAX_XAD_CLIENTS];
    unsigned           xad_total = 0;
    unsigned           xad_internal = 0;
    unsigned           xad_external = 0;
    unsigned           xad_file = 0;
    unsigned           xad_disk = 0;
    unsigned           xad_fs = 0;
    unsigned           xfd_total = 0;
    unsigned           xfd_internal = 0;
    unsigned           xfd_external = 0;
    unsigned           xfd_reloc = 0;
    unsigned           xfd_addr = 0;
    unsigned           xfd_data = 0;
    unsigned           xvs_total = 0;
    unsigned           xvs_boot = 0;
    unsigned           xvs_data = 0;
    unsigned           xvs_file = 0;
    unsigned           xvs_link = 0;
    unsigned           fileid_total = 0;
    unsigned           idm_total = 0;
    unsigned           xpk_sub_libraries = 0;
    int                has_xad_stats = 0;
    int                has_xfd_stats = 0;
    int                has_xvs_stats = 0;
    int                has_fileid_stats = 0;
    int                has_idm_stats = 0;
    int                has_xpk_stats = 0;
    flow_metric_item_t xad_metrics[5];
    flow_metric_item_t xfd_metrics[5];
    flow_metric_item_t xvs_metrics[4];
    int                previous_openlibrary_failure_reporting;
    int                printed_library = 0;

    if (!out)
        return;
    fprintf(out, "\n");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), out);
    fprintf(out, "- Available libraries :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), out);
    fprintf(out, "\n");
    previous_openlibrary_failure_reporting =
        exec_set_openlibrary_failure_reporting(0);
    xvs_identity[0] = 0;
    memset(&xpk_query, 0, sizeof(xpk_query));
    memset(xad_clients_buf, 0, sizeof(xad_clients_buf));

    if (!m68k_embed_init()) {
        fprintf(out, "  xvs <runtime init failed>\n");
        fprintf(out, "  xadmaster <runtime init failed>\n");
        fprintf(out, "  xfdmaster <runtime init failed>\n");
        fprintf(out, "  xpkmaster <runtime init failed>\n");
        fprintf(out, "  FileID.library <runtime init failed>\n");
        fprintf(out, "  Idm.library <runtime init failed>\n");
        fputc('\n', out);
        exec_set_openlibrary_failure_reporting(previous_openlibrary_failure_reporting);
        return;
    }

    runtime_ready = 1;

    g_xvs_base = 0;
    g_xvs_base = load_hunk_library_into_68k("amiga/libs/xvs.library");
    if (g_xvs_base && xvs_init_library()) {
        (void)xvs_get_library_version(&xvs_ver, &xvs_rev);
        if (xvs_get_available_virus_breakdown(&xvs_total, &xvs_boot, &xvs_data,
                                              &xvs_file, &xvs_link)) {
            has_xvs_stats = 1;
        }
        if (g_xvs_base != 0) {
            (void)m68k_lib_get_id_string_from_base(g_xvs_base, xvs_identity,
                                                   sizeof(xvs_identity));
        }
        if (!xvs_identity[0] && g_xvs_resident_addr != 0 &&
            ptr_in_ram_range(g_xvs_resident_addr + RESIDENT_IDSTRING_OFF, 4)) {
            xvs_resident_id_ptr =
                m68k_mem_rd32be_at(g_xvs_resident_addr + RESIDENT_IDSTRING_OFF);
            read_68k_cstr_safe(xvs_resident_id_ptr, xvs_identity,
                               sizeof(xvs_identity));
        }
        trim_line_end(xvs_identity);
    }
    if (xad_init_library()) {
        (void)m68k_lib_get_version_from_base(g_xadmaster_base, &xad_ver, &xad_rev);
        if (xad_get_client_list(xad_clients_buf, MAIN_USAGE_MAX_XAD_CLIENTS,
                                &xad_clients)) {
            xad_total = (unsigned)xad_clients;
            for (i = 0; i < xad_clients && i < MAIN_USAGE_MAX_XAD_CLIENTS; i++) {
                const uint32_t flags = xad_clients_buf[i].flags;
                if (flags & XADCF_EXTERN)
                    xad_external++;
                else
                    xad_internal++;
                if (flags & XADCF_FILEARCHIVER)
                    xad_file++;
                if (flags & XADCF_DISKARCHIVER)
                    xad_disk++;
                if (flags & XADCF_FILESYSTEM)
                    xad_fs++;
            }
            has_xad_stats = 1;
        }
    }
    if (xfd_init_library()) {
        (void)m68k_lib_get_version_from_base(g_xfdmaster_base, &xfd_ver, &xfd_rev);
        if (xfd_get_available_slave_breakdown(&xfd_total, &xfd_internal,
                                              &xfd_external, &xfd_reloc, &xfd_addr,
                                              &xfd_data)) {
            has_xfd_stats = 1;
        }
    }
    if (xpk_init_library()) {
        (void)m68k_lib_get_version_from_base(g_xpkmaster_base, &xpk_ver, &xpk_rev);
        if (xpk_query_packers(&xpk_query) && xpk_query.valid) {
            xpk_sub_libraries = (unsigned)xpk_query.packer_count;
            has_xpk_stats = 1;
        }
    }
    if (fileid_init_library()) {
        int32_t fileid_high_id = -1;

        (void)m68k_lib_get_version_from_base(g_fileid_base, &fileid_ver,
                                             &fileid_rev);
        if (fileid_get_high_id(&fileid_high_id) && fileid_high_id >= 0) {
            fileid_total = (unsigned)fileid_high_id + 1u;
            has_fileid_stats = 1;
        }
    }
    if (idm_init_library()) {
        (void)m68k_lib_get_version_from_base(g_idm_base, &idm_ver, &idm_rev);
        {
            size_t idm_type_count = 0;
            if (idm_get_type_list(NULL, 0, &idm_type_count) &&
                idm_type_count <= 0xFFFFFFFFu) {
                idm_total = (unsigned)idm_type_count;
                has_idm_stats = 1;
            }
        }
    }

    xad_metrics[0].label = "internal";
    xad_metrics[0].value = xad_internal;
    xad_metrics[1].label = "external";
    xad_metrics[1].value = xad_external;
    xad_metrics[2].label = "file";
    xad_metrics[2].value = xad_file;
    xad_metrics[3].label = "disk";
    xad_metrics[3].value = xad_disk;
    xad_metrics[4].label = "fs";
    xad_metrics[4].value = xad_fs;

    xfd_metrics[0].label = "internal";
    xfd_metrics[0].value = xfd_internal;
    xfd_metrics[1].label = "external";
    xfd_metrics[1].value = xfd_external;
    xfd_metrics[2].label = "reloc";
    xfd_metrics[2].value = xfd_reloc;
    xfd_metrics[3].label = "addr";
    xfd_metrics[3].value = xfd_addr;
    xfd_metrics[4].label = "data";
    xfd_metrics[4].value = xfd_data;

    xvs_metrics[0].label = "boot";
    xvs_metrics[0].value = xvs_boot;
    xvs_metrics[1].label = "data";
    xvs_metrics[1].value = xvs_data;
    xvs_metrics[2].label = "file";
    xvs_metrics[2].value = xvs_file;
    xvs_metrics[3].label = "link";
    xvs_metrics[3].value = xvs_link;

    if (g_xadmaster_base || xad_ver != 0 || xad_rev != 0) {
        fputs("  ", out);
        flow_print_library_identity_line(out, "xadmaster", g_xadmaster_base,
                                         xad_ver, xad_rev);
        if (has_xad_stats) {
            flow_print_library_metric_line(out, 4, "Clients", xad_total,
                                           xad_metrics,
                                           sizeof(xad_metrics) /
                                               sizeof(xad_metrics[0]));
        }
        printed_library = 1;
    }

    if (g_xfdmaster_base || xfd_ver != 0 || xfd_rev != 0) {
        if (printed_library)
            fputc('\n', out);
        fputs("  ", out);
        flow_print_library_identity_line(out, "xfdmaster", g_xfdmaster_base,
                                         xfd_ver, xfd_rev);
        if (has_xfd_stats) {
            flow_print_library_metric_line(out, 4, "Slaves", xfd_total,
                                           xfd_metrics,
                                           sizeof(xfd_metrics) /
                                               sizeof(xfd_metrics[0]));
        }
        printed_library = 1;
    }

    if (g_xpkmaster_base || xpk_ver != 0 || xpk_rev != 0) {
        if (printed_library)
            fputc('\n', out);
        fputs("  ", out);
        flow_print_library_identity_line(out, "xpkmaster", g_xpkmaster_base,
                                         xpk_ver, xpk_rev);
        if (has_xpk_stats) {
            flow_print_library_metric_line(out, 4, "Sub libraries", xpk_sub_libraries,
                                           NULL, 0);
        }
        printed_library = 1;
    }

    if (g_xvs_base || xvs_identity[0] || xvs_ver != 0 || xvs_rev != 0) {
        char xvs_line[128];

        if (printed_library)
            fputc('\n', out);
        fputs("  ", out);
        if (xvs_identity[0]) {
            flow_fprint_converted_line(out, xvs_identity);
        } else if (xvs_ver != 0 || xvs_rev != 0) {
            snprintf(xvs_line, sizeof(xvs_line), "xvs %u.%u", (unsigned)xvs_ver,
                     (unsigned)xvs_rev);
            flow_fprint_converted_line(out, xvs_line);
        } else {
            flow_print_library_identity_line(out, "xvs", g_xvs_base, xvs_ver,
                                             xvs_rev);
        }
        if (has_xvs_stats) {
            flow_print_library_metric_line(out, 4, "Viruses", xvs_total,
                                           xvs_metrics,
                                           sizeof(xvs_metrics) /
                                               sizeof(xvs_metrics[0]));
        }
        printed_library = 1;
    }

    if (g_fileid_base || fileid_ver != 0 || fileid_rev != 0) {
        if (printed_library)
            fputc('\n', out);
        fputs("  ", out);
        flow_print_library_identity_line(out, "FileID.library", g_fileid_base,
                                         fileid_ver, fileid_rev);
        if (has_fileid_stats) {
            flow_print_library_metric_line(out, 4, "File types", fileid_total, NULL,
                                           0);
        }
        printed_library = 1;
    }

    if (g_idm_base || idm_ver != 0 || idm_rev != 0) {
        if (printed_library)
            fputc('\n', out);
        fputs("  ", out);
        flow_print_library_identity_line(out, "Idm.library", g_idm_base, idm_ver,
                                         idm_rev);
        if (has_idm_stats) {
            flow_print_library_metric_line(out, 4, "File types", idm_total, NULL,
                                           0);
        }
        printed_library = 1;
    }

    if (!printed_library)
        fputs("  <none>\n", out);

    if (runtime_ready) {
        idm_cleanup();
        fileid_cleanup();
        exec_close_all_tracked_libraries();
        dos_cleanup_runtime();
        m68k_embed_shutdown();
    }
    fputc('\n', out);
    exec_set_openlibrary_failure_reporting(previous_openlibrary_failure_reporting);
}

static void print_usage(void) {
    flow_print_usage_banner(stderr);
    fprintf(stderr, "usage: ami-lib-gate <command> <arguments> [switches]\n");
    fprintf(stderr, "\n");
    fprintf(stderr,
            "Available commands (run 'ami-lib-gate <command>' to see help for "
            "each command):\n");
    fprintf(stderr, "\n");
    fprintf(stderr, "  exe, fileid, id, idm, xad, xfd, xpk, xvs\n");
    fprintf(stderr, "\n");
    flow_print_common_usage_options(stderr);
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Exit codes :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "\n");
    fprintf(stderr, "  0 - success\n");
    fprintf(stderr, "  1 - runtime failure in selected command\n");
    fprintf(stderr, "  2 - invalid arguments or usage error\n");
    fprintf(stderr, "  3 - virus detected (xvs flow only)\n");
    print_available_libraries(stderr);
    flow_print_missing_libraries(stderr, NULL);
}

static int is_known_command(const char* arg) {
    if (!arg || !arg[0])
        return 0;
    if (strcmp(arg, "xvs") == 0)
        return 1;
    if (strcmp(arg, "xfd") == 0)
        return 1;
    if (strcmp(arg, "xad") == 0)
        return 1;
    if (strcmp(arg, "xpk") == 0)
        return 1;
    if (strcmp(arg, "fileid") == 0)
        return 1;
    if (strcmp(arg, "id") == 0)
        return 1;
    if (strcmp(arg, "idm") == 0)
        return 1;
    if (strcmp(arg, "exe") == 0)
        return 1;
    return 0;
}

static int finalize_and_return(int rc) {
    idm_cleanup();
    fileid_cleanup();
    exec_close_all_tracked_libraries();
    dos_cleanup_runtime();
    m68k_embed_shutdown();
    return rc;
}

static void prepare_usage_output(int color_enabled) {
    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();
}

int main(int argc, char** argv) {
    int         color_enabled;
    int         cmd_index = 1;
    int         rc = 2;
    int         version_requested = 0;
    const char* command;

    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        flow_print_version(stdout);
        return 0;
    }

    color_enabled = flow_auto_detect_color_enabled();

#ifdef _WIN32
    if (argc == 2 && strcmp(argv[1], "--helper-stdio") == 0)
        return run_helper_stdio_flow();
#endif

    for (cmd_index = 1; cmd_index < argc; cmd_index++) {
        int runtime_option_rc =
            flow_try_handle_runtime_option(argc, argv, &cmd_index, "main");
        int         common_option_rc;
        const char* arg = argv[cmd_index];
        if (runtime_option_rc < 0) {
            prepare_usage_output(color_enabled);
            print_usage();
            return 2;
        }
        if (runtime_option_rc > 0) {
            continue;
        }
        common_option_rc = flow_try_handle_common_flow_option(
            argc, argv, &cmd_index, "main", &color_enabled, &g_max_cycles_override);
        if (common_option_rc < 0) {
            prepare_usage_output(color_enabled);
            print_usage();
            return 2;
        }
        if (common_option_rc > 0) {
            continue;
        }
        arg = argv[cmd_index];
        if (strcmp(arg, "--version") == 0) {
            if (cmd_index != argc - 1) {
                prepare_usage_output(color_enabled);
                print_usage();
                return 2;
            }
            version_requested = 1;
            continue;
        }
        if (is_known_command(arg)) {
            break;
        }
        prepare_usage_output(color_enabled);
        print_usage();
        return 2;
    }

    if (version_requested) {
        flow_print_version(stdout);
        return 0;
    }

    prepare_usage_output(color_enabled);

    if (argc < 2 || cmd_index >= argc) {
        print_usage();
        return 2;
    }

    command = argv[cmd_index];

    if (strcmp(command, "xvs") == 0) {
        snprintf(g_active_flow_name, sizeof(g_active_flow_name), "%s", "xvs");
        rc = run_xvs_flow(argc - cmd_index, argv + cmd_index);
        return finalize_and_return(rc);
    }

    if (strcmp(command, "xfd") == 0) {
        snprintf(g_active_flow_name, sizeof(g_active_flow_name), "%s", "xfd");
        rc = run_xfd_flow(argc - cmd_index, argv + cmd_index);
        return finalize_and_return(rc);
    }

    if (strcmp(command, "xad") == 0) {
        snprintf(g_active_flow_name, sizeof(g_active_flow_name), "%s", "xad");
        rc = run_xad_flow(argc - cmd_index, argv + cmd_index);
        return finalize_and_return(rc);
    }

    if (strcmp(command, "xpk") == 0) {
        snprintf(g_active_flow_name, sizeof(g_active_flow_name), "%s", "xpk");
        rc = run_xpk_flow(argc - cmd_index, argv + cmd_index);
        return finalize_and_return(rc);
    }

    if (strcmp(command, "fileid") == 0) {
        snprintf(g_active_flow_name, sizeof(g_active_flow_name), "%s", "fileid");
        rc = run_fileid_flow(argc - cmd_index, argv + cmd_index);
        return finalize_and_return(rc);
    }

    if (strcmp(command, "id") == 0) {
        snprintf(g_active_flow_name, sizeof(g_active_flow_name), "%s", "id");
        rc = run_id_flow(argc - cmd_index, argv + cmd_index);
        return finalize_and_return(rc);
    }

    if (strcmp(command, "idm") == 0) {
        snprintf(g_active_flow_name, sizeof(g_active_flow_name), "%s", "idm");
        rc = run_idm_flow(argc - cmd_index, argv + cmd_index);
        return finalize_and_return(rc);
    }

    if (strcmp(command, "exe") == 0) {
        snprintf(g_active_flow_name, sizeof(g_active_flow_name), "%s", "exe");
        rc = run_exe_flow(argc - cmd_index, argv + cmd_index);
        return finalize_and_return(rc);
    }

    print_usage();
    return 2;
}
