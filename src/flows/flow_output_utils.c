#include "flow_output_utils.h"

#include "flow_path_utils.h"
#include "ami_lib_gate_version.h"
#include "shim_api.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

uint32_t xfd_get_decrunch_max_cycles(void);

#if defined(__TINYC__)
#define AMI_LIB_GATE_ACTIVE_COMPILER_NAME "TCC"
#elif defined(__clang__)
#define AMI_LIB_GATE_ACTIVE_COMPILER_NAME "clang"
#elif !defined(_WIN32) && defined(__GNUC__)
#define AMI_LIB_GATE_ACTIVE_COMPILER_NAME "GCC"
#else
#define AMI_LIB_GATE_ACTIVE_COMPILER_NAME "unknown compiler"
#endif
#define AMI_LIB_GATE_ACTIVE_BUILD_STRING AMI_LIB_GATE_BUILD_STRING

#if defined(AMI_LIB_GATE_BUILD_ARCH_X64) || defined(__x86_64__)
#define AMI_LIB_GATE_ACTIVE_ARCHITECTURE "x64"
#elif defined(AMI_LIB_GATE_BUILD_ARCH_X86) || defined(__i386__)
#define AMI_LIB_GATE_ACTIVE_ARCHITECTURE "x86"
#elif defined(__aarch64__)
#define AMI_LIB_GATE_ACTIVE_ARCHITECTURE "arm64"
#else
#define AMI_LIB_GATE_ACTIVE_ARCHITECTURE "unknown architecture"
#endif

#if defined(AMI_LIB_GATE_BUILD_OPT_NATIVE)
#define AMI_LIB_GATE_ACTIVE_OPTIMIZATION "native"
#elif defined(AMI_LIB_GATE_BUILD_OPT_SSE2)
#define AMI_LIB_GATE_ACTIVE_OPTIMIZATION "sse2"
#elif defined(AMI_LIB_GATE_BUILD_OPT_SSE42)
#define AMI_LIB_GATE_ACTIVE_OPTIMIZATION "sse42"
#elif defined(AMI_LIB_GATE_BUILD_OPT_AVX2)
#define AMI_LIB_GATE_ACTIVE_OPTIMIZATION "avx2"
#else
#define AMI_LIB_GATE_ACTIVE_OPTIMIZATION "default"
#endif

#if defined(AMI_LIB_GATE_BUILD_FLAVOR_RELEASE)
#define AMI_LIB_GATE_ACTIVE_BUILD_FLAVOR "release"
#elif defined(AMI_LIB_GATE_BUILD_FLAVOR_DEBUG)
#define AMI_LIB_GATE_ACTIVE_BUILD_FLAVOR "debug"
#else
#define AMI_LIB_GATE_ACTIVE_BUILD_FLAVOR "unknown build"
#endif

#define AMI_LIB_GATE_USAGE_BANNER                                                                                                  \
    "AmiLibGate v" AMI_LIB_GATE_VERSION_STRING " build " AMI_LIB_GATE_ACTIVE_BUILD_STRING                                          \
    " (" AMI_LIB_GATE_RELEASE_DATE_STRING "), " AMI_LIB_GATE_ACTIVE_BUILD_FLAVOR                                                   \
    " compilation [" AMI_LIB_GATE_ACTIVE_COMPILER_NAME "; " AMI_LIB_GATE_ACTIVE_ARCHITECTURE "; " AMI_LIB_GATE_ACTIVE_OPTIMIZATION \
    "], MIT License\n"

#define AMI_LIB_GATE_VERSION_LINE                                                         \
    "AmiLibGate v" AMI_LIB_GATE_VERSION_STRING " build " AMI_LIB_GATE_ACTIVE_BUILD_STRING \
    " (" AMI_LIB_GATE_RELEASE_DATE_STRING "), " AMI_LIB_GATE_ACTIVE_BUILD_FLAVOR          \
    " compilation [" AMI_LIB_GATE_ACTIVE_COMPILER_NAME "; " AMI_LIB_GATE_ACTIVE_ARCHITECTURE "; " AMI_LIB_GATE_ACTIVE_OPTIMIZATION "]\n"

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif

#ifndef FLOW_AMIGA_TEXT_CODEPAGE
#define FLOW_AMIGA_TEXT_CODEPAGE 28591u
#endif

#ifndef CP_ACP
#define CP_ACP 0u
#endif

static int      g_flow_color_enabled = 0;
static int      g_flow_result_path_enabled = 1;
#ifdef _WIN32
static UINT     g_flow_console_output_cp = 0;
static UINT     g_flow_saved_output_cp = 0;
static UINT     g_flow_saved_input_cp = 0;
static DWORD    g_flow_saved_mode_out = 0;
static int      g_flow_saved_mode_out_valid = 0;
#endif
static unsigned g_flow_debug_scan_indent = 0u;

static void flow_debug_scan_print_label(const char* flow_name) {
    printf("[%s][debug-scan] ", (flow_name && flow_name[0]) ? flow_name : "flow");
}

static const char* flow_debug_scan_mode_begin_text(const char* mode) {
    if (!mode || !mode[0])
        return "Opened";
    if (strcmp(mode, "archive-probe") == 0)
        return "Opened archive";
    if (strcmp(mode, "archive-entry") == 0)
        return "Inspecting archive entry";
    if (strcmp(mode, "adf-file") == 0)
        return "Opened ADF image";
    if (strcmp(mode, "adf-entry") == 0)
        return "Inspecting ADF entry";
    if (strcmp(mode, "file-scan") == 0)
        return "Opened file";
    if (strcmp(mode, "scan-embedded") == 0)
        return "Opened embedded scan input";
    if (strcmp(mode, "top-level-file") == 0)
        return "Opened input";
    return "Opened";
}

static const char* flow_debug_scan_mode_done_text(const char* mode) {
    if (!mode || !mode[0])
        return "Completed scan";
    if (strcmp(mode, "archive-probe") == 0)
        return "Finished archive probe";
    if (strcmp(mode, "archive-entry") == 0)
        return "Finished archive entry";
    if (strcmp(mode, "adf-file") == 0)
        return "Finished ADF image scan";
    if (strcmp(mode, "adf-entry") == 0)
        return "Finished ADF entry";
    if (strcmp(mode, "file-scan") == 0)
        return "Finished file scan";
    if (strcmp(mode, "top-level-file") == 0)
        return "Finished input scan";
    if (strcmp(mode, "scan-embedded") == 0)
        return "Finished embedded scan";
    if (strcmp(mode, "scan") == 0)
        return "Finished scan";
    if (strcmp(mode, "contents") == 0)
        return "Finished contents scan";
    return "Finished step";
}

static const char* flow_debug_scan_component_label(const char* mode) {
    if (!mode || !mode[0])
        return "scan";
    if (strcmp(mode, "xad") == 0 || strcmp(mode, "xad-host") == 0 ||
        strcmp(mode, "xad-getinfo") == 0 || strcmp(mode, "xad-recog") == 0)
        return "xad";
    if (strcmp(mode, "internal-adf") == 0 || strcmp(mode, "adf-entry") == 0)
        return "adf";
    if (strcmp(mode, "xvs") == 0 || strcmp(mode, "xvs/xad") == 0)
        return "xvs";
    if (strcmp(mode, "xpk") == 0 || strcmp(mode, "xpk-examine") == 0)
        return "xpk";
    if (strcmp(mode, "host-file") == 0 || strcmp(mode, "fallback-buffer") == 0 ||
        strcmp(mode, "read-error") == 0 || strcmp(mode, "write-error") == 0 ||
        strcmp(mode, "embedded-matches") == 0)
        return "host";
    if (strcmp(mode, "raw") == 0 || strcmp(mode, "scan-error") == 0 ||
        strcmp(mode, "internal-error") == 0 || strcmp(mode, "invalid") == 0 ||
        strcmp(mode, "not-recognized") == 0 || strcmp(mode, "missing-input") == 0)
        return "scan";
    if (strncmp(mode, "xfd:", 4) == 0 || strcmp(mode, "xfd") == 0)
        return "xfd";
    return mode;
}

