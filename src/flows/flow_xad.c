#include "flow_library_summary.h"
#include "flow_output_utils.h"
#include "flow_path_utils.h"
#include "shim_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

#define XAD_INPUT_ADDR EMU_FILE_INPUT_ADDR
#define XAD_ADF_STANDARD_SIZE 901120u
#define XADAIF_CRYPTED (1u << 0)
#define XADERR_PASSWORD 0x000Fu

static void print_client_flags(uint32_t flags) {
    printf("flags=0x%08X", (unsigned)flags);
    if (flags & XADCF_FILEARCHIVER)
        printf(" file");
    if (flags & XADCF_DISKARCHIVER)
        printf(" disk");
    if (flags & XADCF_FILESYSTEM)
        printf(" fs");
    if (flags & XADCF_EXTERN)
        printf(" extern");
}

static int compare_clients_by_name(const void* lhs, const void* rhs) {
    const xad_client_info_t* a = (const xad_client_info_t*)lhs;
    const xad_client_info_t* b = (const xad_client_info_t*)rhs;
    const char*              an = a->archiver_name[0] ? a->archiver_name : "<unnamed>";
    const char*              bn = b->archiver_name[0] ? b->archiver_name : "<unnamed>";
    return _stricmp(an, bn);
}

static const char* client_class_string(uint32_t flags, char* out,
                                       size_t out_size) {
    char*  cursor;
    size_t remaining;
    int    first = 1;
    if (!out || out_size == 0)
        return "-";
    out[0] = 0;
    cursor = out;
    remaining = out_size;

    if (flags & XADCF_FILEARCHIVER) {
        flow_append_delimited_token(&cursor, &remaining, ",", "file", !first);
        first = 0;
    }
    if (flags & XADCF_DISKARCHIVER) {
        flow_append_delimited_token(&cursor, &remaining, ",", "disk", !first);
        first = 0;
    }
    if (flags & XADCF_FILESYSTEM) {
        flow_append_delimited_token(&cursor, &remaining, ",", "fs", !first);
        first = 0;
    }

    if (first) {
        (void)snprintf(cursor, remaining, "-");
    }
    return out;
}

static void print_clients_table_header(void) {
    flow_table_print_border_pipe();
    printf(" %-34s ", "Name");
    flow_table_print_border_pipe();
    printf(" %-8s ", "Scope");
    flow_table_print_border_pipe();
    printf(" %-8s ", "Version");
    flow_table_print_border_pipe();
    printf(" %-12s ", "Class");
    flow_table_print_border_pipe();
    printf(" %6s ", "Recog");
    flow_table_print_border_pipe();
    putchar('\n');
    flow_table_print_border_rule(
        "|------------------------------------|---------"
        "-|----------|--------------|--------|");
}

