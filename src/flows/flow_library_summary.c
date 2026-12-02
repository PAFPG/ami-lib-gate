#include "flow_library_summary.h"

#include "flow_output_utils.h"
#include "flow_path_utils.h"
#include "shim_api.h"

#include <stdio.h>
#include <string.h>
#include "host_platform.h"

typedef struct
{
    const char* flow_name;
    const char* library_name;
    const char* logical_path;
} flow_library_requirement_t;

static const flow_library_requirement_t g_flow_library_requirements[] = {
  {"xvs", "xvs.library", "amiga/libs/xvs.library"},
  {"xfd", "xfdmaster.library", "amiga/libs/xfdmaster.library"},
  {"xad", "xadmaster.library", "amiga/libs/xadmaster.library"},
  {"xpk", "xpkmaster.library", "amiga/libs/xpkmaster.library"},
  {"fileid", "FileID.library", "amiga/libs/FileID.library"},
  {"idm", "Idm.library", "amiga/libs/Idm.library"},
};

static int flow_library_is_required(const char* flow_name,
                                    const char* requirement_flow_name) {
    if (!flow_name || !flow_name[0])
        return 1;
    if (strcmp(flow_name, "id") == 0)
        return strcmp(requirement_flow_name, "xvs") != 0;
    return strcmp(flow_name, requirement_flow_name) == 0;
}

static int flow_host_path_is_regular_file(const char* path) {
    DWORD attributes;

    if (!path || !path[0])
        return 0;
    attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

void flow_print_missing_libraries(FILE* out, const char* flow_name) {
    char   host_path[MAX_PATH * 2];
    char   cpu_logical_path[MAX_PATH * 2];
    char   cpu_host_path[MAX_PATH * 2];
    char   display_path[MAX_PATH * 2];
    size_t i;
    int    missing_count = 0;

    if (!out)
        return;

    for (i = 0; i < sizeof(g_flow_library_requirements) /
                        sizeof(g_flow_library_requirements[0]);
         i++) {
        const flow_library_requirement_t* requirement =
            &g_flow_library_requirements[i];

        if (!flow_library_is_required(flow_name, requirement->flow_name))
            continue;

        flow_amiga_to_host_path(requirement->logical_path, host_path,
                                sizeof(host_path));
        if (flow_host_path_is_regular_file(host_path))
            continue;

        if (flow_should_use_020_library_root() &&
            flow_build_020_library_path(requirement->logical_path,
                                        cpu_logical_path,
                                        sizeof(cpu_logical_path))) {
            flow_amiga_to_host_path(cpu_logical_path, cpu_host_path,
                                    sizeof(cpu_host_path));
            if (flow_host_path_is_regular_file(cpu_host_path))
                continue;
        }

        if (host_path[0] == 0)
            continue;

        if (missing_count == 0) {
            fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), out);
            if (flow_name && flow_name[0])
                fprintf(out, "- Missing libraries for %s flow :\n", flow_name);
            else
                fprintf(out, "- Missing libraries :\n");
            fputs(flow_color_code(FLOW_CLR_RESET), out);
        }
        missing_count++;
        flow_format_host_path_relative(host_path, display_path,
                                       sizeof(display_path));
        fputs(flow_color_code(FLOW_CLR_BRIGHT_RED), out);
        if (flow_name && flow_name[0]) {
            fprintf(out, "  %s: place the file at %s\n", requirement->library_name,
                    display_path[0] ? display_path : "<Amiga root unavailable>");
        } else {
            fprintf(out, "  %s (%s): place the file at %s\n",
                    requirement->library_name, requirement->flow_name,
                    display_path[0] ? display_path : "<Amiga root unavailable>");
        }
        fputs(flow_color_code(FLOW_CLR_RESET), out);
    }

    if (missing_count > 0)
        fputc('\n', out);
}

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