static int flow_debug_scan_is_meaningful_mode_detail(const char* mode) {
    if (!mode || !mode[0])
        return 0;
    if (strcmp(mode, "xad") == 0 || strcmp(mode, "xad-host") == 0 ||
        strcmp(mode, "xad-getinfo") == 0 || strcmp(mode, "xad-recog") == 0 ||
        strcmp(mode, "internal-adf") == 0 || strcmp(mode, "xvs") == 0 ||
        strcmp(mode, "xvs/xad") == 0 || strcmp(mode, "xpk") == 0 ||
        strcmp(mode, "xpk-examine") == 0 || strcmp(mode, "host-file") == 0 ||
        strcmp(mode, "fallback-buffer") == 0 || strcmp(mode, "read-error") == 0 ||
        strcmp(mode, "write-error") == 0 ||
        strcmp(mode, "embedded-matches") == 0 || strcmp(mode, "raw") == 0 ||
        strcmp(mode, "scan-error") == 0 || strcmp(mode, "internal-error") == 0 ||
        strcmp(mode, "invalid") == 0 || strcmp(mode, "not-recognized") == 0 ||
        strcmp(mode, "missing-input") == 0 ||
        strcmp(mode, "archive-entry") == 0 || strcmp(mode, "adf-entry") == 0)
        return 0;
    return 1;
}

static void flow_debug_scan_format_step_message(const char* stage,
                                                const char* mode, char* out,
                                                size_t out_size) {
    const char* effective_stage = (stage && stage[0]) ? stage : "work";
    const char* effective_mode = (mode && mode[0]) ? mode : "";

    if (!out || out_size == 0u)
        return;

    if (strcmp(effective_stage, "read-host") == 0) {
        if (strcmp(effective_mode, "read-error") == 0)
            snprintf(out, out_size, "Failed to read input from host");
        else if (strcmp(effective_mode, "fallback-buffer") == 0)
            snprintf(out, out_size, "Read input for fallback scan");
        else
            snprintf(out, out_size, "Read input from host");
        return;
    }

    if (strcmp(effective_stage, "recognition") == 0) {
        snprintf(out, out_size, "Tested file type");
        return;
    }
    if (strcmp(effective_stage, "getinfo-probe") == 0) {
        snprintf(out, out_size, "Fetched archive metadata");
        return;
    }
    if (strcmp(effective_stage, "archive-list-probe") == 0) {
        snprintf(out, out_size, "Tested archive type");
        return;
    }
    if (strcmp(effective_stage, "archive-list-fill") == 0) {
        snprintf(out, out_size, "Enumerated archive entries");
        return;
    }
    if (strcmp(effective_stage, "archive-extract") == 0) {
        snprintf(out, out_size, "Extracted archive entries");
        return;
    }
    if (strcmp(effective_stage, "archive-overhead") == 0) {
        snprintf(out, out_size, "Archive bookkeeping");
        return;
    }
    if (strcmp(effective_stage, "archive-probe") == 0) {
        if (strcmp(effective_mode, "depth=0-disabled") == 0)
            snprintf(out, out_size, "Skipped archive descent because depth=0");
        else if (strcmp(effective_mode, "recognized-skip") == 0)
            snprintf(out, out_size,
                     "Skipped archive descent after direct recognition");
        else if (strcmp(effective_mode, "not-archive") == 0)
            snprintf(out, out_size, "Input is not an archive");
        else
            snprintf(out, out_size, "Archive probe");
        return;
    }
    if (strcmp(effective_stage, "buffer-scan") == 0 ||
        strcmp(effective_stage, "file-buffer-scan") == 0) {
        const char* buffer_label = strcmp(effective_stage, "file-buffer-scan") == 0
                                       ? "file buffer"
                                       : "buffer";
        if (strcmp(effective_mode, "scan-error") == 0)
            snprintf(out, out_size, "Failed to scan %s", buffer_label);
        else if (strcmp(effective_mode, "raw") == 0)
            snprintf(out, out_size, "Scanned %s as raw data", buffer_label);
        else if (flow_debug_scan_is_meaningful_mode_detail(effective_mode))
            snprintf(out, out_size, "Scanned %s as %s", buffer_label, effective_mode);
        else
            snprintf(out, out_size, "Scanned %s", buffer_label);
        return;
    }
    if (strcmp(effective_stage, "buffer-recognition") == 0) {
        if (strcmp(effective_mode, "scan-error") == 0)
            snprintf(out, out_size, "Failed to recognize buffer format");
        else if (strcmp(effective_mode, "internal-error") == 0)
            snprintf(out, out_size, "Internal error during buffer recognition");
        else if (flow_debug_scan_is_meaningful_mode_detail(effective_mode))
            snprintf(out, out_size, "Recognized buffer format as %s", effective_mode);
        else
            snprintf(out, out_size, "Recognized buffer format");
        return;
    }
    if (strcmp(effective_stage, "embedded-scan") == 0 ||
        strcmp(effective_stage, "embedded-scan-retry") == 0) {
        const char* prefix = strcmp(effective_stage, "embedded-scan-retry") == 0
                                 ? "Retried embedded scan"
                                 : "Scanned embedded stream";
        if (flow_debug_scan_is_meaningful_mode_detail(effective_mode))
            snprintf(out, out_size, "%s (%s)", prefix, effective_mode);
        else
            snprintf(out, out_size, "%s", prefix);
        return;
    }
    if (strcmp(effective_stage, "write-output") == 0) {
        if (strcmp(effective_mode, "write-error") == 0)
            snprintf(out, out_size, "Failed to write output");
        else
            snprintf(out, out_size, "Wrote output");
        return;
    }
    if (strcmp(effective_stage, "range-check") == 0 ||
        strcmp(effective_stage, "buffer-layout") == 0) {
        snprintf(out, out_size, "Rejected input due to invalid size or layout");
        return;
    }
    if (strcmp(effective_stage, "nested-dispatch") == 0) {
        snprintf(out, out_size, "Descended into nested container");
        return;
    }
    if (strcmp(effective_stage, "bootblock-scan") == 0) {
        snprintf(out, out_size, "Scanned bootblock");
        return;
    }
    if (strcmp(effective_stage, "sector-scan") == 0) {
        snprintf(out, out_size, "Scanned sectors");
        return;
    }
    if (strcmp(effective_stage, "adf-list-probe") == 0) {
        snprintf(out, out_size, "Tested ADF filesystem");
        return;
    }
    if (strcmp(effective_stage, "adf-list-fill") == 0) {
        snprintf(out, out_size, "Enumerated ADF files");
        return;
    }
    if (strcmp(effective_stage, "adf-extract") == 0) {
        snprintf(out, out_size, "Extracted ADF files");
        return;
    }
    if (strcmp(effective_stage, "adf-overhead") == 0) {
        snprintf(out, out_size, "ADF bookkeeping");
        return;
    }
    if (strcmp(effective_stage, "arg-check") == 0) {
        snprintf(out, out_size, "Argument validation");
        return;
    }
    if (strcmp(effective_stage, "stat-input") == 0) {
        if (strcmp(effective_mode, "read-error") == 0)
            snprintf(out, out_size, "Failed to read file metadata");
        else
            snprintf(out, out_size, "Read file metadata");
        return;
    }
    if (strcmp(effective_stage, "examine-file") == 0) {
        if (strcmp(effective_mode, "not-recognized") == 0)
            snprintf(out, out_size, "Input not recognized");
        else if (flow_debug_scan_is_meaningful_mode_detail(effective_mode))
            snprintf(out, out_size, "Examined file as %s", effective_mode);
        else
            snprintf(out, out_size, "Examined file");
        return;
    }
    if (strcmp(effective_stage, "entry-overhead") == 0 ||
        strcmp(effective_stage, "file-overhead") == 0 ||
        strcmp(effective_stage, "dispatch-overhead") == 0 ||
        strcmp(effective_stage, "scan-overhead") == 0) {
        snprintf(out, out_size, "Bookkeeping");
        return;
    }

    if (flow_debug_scan_is_meaningful_mode_detail(effective_mode))
        snprintf(out, out_size, "%s (%s)", effective_stage, effective_mode);
    else
        snprintf(out, out_size, "%s", effective_stage);
}