static int run_xad_list_clients(void) {
    enum
    {
        MAX_CLIENTS = 512
    };
    xad_client_info_t  clients[MAX_CLIENTS];
    uint16_t           lib_ver = 0;
    uint16_t           lib_rev = 0;
    size_t             total = 0;
    size_t             shown;
    size_t             i;
    unsigned           total_u = 0;
    size_t             internal_count = 0;
    size_t             external_count = 0;
    size_t             file_count = 0;
    size_t             disk_count = 0;
    size_t             fs_count = 0;
    flow_metric_item_t metrics[5];

    memset(clients, 0, sizeof(clients));
    (void)m68k_lib_get_version_from_base(g_xadmaster_base, &lib_ver, &lib_rev);
    if (!xad_get_client_list(clients, MAX_CLIENTS, &total)) {
        fprintf(stderr, "[xad] xadGetClientInfo failed\n");
        return 1;
    }

    shown = total;
    if (shown > MAX_CLIENTS)
        shown = MAX_CLIENTS;
    total_u = (unsigned)total;
    qsort(clients, shown, sizeof(clients[0]), compare_clients_by_name);

    for (i = 0; i < shown; i++) {
        const xad_client_info_t* c = &clients[i];

        if (c->flags & XADCF_EXTERN)
            external_count++;
        else
            internal_count++;
        if (c->flags & XADCF_FILEARCHIVER)
            file_count++;
        if (c->flags & XADCF_DISKARCHIVER)
            disk_count++;
        if (c->flags & XADCF_FILESYSTEM)
            fs_count++;
    }

    metrics[0].label = "internal";
    metrics[0].value = (unsigned)internal_count;
    metrics[1].label = "external";
    metrics[1].value = (unsigned)external_count;
    metrics[2].label = "file";
    metrics[2].value = (unsigned)file_count;
    metrics[3].label = "disk";
    metrics[3].value = (unsigned)disk_count;
    metrics[4].label = "fs";
    metrics[4].value = (unsigned)fs_count;

    fputs("  ", stdout);
    flow_print_library_identity_line(stdout, "xadmaster", g_xadmaster_base,
                                     lib_ver, lib_rev);
    flow_print_library_metric_line(stdout, 4, "Clients", total_u, metrics,
                                   sizeof(metrics) / sizeof(metrics[0]));

    if (!g_verbose_enabled) {
        print_clients_table_header();
    }

    for (i = 0; i < shown; i++) {
        const xad_client_info_t* c = &clients[i];
        const char*              name = c->archiver_name[0] ? c->archiver_name : "<unnamed>";
        char                     cls[32];

        if (g_verbose_enabled) {
            printf("- [%u] %s addr=0x%08X id=%u v%u.%u master=%u recog=%u ",
                   (unsigned)i, name, (unsigned)c->address, (unsigned)c->identifier,
                   (unsigned)c->client_version, (unsigned)c->client_revision,
                   (unsigned)c->master_version, (unsigned)c->recog_size);
            print_client_flags(c->flags);
            printf("\n");
        } else {
            char        ver[16];
            const char* scope = (c->flags & XADCF_EXTERN) ? "external" : "internal";
            const char* cls_text = client_class_string(c->flags, cls, sizeof(cls));
            snprintf(ver, sizeof(ver), "%u.%u", (unsigned)c->client_version,
                     (unsigned)c->client_revision);
            flow_table_print_border_pipe();
            putchar(' ');
            flow_print_table_cell_left_colored(name, 34, flow_table_name_color());
            putchar(' ');
            flow_table_print_border_pipe();
            putchar(' ');
            flow_print_table_cell_left_colored(scope, 8,
                                               flow_table_semantic_color(scope));
            putchar(' ');
            flow_table_print_border_pipe();
            putchar(' ');
            flow_print_table_cell_left(ver, 8);
            putchar(' ');
            flow_table_print_border_pipe();
            putchar(' ');
            flow_print_table_cell_left_colored(cls_text, 12,
                                               flow_table_semantic_color(cls_text));
            putchar(' ');
            flow_table_print_border_pipe();
            putchar(' ');
            flow_print_table_cell_right_u((unsigned)c->recog_size, 6);
            putchar(' ');
            flow_table_print_border_pipe();
            putchar('\n');
        }
    }

    if (total > shown) {
        printf("- ... truncated, shown %u of %u clients\n", (unsigned)shown,
               (unsigned)total);
    }

    return 0;
}

static void print_user_friendly_result(const char*               input_path,
                                       const xad_recog_result_t* result,
                                       int decrunch_enabled, int decrunch_ok,
                                       const char* effective_output_path,
                                       const char* decrunch_err_txt) {
    flow_print_named_result_line(
        input_path, result && result->recognized,
        (result && result->recognized && result->archiver_name[0])
            ? result->archiver_name
            : NULL,
        NULL, "unknown format", decrunch_enabled && decrunch_ok,
        effective_output_path, NULL, NULL, NULL);
    if (decrunch_enabled && !decrunch_ok)
        flow_print_detail_line("decrunch failed: ", decrunch_err_txt);
}

static int directory_contains_files_recursive(const char* dir_path) {
    char             query[1024];
    WIN32_FIND_DATAA find_data;
    HANDLE           find_handle;

    if (!dir_path || !dir_path[0])
        return 0;
    snprintf(query, sizeof(query) - 1, "%s" HOST_SEP_STR "*", dir_path);
    query[sizeof(query) - 1] = 0;

    find_handle = FindFirstFileA(query, &find_data);
    if (find_handle == INVALID_HANDLE_VALUE) {
        return 0;
    }

    do {
        if (strcmp(find_data.cFileName, ".") == 0 ||
            strcmp(find_data.cFileName, "..") == 0) {
            continue;
        }
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            FindClose(find_handle);
            return 1;
        }
        {
            char subdir[1024];
            snprintf(subdir, sizeof(subdir) - 1, "%s" HOST_SEP_STR "%s", dir_path,
                     find_data.cFileName);
            subdir[sizeof(subdir) - 1] = 0;
            if (directory_contains_files_recursive(subdir)) {
                FindClose(find_handle);
                return 1;
            }
        }
    } while (FindNextFileA(find_handle, &find_data));

    FindClose(find_handle);
    return 0;
}