static void fprint_converted_line(FILE* out, const char* text) {
    char converted[2048];
    if (!out)
        return;
    flow_convert_text_for_console(text ? text : "", converted, sizeof(converted));
    fprintf(out, "%s\n", converted);
}

static void print_colored_metric_label(FILE* out, const char* label) {
    if (!out || !label)
        return;
    fprintf(out, "%s%s%s", flow_color_code(flow_table_semantic_color(label)),
            label, flow_color_code(FLOW_CLR_RESET));
}

double flow_summary_now_ms(void) {
    static LARGE_INTEGER freq;
    static int           freq_ready = 0;
    LARGE_INTEGER        counter;

    if (!freq_ready) {
        QueryPerformanceFrequency(&freq);
        freq_ready = 1;
    }
    QueryPerformanceCounter(&counter);
    return ((double)counter.QuadPart * 1000.0) / (double)freq.QuadPart;
}

void flow_print_library_identity_line(FILE* out, const char* label,
                                      uint32_t base, uint16_t ver,
                                      uint16_t rev) {
    char        id_text[256];
    char        line[512];
    const char* identity = NULL;

    if (!out || !label)
        return;

    if (base != 0 &&
        m68k_lib_get_id_string_from_base(base, id_text, sizeof(id_text))) {
        trim_line_end(id_text);
        identity = id_text;
    } else if (ver != 0 || rev != 0) {
        snprintf(line, sizeof(line), "%s %u.%u", label, (unsigned)ver,
                 (unsigned)rev);
        identity = line;
    } else if (strcmp(label, "Idm.library") == 0 &&
               strcmp(m68k_get_cpu_name(), "68000") == 0) {
        snprintf(line, sizeof(line),
                 "%s <run with --cpu 68020 or newer>", label);
        identity = line;
    } else {
        snprintf(line, sizeof(line), "%s <not available>", label);
        identity = line;
    }

    fprint_converted_line(out, identity);
}

void flow_print_library_metric_line(FILE* out, unsigned indent_spaces,
                                    const char*               primary_label,
                                    unsigned                  primary_value,
                                    const flow_metric_item_t* extras,
                                    size_t                    extras_count) {
    const char* primary_color;
    size_t      i;

    if (!out || !primary_label)
        return;

    primary_color = flow_table_semantic_color(primary_label);
    if (!primary_color || !primary_color[0])
        primary_color = flow_table_name_color();

    for (i = 0; i < (size_t)indent_spaces; i++)
        fputc(' ', out);

    fprintf(out, "%s%s%s: %u", flow_color_code(primary_color), primary_label,
            flow_color_code(FLOW_CLR_RESET), primary_value);

    for (i = 0; i < extras_count; i++) {
        fprintf(out, ", ");
        print_colored_metric_label(out, extras[i].label);
        fprintf(out, " %u", extras[i].value);
    }
    fputc('\n', out);
}

void flow_print_scan_summary_line(FILE* out, unsigned indent_spaces,
                                  const flow_metric_item_t* items,
                                  size_t item_count, double elapsed_ms) {
    size_t i;

    if (!out)
        return;

    for (i = 0; i < (size_t)indent_spaces; i++)
        fputc(' ', out);

    fprintf(out, "%sSummary%s: ", flow_color_code(FLOW_CLR_BRIGHT_WHITE),
            flow_color_code(FLOW_CLR_RESET));

    for (i = 0; i < item_count; i++) {
        if (i > 0)
            fputs(", ", out);
        print_colored_metric_label(out, items[i].label ? items[i].label : "value");
        fprintf(out, " %u", items[i].value);
    }

    if (item_count > 0)
        fputs(", ", out);
    print_colored_metric_label(out, "time");
    if (elapsed_ms >= 1000.0) {
        fprintf(out, " %.2f s", elapsed_ms / 1000.0);
    } else {
        fprintf(out, " %.0f ms", elapsed_ms);
    }
    fputc('\n', out);
}