double flow_debug_scan_now_ms(void) {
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

static void flow_debug_scan_print_indent(unsigned indent) {
    unsigned i;

    for (i = 0; i < indent; i++)
        fputs("  ", stdout);
}

void flow_debug_scan_begin(const char* flow_name, const char* path,
                           const char* mode) {
    if (!g_debug_scan_enabled)
        return;

    flow_debug_scan_print_indent(g_flow_debug_scan_indent);
    flow_debug_scan_print_label(flow_name);
    printf("%s ", flow_debug_scan_mode_begin_text(mode));
    flow_print_converted_text((path && path[0]) ? path : "<unknown>");
    putchar('\n');
    g_flow_debug_scan_indent++;
}

void flow_debug_scan_step(const char* stage, const char* mode,
                          double elapsed_ms) {
    char message[160];

    if (!g_debug_scan_enabled)
        return;

    flow_debug_scan_format_step_message(stage, mode, message, sizeof(message));
    flow_debug_scan_print_indent(g_flow_debug_scan_indent);
    printf("%s: %s [%.2f ms]\n", flow_debug_scan_component_label(mode), message,
           elapsed_ms);
}

void flow_debug_scan_done(const char* flow_name, const char* path,
                          const char* mode, double total_ms) {
    (void)path;

    if (!g_debug_scan_enabled)
        return;

    if (g_flow_debug_scan_indent > 0u)
        g_flow_debug_scan_indent--;
    flow_debug_scan_print_indent(g_flow_debug_scan_indent);
    flow_debug_scan_print_label(flow_name);
    printf("%s [%.2f ms]\n", flow_debug_scan_mode_done_text(mode), total_ms);
}

#ifdef _WIN32
static int flow_is_console_handle(HANDLE h) {
    DWORD mode = 0;
    if (h == INVALID_HANDLE_VALUE || h == NULL)
        return 0;
    return GetConsoleMode(h, &mode) ? 1 : 0;
}

static void flow_emit_console_ansi_reset(HANDLE h) {
    DWORD mode;
    DWORD written = 0;
    if (h == INVALID_HANDLE_VALUE || h == NULL)
        return;
    if (!GetConsoleMode(h, &mode))
        return;
    if ((mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) == 0)
        return;
    WriteConsoleA(h, "\x1b[0m", 4u, &written, NULL);
}

static void flow_restore_console_settings(void) {
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);

    if (g_flow_color_enabled) {
        flow_emit_console_ansi_reset(h_out);
    }

    if (g_flow_saved_mode_out_valid && h_out != INVALID_HANDLE_VALUE &&
        h_out != NULL) {
        SetConsoleMode(h_out, g_flow_saved_mode_out);
    }
    if (g_flow_saved_output_cp != 0) {
        SetConsoleOutputCP(g_flow_saved_output_cp);
    }
    if (g_flow_saved_input_cp != 0) {
        SetConsoleCP(g_flow_saved_input_cp);
    }
}

#endif

static int flow_is_plain_ascii_text(const char* input) {
    const unsigned char* p = (const unsigned char*)(input ? input : "");
    while (*p) {
        if (*p >= 0x80u)
            return 0;
        p++;
    }
    return 1;
}

void flow_set_color_enabled(int enabled) {
    g_flow_color_enabled = enabled ? 1 : 0;
}

int flow_is_color_enabled(void) { return g_flow_color_enabled; }

void flow_set_result_path_enabled(int enabled) {
    g_flow_result_path_enabled = enabled ? 1 : 0;
}

int flow_is_result_path_enabled(void) { return g_flow_result_path_enabled; }

int flow_auto_detect_color_enabled(void) {
    const char* no_color = getenv("NO_COLOR");
#ifndef _WIN32
    return !(no_color && no_color[0]) && isatty(STDOUT_FILENO) && isatty(STDERR_FILENO);
#else
    HANDLE      h_out;
    HANDLE      h_err;

    if (no_color && no_color[0]) {
        return 0;
    }

    h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    h_err = GetStdHandle(STD_ERROR_HANDLE);

    if (!flow_is_console_handle(h_out)) {
        return 0;
    }

    if (!flow_is_console_handle(h_err)) {
        return 0;
    }

    return 1;
#endif
}

int flow_parse_u32_value(const char* text, uint32_t* out_value,
                         int allow_zero) {
    char*         endp = NULL;
    unsigned long parsed;

    if (out_value)
        *out_value = 0u;
    if (!text || !text[0] || !out_value)
        return 0;

    parsed = strtoul(text, &endp, 10);
    if (!endp || *endp != 0)
        return 0;
    if (!allow_zero && parsed == 0ul)
        return 0;
    if (parsed > 0xFFFFFFFFul)
        return 0;

    *out_value = (uint32_t)parsed;
    return 1;
}

int flow_parse_cycles_value(const char* text, uint32_t* out_cycles) {
    char*              endp = NULL;
    double             value;
    double             multiplier = 1.0;
    double             scaled;
    unsigned long long rounded;

    if (out_cycles)
        *out_cycles = 0u;
    if (!text || !text[0] || !out_cycles)
        return 0;

    value = strtod(text, &endp);
    if (endp == text || value <= 0.0)
        return 0;

    if (*endp != '\0') {
        if (endp[1] != '\0')
            return 0;
        switch ((char)tolower((unsigned char)endp[0])) {
            case 'k':
                multiplier = 1000.0;
                break;
            case 'm':
                multiplier = 1000000.0;
                break;
            case 'g':
                multiplier = 1000000000.0;
                break;
            default:
                return 0;
        }
    }

    scaled = value * multiplier;
    if (scaled < 1.0 || scaled > 4294967295.0)
        return 0;

    rounded = (unsigned long long)(scaled + 0.5);
    if (rounded == 0ull || rounded > 4294967295ull)
        return 0;

    *out_cycles = (uint32_t)rounded;
    return 1;
}

int flow_progress_value_looks_numeric(const char* text) {
    unsigned char ch;

    if (!text || !text[0])
        return 0;
    ch = (unsigned char)text[0];
    return (ch >= (unsigned char)'0' && ch <= (unsigned char)'9') ||
           ch == (unsigned char)'.';
}

int flow_parse_progress_seconds(const char* text, double* out_seconds) {
    char*  endp = NULL;
    double value;

    if (out_seconds)
        *out_seconds = 0.0;
    if (!text || !text[0] || !out_seconds)
        return 0;

    value = strtod(text, &endp);
    if (endp == text || !endp || *endp != 0 || value <= 0.0)
        return 0;

    *out_seconds = value;
    return 1;
}

int flow_try_handle_progress_option(int argc, char** argv, int* argi,
                                    const char* scope_name,
                                    int*        progress_enabled,
                                    double*     progress_interval_seconds) {
    const char* arg;
    const char* scope = (scope_name && scope_name[0]) ? scope_name : "flow";

    if (!argv || !argi || *argi < 0 || *argi >= argc)
        return 0;

    arg = argv[*argi];
    if (!arg || strcmp(arg, "--progress") != 0)
        return 0;

    if (progress_enabled)
        *progress_enabled = 1;

    if (progress_interval_seconds && *progress_interval_seconds <= 0.0)
        *progress_interval_seconds = 5.0;

    if ((*argi + 1) < argc && argv[*argi + 1] && argv[*argi + 1][0] &&
        argv[*argi + 1][0] != '-') {
        double parsed_progress_seconds = 0.0;
        if (flow_parse_progress_seconds(argv[*argi + 1],
                                        &parsed_progress_seconds)) {
            if (progress_interval_seconds)
                *progress_interval_seconds = parsed_progress_seconds;
            *argi += 1;
            return 1;
        }
        if (flow_progress_value_looks_numeric(argv[*argi + 1])) {
            fprintf(stderr, "[%s] invalid --progress value: %s\n", scope,
                    argv[*argi + 1]);
            return -1;
        }
    }

    return 1;
}