static int run_xad_single(const char* input_path, const char* output_path,
                          int decrunch_enabled, int info_enabled,
                          uint32_t selected_entry, const char* selected_file,
                          int password_supplied) {
    size_t                     size;
    unsigned char*             host_buf;
    xad_recog_result_t         result;
    xad_decrunch_result_t      decrunch_result;
    xad_getinfo_probe_result_t getinfo_default;
    char                       err_txt[128];
    char                       decrunch_err_txt[128];
    char                       auto_output_path[1024];
    const char*                effective_output_path = output_path;
    int                        partial_output_saved = 0;
    uint32_t                   usable_limit = m68k_get_usable_memory_limit();
    double                     debug_total_t0 = 0.0;
    double                     debug_accounted_ms = 0.0;

    if (g_debug_scan_enabled && !decrunch_enabled) {
        debug_total_t0 = flow_debug_scan_now_ms();
        flow_debug_scan_begin("xad", input_path,
                              info_enabled ? "contents" : "scan");
    }

    if (decrunch_enabled && !effective_output_path) {
        const char* input_name = flow_path_basename_ptr(input_path);
        char        default_name[512];
        snprintf(default_name, sizeof(default_name) - 1, "%s.decrunched",
                 input_name && input_name[0] ? input_name : "output");
        default_name[sizeof(default_name) - 1] = 0;
        if (!flow_resolve_default_output_path(default_name, auto_output_path,
                                              sizeof(auto_output_path))) {
            fprintf(stderr, "[xad] cannot prepare output path\n");
            return 1;
        }
        effective_output_path = auto_output_path;
    }

    {
        double read_t0 = flow_debug_scan_now_ms();
        if (!flow_read_host_file(input_path, &host_buf, &size)) {
            fprintf(stderr, "[xad] cannot read input: %s\n", input_path);
            if (g_debug_scan_enabled && !decrunch_enabled) {
                flow_debug_scan_step("read-host", "read-error",
                                     flow_debug_scan_now_ms() - read_t0);
                flow_debug_scan_done("xad", input_path,
                                     info_enabled ? "contents" : "scan",
                                     flow_debug_scan_now_ms() - debug_total_t0);
            }
            return 1;
        }
        if (g_debug_scan_enabled && !decrunch_enabled) {
            double read_ms = flow_debug_scan_now_ms() - read_t0;
            flow_debug_scan_step("read-host", "host-file", read_ms);
            debug_accounted_ms += read_ms;
        }
    }

    if (XAD_INPUT_ADDR >= usable_limit ||
        size + 0x2000u > (size_t)(usable_limit - XAD_INPUT_ADDR)) {
        free(host_buf);
        fprintf(stderr, "[xad] invalid input size: %u\n", (unsigned)size);
        if (g_debug_scan_enabled && !decrunch_enabled) {
            double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
            double residual_ms = total_ms - debug_accounted_ms;

            if (residual_ms > 0.0) {
                flow_debug_scan_step("range-check", "invalid", residual_ms);
            }
            flow_debug_scan_done("xad", input_path,
                                 info_enabled ? "contents" : "scan", total_ms);
        }
        return 1;
    }

    memcpy(&g_ram[XAD_INPUT_ADDR], host_buf, size);
    free(host_buf);

    memset(&result, 0, sizeof(result));
    memset(&decrunch_result, 0, sizeof(decrunch_result));
    memset(&getinfo_default, 0, sizeof(getinfo_default));
    err_txt[0] = 0;
    decrunch_err_txt[0] = 0;
    {
        double recog_t0 = flow_debug_scan_now_ms();
        xad_recog_file(XAD_INPUT_ADDR, (uint32_t)size, &result);
        if (g_debug_scan_enabled && !decrunch_enabled) {
            double recog_ms = flow_debug_scan_now_ms() - recog_t0;
            flow_debug_scan_step("recognition",
                                 result.recognized ? "xad-recog" : "not-recognized",
                                 recog_ms);
            debug_accounted_ms += recog_ms;
        }
    }
    if (result.recognized && ((g_verbose_enabled && !decrunch_enabled) ||
                              (decrunch_enabled && !password_supplied))) {
        double getinfo_t0 = flow_debug_scan_now_ms();
        (void)xad_probe_getinfo(XAD_INPUT_ADDR, (uint32_t)size, input_path,
                                &getinfo_default);
        if (g_debug_scan_enabled && !decrunch_enabled) {
            double getinfo_ms = flow_debug_scan_now_ms() - getinfo_t0;
            flow_debug_scan_step("getinfo-probe", "xad-getinfo", getinfo_ms);
            debug_accounted_ms += getinfo_ms;
        }
    }

    if (result.error_code && result.error_code != 0xFFFFFFFFu) {
        (void)xad_get_error_text(result.error_code, err_txt, sizeof(err_txt));
    }

    if (info_enabled) {
        if (!g_verbose_enabled) {
            print_user_friendly_result(input_path, &result, 0, 0, NULL, NULL);
        }
        (void)xad_dump_archive_info(XAD_INPUT_ADDR, (uint32_t)size, input_path,
                                    g_verbose_enabled ? 1 : 0);
    }

    if (decrunch_enabled) {
        if (!result.recognized) {
            snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                     "input not recognized as archive");
        } else if ((getinfo_default.valid &&
                    (getinfo_default.ai_flags & XADAIF_CRYPTED) != 0u) &&
                   !password_supplied) {
            decrunch_result.success = 0;
            decrunch_result.error_code = XADERR_PASSWORD;
            if (!xad_get_error_text(XADERR_PASSWORD, decrunch_err_txt,
                                    sizeof(decrunch_err_txt)) ||
                decrunch_err_txt[0] == 0) {
                snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                         "archive is encrypted; provide --pass PASSWORD");
            } else {
                size_t used = strlen(decrunch_err_txt);
                if (used + 48 < sizeof(decrunch_err_txt)) {
                    snprintf(decrunch_err_txt + used, sizeof(decrunch_err_txt) - used,
                             " (provide --pass PASSWORD)");
                    decrunch_err_txt[sizeof(decrunch_err_txt) - 1] = 0;
                }
            }
        } else if (!xad_decrunch_buffer(XAD_INPUT_ADDR, (uint32_t)size, input_path,
                                        effective_output_path, selected_entry,
                                        selected_file, &decrunch_result)) {
            if (result.recognized && (result.flags & XADCF_FILESYSTEM)) {
                decrunch_result.success = 1;
                decrunch_result.used_disk_file_unarc = 1;
                decrunch_result.error_code = 0;
            }
            if (effective_output_path &&
                directory_contains_files_recursive(effective_output_path)) {
                decrunch_result.success = 1;
                decrunch_result.used_disk_file_unarc = 1;
                decrunch_result.error_code = 0;
            }
            if (!decrunch_result.success) {
                if (decrunch_result.error_code &&
                    decrunch_result.error_code != 0xFFFFFFFFu) {
                    (void)xad_get_error_text(decrunch_result.error_code, decrunch_err_txt,
                                             sizeof(decrunch_err_txt));
                }
                if (decrunch_result.used_disk_unarc && effective_output_path &&
                    effective_output_path[0] &&
                    m68k_is_legal_memory_range(decrunch_result.output_ptr_68k,
                                               decrunch_result.output_len)) {
                    partial_output_saved = flow_write_host_output_file(
                        effective_output_path, &g_ram[decrunch_result.output_ptr_68k],
                        decrunch_result.output_len, NULL, 0);
                }
                if (selected_entry > 0 && decrunch_result.output_entries == 0) {
                    snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                             "selected entry not found: %u", (unsigned)selected_entry);
                }
                if (selected_file && selected_file[0] &&
                    decrunch_result.output_entries == 0) {
                    snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                             "selected file not found: %s", selected_file);
                    decrunch_err_txt[sizeof(decrunch_err_txt) - 1] = 0;
                }
                if (decrunch_err_txt[0] == 0) {
                    snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                             "decrunch failed");
                }
                if (partial_output_saved && decrunch_result.used_disk_unarc) {
                    size_t used = strlen(decrunch_err_txt);
                    if (used + 64 < sizeof(decrunch_err_txt)) {
                        snprintf(decrunch_err_txt + used, sizeof(decrunch_err_txt) - used,
                                 " (partial output saved: %u bytes)",
                                 (unsigned)decrunch_result.output_len);
                        decrunch_err_txt[sizeof(decrunch_err_txt) - 1] = 0;
                    }
                }
            } else {
                decrunch_err_txt[0] = 0;
            }
        } else {
            if (!output_path && decrunch_result.used_disk_unarc &&
                decrunch_result.output_len == XAD_ADF_STANDARD_SIZE) {
                const char* input_name = flow_path_basename_ptr(input_path);
                char        default_name[512];
                snprintf(default_name, sizeof(default_name) - 1, "%s.adf",
                         input_name && input_name[0] ? input_name : "output");
                default_name[sizeof(default_name) - 1] = 0;
                if (!flow_resolve_default_output_path(default_name, auto_output_path,
                                                      sizeof(auto_output_path))) {
                    snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                             "cannot prepare output path");
                    decrunch_result.success = 0;
                }
                if (decrunch_err_txt[0] == 0) {
                    effective_output_path = auto_output_path;
                }
            }
            if (decrunch_result.used_disk_unarc && decrunch_err_txt[0] == 0) {
                if (!m68k_is_legal_memory_range(decrunch_result.output_ptr_68k,
                                                decrunch_result.output_len)) {
                    snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                             "invalid output memory range");
                } else if (!flow_write_host_output_file(
                               effective_output_path,
                               &g_ram[decrunch_result.output_ptr_68k],
                               decrunch_result.output_len, decrunch_err_txt,
                               sizeof(decrunch_err_txt))) {
                    decrunch_err_txt[sizeof(decrunch_err_txt) - 1] = 0;
                }
            }
        }
    }

    if (g_verbose_enabled) {
        printf("XAD recognition\n");
        printf("- input: %s\n", input_path);
        printf("- xadmaster_base: 0x%08X\n", g_xadmaster_base);
        printf("- recognized: %s\n", result.recognized ? "true" : "false");
        printf("- error_code: %u\n", (unsigned)result.error_code);
        if (err_txt[0]) {
            printf("- error_text: ");
            flow_print_converted_text(err_txt);
            printf("\n");
        }
        printf("- archiver_name: ");
        flow_print_converted_text(result.archiver_name[0] ? result.archiver_name
                                                          : "<none>");
        printf("\n");
        printf("- client_version: %u\n", (unsigned)result.client_version);
        printf("- master_version: %u\n", (unsigned)result.master_version);
        printf("- archiver_version: %u\n", (unsigned)result.archiver_version);
        printf("- archiver_revision: %u\n", (unsigned)result.archiver_revision);
        printf("- recog_size: %u\n", (unsigned)result.recog_size);
        printf("- flags: 0x%08X\n", (unsigned)result.flags);
        printf("- identifier: %u\n", (unsigned)result.identifier);
        printf("- class_file_archiver: %s\n",
               (result.flags & XADCF_FILEARCHIVER) ? "true" : "false");
        printf("- class_disk_archiver: %s\n",
               (result.flags & XADCF_DISKARCHIVER) ? "true" : "false");
        printf("- class_filesystem: %s\n",
               (result.flags & XADCF_FILESYSTEM) ? "true" : "false");
        if (getinfo_default.valid) {
            printf("- getinfo_default_recognized: %s\n",
                   getinfo_default.recognized ? "true" : "false");
            printf("- getinfo_default_error_code: %u\n",
                   (unsigned)getinfo_default.error_code);
            printf("- getinfo_default_client: ");
            flow_print_converted_text(getinfo_default.client_name[0]
                                          ? getinfo_default.client_name
                                          : "<none>");
            printf("\n");
            printf("- getinfo_default_client_flags: 0x%08X\n",
                   (unsigned)getinfo_default.client_flags);
        }
        if (!decrunch_enabled) {
            printf("- decrunch_status: not_requested\n");
        } else if (decrunch_err_txt[0] == 0 && decrunch_result.success) {
            printf("- password_supplied: %s\n", password_supplied ? "true" : "false");
            if (selected_entry > 0) {
                printf("- selected_entry: %u\n", (unsigned)selected_entry);
            }
            if (selected_file && selected_file[0]) {
                printf("- selected_file: %s\n", selected_file);
            }
            printf("- output: %s\n",
                   effective_output_path ? effective_output_path : "<none>");
            printf("- decrunched_size: %u\n", (unsigned)decrunch_result.output_len);
            printf("- decrunch_method: %s\n",
                   decrunch_result.used_disk_unarc        ? "disk_unarc"
                   : decrunch_result.used_disk_file_unarc ? "disk_file_unarc"
                                                          : "file_unarc");
            if (decrunch_result.used_file_unarc ||
                decrunch_result.used_disk_file_unarc) {
                printf("- extracted_entries: %u\n",
                       (unsigned)decrunch_result.output_entries);
            }
            printf("- decrunch_status: ok\n");
        } else {
            printf("- decrunch_status: failed\n");
            if (decrunch_result.error_code) {
                char decrunch_code_text[128];
                decrunch_code_text[0] = 0;
                if (xad_get_error_text(decrunch_result.error_code, decrunch_code_text,
                                       sizeof(decrunch_code_text)) &&
                    decrunch_code_text[0]) {
                    printf("- decrunch_error_code: 0x%08X (",
                           (unsigned)decrunch_result.error_code);
                    flow_print_converted_text(decrunch_code_text);
                    printf(")\n");
                } else {
                    printf("- decrunch_error_code: 0x%08X\n",
                           (unsigned)decrunch_result.error_code);
                }
            }
            printf("- decrunch_error: ");
            flow_print_converted_text(decrunch_err_txt[0] ? decrunch_err_txt
                                                          : "decrunch failed");
            printf("\n");
        }
    } else {
        if (!info_enabled) {
            print_user_friendly_result(input_path, &result, decrunch_enabled,
                                       decrunch_enabled && decrunch_result.success &&
                                           decrunch_err_txt[0] == 0,
                                       effective_output_path, decrunch_err_txt);
        }
    }

    if (g_debug_scan_enabled && !decrunch_enabled) {
        double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
        double residual_ms = total_ms - debug_accounted_ms;

        if (residual_ms > 0.01) {
            flow_debug_scan_step("scan-overhead", "xad", residual_ms);
        }
        flow_debug_scan_done("xad", input_path, info_enabled ? "contents" : "scan",
                             total_ms);
    }

    if (!result.recognized) {
        return 1;
    }
    if (decrunch_enabled &&
        (decrunch_err_txt[0] != 0 || !decrunch_result.success)) {
        return 1;
    }
    return 0;
}