int flow_try_handle_runtime_option(int argc, char** argv, int* argi,
                                   const char* scope_name) {
    const char* arg;
    const char* scope = (scope_name && scope_name[0]) ? scope_name : "main";

    if (!argv || !argi || *argi < 0 || *argi >= argc)
        return 0;

    arg = argv[*argi];
    if (!arg)
        return 0;

    if (strncmp(arg, "--amiga=", 8) == 0) {
        const char* value = arg + 8;
        if (!flow_set_amiga_root_host(value)) {
            fprintf(stderr, "[%s] invalid --amiga directory: %s\n", scope,
                    value[0] ? value : "<empty>");
            return -1;
        }
        return 1;
    }

    if (strcmp(arg, "--amiga") == 0) {
        const char* value;
        if ((*argi + 1) >= argc) {
            fprintf(stderr, "[%s] missing --amiga value\n", scope);
            return -1;
        }
        value = argv[*argi + 1];
        if (!flow_set_amiga_root_host(value)) {
            fprintf(stderr, "[%s] invalid --amiga directory: %s\n", scope,
                    value && value[0] ? value : "<empty>");
            return -1;
        }
        *argi += 1;
        return 1;
    }

    if (strcmp(arg, "--cpu") == 0) {
        if ((*argi + 1) >= argc) {
            fprintf(stderr, "[%s] missing --cpu value\n", scope);
            return -1;
        }
        if (!m68k_set_cpu_name(argv[*argi + 1])) {
            fprintf(stderr,
                    "[%s] invalid --cpu value: %s (supported: 68000, "
                    "68020, 68030, 68040)\n",
                    scope, argv[*argi + 1]);
            return -1;
        }
        *argi += 1;
        return 1;
    }

    if (strcmp(arg, "--mem") == 0) {
        uint32_t mem_mb = 0u;
        uint32_t min_mb = RAM_SIZE_MIN_MB;
        uint32_t max_mb = RAM_SIZE_MAX_MB;
        if ((*argi + 1) >= argc) {
            fprintf(stderr, "[%s] missing --mem value\n", scope);
            return -1;
        }
        m68k_get_ram_size_limits_megabytes(&min_mb, &max_mb);
        if (!m68k_parse_ram_size_megabytes(argv[*argi + 1], &mem_mb) ||
            !m68k_set_ram_size_megabytes(mem_mb)) {
            fprintf(stderr,
                    "[%s] invalid --mem value: %s (expected MB in range %u..%u)\n",
                    scope, argv[*argi + 1], (unsigned)min_mb, (unsigned)max_mb);
            return -1;
        }
        *argi += 1;
        return 1;
    }

    if (strcmp(arg, "--output-dir") == 0) {
        const char* value;
        if ((*argi + 1) >= argc) {
            fprintf(stderr, "[%s] missing --output-dir value\n", scope);
            return -1;
        }
        value = argv[*argi + 1];
        if (!value || !value[0]) {
            fprintf(stderr, "[%s] invalid --output-dir value\n", scope);
            return -1;
        }
        if (!ensure_directory_recursive_host(value)) {
            fprintf(stderr, "[%s] cannot create --output-dir: %s\n", scope, value);
            return -1;
        }
        snprintf(g_output_dir_host, sizeof(g_output_dir_host) - 1u, "%s", value);
        g_output_dir_host[sizeof(g_output_dir_host) - 1u] = 0;
        *argi += 1;
        return 1;
    }

    return 0;
}

int flow_try_handle_common_flow_option(int argc, char** argv, int* argi,
                                       const char* scope_name,
                                       int*        color_enabled,
                                       uint32_t*   max_cycles) {
    const char* arg;
    const char* scope = (scope_name && scope_name[0]) ? scope_name : "main";

    if (!argv || !argi || *argi < 0 || *argi >= argc)
        return 0;

    arg = argv[*argi];
    if (!arg)
        return 0;

    if (strcmp(arg, "--trace") == 0) {
        g_trace_enabled = 1;
        return 1;
    }

    if (strcmp(arg, "--verbose") == 0) {
        g_verbose_enabled = 1;
        return 1;
    }

    if (strcmp(arg, "--debug-scan") == 0) {
        g_debug_scan_enabled = 1;
        return 1;
    }

    if (strcmp(arg, "--ignore-missing-lvo") == 0) {
        g_ignore_missing_lvo = 1;
        return 1;
    }

    if (strcmp(arg, "--color") == 0) {
        if (color_enabled)
            *color_enabled = 1;
        return 1;
    }

    if (strcmp(arg, "--no-color") == 0) {
        if (color_enabled)
            *color_enabled = 0;
        return 1;
    }

    if (strcmp(arg, "--no-max-cycles") == 0) {
        g_no_max_cycles = 1;
        if (max_cycles)
            *max_cycles = 0u;
        return 1;
    }

    if (strcmp(arg, "--max-cycles") == 0) {
        uint32_t parsed = 0u;
        if (!max_cycles)
            return 0;
        if ((*argi + 1) >= argc) {
            fprintf(stderr, "[%s] missing --max-cycles value\n", scope);
            return -1;
        }
        if (!flow_parse_cycles_value(argv[*argi + 1], &parsed)) {
            fprintf(stderr, "[%s] invalid --max-cycles value: %s\n", scope,
                    argv[*argi + 1]);
            return -1;
        }
        g_no_max_cycles = 0;
        *max_cycles = parsed;
        *argi += 1;
        return 1;
    }

    return 0;
}

void flow_enable_ansi_colors(void) {
#ifdef _WIN32
    static int setup_done = 0;
    static int restore_registered = 0;
    HANDLE     h_out;
    if (!setup_done) {
        setup_done = 1;

        if (g_flow_saved_output_cp == 0) {
            UINT cp = GetConsoleOutputCP();
            g_flow_saved_output_cp = cp ? cp : CP_ACP;
        }
        if (g_flow_saved_input_cp == 0) {
            UINT cp = GetConsoleCP();
            g_flow_saved_input_cp = cp ? cp : CP_ACP;
        }

        h_out = GetStdHandle(STD_OUTPUT_HANDLE);

        if (h_out != INVALID_HANDLE_VALUE && h_out != NULL) {
            g_flow_saved_mode_out_valid =
                GetConsoleMode(h_out, &g_flow_saved_mode_out) ? 1 : 0;
        }

        if (!restore_registered) {
            atexit(flow_restore_console_settings);
            restore_registered = 1;
        }

        if (SetConsoleOutputCP(CP_UTF8)) {
            g_flow_console_output_cp = CP_UTF8;
        } else {
            UINT cp = GetConsoleOutputCP();
            g_flow_console_output_cp = cp ? cp : CP_ACP;
        }
        SetConsoleCP(CP_UTF8);
    }

    h_out = GetStdHandle(STD_OUTPUT_HANDLE);

    if (!g_flow_color_enabled)
        return;

    if (h_out != INVALID_HANDLE_VALUE && h_out != NULL) {
        DWORD mode;
        if (GetConsoleMode(h_out, &mode)) {
            SetConsoleMode(h_out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
    }
#endif
}

void flow_format_progress_bar(unsigned percent, char* out, size_t out_size) {
    enum
    {
        FLOW_PROGRESS_BAR_WIDTH = 20
    };
    unsigned fill;
    unsigned i;

    if (!out || out_size == 0u)
        return;

    if (out_size < (size_t)(FLOW_PROGRESS_BAR_WIDTH + 1)) {
        out[0] = 0;
        return;
    }

    if (percent > 100u)
        percent = 100u;

    fill = (percent * FLOW_PROGRESS_BAR_WIDTH) / 100u;
    if (fill > FLOW_PROGRESS_BAR_WIDTH)
        fill = FLOW_PROGRESS_BAR_WIDTH;

    for (i = 0; i < FLOW_PROGRESS_BAR_WIDTH; i++)
        out[i] = (i < fill) ? 'o' : '.';
    out[FLOW_PROGRESS_BAR_WIDTH] = 0;
}

static void flow_emit_batch_progress_line(const flow_batch_progress_t* progress,
                                          unsigned                     metric_total) {
    char        bar[21];
    unsigned    percent;
    const char* flow_name;
    const char* item_label;
    const char* metric_label;

    if (!progress || !progress->enabled || progress->total_items == 0u)
        return;

    percent = (progress->processed_items * 100u) / progress->total_items;
    if (progress->processed_items >= progress->total_items)
        percent = 100u;
    flow_name = (progress->flow_name && progress->flow_name[0])
                    ? progress->flow_name
                    : "flow";
    item_label = (progress->item_label && progress->item_label[0])
                     ? progress->item_label
                     : "items";
    metric_label = (progress->metric_label && progress->metric_label[0])
                       ? progress->metric_label
                       : "completed";
    flow_format_progress_bar(percent, bar, sizeof(bar));
    fprintf(stderr, "%s: [%s] %3u%% | scanned %u/%u %s, %s %u\n", flow_name, bar,
            percent, progress->processed_items, progress->total_items, item_label,
            metric_label, metric_total);
}

void flow_batch_progress_print_counting(const char* flow_name,
                                        const char* item_label) {
    const char* display_flow_name =
        (flow_name && flow_name[0]) ? flow_name : "flow";
    const char* display_item_label =
        (item_label && item_label[0]) ? item_label : "items";

    fprintf(stderr, "%s: Counting %s to be scanned...\n", display_flow_name,
            display_item_label);
}

int flow_batch_progress_prepare_for_wildcard(
    flow_batch_progress_t* progress, const char* flow_name,
    const char* item_label, const char* metric_label, const char* pattern,
    int recursive, double interval_seconds, unsigned metric_total) {
    int counted_items = 0;

    if (progress)
        memset(progress, 0, sizeof(*progress));

    if (!pattern || !pattern[0])
        return -1;

    flow_batch_progress_print_counting(flow_name, item_label);
    if (flow_count_wildcard_matches_ex(pattern, &counted_items, recursive) != 0)
        return -1;

    if (progress && counted_items > 0) {
        flow_batch_progress_begin(progress, flow_name, item_label, metric_label,
                                  (unsigned)counted_items, interval_seconds,
                                  metric_total);
    }

    return counted_items;
}

void flow_batch_progress_begin(flow_batch_progress_t* progress,
                               const char* flow_name, const char* item_label,
                               const char* metric_label, unsigned total_items,
                               double interval_seconds, unsigned metric_total) {
    if (!progress || total_items == 0u)
        return;

    memset(progress, 0, sizeof(*progress));
    progress->enabled = 1;
    progress->interval_ms = interval_seconds * 1000.0;
    if (progress->interval_ms < 1.0)
        progress->interval_ms = 1.0;
    progress->next_emit_ms = (double)GetTickCount() + progress->interval_ms;
    progress->total_items = total_items;
    progress->flow_name = flow_name;
    progress->item_label = item_label;
    progress->metric_label = metric_label;
    flow_emit_batch_progress_line(progress, metric_total);
}

void flow_batch_progress_advance(flow_batch_progress_t* progress,
                                 unsigned               metric_total) {
    double now_ms;

    if (!progress || !progress->enabled)
        return;

    if (progress->processed_items < progress->total_items)
        progress->processed_items++;

    now_ms = (double)GetTickCount();
    if (progress->processed_items >= progress->total_items ||
        now_ms < progress->next_emit_ms)
        return;

    flow_emit_batch_progress_line(progress, metric_total);
    progress->next_emit_ms = now_ms + progress->interval_ms;
}

void flow_batch_progress_finish(flow_batch_progress_t* progress,
                                unsigned               metric_total) {
    if (!progress || !progress->enabled)
        return;

    progress->processed_items = progress->total_items;
    flow_emit_batch_progress_line(progress, metric_total);
}

void flow_print_version(FILE* out) {
    fputs(AMI_LIB_GATE_VERSION_LINE, out ? out : stdout);
}

void flow_print_usage_banner(FILE* out) {
    FILE* target = out ? out : stderr;
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), target);
    fputs(
        " ___  _   ___ ___  ___\n"
        "| _ \\/_\\ | __| _ \\/ __|\n"
        "|  _/ _ \\| _||  _/ (_ |\n"
        "|_|/_/ \\_\\_| |_|  \\___|.pl proudly presents\n\n",
        target);

    fputs(flow_color_code(FLOW_CLR_YELLOW), target);
    fputs(AMI_LIB_GATE_USAGE_BANNER, target);
    fputs(flow_color_code(FLOW_CLR_RESET), target);
    fputs(
        "Vibe-coded by ZeeWolf (zeewolf16@gmail.com) of Polish Amiga Floppy "
        "Preservation Group\n\n",
        target);
    fputs(flow_color_code(FLOW_CLR_GREEN), target);
    fputs("Harness XAD, XFD, XPK, XVS, FileID, Idm (and more!) Amiga libraries directly from " HOST_PLATFORM_NAME " !\n\n",
          target);
    fputs(flow_color_code(FLOW_CLR_RESET), target);
}

static void format_cycles_short(uint32_t cycles, char* out, size_t out_size) {
    uint32_t unit = 1000000u;
    char     suffix = 'M';
    uint32_t whole;
    uint32_t rem;
    uint32_t tenths;

    if (!out || out_size == 0u)
        return;
    out[0] = 0;

    if (cycles >= 1000000000u) {
        unit = 1000000000u;
        suffix = 'G';
    }

    whole = cycles / unit;
    rem = cycles % unit;
    tenths = (uint32_t)((((unsigned long long)rem * 10ull) +
                         (unsigned long long)(unit / 2u)) /
                        (unsigned long long)unit);
    if (tenths >= 10u) {
        whole += 1u;
        tenths = 0u;
    }

    if (tenths == 0u) {
        snprintf(out, out_size, "%u%c", (unsigned)whole, suffix);
    } else {
        snprintf(out, out_size, "%u.%u%c", (unsigned)whole, (unsigned)tenths,
                 suffix);
    }
}

void flow_print_common_usage_options(FILE* out) {
    FILE*    target = out ? out : stderr;
    uint32_t def_cycles = xfd_get_decrunch_max_cycles();
    uint32_t def_mem_mb = m68k_get_ram_size_megabytes();
    char     def_cycles_short[32];

    format_cycles_short(def_cycles, def_cycles_short, sizeof(def_cycles_short));

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), target);
    fprintf(target, "- Common options :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), target);
    fprintf(target, "  --amiga DIR           use DIR as the Amiga files root\n");
    fprintf(target,
            "  --cpu MODEL           set CPU model (68000, 68020, 68030, 68040)\n");
    fprintf(target, "                          default: 68000\n");
    fprintf(target, "  --mem MB              set emulated 68k RAM size in MB\n");
    fprintf(target, "                          68000: %u..%u, 68020+: %u..%u\n",
            (unsigned)RAM_SIZE_MIN_MB, (unsigned)RAM_SIZE_MAX_MB_68000_68010,
            (unsigned)RAM_SIZE_MIN_MB, (unsigned)RAM_SIZE_MAX_MB_68020_PLUS);
    fprintf(target, "                          default: %u MB\n",
            (unsigned)def_mem_mb);
    fprintf(target, "  --output-dir DIR      put default output files into DIR\n");
    fprintf(target, "  --trace               enable internal trace diagnostics\n");
    fprintf(target, "  --verbose             display additional flow information\n");
    fprintf(target,
            "  --debug-scan          print nested scan timings where applicable\n");
    fprintf(target,
            "  --ignore-missing-lvo  continue past unimplemented library calls\n");
    fprintf(target, "  --color               force ANSI color output\n");
    fprintf(target, "  --no-color            disable ANSI color output\n");
    fprintf(target, "  --max-cycles N[K|M|G] set the 68k cycle budget\n");
    fprintf(target, "                          default: %u (%s)\n",
            (unsigned)def_cycles, def_cycles_short);
    fprintf(target, "  --no-max-cycles       disable the 68k cycle budget (risk of freezing)\n\n");
}