typedef struct
{
    int                    any_error;
    unsigned               scanned_files;
    unsigned               recognized_files;
    int                    decrunch_enabled;
    int                    info_enabled;
    uint32_t               selected_entry;
    const char*            selected_file;
    int                    password_supplied;
    flow_batch_progress_t* progress;
} xad_wildcard_ctx_t;

static int run_xad_wildcard_cb(const char* full_path, void* user_ctx) {
    xad_wildcard_ctx_t* ctx = (xad_wildcard_ctx_t*)user_ctx;
    int                 rc;
    if (ctx && ctx->decrunch_enabled &&
        flow_path_ends_with_decrunched(full_path)) {
        return 0;
    }
    if (g_verbose_enabled) {
        printf("=== file: %s ===\n", full_path);
    }
    rc = run_xad_single(
        full_path, NULL, ctx ? ctx->decrunch_enabled : 0,
        ctx ? ctx->info_enabled : 0, ctx ? ctx->selected_entry : 0u,
        ctx ? ctx->selected_file : NULL, ctx ? ctx->password_supplied : 0);
    if (ctx) {
        ctx->scanned_files++;
        if (rc == 0)
            ctx->recognized_files++;
        if (rc != 0)
            ctx->any_error = 1;
        flow_batch_progress_advance(ctx->progress, ctx->recognized_files);
    }
    return 0;
}