void flow_force_ansi_reset_now(void) {
#ifndef _WIN32
    if (g_flow_color_enabled && isatty(STDOUT_FILENO)) fputs("\x1b[0m", stdout);
#else
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!g_flow_color_enabled)
        return;
    flow_emit_console_ansi_reset(h_out);
#endif
}

const char* flow_color_code(const char* code) {
    if (!g_flow_color_enabled)
        return "";
    return code ? code : "";
}

size_t flow_strip_ansi_bytes(const uint8_t* src, size_t len, char* out,
                             size_t out_size, unsigned flags) {
    size_t i = 0;
    size_t o = 0;

    if (!out || out_size == 0)
        return 0;
    out[0] = 0;
    if (!src || len == 0)
        return 0;

    while (i < len && src[i] != 0 && (o + 1u) < out_size) {
        if (src[i] == 0x1Bu || src[i] == 0x9Bu) {
            size_t        j = i + 1u;
            unsigned long csi_first_param = 0ul;
            int           csi_have_param = 0;
            int           csi_single_param = 1;
            uint8_t       introducer = src[i];
            uint8_t       final = 0u;

            if (introducer == 0x1Bu) {
                if (j >= len || src[j] == 0) {
                    i += 1u;
                    continue;
                }

                if (src[j] == '[') {
                    j++;
                    while (j < len && src[j] != 0) {
                        uint8_t c = src[j];
                        if (c >= '0' && c <= '9') {
                            if (csi_single_param) {
                                csi_first_param =
                                    (csi_first_param * 10ul) + (unsigned long)(c - '0');
                                csi_have_param = 1;
                            }
                            j++;
                            continue;
                        }
                        if (c == ';') {
                            csi_single_param = 0;
                            j++;
                            continue;
                        }
                        if (c >= 0x40u && c <= 0x7Eu) {
                            final = c;
                            j++;
                            break;
                        }
                        j++;
                    }
                } else if (src[j] == ']') {
                    j++;
                    while (j < len && src[j] != 0) {
                        if (src[j] == 0x07u) {
                            j++;
                            break;
                        }
                        if (src[j] == 0x1Bu && (j + 1u) < len && src[j + 1u] == '\\') {
                            j += 2u;
                            break;
                        }
                        j++;
                    }
                } else {
                    j += 1u;
                    final = src[i + 1u];
                }
            } else {
                while (j < len && src[j] != 0) {
                    uint8_t c = src[j];
                    if (c >= '0' && c <= '9') {
                        if (csi_single_param) {
                            csi_first_param =
                                (csi_first_param * 10ul) + (unsigned long)(c - '0');
                            csi_have_param = 1;
                        }
                        j++;
                        continue;
                    }
                    if (c == ';') {
                        csi_single_param = 0;
                        j++;
                        continue;
                    }
                    if (c >= 0x40u && c <= 0x7Eu) {
                        final = c;
                        j++;
                        break;
                    }
                    j++;
                }
            }

            if ((flags & FLOW_ANSI_STRIP_EXPAND_CUF) != 0u && final == 'C') {
                unsigned long count =
                    (csi_have_param && csi_single_param && csi_first_param > 0ul)
                        ? csi_first_param
                        : 1ul;
                while (count > 0ul && (o + 1u) < out_size) {
                    out[o++] = ' ';
                    count--;
                }
            }

            if (j <= i) {
                i++;
            } else {
                i = j;
            }
            continue;
        }

        out[o++] = (char)src[i++];
    }

    out[o] = 0;
    return o;
}

void flow_convert_text_for_console(const char* input, char* out,
                                   size_t out_size) {
#ifdef _WIN32
    UINT        target_cp;
    int         wide_len;
    wchar_t*    wide_buf;
#endif
    char*       stripped_input = NULL;
    const char* normalized_input = input;

    if (!out || out_size == 0)
        return;
    out[0] = 0;

    if (!input) {
        return;
    }

    if (!g_flow_color_enabled) {
        size_t input_len = strlen(input);
        stripped_input = (char*)malloc(input_len + 1);
        if (stripped_input) {
            flow_strip_ansi_bytes((const uint8_t*)input, input_len, stripped_input,
                                  input_len + 1u, 0u);
            normalized_input = stripped_input;
        }
    }

    if (flow_is_plain_ascii_text(normalized_input)) {
        snprintf(out, out_size, "%s", normalized_input);
        if (stripped_input)
            free(stripped_input);
        return;
    }

#ifdef _WIN32
    if (g_flow_console_output_cp == 0) {
        UINT cp = GetConsoleOutputCP();
        g_flow_console_output_cp = cp ? cp : CP_ACP;
    }
    target_cp = g_flow_console_output_cp ? g_flow_console_output_cp : CP_ACP;

    wide_len = MultiByteToWideChar(FLOW_AMIGA_TEXT_CODEPAGE, 0, normalized_input,
                                   -1, NULL, 0);
    if (wide_len <= 0) {
        snprintf(out, out_size, "%s", normalized_input);
        if (stripped_input)
            free(stripped_input);
        return;
    }

    wide_buf = (wchar_t*)malloc((size_t)wide_len * sizeof(wchar_t));
    if (!wide_buf) {
        snprintf(out, out_size, "%s", normalized_input);
        if (stripped_input)
            free(stripped_input);
        return;
    }

    if (MultiByteToWideChar(FLOW_AMIGA_TEXT_CODEPAGE, 0, normalized_input, -1,
                            wide_buf, wide_len) <= 0) {
        free(wide_buf);
        snprintf(out, out_size, "%s", normalized_input);
        if (stripped_input)
            free(stripped_input);
        return;
    }

    {
        BOOL used_default = FALSE;
        if (WideCharToMultiByte(target_cp, WC_NO_BEST_FIT_CHARS, wide_buf, -1, out,
                                (int)out_size, "?", &used_default) <= 0) {
            free(wide_buf);
            snprintf(out, out_size, "%s", normalized_input);
            if (stripped_input)
                free(stripped_input);
            return;
        }
    }

    free(wide_buf);
#else
    size_t written = 0;
    const unsigned char *p = (const unsigned char *)normalized_input;
    while (*p && written + (*p >= 128 ? 2u : 1u) < out_size) {
        unsigned char c = *p++;
        if (c >= 128) {
            out[written++] = (char)(0xc0 | (c >> 6));
            c = 0x80 | (c & 0x3f);
        }
        out[written++] = (char)c;
    }
    out[written] = 0;
#endif
    if (stripped_input)
        free(stripped_input);
}

void flow_print_converted_text(const char* text) {
    char converted[2048];
    flow_convert_text_for_console(text ? text : "", converted, sizeof(converted));
    fputs(converted, stdout);
}

static int flow_is_utf8_cont(unsigned char c) { return (c & 0xC0u) == 0x80u; }

static size_t flow_utf8_char_bytes(const unsigned char* p) {
    if (!p || p[0] == 0)
        return 0;
    if (p[0] < 0x80u)
        return 1;
    if ((p[0] & 0xE0u) == 0xC0u && flow_is_utf8_cont(p[1]))
        return 2;
    if ((p[0] & 0xF0u) == 0xE0u && flow_is_utf8_cont(p[1]) &&
        flow_is_utf8_cont(p[2]))
        return 3;
    if ((p[0] & 0xF8u) == 0xF0u && flow_is_utf8_cont(p[1]) &&
        flow_is_utf8_cont(p[2]) && flow_is_utf8_cont(p[3]))
        return 4;
    return 1;
}

static size_t flow_skip_ansi_escape(const unsigned char* p) {
    size_t i = 0;
    if (!p || p[0] != 0x1Bu || p[1] != '[')
        return 0;
    i = 2;
    while (p[i]) {
        if (p[i] >= 0x40u && p[i] <= 0x7Eu) {
            return i + 1;
        }
        i++;
    }
    return 0;
}

size_t flow_text_display_width(const char* text) {
    const unsigned char* p = (const unsigned char*)(text ? text : "");
    size_t               width = 0;

    while (*p) {
        size_t ansi_len = flow_skip_ansi_escape(p);
        if (ansi_len > 0) {
            p += ansi_len;
            continue;
        }

        if (*p < 0x20u || *p == 0x7Fu) {
            p++;
            continue;
        }

        p += flow_utf8_char_bytes(p);
        width++;
    }

    return width;
}

const char* flow_table_border_color(void) { return FLOW_CLR_DIM; }

const char* flow_table_name_color(void) { return FLOW_CLR_BRIGHT_WHITE; }

const char* flow_table_semantic_color(const char* text) {
    if (!text || !text[0])
        return "";
    if (_stricmp(text, "viruses") == 0)
        return FLOW_CLR_BRIGHT_RED;
    if (_stricmp(text, "clients") == 0)
        return FLOW_CLR_BRIGHT_BLUE;
    if (_stricmp(text, "slaves") == 0)
        return FLOW_CLR_BRIGHT_YELLOW;
    if (_stricmp(text, "sub libraries") == 0)
        return FLOW_CLR_BRIGHT_WHITE;
    if (_stricmp(text, "file types") == 0)
        return FLOW_CLR_CYAN;
    if (_stricmp(text, "external") == 0)
        return FLOW_CLR_MAGENTA;
    if (_stricmp(text, "internal") == 0)
        return FLOW_CLR_CYAN;
    if (strcmp(text, "+") == 0)
        return FLOW_CLR_GREEN;
    if (strcmp(text, "-") == 0)
        return FLOW_CLR_RED;
    if (_stricmp(text, "boot") == 0)
        return FLOW_CLR_RED;
    if (_stricmp(text, "data") == 0)
        return FLOW_CLR_YELLOW;
    if (_stricmp(text, "file") == 0)
        return FLOW_CLR_CYAN;
    if (_stricmp(text, "link") == 0)
        return FLOW_CLR_MAGENTA;
    if (_stricmp(text, "disk") == 0)
        return FLOW_CLR_BLUE;
    if (_stricmp(text, "fs") == 0)
        return FLOW_CLR_GREEN;
    if (strstr(text, "file") != NULL)
        return FLOW_CLR_CYAN;
    if (strstr(text, "disk") != NULL)
        return FLOW_CLR_BLUE;
    if (strstr(text, "fs") != NULL)
        return FLOW_CLR_GREEN;
    if (_stricmp(text, "reloc") == 0)
        return FLOW_CLR_BLUE;
    if (_stricmp(text, "addr") == 0)
        return FLOW_CLR_CYAN;
    if (_stricmp(text, "files") == 0)
        return FLOW_CLR_BRIGHT_WHITE;
    if (_stricmp(text, "recognized") == 0)
        return FLOW_CLR_GREEN;
    if (_stricmp(text, "detected") == 0)
        return FLOW_CLR_BRIGHT_RED;
    if (_stricmp(text, "errors") == 0)
        return FLOW_CLR_RED;
    if (_stricmp(text, "time") == 0)
        return FLOW_CLR_BRIGHT_BLUE;
    return "";
}

void flow_table_print_border_pipe(void) {
    fputs(flow_color_code(flow_table_border_color()), stdout);
    putchar(FLOW_TABLE_COL_SEP);
    fputs(flow_color_code(FLOW_CLR_RESET), stdout);
}

void flow_table_print_border_rule(const char* rule) {
    char   normalized[1024];
    size_t in_len;
    size_t i;
    size_t out_len = 0;

    if (!rule)
        rule = "";

    in_len = strlen(rule);
    for (i = 0; i < in_len && out_len + 1 < sizeof(normalized); i++) {
        char c = rule[i];
        if (c == '|') {
            if (i == 0 || i + 1 == in_len) {
                normalized[out_len++] = FLOW_TABLE_COL_SEP;
            } else {
                normalized[out_len++] = FLOW_TABLE_RULE_CROSS;
            }
        } else {
            normalized[out_len++] = c;
        }
    }
    normalized[out_len] = 0;

    fputs(flow_color_code(flow_table_border_color()), stdout);
    fputs(normalized, stdout);
    fputs(flow_color_code(FLOW_CLR_RESET), stdout);
    putchar('\n');
}

void flow_append_delimited_token(char** cursor, size_t* remaining,
                                 const char* separator, const char* token,
                                 int add_separator) {
    int written;
    if (!cursor || !remaining || !*cursor || *remaining == 0 || !token)
        return;

    if (add_separator && separator && separator[0]) {
        written = snprintf(*cursor, *remaining, "%s", separator);
        if (written > 0) {
            size_t used = (size_t)written;
            if (used >= *remaining) {
                *cursor += *remaining - 1;
                *remaining = 1;
            } else {
                *cursor += used;
                *remaining -= used;
            }
        }
    }

    written = snprintf(*cursor, *remaining, "%s", token);
    if (written > 0) {
        size_t used = (size_t)written;
        if (used >= *remaining) {
            *cursor += *remaining - 1;
            *remaining = 1;
        } else {
            *cursor += used;
            *remaining -= used;
        }
    }
}

static int flow_path_exists_exact(const char* path) {
    DWORD attrs;

    if (!path || !path[0])
        return 0;

    attrs = GetFileAttributesA(path);
    return attrs != INVALID_FILE_ATTRIBUTES ? 1 : 0;
}

static const char* flow_find_display_archive_separator(const char* input_path) {
    const char* p;
    char        prefix[MAX_PATH * 2];

    if (!input_path || !input_path[0])
        return NULL;

    if (flow_path_exists_exact(input_path))
        return NULL;

    for (p = input_path; *p; p++) {
        size_t prefix_len;
        size_t i;

        if (*p != '!')
            continue;

        prefix_len = (size_t)(p - input_path);
        if (prefix_len == 0u || prefix_len >= sizeof(prefix))
            continue;

        memcpy(prefix, input_path, prefix_len);
        prefix[prefix_len] = 0;
        for (i = 0; i < prefix_len; i++) {
            if (prefix[i] == '/')
                prefix[i] = HOST_SEP;
        }

        if (flow_path_exists_exact(prefix))
            return p;
    }

    return NULL;
}

static void flow_print_display_path(const char* input_path) {
    const char* archive_sep;
    int         highlight_archive_suffix = 0;

    if (!input_path)
        return;

    archive_sep = flow_find_display_archive_separator(input_path);

    while (*input_path) {
        char c = *input_path++;

        if (c == '\\') {
            putchar('/');
            continue;
        }

        if (archive_sep && (input_path - 1) == archive_sep) {
            putchar('/');
            if (!highlight_archive_suffix) {
                fputs(flow_color_code(FLOW_CLR_BRIGHT_YELLOW), stdout);
                highlight_archive_suffix = 1;
            }
            continue;
        }

        putchar(c);
    }

    if (highlight_archive_suffix) {
        fputs(flow_color_code(FLOW_CLR_RESET), stdout);
    }
}

void flow_format_display_path(const char* input_path, char* out,
                              size_t out_size) {
    const char* archive_sep;
    char*       cursor;
    size_t      remaining;
    if (!out || out_size == 0)
        return;
    if (!input_path) {
        out[0] = 0;
        return;
    }
    archive_sep = flow_find_display_archive_separator(input_path);
    cursor = out;
    remaining = out_size;
    while (*input_path && remaining > 1) {
        char c = *input_path++;
        if (c == '\\') {
            *cursor++ = '/';
            remaining--;
            continue;
        }
        if (archive_sep && (input_path - 1) == archive_sep) {
            const char* archive_sep_text = "/";
            while (*archive_sep_text && remaining > 1) {
                *cursor++ = *archive_sep_text++;
                remaining--;
            }
            continue;
        }
        *cursor++ = c;
        remaining--;
    }
    *cursor = 0;
}