static void print_usage(void) {
    flow_print_usage_banner(stderr);
    fprintf(stderr, "usage: ami-lib-gate xad\n\n");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr,
            "XAD flow: inspect and unpack archives via xadmaster.library.\n\n");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- List available archive clients :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xad list\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Scan input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xad scan ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, " [--summary] \n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- List archive contents :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xad contents ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<archive_file>\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Unpack input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xad unpack ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr,
            " [output_file] [--entry N | --file archive/path] [--pass "
            "PASSWORD]\n\n");

    fprintf(stderr, "  --entry N        unpack entry N only\n");
    fprintf(stderr, "  --file PATH      unpack the archive entry at PATH only\n");
    fprintf(stderr, "  --pass PASSWORD  provide the password for an encrypted archive\n");
    fprintf(stderr, "  --recursive      scan wildcard and directory matches recursively\n");
    fprintf(stderr, "  --summary        print a scan summary\n");
    fprintf(stderr, "  --progress [sec] show periodic wildcard batch progress\n\n");
    flow_print_common_usage_options(stderr);
    flow_print_missing_libraries(stderr, "xad");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Exit codes :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  0=success, 1=runtime/scan error, 2=invalid arguments\n");
}

int run_xad_flow(int argc, char** argv) {
    const char* command = NULL;
    const char* input_path = NULL;
    char        input_pattern[MAX_PATH * 2];
    const char* effective_input = NULL;
    int         input_is_wildcard = 0;
    int         recursive = 0;
    const char* output_path = NULL;
    uint32_t    max_cycles = g_max_cycles_override;
    int         color_enabled = flow_auto_detect_color_enabled();
    int         list_clients = 0;
    int         info_enabled = 0;
    int         contents_enabled = 0;
    int         decrunch_enabled = 0;
    int         summary_enabled = 0;
    int         progress_enabled = 0;
    const char* pass_value = NULL;
    uint32_t    selected_entry = 0;
    const char* selected_file = NULL;
    double      progress_interval_seconds = 5.0;
    int         argi;

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();

    for (argi = 1; argi < argc; argi++) {
        int runtime_option_rc =
            flow_try_handle_runtime_option(argc, argv, &argi, "xad");
        int         common_option_rc;
        const char* arg = argv[argi];
        if (runtime_option_rc < 0) {
            return 2;
        }
        if (runtime_option_rc > 0) {
            continue;
        }
        common_option_rc = flow_try_handle_common_flow_option(
            argc, argv, &argi, "xad", &color_enabled, &max_cycles);
        if (common_option_rc < 0) {
            return 2;
        }
        if (common_option_rc > 0) {
            continue;
        }
        arg = argv[argi];
        if (strcmp(arg, "--entry") == 0) {
            unsigned long parsed;
            char*         endp = NULL;
            if (argi + 1 >= argc) {
                print_usage();
                return 2;
            }
            parsed = strtoul(argv[++argi], &endp, 10);
            if (!endp || *endp != '\0' || parsed == 0ul || parsed > 0xFFFFFFFFul) {
                fprintf(stderr, "[xad] invalid --entry value: %s\n", argv[argi]);
                return 2;
            }
            selected_entry = (uint32_t)parsed;
            continue;
        }
        if (strcmp(arg, "--file") == 0) {
            if (argi + 1 >= argc) {
                print_usage();
                return 2;
            }
            selected_file = argv[++argi];
            if (!selected_file || !selected_file[0]) {
                fprintf(stderr, "[xad] invalid --file value\n");
                return 2;
            }
            continue;
        }
        if (strcmp(arg, "--pass") == 0) {
            if (argi + 1 >= argc) {
                print_usage();
                return 2;
            }
            pass_value = argv[++argi];
            if (!pass_value || !pass_value[0]) {
                fprintf(stderr, "[xad] invalid --pass value\n");
                return 2;
            }
            continue;
        }
        if (strcmp(arg, "--recursive") == 0) {
            recursive = 1;
            continue;
        }
        if (strcmp(arg, "--summary") == 0) {
            summary_enabled = 1;
            continue;
        }
        {
            int progress_option_rc = flow_try_handle_progress_option(
                argc, argv, &argi, "xad", &progress_enabled,
                &progress_interval_seconds);
            if (progress_option_rc < 0) {
                return 2;
            }
            if (progress_option_rc > 0) {
                continue;
            }
        }
        if (arg[0] == '-' && arg[1] == '-') {
            print_usage();
            return 2;
        }
        if (!command) {
            command = arg;
        } else if (!input_path) {
            input_path = arg;
        } else if (!output_path) {
            output_path = arg;
        } else {
            print_usage();
            return 2;
        }
    }

    g_max_cycles_override = max_cycles;

    if (!command) {
        print_usage();
        return 2;
    }

    if (strcmp(command, "list") == 0) {
        list_clients = 1;
        if (input_path || output_path) {
            print_usage();
            return 2;
        }
    } else if (strcmp(command, "scan") == 0) {
        if (!input_path || output_path) {
            print_usage();
            return 2;
        }
    } else if (strcmp(command, "contents") == 0) {
        contents_enabled = 1;
        info_enabled = 1;
        if (!input_path || output_path) {
            print_usage();
            return 2;
        }
        if (flow_has_wildcards(input_path)) {
            fprintf(stderr, "[xad] contents does not support wildcard input\n");
            return 2;
        }
    } else if (strcmp(command, "unpack") == 0) {
        if (!input_path) {
            print_usage();
            return 2;
        }
        decrunch_enabled = 1;
    } else {
        print_usage();
        return 2;
    }

    if (output_path && !decrunch_enabled) {
        fprintf(stderr, "[xad] output_file requires unpack command\n");
        return 2;
    }

    if (selected_entry > 0 && !decrunch_enabled) {
        fprintf(stderr, "[xad] --entry requires unpack command\n");
        return 2;
    }

    if (selected_file && !decrunch_enabled) {
        fprintf(stderr, "[xad] --file requires unpack command\n");
        return 2;
    }

    if (selected_entry > 0 && selected_file && selected_file[0]) {
        fprintf(stderr, "[xad] use either --entry or --file, not both\n");
        return 2;
    }

    if (pass_value && !decrunch_enabled) {
        fprintf(stderr, "[xad] --pass requires unpack command\n");
        return 2;
    }

    if (progress_enabled &&
        (decrunch_enabled || list_clients || contents_enabled)) {
        fprintf(stderr, "[xad] --progress is supported only with scan command\n");
        return 2;
    }

    if (list_clients && output_path) {
        print_usage();
        return 2;
    }

    if (!list_clients) {
        if (!flow_prepare_input_pattern(input_path, input_pattern,
                                        sizeof(input_pattern),
                                        &input_is_wildcard)) {
            fprintf(stderr, "[xad] invalid input path: %s\n",
                    input_path ? input_path : "<none>");
            return 2;
        }
        effective_input = input_pattern;
    }

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();

    if (!m68k_embed_init()) {
        fprintf(stderr, "[xad] m68k init failed\n");
        return 1;
    }
    if (!xad_init_library()) {
        fprintf(stderr, "[xad] xadmaster init failed\n");
        return 1;
    }
    xad_set_password(pass_value);

    if (list_clients) {
        return run_xad_list_clients();
    }

    if (input_is_wildcard) {
        xad_wildcard_ctx_t    ctx;
        flow_batch_progress_t progress;
        int                   matched = 0;
        int                   rc = 0;
        double                scan_started_ms = 0.0;
        double                scan_elapsed_ms = 0.0;
        if (contents_enabled) {
            fprintf(stderr, "[xad] contents does not support wildcard input\n");
            return 2;
        }
        if (output_path) {
            fprintf(stderr,
                    "[xad] wildcard input does not support output_file argument\n");
            return 2;
        }
        memset(&ctx, 0, sizeof(ctx));
        memset(&progress, 0, sizeof(progress));
        ctx.decrunch_enabled = decrunch_enabled;
        ctx.info_enabled = info_enabled;
        ctx.selected_entry = selected_entry;
        ctx.selected_file = selected_file;
        ctx.password_supplied = (pass_value && pass_value[0]) ? 1 : 0;
        ctx.progress = progress_enabled ? &progress : NULL;
        if (progress_enabled) {
            if (flow_batch_progress_prepare_for_wildcard(
                    &progress, "xad", "files", "recognized", effective_input,
                    recursive, progress_interval_seconds, 0u) < 0) {
                fprintf(stderr, "[xad] wildcard matched no files: %s\n",
                        effective_input);
                return 1;
            }
        }
        if (!decrunch_enabled)
            scan_started_ms = flow_summary_now_ms();
        if (flow_expand_wildcard_matches_ex(effective_input, run_xad_wildcard_cb,
                                            &ctx, &matched, recursive) != 0 ||
            matched == 0) {
            fprintf(stderr, "[xad] wildcard matched no files: %s\n", effective_input);
            return 1;
        }
        if (progress_enabled) {
            flow_batch_progress_finish(&progress, ctx.recognized_files);
        }
        rc = ctx.any_error ? 1 : 0;
        if (summary_enabled && !decrunch_enabled) {
            flow_metric_item_t summary_items[3];
            scan_elapsed_ms = flow_summary_now_ms() - scan_started_ms;
            summary_items[0].label = "files";
            summary_items[0].value = ctx.scanned_files;
            summary_items[1].label = "recognized";
            summary_items[1].value = ctx.recognized_files;
            summary_items[2].label = "errors";
            summary_items[2].value = ctx.scanned_files >= ctx.recognized_files
                                         ? (ctx.scanned_files - ctx.recognized_files)
                                         : 0u;
            flow_print_scan_summary_line(
                stdout, 2, summary_items,
                sizeof(summary_items) / sizeof(summary_items[0]), scan_elapsed_ms);
        }
        return rc;
    }
    {
        int    rc;
        double scan_started_ms = 0.0;
        double scan_elapsed_ms = 0.0;
        if (!decrunch_enabled)
            scan_started_ms = flow_summary_now_ms();
        rc = run_xad_single(effective_input, output_path, decrunch_enabled,
                            info_enabled, selected_entry, selected_file,
                            (pass_value && pass_value[0]) ? 1 : 0);
        if (summary_enabled && !decrunch_enabled) {
            flow_metric_item_t summary_items[3];
            scan_elapsed_ms = flow_summary_now_ms() - scan_started_ms;
            summary_items[0].label = "files";
            summary_items[0].value = 1u;
            summary_items[1].label = "recognized";
            summary_items[1].value = (rc == 0) ? 1u : 0u;
            summary_items[2].label = "errors";
            summary_items[2].value = (rc == 0) ? 0u : 1u;
            flow_print_scan_summary_line(
                stdout, 2, summary_items,
                sizeof(summary_items) / sizeof(summary_items[0]), scan_elapsed_ms);
        }
        return rc;
    }
}