void flow_print_compact_line(const char* input_path, const char* color,
                             const char* text) {
    char console_text[1024];
    flow_convert_text_for_console(text ? text : "", console_text,
                                  sizeof(console_text));
    if (g_flow_result_path_enabled) {
        flow_print_display_path(input_path);
        printf(" : ");
    }
    printf("%s%s%s\n", flow_color_code(color), console_text,
           flow_color_code(FLOW_CLR_RESET));
}

void flow_print_named_result_line(
    const char* input_path, int recognized, const char* recognized_name,
    const char* recognized_color, const char* unrecognized_text,
    int output_written, const char* effective_output_path,
    const char* trailing_color, const char* trailing_label,
    const char* trailing_text) {
    if (recognized) {
        const char* name = (recognized_name && recognized_name[0]) ? recognized_name
                                                                   : "recognized";
        const char* name_color = (recognized_color && recognized_color[0])
                                     ? recognized_color
                                     : FLOW_CLR_GREEN;
        if (g_flow_result_path_enabled) {
            flow_print_display_path(input_path);
            printf(" : ");
        }
        printf("%s", flow_color_code(name_color));
        flow_print_converted_text(name);
        printf("%s", flow_color_code(FLOW_CLR_RESET));
        if (output_written && effective_output_path && effective_output_path[0]) {
            char out_disp[1024];
            flow_format_display_path(effective_output_path, out_disp,
                                     sizeof(out_disp));
            printf(" -> %s", out_disp);
        }
        if (trailing_text && trailing_text[0]) {
            printf(" %s", flow_color_code((trailing_color && trailing_color[0])
                                              ? trailing_color
                                              : FLOW_CLR_GRAY));
            if (trailing_label && trailing_label[0])
                fputs(trailing_label, stdout);
            flow_print_converted_text(trailing_text);
            printf("%s", flow_color_code(FLOW_CLR_RESET));
        }
        putchar('\n');
        return;
    }

    if (g_flow_result_path_enabled) {
        flow_print_display_path(input_path);
        printf(" : ");
    }
    printf("%s", flow_color_code(FLOW_CLR_GRAY));
    flow_print_converted_text((unrecognized_text && unrecognized_text[0])
                                  ? unrecognized_text
                                  : "unknown format");
    printf("%s\n", flow_color_code(FLOW_CLR_RESET));
}

void flow_print_detail_line(const char* label, const char* text) {
    if (!text || !text[0])
        return;

    printf("  %s", flow_color_code(FLOW_CLR_GRAY));
    if (label && label[0])
        fputs(label, stdout);
    flow_print_converted_text(text);
    printf("%s\n", flow_color_code(FLOW_CLR_RESET));
}

int flow_write_host_output_file(const char* output_path, const void* data,
                                size_t data_len, char* out_err,
                                size_t out_err_size) {
    FILE* out_f;

    if (out_err && out_err_size > 0)
        out_err[0] = 0;
    if (!output_path || !output_path[0] || (data_len > 0 && !data)) {
        if (out_err && out_err_size > 0) {
            snprintf(out_err, out_err_size, "invalid output file request");
            out_err[out_err_size - 1] = 0;
        }
        return 0;
    }

    out_f = fopen(output_path, "wb");
    if (!out_f) {
        if (out_err && out_err_size > 0) {
            snprintf(out_err, out_err_size, "cannot open output file");
            out_err[out_err_size - 1] = 0;
        }
        return 0;
    }

    if (data_len > 0 && fwrite(data, 1, data_len, out_f) != data_len) {
        fclose(out_f);
        if (out_err && out_err_size > 0) {
            snprintf(out_err, out_err_size, "short write to output file");
            out_err[out_err_size - 1] = 0;
        }
        return 0;
    }

    fclose(out_f);
    return 1;
}

void flow_print_table_cell_left(const char* text, int width) {
    flow_print_table_cell_left_colored(text, width, "");
}

void flow_print_table_cell_left_colored(const char* text, int width,
                                        const char* color) {
    char                 converted[1024];
    const unsigned char* p;
    size_t               disp_len;
    size_t               cols_printed = 0;
    size_t               target_cols;
    int                  i;
    if (!text)
        text = "";

    flow_convert_text_for_console(text, converted, sizeof(converted));
    p = (const unsigned char*)converted;
    disp_len = flow_text_display_width(converted);

    if (color && color[0])
        fputs(flow_color_code(color), stdout);

    if (disp_len > (size_t)width) {
        if (width <= 1) {
            for (i = 0; i < width; i++)
                putchar('.');
            if (color && color[0])
                fputs(flow_color_code(FLOW_CLR_RESET), stdout);
            return;
        }

        target_cols = (size_t)(width - 1);
        while (*p && cols_printed < target_cols) {
            size_t ansi_len = flow_skip_ansi_escape(p);
            if (ansi_len > 0) {
                fwrite(p, 1, ansi_len, stdout);
                p += ansi_len;
                continue;
            }
            if (*p < 0x20u || *p == 0x7Fu) {
                p++;
                continue;
            }
            {
                size_t n = flow_utf8_char_bytes(p);
                fwrite(p, 1, n, stdout);
                p += n;
                cols_printed++;
            }
        }
        putchar('.');
        if (color && color[0])
            fputs(flow_color_code(FLOW_CLR_RESET), stdout);
        return;
    }

    while (*p) {
        size_t ansi_len = flow_skip_ansi_escape(p);
        if (ansi_len > 0) {
            fwrite(p, 1, ansi_len, stdout);
            p += ansi_len;
            continue;
        }
        if (*p < 0x20u || *p == 0x7Fu) {
            p++;
            continue;
        }
        {
            size_t n = flow_utf8_char_bytes(p);
            fwrite(p, 1, n, stdout);
            p += n;
        }
    }
    if (color && color[0])
        fputs(flow_color_code(FLOW_CLR_RESET), stdout);
    for (i = (int)disp_len; i < width; i++)
        putchar(' ');
}

void flow_print_table_cell_right_u(unsigned value, int width) {
    char tmp[32];
    int  i = 0;
    int  len;

    snprintf(tmp, sizeof(tmp), "%u", value);
    while (tmp[i])
        i++;
    len = i;

    for (i = len; i < width; i++)
        putchar(' ');
    fputs(tmp, stdout);
}

void flow_print_table_cell_right_ull(unsigned long long value, int width) {
    char tmp[40];
    int  i = 0;
    int  len;

    snprintf(tmp, sizeof(tmp), "%llu", value);
    while (tmp[i])
        i++;
    len = i;

    for (i = len; i < width; i++)
        putchar(' ');
    fputs(tmp, stdout);
}

void flow_format_filetime_local(const struct _FILETIME* filetime, char* out,
                                size_t out_size) {
#ifdef _WIN32
    FILETIME   local_ft;
#endif
    SYSTEMTIME st;
    if (!out || out_size == 0) {
        return;
    }
    out[0] = 0;
    if (!filetime) {
        snprintf(out, out_size, "-");
        return;
    }
#ifdef _WIN32
    if (!FileTimeToLocalFileTime(filetime, &local_ft) ||
        !FileTimeToSystemTime(&local_ft, &st)) {
#else
    if (!host_filetime_local(filetime, &st)) {
#endif
        snprintf(out, out_size, "-");
        return;
    }
    snprintf(out, out_size, "%04u-%02u-%02u %02u:%02u", (unsigned)st.wYear,
             (unsigned)st.wMonth, (unsigned)st.wDay, (unsigned)st.wHour,
             (unsigned)st.wMinute);
}

void flow_print_library_info_header(const char* library_name, uint16_t version,
                                    uint16_t revision) {
    printf("%s %u.%u\n", library_name ? library_name : "-", (unsigned)version,
           (unsigned)revision);
}
