#include "flow_library_summary.h"
#include "flow_output_utils.h"
#include "flow_path_utils.h"
#include "shim_api.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

#define XPK_PACK_INPUT_ADDR EMU_FILE_INPUT_ADDR
#define XPK_PACK_GAP_BYTES 0x00001000u
#define XPK_UNPACK_INPUT_ADDR EMU_FILE_INPUT_ADDR
#define XPK_UNPACK_GAP_BYTES 0x00001000u

typedef enum
{
    XPK_TRANSPORT_AUTO = 0,
    XPK_TRANSPORT_MEM,
    XPK_TRANSPORT_FILE,
    XPK_TRANSPORT_STREAM
} xpk_transport_mode_t;

typedef struct
{
    char id[16];
    char name[128];
    char desc[160];
} xpk_list_row_t;

typedef struct
{
    char     method[8];
    char     status[64];
    uint32_t packed_size;
    int32_t  gain_tenths_percent;
    uint32_t pack_time_ms;
    uint32_t unpack_time_ms;
    uint32_t crunch_speed_kbs;
    uint32_t decrunch_speed_kbs;
    int32_t  pack_error;
    int32_t  unpack_error;
    uint8_t  success;
} xpk_bench_row_t;

typedef struct
{
    int                    any_error;
    unsigned               scanned_files;
    unsigned               recognized_files;
    flow_batch_progress_t* progress;
} xpk_wildcard_info_ctx_t;

typedef struct
{
    int                  any_error;
    uint32_t             pack_mode;
    xpk_transport_mode_t transport_mode;
    const char*          method;
} xpk_wildcard_pack_ctx_t;

typedef struct
{
    int                  any_error;
    xpk_transport_mode_t transport_mode;
} xpk_wildcard_unpack_ctx_t;

typedef struct
{
    int         any_error;
    const char* methods_csv;
} xpk_wildcard_bench_ctx_t;

static const char* xpk_error_text_or_fallback(int32_t error_code, char* buffer,
                                              size_t buffer_size) {
    if (!buffer || buffer_size == 0)
        return NULL;
    buffer[0] = 0;
    if (error_code == -13) {
        snprintf(buffer, buffer_size - 1, "Password required");
        buffer[buffer_size - 1] = 0;
        return buffer;
    }
    if (xpk_get_last_error_text(buffer, buffer_size) && buffer[0])
        return buffer;
    if (error_code == -1000) {
        snprintf(buffer, buffer_size - 1,
                 "bridge call failed before xpkmaster returned a fault string");
        buffer[buffer_size - 1] = 0;
        return buffer;
    }
    if (error_code == -1) {
        snprintf(buffer, buffer_size - 1, "xpkmaster.library is not available");
        buffer[buffer_size - 1] = 0;
        return buffer;
    }
    return NULL;
}

static void xpk_bench_set_failure_status(xpk_bench_row_t* row,
                                         const char*      stage,
                                         int32_t          error_code) {
    char        error_text[128];
    const char* detail;

    if (!row || !stage || !stage[0])
        return;

    detail = xpk_error_text_or_fallback(error_code, error_text,
                                        sizeof(error_text));
    if (error_code == -1000) {
        snprintf(row->status, sizeof(row->status),
                 "%s err=%ld: bridge call did not return", stage,
                 (long)error_code);
    } else if (detail) {
        snprintf(row->status, sizeof(row->status), "%s err=%ld: %.40s", stage,
                 (long)error_code, detail);
    } else {
        snprintf(row->status, sizeof(row->status), "%s err=%ld", stage,
                 (long)error_code);
    }
}

static void xpk_print_operation_error(const char* operation,
                                      int32_t     error_code) {
    char        error_text[128];
    const char* detail =
        xpk_error_text_or_fallback(error_code, error_text, sizeof(error_text));

    if (detail) {
        fprintf(stderr, "[xpk] %s failed (err=%d): %s\n", operation,
                (int)error_code, detail);
    } else {
        fprintf(stderr, "[xpk] %s failed (err=%d)\n", operation, (int)error_code);
    }
}

static int xpk_bench_buffer(const char*          input_label,
                            const unsigned char* host_buf, size_t host_size,
                            const char* methods_csv);
static int xpk_info_single_file(const char* input_path);
static int xpk_pack_single_file(const char* input_path, const char* method,
                                uint32_t             pack_mode,
                                xpk_transport_mode_t transport_mode);
static int xpk_unpack_single_file(const char*          input_path,
                                  const char*          output_override,
                                  xpk_transport_mode_t transport_mode);
static int xpk_pack_all_methods(const char* input_path, uint32_t pack_mode,
                                xpk_transport_mode_t transport_mode);
static int xpk_bench_file(const char* input_path, const char* methods_csv);

static int xpk_wildcard_info_cb(const char* full_path, void* user_ctx) {
    xpk_wildcard_info_ctx_t* ctx = (xpk_wildcard_info_ctx_t*)user_ctx;
    int                      rc;
    if (g_verbose_enabled) {
        printf("=== file: %s ===\n", full_path);
    }
    rc = xpk_info_single_file(full_path);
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

static int xpk_wildcard_pack_cb(const char* full_path, void* user_ctx) {
    xpk_wildcard_pack_ctx_t* ctx = (xpk_wildcard_pack_ctx_t*)user_ctx;
    int                      rc;
    if (!ctx || !ctx->method || !ctx->method[0])
        return 0;

    if (_stricmp(ctx->method, "ALL") == 0) {
        rc = xpk_pack_all_methods(full_path, ctx->pack_mode, ctx->transport_mode);
    } else {
        xpk_progress_console_begin(0);
        rc = xpk_pack_single_file(full_path, ctx->method, ctx->pack_mode,
                                  ctx->transport_mode);
        xpk_progress_console_finalize(rc == 0);
    }

    if (rc != 0) {
        ctx->any_error = 1;
    }
    return 0;
}

static int xpk_wildcard_unpack_cb(const char* full_path, void* user_ctx) {
    xpk_wildcard_unpack_ctx_t* ctx = (xpk_wildcard_unpack_ctx_t*)user_ctx;
    int                        rc;
    if (!ctx)
        return 0;

    rc = xpk_unpack_single_file(full_path, NULL, ctx->transport_mode);
    if (rc != 0) {
        ctx->any_error = 1;
    }
    return 0;
}

static int xpk_wildcard_bench_cb(const char* full_path, void* user_ctx) {
    xpk_wildcard_bench_ctx_t* ctx = (xpk_wildcard_bench_ctx_t*)user_ctx;
    int                       rc = xpk_bench_file(full_path, ctx ? ctx->methods_csv : NULL);
    if (rc != 0 && ctx) {
        ctx->any_error = 1;
    }
    return 0;
}

static int xpk_csv_contains_method(const char* csv, const char* method) {
    const char* p;
    if (!method || !method[0])
        return 0;
    if (!csv || !csv[0])
        return 1;

    p = csv;
    while (*p) {
        const char* start;
        const char* end;
        size_t      len;
        while (*p == ' ' || *p == '\t' || *p == ',')
            p++;
        start = p;
        while (*p && *p != ',')
            p++;
        end = p;
        while (end > start && (end[-1] == ' ' || end[-1] == '\t'))
            end--;
        len = (size_t)(end - start);
        if (len > 0 && _strnicmp(start, method, (int)len) == 0 &&
            method[len] == 0) {
            return 1;
        }
        if (*p == ',')
            p++;
    }
    return 0;
}

static void print_table_rule(size_t id_width, size_t name_width,
                             size_t desc_width) {
    size_t i;
    fputs(flow_color_code(flow_table_border_color()), stdout);
    putchar(FLOW_TABLE_COL_SEP);
    for (i = 0; i < id_width + 2; i++)
        putchar(FLOW_TABLE_RULE_DASH);
    putchar(FLOW_TABLE_RULE_CROSS);
    for (i = 0; i < name_width + 2; i++)
        putchar(FLOW_TABLE_RULE_DASH);
    putchar(FLOW_TABLE_RULE_CROSS);
    for (i = 0; i < desc_width + 2; i++)
        putchar(FLOW_TABLE_RULE_DASH);
    putchar(FLOW_TABLE_COL_SEP);
    putchar('\n');
    fputs(flow_color_code(FLOW_CLR_RESET), stdout);
}

static void print_algorithms_table_header(size_t id_width, size_t name_width,
                                          size_t desc_width) {
    flow_table_print_border_pipe();
    printf(" %-*s ", (int)id_width, "Id");
    flow_table_print_border_pipe();
    printf(" %-*s ", (int)name_width, "Name");
    flow_table_print_border_pipe();
    printf(" %-*s ", (int)desc_width, "Desc.");
    flow_table_print_border_pipe();
    putchar('\n');
    print_table_rule(id_width, name_width, desc_width);
}

static void format_speed_value(uint32_t speed, char* out, size_t out_size) {
    if (!out || out_size == 0)
        return;
    if (speed > 9999999u) {
        snprintf(out, out_size, "n/a");
        return;
    }
    snprintf(out, out_size, "%uK/s", (unsigned)speed);
}

static void print_mode_table_header_verbose(void) {
    flow_table_print_border_pipe();
    printf(" %-8s ", "Mode");
    flow_table_print_border_pipe();
    printf(" %-6s ", "Ratio");
    flow_table_print_border_pipe();
    printf(" %-10s ", "Pack");
    flow_table_print_border_pipe();
    printf(" %-12s ", "Unpack");
    flow_table_print_border_pipe();
    printf(" %-8s ", "Pack");
    flow_table_print_border_pipe();
    printf(" %-10s ", "Unpack");
    flow_table_print_border_pipe();
    printf(" %-24s ", "Desc.");
    flow_table_print_border_pipe();
    putchar('\n');

    flow_table_print_border_pipe();
    printf(" %-8s ", "");
    flow_table_print_border_pipe();
    printf(" %-6s ", "");
    flow_table_print_border_pipe();
    printf(" %-10s ", "Speed");
    flow_table_print_border_pipe();
    printf(" %-12s ", "Speed");
    flow_table_print_border_pipe();
    printf(" %-8s ", "Mem");
    flow_table_print_border_pipe();
    printf(" %-10s ", "Mem");
    flow_table_print_border_pipe();
    printf(" %-24s ", "");
    flow_table_print_border_pipe();
    putchar('\n');

    flow_table_print_border_rule(
        "|----------|--------|------------|--------------|----------|------------"
        "|--------------------------|");
}

static void print_mode_range_verbose(uint32_t start_mode, uint32_t end_mode,
                                     const xpk_mode_info_t* mode) {
    char        mode_range[20];
    char        ratio_text[16];
    char        pack_speed[16];
    char        unpack_speed[16];
    char        pack_mem_text[16];
    char        unpack_mem_text[16];
    const char* desc = (mode && mode->description[0]) ? mode->description : "-";
    unsigned    ratio_int = 0;
    unsigned    ratio_dec = 0;
    unsigned    pack_mem_k = 0;
    unsigned    unpack_mem_k = 0;

    if (!mode)
        return;
    if (end_mode > 100u)
        end_mode = 100u;
    if (start_mode > end_mode)
        start_mode = end_mode;

    if (start_mode == end_mode) {
        snprintf(mode_range, sizeof(mode_range), "%u", (unsigned)start_mode);
    } else {
        snprintf(mode_range, sizeof(mode_range), "%u..%u", (unsigned)start_mode,
                 (unsigned)end_mode);
    }

    ratio_int = (unsigned)(mode->ratio_tenths_percent / 10u);
    ratio_dec = (unsigned)(mode->ratio_tenths_percent % 10u);
    pack_mem_k = (unsigned)((mode->pack_memory + 1023u) / 1024u);
    unpack_mem_k = (unsigned)((mode->unpack_memory + 1023u) / 1024u);
    snprintf(ratio_text, sizeof(ratio_text), "%u.%u%%", ratio_int, ratio_dec);
    format_speed_value(mode->pack_speed, pack_speed, sizeof(pack_speed));
    format_speed_value(mode->unpack_speed, unpack_speed, sizeof(unpack_speed));
    snprintf(pack_mem_text, sizeof(pack_mem_text), "%uK", pack_mem_k);
    snprintf(unpack_mem_text, sizeof(unpack_mem_text), "%uK", unpack_mem_k);

    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left(mode_range, 8);
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left(ratio_text, 6);
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left(pack_speed, 10);
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left(unpack_speed, 12);
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left(pack_mem_text, 8);
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left(unpack_mem_text, 10);
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left(desc, 24);
    putchar(' ');
    flow_table_print_border_pipe();
    putchar('\n');
}

static void print_usage(void) {
    flow_print_usage_banner(stderr);
    fprintf(stderr, "usage: ami-lib-gate xpk\n\n");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(
        stderr,
        "XPK flow: list, detect, pack, unpack, and benchmark XPK packers.\n\n");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- List available packers :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xpk list\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Scan input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xpk scan ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, " [--pass <password>] [--summary]\n\n");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Pack input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xpk pack ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr,
            " --method <PACKER|ALL> [--pass <password>] [--pack-mode "
            "<0..100>] [--transport <auto|mem|file|stream>]\n\n");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Unpack input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xpk unpack ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(
        stderr,
        " [output_file] [--pass <password>] "
        "[--transport <auto|mem|file|stream>]\n\n");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Benchmark packers (all/selected) on input file :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "  ami-lib-gate xpk bench ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, " [--pass <password>] [--methods <M1,M2,...>]\n\n");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(
        stderr,
        "- Benchmark packers (all/selected) on deterministic generated data :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "  ami-lib-gate xpk bench --size");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, " <bytes><K|M|G>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, " [--pass <password>]\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);

    fprintf(stderr, "  --method PACKER|ALL select the packer used by pack\n");
    fprintf(stderr, "  --transport MODE    select how XPK receives input and output:\n");
    fprintf(stderr, "      auto            default; use mem when the fixed staging area fits,\n");
    fprintf(stderr, "                      otherwise use file for low-memory operation\n");
    fprintf(stderr, "      mem             copy complete input/output through emulated RAM;\n");
    fprintf(stderr, "                      fastest direct API, but requires staging above 9 MB\n");
    fprintf(stderr, "      file            let XPK read/write AmigaDOS paths; lowest emulated\n");
    fprintf(stderr, "                      RAM usage and preferred with --mem 1..8\n");
    fprintf(stderr, "      stream          use XpkOpen/Read/Write/Close in chunks; useful for\n");
    fprintf(stderr, "                      large files and streaming API compatibility tests\n");
    fprintf(stderr, "  --mem MB            set emulated RAM available to libraries/transport;\n");
    fprintf(stderr, "                      pack may need more RAM than unpack, and this is not\n");
    fprintf(stderr, "                      the original Amiga depacker's minimum requirement\n");
    fprintf(stderr, "  --pack-mode N       set packer mode from 0 through 100\n");
    fprintf(stderr, "  --size N[K|M|G]     benchmark deterministic generated input\n");
    fprintf(stderr, "  --methods M1,M2     benchmark only the listed packers\n");
    fprintf(stderr, "  --pass PASSWORD     provide an XPK password\n");
    fprintf(stderr, "  --recursive         scan wildcard and directory matches recursively\n");
    fprintf(stderr, "  --summary           print a scan summary\n");
    fprintf(stderr, "  --progress [sec]    show periodic wildcard batch progress\n\n");
    flow_print_common_usage_options(stderr);
    flow_print_missing_libraries(stderr, "xpk");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Exit codes :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  0=success, 1=runtime/scan error, 2=invalid arguments\n");
}

static const char* xpk_type_name(uint32_t type) {
    switch (type) {
        case 0u:
            return "unpacked";
        case 1u:
            return "packed";
        case 2u:
            return "archive";
        default:
            return "unknown";
    }
}

static void fourcc_to_text(uint32_t id, char* out, size_t out_size) {
    unsigned char a = (unsigned char)((id >> 24) & 0xFFu);
    unsigned char b = (unsigned char)((id >> 16) & 0xFFu);
    unsigned char c = (unsigned char)((id >> 8) & 0xFFu);
    unsigned char d = (unsigned char)(id & 0xFFu);
    if (!out || out_size < 5u)
        return;
    out[0] = (a >= 32u && a <= 126u) ? (char)a : '.';
    out[1] = (b >= 32u && b <= 126u) ? (char)b : '.';
    out[2] = (c >= 32u && c <= 126u) ? (char)c : '.';
    out[3] = (d >= 32u && d <= 126u) ? (char)d : '.';
    out[4] = 0;
}

static int read_host_file_size_u32(const char* input_path, uint32_t* out_size) {
    FILE* f;
    long  sz;

    if (out_size)
        *out_size = 0u;
    if (!input_path || !input_path[0] || !out_size)
        return 0;

    f = fopen(input_path, "rb");
    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    sz = ftell(f);
    fclose(f);
    if (sz < 0 || (unsigned long)sz > 0xFFFFFFFFul) {
        return 0;
    }
    *out_size = (uint32_t)sz;
    return 1;
}

static int xpk_parse_size_u32(const char* text, uint32_t* out_size) {
    unsigned long long base;
    unsigned long long mult = 1ull;
    unsigned long long value;
    char*              endptr = 0;
    char               suffix = 0;

    if (out_size)
        *out_size = 0u;
    if (!text || !text[0] || !out_size)
        return 0;

    base = _strtoui64(text, &endptr, 10);
    if (!endptr || endptr == text)
        return 0;

    suffix = *endptr;
    if (suffix) {
        if (endptr[1] != 0)
            return 0;
        if (suffix == 'k' || suffix == 'K') {
            mult = 1024ull;
        } else if (suffix == 'm' || suffix == 'M') {
            mult = 1024ull * 1024ull;
        } else if (suffix == 'g' || suffix == 'G') {
            mult = 1024ull * 1024ull * 1024ull;
        } else {
            return 0;
        }
    }

    value = base * mult;
    if (value == 0ull || value > 0xFFFFFFFFull)
        return 0;
    *out_size = (uint32_t)value;
    return 1;
}

static void xpk_fill_compressible_bench_data(unsigned char* buf, size_t size) {
    static const unsigned char pattern[] =
        "AMI_LIB_GATE_XPK_BENCH_COMPRESSIBLE_BLOCK_0123456789_"
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ_";
    const size_t pattern_len = sizeof(pattern) - 1u;
    size_t       offset = 0;
    size_t       block_index = 0;

    if (!buf || size == 0u)
        return;

    while (offset < size) {
        size_t remain = size - offset;
        size_t chunk = (remain < 256u) ? remain : 256u;
        size_t i;

        if ((block_index % 4u) == 0u) {
            memset(buf + offset, 'A' + (int)(block_index % 26u), chunk);
        } else if ((block_index % 4u) == 1u) {
            for (i = 0; i < chunk; i++) {
                buf[offset + i] = pattern[(offset + i) % pattern_len];
            }
        } else if ((block_index % 4u) == 2u) {
            for (i = 0; i < chunk; i++) {
                buf[offset + i] = (unsigned char)(i & 0xFFu);
            }
        } else {
            size_t src_off = (offset >= 256u) ? (offset - 256u) : 0u;
            size_t copy_len = chunk;
            if (src_off + copy_len > offset) {
                copy_len = offset - src_off;
            }
            if (copy_len > 0u) {
                memcpy(buf + offset, buf + src_off, copy_len);
            }
            if (copy_len < chunk) {
                memset(buf + offset + copy_len, 'Z', chunk - copy_len);
            }
        }

        offset += chunk;
        block_index++;
    }
}

static int xpk_info_single_file(const char* input_path) {
    uint32_t        input_size = 0;
    xpk_file_info_t info;
    char            id_text[8] = {0};
    char            err_text[128];
    const char*     recognized_name = NULL;
    int             recognized = 0;
    double          debug_total_t0 = 0.0;
    double          debug_accounted_ms = 0.0;

    if (g_debug_scan_enabled) {
        debug_total_t0 = flow_debug_scan_now_ms();
        flow_debug_scan_begin("xpk", input_path, "scan");
    }

    if (!input_path || !input_path[0]) {
        fprintf(stderr, "[xpk] missing input path\n");
        if (g_debug_scan_enabled) {
            flow_debug_scan_step("arg-check", "missing-input", 0.0);
            flow_debug_scan_done("xpk", input_path ? input_path : "<missing>", "scan",
                                 flow_debug_scan_now_ms() - debug_total_t0);
        }
        return 2;
    }

    {
        double size_t0 = flow_debug_scan_now_ms();
        if (!read_host_file_size_u32(input_path, &input_size)) {
            fprintf(stderr, "[xpk] cannot read input file: %s\n", input_path);
            if (g_debug_scan_enabled) {
                flow_debug_scan_step("stat-input", "read-error",
                                     flow_debug_scan_now_ms() - size_t0);
                flow_debug_scan_done("xpk", input_path, "scan",
                                     flow_debug_scan_now_ms() - debug_total_t0);
            }
            return 1;
        }
        if (g_debug_scan_enabled) {
            double stat_ms = flow_debug_scan_now_ms() - size_t0;
            flow_debug_scan_step("stat-input", "host-file", stat_ms);
            debug_accounted_ms += stat_ms;
        }
    }

    memset(&info, 0, sizeof(info));
    {
        double examine_t0 = flow_debug_scan_now_ms();
        if (!xpk_examine_file(input_path, &info)) {
            err_text[0] = 0;
            (void)xpk_get_last_error_text(err_text, sizeof(err_text));

            if (g_verbose_enabled) {
                printf("XPK recognition\n");
                printf("- input: %s\n", input_path);
                printf("- recognized: false\n");
                printf("- error_code: %d\n", (int)info.error_code);
                if (err_text[0]) {
                    printf("- error_text: ");
                    flow_print_converted_text(err_text);
                    printf("\n");
                }
            } else {
                flow_print_compact_line(input_path, FLOW_CLR_GRAY, "unknown format");
            }
            if (g_debug_scan_enabled) {
                double examine_ms = flow_debug_scan_now_ms() - examine_t0;
                double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
                double residual_ms = total_ms - examine_ms - debug_accounted_ms;

                flow_debug_scan_step("examine-file", "not-recognized", examine_ms);
                if (residual_ms > 0.01) {
                    flow_debug_scan_step("scan-overhead", "xpk", residual_ms);
                }
                flow_debug_scan_done("xpk", input_path, "scan", total_ms);
            }
            return 1;
        }
        if (g_debug_scan_enabled) {
            double examine_ms = flow_debug_scan_now_ms() - examine_t0;
            flow_debug_scan_step("examine-file", "xpk-examine", examine_ms);
            debug_accounted_ms += examine_ms;
        }
    }

    fourcc_to_text(info.packer_id, id_text, sizeof(id_text));

    recognized = (info.type == 1u || info.type == 2u || info.packer_name[0]);
    if (!recognized) {
        if (g_verbose_enabled) {
            printf("XPK recognition\n");
            printf("- input: %s\n", input_path);
            printf("- recognized: false\n");
            printf("- type: %u (%s)\n", (unsigned)info.type,
                   xpk_type_name(info.type));
            printf("- error_code: 0\n");
        } else {
            flow_print_compact_line(input_path, FLOW_CLR_GRAY, "unknown format");
        }
        if (g_debug_scan_enabled) {
            double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
            double residual_ms = total_ms - debug_accounted_ms;

            if (residual_ms > 0.01) {
                flow_debug_scan_step("scan-overhead", "xpk", residual_ms);
            }
            flow_debug_scan_done("xpk", input_path, "scan", total_ms);
        }
        return 1;
    }

    recognized_name =
        info.packer_name[0] ? info.packer_name : xpk_type_name(info.type);
    if (!recognized_name || !recognized_name[0]) {
        recognized_name = "recognized";
    }

    if (!g_verbose_enabled) {
        flow_print_compact_line(input_path, FLOW_CLR_GREEN, recognized_name);
        if (g_debug_scan_enabled) {
            double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
            double residual_ms = total_ms - debug_accounted_ms;

            if (residual_ms > 0.01) {
                flow_debug_scan_step("scan-overhead", "xpk", residual_ms);
            }
            flow_debug_scan_done("xpk", input_path, "scan", total_ms);
        }
        return 0;
    }

    printf("XPK recognition\n");
    printf("- input: %s\n", input_path);
    printf("- recognized: true\n");
    printf("- input_size: %u\n", (unsigned)input_size);
    printf("- type: %u (%s)\n", (unsigned)info.type, xpk_type_name(info.type));
    printf("- packer: %s\n", info.packer_name[0] ? info.packer_name : "<none>");
    printf("- packer_id: %s (0x%08X)\n", id_text, (unsigned)info.packer_id);
    printf("- unpacked_len: %u\n", (unsigned)info.unpacked_len);
    printf("- packed_len: %u\n", (unsigned)info.packed_len);
    printf("- next_chunk_len: %u\n", (unsigned)info.next_chunk_len);
    printf("- unpacked_cur: %u\n", (unsigned)info.unpacked_cur);
    printf("- packed_cur: %u\n", (unsigned)info.packed_cur);
    printf("- ratio_tenths_percent: %d\n", (int)info.ratio_tenths_percent);
    printf("- flags: 0x%08X\n", (unsigned)info.flags);
    printf("- sub_version: %u\n", (unsigned)info.sub_version);
    printf("- master_version: %u\n", (unsigned)info.master_version);
    if (g_debug_scan_enabled) {
        double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
        double residual_ms = total_ms - debug_accounted_ms;

        if (residual_ms > 0.01) {
            flow_debug_scan_step("scan-overhead", "xpk", residual_ms);
        }
        flow_debug_scan_done("xpk", input_path, "scan", total_ms);
    }
    return 0;
}

static int is_known_packer_extension(const char* ext_no_dot) {
    xpk_query_result_t query;
    uint32_t           i;

    if (!ext_no_dot || !ext_no_dot[0])
        return 0;
    if (strlen(ext_no_dot) >= sizeof(query.packer_names[0]))
        return 0;

    memset(&query, 0, sizeof(query));
    if (!xpk_query_packers(&query))
        return 0;
    if (query.packer_count > XPK_MAX_PACKERS)
        query.packer_count = XPK_MAX_PACKERS;

    for (i = 0; i < query.packer_count; i++) {
        if (query.packer_names[i][0] &&
            _stricmp(query.packer_names[i], ext_no_dot) == 0) {
            return 1;
        }
    }
    return 0;
}

static void derive_unpack_output_path(const char* input_path, char* output_path,
                                      size_t output_path_size) {
    const char* input_name;
    const char* dot;
    int         stripped = 0;

    if (!output_path || output_path_size == 0)
        return;
    output_path[0] = 0;

    if (!input_path || !input_path[0]) {
        return;
    }

    input_name = flow_path_basename_ptr(input_path);
    if (!input_name || !input_name[0])
        input_name = input_path;

    dot = strrchr(input_name, '.');
    if (dot && dot[1]) {
        const char* ext = dot + 1;
        if (_stricmp(ext, "xpk") == 0 || is_known_packer_extension(ext)) {
            size_t base_len = (size_t)(dot - input_name);
            if (base_len > 0 && base_len < output_path_size) {
                memcpy(output_path, input_name, base_len);
                output_path[base_len] = 0;
                stripped = 1;
            }
        }
    }

    if (!stripped) {
        if (!flow_resolve_default_output_path_from_input(
                input_path, ".unpacked", 0, output_path, output_path_size)) {
            output_path[0] = 0;
            return;
        }
        return;
    }

    {
        char resolved[MAX_PATH * 2];
        if (!flow_resolve_default_output_path(output_path, resolved,
                                              sizeof(resolved))) {
            output_path[0] = 0;
            return;
        }
        snprintf(output_path, output_path_size - 1, "%s", resolved);
        output_path[output_path_size - 1] = 0;
    }
}

static void derive_pack_output_path(const char* input_path, const char* method,
                                    char*  output_path,
                                    size_t output_path_size) {
    char suffix[64];

    if (!output_path || output_path_size == 0)
        return;
    output_path[0] = 0;
    if (!input_path || !input_path[0] || !method || !method[0])
        return;

    snprintf(suffix, sizeof(suffix) - 1, ".%s", method);
    suffix[sizeof(suffix) - 1] = 0;
    if (!flow_resolve_default_output_path_from_input(
            input_path, suffix, 0, output_path, output_path_size)) {
        output_path[0] = 0;
    }
}

static int xpk_pack_single_file_file_transport(const char* input_path,
                                               const char* method,
                                               uint32_t    pack_mode,
                                               int         use_stream_api) {
    uint32_t input_size = 0;
    uint32_t packed_size = 0;
    char     output_path[MAX_PATH * 2];
    int32_t  error_code = -1;

    if (!read_host_file_size_u32(input_path, &input_size)) {
        fprintf(stderr, "[xpk] cannot read input file: %s\n", input_path);
        return 1;
    }

    derive_pack_output_path(input_path, method, output_path, sizeof(output_path));
    if (!output_path[0]) {
        fprintf(stderr, "[xpk] failed to derive output path for: %s\n", input_path);
        return 1;
    }

    if (use_stream_api) {
        if (!xpk_pack_file_stream(input_path, output_path, method, pack_mode,
                                  &error_code)) {
            char        error_text[128];
            const char* detail = xpk_error_text_or_fallback(error_code, error_text,
                                                            sizeof(error_text));
            if (detail) {
                fprintf(
                    stderr,
                    "[xpk] stream transport pack failed (err=%d): %s; falling back to "
                    "file transport\n",
                    (int)error_code, detail);
            } else {
                fprintf(stderr,
                        "[xpk] stream transport pack failed (err=%d); falling back to "
                        "file transport\n",
                        (int)error_code);
            }
            if (!xpk_pack_file(input_path, output_path, method, pack_mode,
                               &error_code)) {
                xpk_print_operation_error("XpkPack", error_code);
                return 1;
            }
        }
    } else {
        if (!xpk_pack_file(input_path, output_path, method, pack_mode,
                           &error_code)) {
            xpk_print_operation_error("XpkPack", error_code);
            return 1;
        }
    }

    if (!read_host_file_size_u32(output_path, &packed_size)) {
        fprintf(stderr, "[xpk] cannot read packed output file: %s\n", output_path);
        return 1;
    }

    printf("XPK pack\n");
    printf("- input: %s\n", input_path);
    printf("- method: %s\n", method);
    printf("- output: %s\n", output_path);
    printf("- input_size: %u\n", (unsigned)input_size);
    printf("- packed_size: %u\n", (unsigned)packed_size);
    return 0;
}

static int xpk_pack_single_file(const char* input_path, const char* method,
                                uint32_t             pack_mode,
                                xpk_transport_mode_t transport_mode) {
    FILE*          f;
    size_t         size;
    unsigned char* host_buf;
    uint32_t       out_ptr;
    uint32_t       out_capacity;
    uint32_t       packed_len = 0;
    int32_t        error_code = -1;
    char           output_path[MAX_PATH * 2];
    int            has_dot = 0;
    int            guard_in_added = 0;
    int            guard_out_added = 0;
    uint32_t       usable_limit = m68k_get_usable_memory_limit();
    size_t         i;

    if (!input_path || !input_path[0] || !method || !method[0]) {
        fprintf(stderr, "[xpk] missing input path or method\n");
        return 2;
    }

    for (i = 0; method[i]; i++) {
        if (method[i] == '.') {
            has_dot = 1;
            break;
        }
    }
    if (has_dot) {
        fprintf(stderr, "[xpk] invalid method '%s'\n", method);
        return 2;
    }

    if (transport_mode == XPK_TRANSPORT_AUTO &&
        XPK_PACK_INPUT_ADDR >= usable_limit) {
        transport_mode = XPK_TRANSPORT_FILE;
    }

    if (transport_mode == XPK_TRANSPORT_FILE ||
        transport_mode == XPK_TRANSPORT_STREAM) {
        return xpk_pack_single_file_file_transport(
            input_path, method, pack_mode,
            (transport_mode == XPK_TRANSPORT_STREAM) ? 1 : 0);
    }

    if (!flow_read_host_file(input_path, &host_buf, &size)) {
        fprintf(stderr, "[xpk] cannot read input file: %s\n", input_path);
        return 1;
    }

    out_ptr = XPK_PACK_INPUT_ADDR + (uint32_t)size + XPK_PACK_GAP_BYTES;
    out_ptr = (out_ptr + 1u) & ~1u;
    if (out_ptr >= usable_limit) {
        free(host_buf);
        if (transport_mode == XPK_TRANSPORT_AUTO) {
            return xpk_pack_single_file_file_transport(input_path, method, pack_mode,
                                                       0);
        }
        fprintf(stderr, "[xpk] input too large for 68k memory: %s\n", input_path);
        return 1;
    }
    out_capacity = (uint32_t)size + ((uint32_t)size / 32u) + 65536u;
    if (out_capacity >= (usable_limit - out_ptr)) {
        free(host_buf);
        if (transport_mode == XPK_TRANSPORT_AUTO) {
            return xpk_pack_single_file_file_transport(input_path, method, pack_mode,
                                                       0);
        }
        fprintf(stderr, "[xpk] insufficient output memory for packing: %s\n",
                input_path);
        return 1;
    }
    if (out_capacity < 4096u) {
        free(host_buf);
        fprintf(stderr, "[xpk] insufficient output memory for packing: %s\n",
                input_path);
        return 1;
    }

    memcpy(&g_ram[XPK_PACK_INPUT_ADDR], host_buf, size);
    free(host_buf);

    if (!exec_heap_guard_add(XPK_PACK_INPUT_ADDR, (uint32_t)size,
                             "xpk.pack.input")) {
        fprintf(stderr,
                "[xpk] failed to register protected input buffer for packing\n");
        return 1;
    }
    guard_in_added = 1;
    if (!exec_heap_guard_add(out_ptr, out_capacity, "xpk.pack.output")) {
        exec_heap_guard_remove(XPK_PACK_INPUT_ADDR, (uint32_t)size);
        fprintf(stderr,
                "[xpk] failed to register protected output buffer for packing\n");
        return 1;
    }
    guard_out_added = 1;

    if (!xpk_pack_buffer(XPK_PACK_INPUT_ADDR, (uint32_t)size, input_path, method,
                         pack_mode, out_ptr, out_capacity, &packed_len,
                         &error_code)) {
        if (guard_out_added)
            exec_heap_guard_remove(out_ptr, out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(XPK_PACK_INPUT_ADDR, (uint32_t)size);
        xpk_print_operation_error("XpkPack", error_code);
        return 1;
    }

    if (packed_len == 0 || packed_len > out_capacity) {
        if (guard_out_added)
            exec_heap_guard_remove(out_ptr, out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(XPK_PACK_INPUT_ADDR, (uint32_t)size);
        fprintf(stderr, "[xpk] XpkPack returned invalid output length: %u\n",
                (unsigned)packed_len);
        return 1;
    }

    derive_pack_output_path(input_path, method, output_path, sizeof(output_path));
    if (!output_path[0]) {
        if (guard_out_added)
            exec_heap_guard_remove(out_ptr, out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(XPK_PACK_INPUT_ADDR, (uint32_t)size);
        fprintf(stderr, "[xpk] failed to derive output path for: %s\n", input_path);
        return 1;
    }

    f = fopen(output_path, "wb");
    if (!f) {
        if (guard_out_added)
            exec_heap_guard_remove(out_ptr, out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(XPK_PACK_INPUT_ADDR, (uint32_t)size);
        fprintf(stderr, "[xpk] cannot create output file: %s\n", output_path);
        return 1;
    }

    if (fwrite(&g_ram[out_ptr], 1, packed_len, f) != packed_len) {
        fclose(f);
        if (guard_out_added)
            exec_heap_guard_remove(out_ptr, out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(XPK_PACK_INPUT_ADDR, (uint32_t)size);
        fprintf(stderr, "[xpk] failed to write output file: %s\n", output_path);
        return 1;
    }
    fclose(f);

    if (guard_out_added)
        exec_heap_guard_remove(out_ptr, out_capacity);
    if (guard_in_added)
        exec_heap_guard_remove(XPK_PACK_INPUT_ADDR, (uint32_t)size);

    return 0;
}

static int xpk_reinitialize_runtime(const char* context) {
    const char* where = (context && context[0]) ? context : "xpk operation";
    exec_close_all_tracked_libraries();
    dos_cleanup_runtime();
    g_xpkmaster_base = 0;
    m68k_embed_shutdown();

    if (!m68k_embed_init()) {
        fprintf(stderr, "[xpk] m68k reinit failed during %s\n", where);
        return 0;
    }
    if (!xpk_init_library()) {
        fprintf(stderr, "[xpk] xpkmaster reinit failed during %s\n", where);
        return 0;
    }
    return 1;
}

static int xpk_unpack_single_file_file_transport(const char* input_path,
                                                 const char* output_override,
                                                 int         use_stream_api) {
    uint32_t input_size = 0;
    uint32_t unpacked_size = 0;
    char     output_path[MAX_PATH * 2];
    int32_t  error_code = -1;
    int      progress_started = 0;

    if (!read_host_file_size_u32(input_path, &input_size)) {
        fprintf(stderr, "[xpk] cannot read input file: %s\n", input_path);
        return 1;
    }

    fprintf(stderr, "Decompressing %s\n", input_path);
    xpk_progress_console_begin(1);
    progress_started = 1;

    if (output_override && output_override[0]) {
        snprintf(output_path, sizeof(output_path) - 1, "%s", output_override);
        output_path[sizeof(output_path) - 1] = 0;
    } else {
        derive_unpack_output_path(input_path, output_path, sizeof(output_path));
        if (!output_path[0]) {
            if (progress_started)
                xpk_progress_console_finalize(0);
            fprintf(stderr, "[xpk] failed to derive output path for: %s\n",
                    input_path);
            return 1;
        }
    }

    if ((use_stream_api
             ? !xpk_unpack_file_stream(input_path, output_path, &error_code)
             : !xpk_unpack_file(input_path, output_path, &error_code))) {
        if (progress_started)
            xpk_progress_console_finalize(0);
        xpk_print_operation_error("XpkUnpack", error_code);
        return 1;
    }

    if (!read_host_file_size_u32(output_path, &unpacked_size)) {
        if (progress_started)
            xpk_progress_console_finalize(0);
        fprintf(stderr, "[xpk] cannot read unpacked output file: %s\n",
                output_path);
        return 1;
    }

    if (progress_started)
        xpk_progress_console_finalize(1);
    (void)input_size;
    (void)unpacked_size;
    return 0;
}

static int xpk_unpack_single_file(const char*          input_path,
                                  const char*          output_override,
                                  xpk_transport_mode_t transport_mode) {
    FILE*          f;
    size_t         size;
    unsigned char* host_buf;
    uint32_t       out_ptr;
    uint32_t       out_capacity;
    uint32_t       unpacked_len = 0;
    int32_t        error_code = -1;
    char           output_path[MAX_PATH * 2];
    int            guard_in_added = 0;
    int            guard_out_added = 0;
    int            progress_started = 0;
    uint32_t       usable_limit = m68k_get_usable_memory_limit();

    if (!input_path || !input_path[0]) {
        fprintf(stderr, "[xpk] missing input path\n");
        return 2;
    }

    if (transport_mode == XPK_TRANSPORT_AUTO &&
        XPK_UNPACK_INPUT_ADDR >= usable_limit) {
        transport_mode = XPK_TRANSPORT_FILE;
    }

    if (transport_mode == XPK_TRANSPORT_FILE ||
        transport_mode == XPK_TRANSPORT_STREAM) {
        return xpk_unpack_single_file_file_transport(
            input_path, output_override,
            (transport_mode == XPK_TRANSPORT_STREAM) ? 1 : 0);
    }

    fprintf(stderr, "Decompressing %s\n", input_path);
    xpk_progress_console_begin(1);
    progress_started = 1;

    if (!flow_read_host_file(input_path, &host_buf, &size)) {
        if (progress_started)
            xpk_progress_console_finalize(0);
        fprintf(stderr, "[xpk] cannot read input file: %s\n", input_path);
        return 1;
    }

    out_ptr = XPK_UNPACK_INPUT_ADDR + (uint32_t)size + XPK_UNPACK_GAP_BYTES;
    out_ptr = (out_ptr + 1u) & ~1u;
    if (out_ptr >= usable_limit) {
        free(host_buf);
        if (progress_started)
            xpk_progress_console_finalize(0);
        fprintf(stderr, "[xpk] input too large for 68k memory: %s\n", input_path);
        return 1;
    }

    out_capacity = usable_limit - out_ptr;
    if (out_capacity <= 4096u) {
        free(host_buf);
        if (progress_started)
            xpk_progress_console_finalize(0);
        fprintf(stderr, "[xpk] insufficient output memory for unpacking: %s\n",
                input_path);
        return 1;
    }

    memcpy(&g_ram[XPK_UNPACK_INPUT_ADDR], host_buf, size);
    free(host_buf);

    if (!exec_heap_guard_add(XPK_UNPACK_INPUT_ADDR, (uint32_t)size,
                             "xpk.unpack.input")) {
        if (progress_started)
            xpk_progress_console_finalize(0);
        fprintf(stderr,
                "[xpk] failed to register protected input buffer for unpacking\n");
        return 1;
    }
    guard_in_added = 1;
    if (!exec_heap_guard_add(out_ptr, out_capacity, "xpk.unpack.output")) {
        exec_heap_guard_remove(XPK_UNPACK_INPUT_ADDR, (uint32_t)size);
        if (progress_started)
            xpk_progress_console_finalize(0);
        fprintf(stderr,
                "[xpk] failed to register protected output buffer for unpacking\n");
        return 1;
    }
    guard_out_added = 1;

    xpk_progress_set_file_hint(input_path);
    if (!xpk_unpack_buffer(XPK_UNPACK_INPUT_ADDR, (uint32_t)size, out_ptr,
                           out_capacity, &unpacked_len, &error_code)) {
        xpk_progress_set_file_hint(NULL);
        if (guard_out_added)
            exec_heap_guard_remove(out_ptr, out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(XPK_UNPACK_INPUT_ADDR, (uint32_t)size);
        xpk_print_operation_error("XpkUnpack", error_code);
        if (progress_started)
            xpk_progress_console_finalize(0);
        return 1;
    }
    xpk_progress_set_file_hint(NULL);

    if (unpacked_len == 0 || unpacked_len > out_capacity) {
        if (guard_out_added)
            exec_heap_guard_remove(out_ptr, out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(XPK_UNPACK_INPUT_ADDR, (uint32_t)size);
        fprintf(stderr, "[xpk] XpkUnpack returned invalid output length: %u\n",
                (unsigned)unpacked_len);
        if (progress_started)
            xpk_progress_console_finalize(0);
        return 1;
    }

    if (output_override && output_override[0]) {
        snprintf(output_path, sizeof(output_path) - 1, "%s", output_override);
        output_path[sizeof(output_path) - 1] = 0;
    } else {
        derive_unpack_output_path(input_path, output_path, sizeof(output_path));
    }
    if (!output_path[0]) {
        if (guard_out_added)
            exec_heap_guard_remove(out_ptr, out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(XPK_UNPACK_INPUT_ADDR, (uint32_t)size);
        fprintf(stderr, "[xpk] failed to derive output path for: %s\n", input_path);
        if (progress_started)
            xpk_progress_console_finalize(0);
        return 1;
    }

    f = fopen(output_path, "wb");
    if (!f) {
        if (guard_out_added)
            exec_heap_guard_remove(out_ptr, out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(XPK_UNPACK_INPUT_ADDR, (uint32_t)size);
        fprintf(stderr, "[xpk] cannot create output file: %s\n", output_path);
        if (progress_started)
            xpk_progress_console_finalize(0);
        return 1;
    }

    if (fwrite(&g_ram[out_ptr], 1, unpacked_len, f) != unpacked_len) {
        fclose(f);
        if (guard_out_added)
            exec_heap_guard_remove(out_ptr, out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(XPK_UNPACK_INPUT_ADDR, (uint32_t)size);
        fprintf(stderr, "[xpk] failed to write output file: %s\n", output_path);
        if (progress_started)
            xpk_progress_console_finalize(0);
        return 1;
    }
    fclose(f);

    if (guard_out_added)
        exec_heap_guard_remove(out_ptr, out_capacity);
    if (guard_in_added)
        exec_heap_guard_remove(XPK_UNPACK_INPUT_ADDR, (uint32_t)size);

    if (progress_started)
        xpk_progress_console_finalize(1);
    (void)size;
    return 0;
}

static int xpk_pack_all_methods(const char* input_path, uint32_t pack_mode,
                                xpk_transport_mode_t transport_mode) {
    xpk_query_result_t query;
    uint32_t           i;
    uint32_t           ok_count = 0;
    uint32_t           fail_count = 0;

    if (!input_path || !input_path[0]) {
        fprintf(stderr, "[xpk] missing input path\n");
        return 2;
    }

    memset(&query, 0, sizeof(query));
    if (!xpk_query_packers(&query)) {
        xpk_print_operation_error("XpkQuery", query.error_code);
        return 1;
    }
    if (query.packer_count > XPK_MAX_PACKERS) {
        query.packer_count = XPK_MAX_PACKERS;
    }

    for (i = 0; i < query.packer_count; i++) {
        const char* method = query.packer_names[i];
        int         rc;
        if (!method || !method[0])
            continue;

        if (!xpk_reinitialize_runtime("xpk pack all")) {
            fail_count++;
            continue;
        }

        printf("XPK pack ALL\n");
        printf("- method: %s\n", method);
        xpk_progress_console_begin(0);
        rc = xpk_pack_single_file(input_path, method, pack_mode, transport_mode);
        xpk_progress_console_finalize(rc == 0);
        if (rc == 0) {
            ok_count++;
        } else {
            fail_count++;
        }
    }

    printf("XPK pack ALL summary\n");
    printf("- input: %s\n", input_path);
    printf("- success: %u\n", (unsigned)ok_count);
    printf("- failed: %u\n", (unsigned)fail_count);

    return (fail_count == 0) ? 0 : 1;
}

static uint64_t xpk_qpc_now(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (uint64_t)t.QuadPart;
}

static uint32_t xpk_elapsed_ms_since(uint64_t start_tick) {
    LARGE_INTEGER freq;
    uint64_t      now = xpk_qpc_now();
    QueryPerformanceFrequency(&freq);
    if (freq.QuadPart == 0)
        return 0;
    return (uint32_t)(((now - start_tick) * 1000ull) / (uint64_t)freq.QuadPart);
}

static int compare_xpk_bench_rows(const void* a, const void* b) {
    const xpk_bench_row_t* lhs = (const xpk_bench_row_t*)a;
    const xpk_bench_row_t* rhs = (const xpk_bench_row_t*)b;
    if (lhs->success != rhs->success) {
        return rhs->success - lhs->success;
    }
    if (lhs->gain_tenths_percent != rhs->gain_tenths_percent) {
        if (lhs->gain_tenths_percent < rhs->gain_tenths_percent)
            return 1;
        return -1;
    }
    if (lhs->packed_size != rhs->packed_size) {
        if (lhs->packed_size > rhs->packed_size)
            return 1;
        return -1;
    }
    return _stricmp(lhs->method, rhs->method);
}

static void xpk_format_percent_tenths(int32_t value, char* out,
                                      size_t out_size) {
    int32_t     abs_val;
    int32_t     whole;
    int32_t     frac;
    const char* sign;
    if (!out || out_size == 0)
        return;
    sign = (value < 0) ? "-" : "";
    abs_val = (value < 0) ? -value : value;
    whole = abs_val / 10;
    frac = abs_val % 10;
    snprintf(out, out_size, "%s%ld.%ld%%", sign, (long)whole, (long)frac);
}

static uint32_t xpk_compute_speed_kbs(uint32_t bytes, uint32_t elapsed_ms) {
    uint64_t bps;
    if (bytes == 0u || elapsed_ms == 0u)
        return 0u;
    bps = ((uint64_t)bytes * 1000u) / (uint64_t)elapsed_ms;
    return (uint32_t)((bps + 512u) / 1024u);
}

static int xpk_bench_file(const char* input_path, const char* methods_csv) {
    unsigned char* host_buf = 0;
    size_t         host_size = 0;
    int            rc;

    if (!input_path || !input_path[0]) {
        fprintf(stderr, "[xpk] missing input path\n");
        return 2;
    }

    if (!flow_read_host_file(input_path, &host_buf, &host_size)) {
        fprintf(stderr, "[xpk] cannot read input file: %s\n", input_path);
        return 1;
    }

    rc = xpk_bench_buffer(input_path, host_buf, host_size, methods_csv);
    free(host_buf);
    return rc;
}

static int xpk_bench_generated_size(uint32_t    buffer_size,
                                    const char* methods_csv) {
    unsigned char* host_buf;
    char           label[64];
    int            rc;

    if (buffer_size == 0u) {
        fprintf(stderr, "[xpk] invalid generated bench buffer size\n");
        return 1;
    }

    host_buf = (unsigned char*)malloc((size_t)buffer_size);
    if (!host_buf) {
        fprintf(stderr, "[xpk] cannot allocate generated bench buffer (%u bytes)\n",
                (unsigned)buffer_size);
        return 1;
    }

    xpk_fill_compressible_bench_data(host_buf, (size_t)buffer_size);
    snprintf(label, sizeof(label), "<generated:%u>", (unsigned)buffer_size);
    rc = xpk_bench_buffer(label, host_buf, (size_t)buffer_size, methods_csv);
    free(host_buf);
    return rc;
}

static int xpk_bench_buffer(const char*          input_label,
                            const unsigned char* host_buf, size_t host_size,
                            const char* methods_csv) {
    xpk_query_result_t query;
    xpk_bench_row_t    rows[XPK_MAX_PACKERS];
    uint32_t           pack_in_ptr = XPK_PACK_INPUT_ADDR;
    uint32_t           pack_out_ptr;
    uint32_t           pack_out_capacity;
    uint32_t           unpack_out_ptr;
    uint32_t           unpack_out_capacity;
    uint32_t           i;
    uint32_t           row_count = 0;
    uint32_t           selected_count = 0;
    uint32_t           failed = 0;
    uint32_t           usable_limit = m68k_get_usable_memory_limit();

    if (!input_label || !input_label[0])
        input_label = "<buffer>";
    if (!host_buf) {
        fprintf(stderr, "[xpk] missing bench input buffer\n");
        return 1;
    }

    if (host_size == 0 || host_size > 0xFFFFFFFFu) {
        fprintf(stderr, "[xpk] invalid input size for bench: %s\n", input_label);
        return 1;
    }

    memset(&query, 0, sizeof(query));
    if (!xpk_query_packers(&query)) {
        xpk_print_operation_error("XpkQuery", query.error_code);
        return 1;
    }
    if (query.packer_count > XPK_MAX_PACKERS) {
        query.packer_count = XPK_MAX_PACKERS;
    }

    memset(rows, 0, sizeof(rows));

    pack_out_ptr = pack_in_ptr + (uint32_t)host_size + XPK_PACK_GAP_BYTES;
    pack_out_ptr = (pack_out_ptr + 1u) & ~1u;
    if (pack_out_ptr >= usable_limit) {
        fprintf(stderr, "[xpk] input too large for bench memory layout: %s\n",
                input_label);
        return 1;
    }

    pack_out_capacity =
        (uint32_t)host_size + ((uint32_t)host_size / 32u) + 65536u;
    if (pack_out_capacity < 4096u ||
        pack_out_capacity >= (usable_limit - pack_out_ptr)) {
        fprintf(stderr, "[xpk] insufficient packing memory for bench: %s\n",
                input_label);
        return 1;
    }

    unpack_out_ptr = pack_out_ptr + pack_out_capacity + XPK_UNPACK_GAP_BYTES;
    unpack_out_ptr = (unpack_out_ptr + 1u) & ~1u;
    if (unpack_out_ptr >= usable_limit) {
        fprintf(stderr, "[xpk] insufficient unpack memory for bench: %s\n",
                input_label);
        return 1;
    }
    unpack_out_capacity = usable_limit - unpack_out_ptr;
    if (unpack_out_capacity <= 4096u) {
        fprintf(stderr, "[xpk] insufficient unpack memory for bench: %s\n",
                input_label);
        return 1;
    }

    for (i = 0; i < query.packer_count; i++) {
        const char*      method = query.packer_names[i];
        xpk_bench_row_t* row;
        uint32_t         packed_len = 0;
        uint32_t         unpacked_len = 0;
        int32_t          pack_error = -1;
        int32_t          unpack_error = -1;
        uint64_t         start_tick;
        int              guard_in_added = 0;
        int              guard_pack_added = 0;
        int              guard_unpack_added = 0;

        if (!xpk_csv_contains_method(methods_csv, method)) {
            continue;
        }
        selected_count++;
        row = &rows[row_count++];
        memset(row, 0, sizeof(*row));
        if (method && method[0]) {
            snprintf(row->method, sizeof(row->method), "%s", method);
        } else {
            snprintf(row->method, sizeof(row->method), "%s", "<none>");
            row->pack_error = -16;
            row->unpack_error = -16;
            xpk_bench_set_failure_status(row, "setup", -16);
            row->gain_tenths_percent = -10000;
            failed++;
            continue;
        }

        if (!xpk_reinitialize_runtime("xpk bench")) {
            row->pack_error = -1;
            row->unpack_error = -16;
            xpk_bench_set_failure_status(row, "reinit", -1);
            row->gain_tenths_percent = -10000;
            failed++;
            continue;
        }

        if (!exec_heap_guard_add(pack_in_ptr, (uint32_t)host_size,
                                 "xpk.bench.input")) {
            row->pack_error = -7;
            row->unpack_error = -16;
            xpk_bench_set_failure_status(row, "setup/input", -7);
            row->gain_tenths_percent = -10000;
            failed++;
            continue;
        }
        guard_in_added = 1;
        if (!exec_heap_guard_add(pack_out_ptr, pack_out_capacity,
                                 "xpk.bench.pack.output")) {
            exec_heap_guard_remove(pack_in_ptr, (uint32_t)host_size);
            row->pack_error = -7;
            row->unpack_error = -16;
            xpk_bench_set_failure_status(row, "setup/pack", -7);
            row->gain_tenths_percent = -10000;
            failed++;
            continue;
        }
        guard_pack_added = 1;
        if (!exec_heap_guard_add(unpack_out_ptr, unpack_out_capacity,
                                 "xpk.bench.unpack.output")) {
            exec_heap_guard_remove(pack_out_ptr, pack_out_capacity);
            exec_heap_guard_remove(pack_in_ptr, (uint32_t)host_size);
            row->pack_error = -7;
            row->unpack_error = -16;
            xpk_bench_set_failure_status(row, "setup/unpack", -7);
            row->gain_tenths_percent = -10000;
            failed++;
            continue;
        }
        guard_unpack_added = 1;

        memcpy(&g_ram[pack_in_ptr], host_buf, host_size);

        start_tick = xpk_qpc_now();
        if (!xpk_pack_buffer(pack_in_ptr, (uint32_t)host_size, input_label, method,
                             0u, pack_out_ptr, pack_out_capacity, &packed_len,
                             &pack_error)) {
            row->pack_time_ms = xpk_elapsed_ms_since(start_tick);
            row->pack_error = pack_error;
            row->unpack_error = -16;
            xpk_bench_set_failure_status(row, "pack", pack_error);
            row->gain_tenths_percent = -10000;
            if (guard_unpack_added)
                exec_heap_guard_remove(unpack_out_ptr, unpack_out_capacity);
            if (guard_pack_added)
                exec_heap_guard_remove(pack_out_ptr, pack_out_capacity);
            if (guard_in_added)
                exec_heap_guard_remove(pack_in_ptr, (uint32_t)host_size);
            failed++;
            continue;
        }
        row->pack_time_ms = xpk_elapsed_ms_since(start_tick);
        row->packed_size = packed_len;
        row->crunch_speed_kbs =
            xpk_compute_speed_kbs((uint32_t)host_size, row->pack_time_ms);
        row->pack_error = pack_error;

        start_tick = xpk_qpc_now();
        xpk_progress_set_file_hint(input_label);
        if (!xpk_unpack_buffer(pack_out_ptr, packed_len, unpack_out_ptr,
                               unpack_out_capacity, &unpacked_len, &unpack_error)) {
            xpk_progress_set_file_hint(NULL);
            row->unpack_time_ms = xpk_elapsed_ms_since(start_tick);
            row->unpack_error = unpack_error;
            xpk_bench_set_failure_status(row, "unpack", unpack_error);
            row->gain_tenths_percent = -10000;
            if (guard_unpack_added)
                exec_heap_guard_remove(unpack_out_ptr, unpack_out_capacity);
            if (guard_pack_added)
                exec_heap_guard_remove(pack_out_ptr, pack_out_capacity);
            if (guard_in_added)
                exec_heap_guard_remove(pack_in_ptr, (uint32_t)host_size);
            failed++;
            continue;
        }
        xpk_progress_set_file_hint(NULL);
        row->unpack_time_ms = xpk_elapsed_ms_since(start_tick);
        row->decrunch_speed_kbs =
            xpk_compute_speed_kbs(unpacked_len, row->unpack_time_ms);
        row->unpack_error = unpack_error;

        if (unpacked_len != (uint32_t)host_size ||
            memcmp(&g_ram[unpack_out_ptr], host_buf, host_size) != 0) {
            row->unpack_error = -20;
            xpk_bench_set_failure_status(row, "roundtrip", -20);
            row->gain_tenths_percent = -10000;
            if (guard_unpack_added)
                exec_heap_guard_remove(unpack_out_ptr, unpack_out_capacity);
            if (guard_pack_added)
                exec_heap_guard_remove(pack_out_ptr, pack_out_capacity);
            if (guard_in_added)
                exec_heap_guard_remove(pack_in_ptr, (uint32_t)host_size);
            failed++;
            continue;
        }

        {
            int64_t delta = (int64_t)(uint32_t)host_size - (int64_t)packed_len;
            int64_t scaled = (delta * 1000ll) / (int64_t)(uint32_t)host_size;
            row->gain_tenths_percent = (int32_t)scaled;
        }
        snprintf(row->status, sizeof(row->status), "%s", "ok");
        row->success = 1;

        if (guard_unpack_added)
            exec_heap_guard_remove(unpack_out_ptr, unpack_out_capacity);
        if (guard_pack_added)
            exec_heap_guard_remove(pack_out_ptr, pack_out_capacity);
        if (guard_in_added)
            exec_heap_guard_remove(pack_in_ptr, (uint32_t)host_size);
    }

    if (methods_csv && methods_csv[0] && selected_count == 0u) {
        fprintf(stderr, "[xpk] --methods matched no available packers: %s\n",
                methods_csv);
        return 2;
    }

    qsort(rows, row_count, sizeof(rows[0]), compare_xpk_bench_rows);

    flow_table_print_border_pipe();
    printf(" %-6s ", "Method");
    flow_table_print_border_pipe();
    printf(" %-47s ", "Status");
    flow_table_print_border_pipe();
    printf(" %-11s ", "Packed size");
    flow_table_print_border_pipe();
    printf(" %-8s ", "Gain");
    flow_table_print_border_pipe();
    printf(" %-12s ", "Crunch speed");
    flow_table_print_border_pipe();
    printf(" %-14s ", "Decrunch speed");
    flow_table_print_border_pipe();
    putchar('\n');
    flow_table_print_border_rule(
        "|--------|-------------------------------------------------|-------------|----------|--------------|----------------|");

    for (i = 0; i < row_count; i++) {
        char gain_text[24];
        char crunch_speed_text[24];
        char decrunch_speed_text[24];
        char packed_text[24];

        if (rows[i].success) {
            snprintf(packed_text, sizeof(packed_text), "%u",
                     (unsigned)rows[i].packed_size);
            xpk_format_percent_tenths(rows[i].gain_tenths_percent, gain_text,
                                      sizeof(gain_text));
            if (rows[i].crunch_speed_kbs > 0u) {
                snprintf(crunch_speed_text, sizeof(crunch_speed_text), "%u kB/s",
                         (unsigned)rows[i].crunch_speed_kbs);
            } else {
                snprintf(crunch_speed_text, sizeof(crunch_speed_text), "%s", "n/a");
            }
            if (rows[i].decrunch_speed_kbs > 0u) {
                snprintf(decrunch_speed_text, sizeof(decrunch_speed_text), "%u kB/s",
                         (unsigned)rows[i].decrunch_speed_kbs);
            } else {
                snprintf(decrunch_speed_text, sizeof(decrunch_speed_text), "%s", "n/a");
            }
        } else {
            snprintf(packed_text, sizeof(packed_text), "%s", "-");
            snprintf(gain_text, sizeof(gain_text), "%s", "-");
            snprintf(crunch_speed_text, sizeof(crunch_speed_text), "%s", "-");
            snprintf(decrunch_speed_text, sizeof(decrunch_speed_text), "%s", "-");
        }

        flow_table_print_border_pipe();
        printf(" %-6s ", rows[i].method[0] ? rows[i].method : "-");
        flow_table_print_border_pipe();
        printf(" %-47.47s ", rows[i].status[0] ? rows[i].status : "unknown failure");
        flow_table_print_border_pipe();
        printf(" %11s ", packed_text);
        flow_table_print_border_pipe();
        printf(" %8s ", gain_text);
        flow_table_print_border_pipe();
        printf(" %12s ", crunch_speed_text);
        flow_table_print_border_pipe();
        printf(" %14s ", decrunch_speed_text);
        flow_table_print_border_pipe();
        putchar('\n');
    }
    return (failed == 0u) ? 0 : 1;
}

int run_xpk_flow(int argc, char** argv) {
    enum
    {
        MAX_PACKERS = XPK_MAX_PACKERS
    };
    int                  color_enabled = flow_auto_detect_color_enabled();
    int                  do_query = 0;
    int                  do_file_info = 0;
    int                  do_bench = 0;
    int                  do_pack = 0;
    int                  do_unpack = 0;
    const char*          pack_input = 0;
    const char*          effective_pack_input = 0;
    const char*          unpack_output = 0;
    const char*          pack_method = 0;
    const char*          pass_value = 0;
    const char*          transport_arg = 0;
    const char*          bench_methods = 0;
    uint32_t             pack_mode = 0;
    uint32_t             bench_size = 0;
    char                 pack_input_pattern[MAX_PATH * 2];
    int                  pack_mode_set = 0;
    int                  bench_size_set = 0;
    int                  input_is_wildcard = 0;
    int                  recursive = 0;
    int                  summary_enabled = 0;
    int                  progress_enabled = 0;
    xpk_transport_mode_t transport_mode = XPK_TRANSPORT_AUTO;
    double               progress_interval_seconds = 5.0;
    int                  argi;
    uint16_t             lib_ver = 0;
    uint16_t             lib_rev = 0;
    xpk_query_result_t   query;
    xpk_packer_info_t    info;
    xpk_list_row_t       rows[MAX_PACKERS];
    uint8_t              row_query_error[MAX_PACKERS];
    uint32_t             info_ok = 0;
    uint32_t             info_fail = 0;
    size_t               id_width = 6;
    size_t               name_width = 4;
    size_t               desc_width = 5;
    uint32_t             i;

    memset(row_query_error, 0, sizeof(row_query_error));

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();

    if (argc >= 2 && strcmp(argv[1], "list") == 0) {
        do_query = 1;
        argi = 2;
    } else if (argc >= 2 && strcmp(argv[1], "pack") == 0) {
        do_pack = 1;
        if (argc >= 3) {
            pack_input = argv[2];
        }
        argi = 3;
    } else if (argc >= 2 && strcmp(argv[1], "unpack") == 0) {
        do_unpack = 1;
        if (argc >= 3) {
            pack_input = argv[2];
        }
        if (argc >= 4 && argv[3][0] != '-') {
            unpack_output = argv[3];
            argi = 4;
        } else {
            argi = 3;
        }
    } else if (argc >= 2 && strcmp(argv[1], "scan") == 0) {
        do_file_info = 1;
        if (argc >= 3) {
            pack_input = argv[2];
        }
        argi = 3;
    } else if (argc >= 2 && strcmp(argv[1], "bench") == 0) {
        do_bench = 1;
        if (argc >= 3 && argv[2][0] != '-') {
            pack_input = argv[2];
            argi = 3;
        } else {
            argi = 2;
        }
    } else {
        print_usage();
        return 2;
    }

    for (; argi < argc; argi++) {
        int runtime_option_rc =
            flow_try_handle_runtime_option(argc, argv, &argi, "xpk");
        int         common_option_rc;
        const char* arg = argv[argi];
        if (runtime_option_rc < 0) {
            return 2;
        }
        if (runtime_option_rc > 0) {
            continue;
        }
        common_option_rc = flow_try_handle_common_flow_option(
            argc, argv, &argi, "xpk", &color_enabled, NULL);
        if (common_option_rc < 0) {
            return 2;
        }
        if (common_option_rc > 0) {
            continue;
        }
        arg = argv[argi];
        if (strcmp(arg, "--method") == 0) {
            if ((argi + 1) >= argc) {
                print_usage();
                return 2;
            }
            pack_method = argv[++argi];
            continue;
        }
        if (strcmp(arg, "--transport") == 0) {
            if ((argi + 1) >= argc) {
                print_usage();
                return 2;
            }
            transport_arg = argv[++argi];
            if (_stricmp(transport_arg, "auto") == 0) {
                transport_mode = XPK_TRANSPORT_AUTO;
            } else if (_stricmp(transport_arg, "mem") == 0) {
                transport_mode = XPK_TRANSPORT_MEM;
            } else if (_stricmp(transport_arg, "file") == 0) {
                transport_mode = XPK_TRANSPORT_FILE;
            } else if (_stricmp(transport_arg, "stream") == 0) {
                transport_mode = XPK_TRANSPORT_STREAM;
            } else {
                fprintf(stderr,
                        "[xpk] invalid --transport '%s' "
                        "(expected auto|mem|file|stream)\n",
                        transport_arg);
                return 2;
            }
            continue;
        }
        if (strcmp(arg, "--pack-mode") == 0) {
            unsigned long parsed = 0;
            char*         endptr = 0;
            if ((argi + 1) >= argc) {
                print_usage();
                return 2;
            }
            parsed = strtoul(argv[++argi], &endptr, 10);
            if (!endptr || *endptr != 0 || parsed > 100ul) {
                fprintf(stderr, "[xpk] invalid --pack-mode '%s' (expected 0..100)\n",
                        argv[argi]);
                return 2;
            }
            pack_mode = (uint32_t)parsed;
            pack_mode_set = 1;
            continue;
        }
        if (strcmp(arg, "--size") == 0) {
            if ((argi + 1) >= argc ||
                !xpk_parse_size_u32(argv[argi + 1], &bench_size)) {
                fprintf(stderr,
                        "[xpk] invalid --size '%s' (expected positive bytes, optional "
                        "K/M/G suffix)\n",
                        (argi + 1) < argc ? argv[argi + 1] : "");
                return 2;
            }
            bench_size_set = 1;
            argi++;
            continue;
        }
        if (strcmp(arg, "--methods") == 0) {
            if ((argi + 1) >= argc) {
                print_usage();
                return 2;
            }
            bench_methods = argv[++argi];
            if (!bench_methods[0]) {
                fprintf(stderr, "[xpk] invalid --methods value\n");
                return 2;
            }
            continue;
        }
        if (strcmp(arg, "--pass") == 0) {
            if ((argi + 1) >= argc) {
                print_usage();
                return 2;
            }
            pass_value = argv[++argi];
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
                argc, argv, &argi, "xpk", &progress_enabled,
                &progress_interval_seconds);
            if (progress_option_rc < 0) {
                return 2;
            }
            if (progress_option_rc > 0) {
                continue;
            }
        }
        print_usage();
        return 2;
    }

    if ((do_file_info || do_pack || do_unpack || do_bench) && !bench_size_set) {
        if (pack_input && pack_input[0]) {
            if (!flow_prepare_input_pattern(pack_input, pack_input_pattern,
                                            sizeof(pack_input_pattern),
                                            &input_is_wildcard)) {
                fprintf(stderr, "[xpk] invalid input path: %s\n", pack_input);
                return 2;
            }
            effective_pack_input = pack_input_pattern;
        }
    }
    if (!effective_pack_input) {
        effective_pack_input = pack_input;
    }

    if (progress_enabled && !do_file_info) {
        fprintf(stderr, "[xpk] --progress is supported only with scan command\n");
        return 2;
    }

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();

    if (!m68k_embed_init()) {
        fprintf(stderr, "[xpk] m68k init failed\n");
        return 1;
    }
    xpk_set_password(pass_value);
    if (!xpk_init_library()) {
        fprintf(stderr, "[xpk] xpkmaster init failed\n");
        return 1;
    }

    if (do_file_info) {
        double   scan_started_ms = flow_summary_now_ms();
        double   scan_elapsed_ms = 0.0;
        unsigned scanned_files = 0;
        unsigned recognized_files = 0;
        if (!pack_input || pack_method || pack_mode_set || unpack_output) {
            print_usage();
            return 2;
        }
        if (input_is_wildcard) {
            xpk_wildcard_info_ctx_t ctx;
            flow_batch_progress_t   progress;
            int                     matched = 0;
            memset(&ctx, 0, sizeof(ctx));
            memset(&progress, 0, sizeof(progress));
            ctx.progress = progress_enabled ? &progress : NULL;
            if (progress_enabled) {
                if (flow_batch_progress_prepare_for_wildcard(
                        &progress, "xpk", "files", "recognized", effective_pack_input,
                        recursive, progress_interval_seconds, 0u) < 0) {
                    fprintf(stderr, "[xpk] wildcard matched no files: %s\n",
                            effective_pack_input);
                    return 1;
                }
            }
            if (flow_expand_wildcard_matches_ex(effective_pack_input,
                                                xpk_wildcard_info_cb, &ctx, &matched,
                                                recursive) != 0 ||
                matched == 0) {
                fprintf(stderr, "[xpk] wildcard matched no files: %s\n",
                        effective_pack_input);
                return 1;
            }
            if (progress_enabled) {
                flow_batch_progress_finish(&progress, ctx.recognized_files);
            }
            scanned_files = ctx.scanned_files;
            recognized_files = ctx.recognized_files;
            scan_elapsed_ms = flow_summary_now_ms() - scan_started_ms;
            if (summary_enabled) {
                flow_metric_item_t summary_items[3];
                summary_items[0].label = "files";
                summary_items[0].value = scanned_files;
                summary_items[1].label = "recognized";
                summary_items[1].value = recognized_files;
                summary_items[2].label = "errors";
                summary_items[2].value = scanned_files >= recognized_files
                                             ? (scanned_files - recognized_files)
                                             : 0u;
                flow_print_scan_summary_line(
                    stdout, 2, summary_items,
                    sizeof(summary_items) / sizeof(summary_items[0]), scan_elapsed_ms);
            }
            return ctx.any_error ? 1 : 0;
        }
        {
            int rc = xpk_info_single_file(effective_pack_input);
            scanned_files = 1;
            recognized_files = (rc == 0) ? 1u : 0u;
            scan_elapsed_ms = flow_summary_now_ms() - scan_started_ms;
            if (summary_enabled) {
                flow_metric_item_t summary_items[3];
                summary_items[0].label = "files";
                summary_items[0].value = scanned_files;
                summary_items[1].label = "recognized";
                summary_items[1].value = recognized_files;
                summary_items[2].label = "errors";
                summary_items[2].value = (rc == 0) ? 0u : 1u;
                flow_print_scan_summary_line(
                    stdout, 2, summary_items,
                    sizeof(summary_items) / sizeof(summary_items[0]), scan_elapsed_ms);
            }
            return rc;
        }
    }

    if (do_bench) {
        if (pack_method || pack_mode_set || unpack_output || do_query || do_pack ||
            do_unpack) {
            print_usage();
            return 2;
        }
        if ((pack_input && pack_input[0]) && bench_size_set) {
            fprintf(stderr,
                    "[xpk] bench accepts either <input_file> or --size, not both\n");
            return 2;
        }
        if ((!pack_input || !pack_input[0]) && !bench_size_set) {
            print_usage();
            return 2;
        }
        if (bench_size_set) {
            return xpk_bench_generated_size(bench_size, bench_methods);
        }
        if (input_is_wildcard) {
            xpk_wildcard_bench_ctx_t ctx;
            int                      matched = 0;
            memset(&ctx, 0, sizeof(ctx));
            ctx.methods_csv = bench_methods;
            if (flow_expand_wildcard_matches_ex(effective_pack_input,
                                                xpk_wildcard_bench_cb, &ctx, &matched,
                                                recursive) != 0 ||
                matched == 0) {
                fprintf(stderr, "[xpk] wildcard matched no files: %s\n",
                        effective_pack_input);
                return 1;
            }
            return ctx.any_error ? 1 : 0;
        }
        return xpk_bench_file(effective_pack_input, bench_methods);
    }

    if (do_pack) {
        int rc;
        if (!pack_input || !pack_method) {
            print_usage();
            return 2;
        }
        if (input_is_wildcard) {
            xpk_wildcard_pack_ctx_t ctx;
            int                     matched = 0;
            memset(&ctx, 0, sizeof(ctx));
            ctx.pack_mode = pack_mode;
            ctx.transport_mode = transport_mode;
            ctx.method = pack_method;
            if (flow_expand_wildcard_matches_ex(effective_pack_input,
                                                xpk_wildcard_pack_cb, &ctx, &matched,
                                                recursive) != 0 ||
                matched == 0) {
                fprintf(stderr, "[xpk] wildcard matched no files: %s\n",
                        effective_pack_input);
                return 1;
            }
            return ctx.any_error ? 1 : 0;
        }
        if (_stricmp(pack_method, "ALL") == 0) {
            return xpk_pack_all_methods(effective_pack_input, pack_mode,
                                        transport_mode);
        }
        xpk_progress_console_begin(0);
        rc = xpk_pack_single_file(effective_pack_input, pack_method, pack_mode,
                                  transport_mode);
        xpk_progress_console_finalize(rc == 0);
        return rc;
    }

    if (do_unpack) {
        int                  rc;
        xpk_transport_mode_t unpack_mode = transport_mode;
        if (!pack_input || pack_method || pack_mode_set) {
            print_usage();
            return 2;
        }
        if (input_is_wildcard && unpack_output && unpack_output[0]) {
            fprintf(stderr,
                    "[xpk] wildcard input does not support output_file argument\n");
            return 2;
        }
        if (input_is_wildcard) {
            xpk_wildcard_unpack_ctx_t ctx;
            int                       matched = 0;
            memset(&ctx, 0, sizeof(ctx));
            ctx.transport_mode = unpack_mode;
            if (flow_expand_wildcard_matches_ex(effective_pack_input,
                                                xpk_wildcard_unpack_cb, &ctx,
                                                &matched, recursive) != 0 ||
                matched == 0) {
                fprintf(stderr, "[xpk] wildcard matched no files: %s\n",
                        effective_pack_input);
                return 1;
            }
            return ctx.any_error ? 1 : 0;
        }
        rc = xpk_unpack_single_file(effective_pack_input, unpack_output,
                                    unpack_mode);
        return rc;
    }

    if (!do_query) {
        print_usage();
        return 2;
    }

    (void)m68k_lib_get_version_from_base(g_xpkmaster_base, &lib_ver, &lib_rev);

    memset(&query, 0, sizeof(query));
    if (!xpk_query_packers(&query)) {
        xpk_print_operation_error("XpkQuery", query.error_code);
        return 1;
    }

    fputs("  ", stdout);
    flow_print_library_identity_line(stdout, "xpkmaster", g_xpkmaster_base,
                                     lib_ver, lib_rev);
    if (query.packer_count > MAX_PACKERS) {
        query.packer_count = MAX_PACKERS;
    }

    flow_print_library_metric_line(stdout, 4, "Sub libraries",
                                   (unsigned)query.packer_count, NULL, 0);

    for (i = 0; i < query.packer_count; i++) {
        const char* id =
            query.packer_names[i][0] ? query.packer_names[i] : "<unnamed>";
        const char* long_name = id;
        const char* desc = "-";
        size_t      len_id;
        size_t      len_name;
        size_t      len_desc;

        memset(&info, 0, sizeof(info));
        memset(&rows[i], 0, sizeof(rows[i]));
        row_query_error[i] = 0u;

        if (xpk_query_packer_info(id, &info)) {
            info_ok++;
            if (info.long_name[0])
                long_name = info.long_name;
            if (info.description[0])
                desc = info.description;
        } else {
            info_fail++;
            row_query_error[i] = 1u;
        }

        flow_convert_text_for_console(id, rows[i].id, sizeof(rows[i].id));
        flow_convert_text_for_console(long_name, rows[i].name,
                                      sizeof(rows[i].name));
        flow_convert_text_for_console(desc, rows[i].desc, sizeof(rows[i].desc));

        len_id = flow_text_display_width(rows[i].id);
        len_name = flow_text_display_width(rows[i].name);
        len_desc = flow_text_display_width(rows[i].desc);
        if (len_id > id_width)
            id_width = len_id;
        if (len_name > name_width)
            name_width = len_name;
        if (len_desc > desc_width)
            desc_width = len_desc;
    }

    if (!g_verbose_enabled) {
        print_algorithms_table_header(id_width, name_width, desc_width);
    }
    for (i = 0; i < query.packer_count; i++) {
        const char* id = rows[i].id[0] ? rows[i].id : "<unnamed>";

        if (!g_verbose_enabled) {
            flow_table_print_border_pipe();
            printf(" %-*s ", (int)id_width, rows[i].id);
            flow_table_print_border_pipe();
            putchar(' ');
            flow_print_table_cell_left_colored(rows[i].name, (int)name_width,
                                               flow_table_name_color());
            putchar(' ');
            flow_table_print_border_pipe();
            printf(" %-*s ", (int)desc_width, rows[i].desc);
            flow_table_print_border_pipe();
            putchar('\n');
        }

        if (g_verbose_enabled) {
            xpk_mode_info_t mode_info;
            xpk_mode_info_t mode_infos[128];
            uint32_t        mode_starts[128];
            uint32_t        mode_ends[128];
            uint32_t        mode_cursor = 0;
            uint32_t        mode_rows = 0;
            int32_t         first_mode_error = 0;
            const char*     display_name = rows[i].name[0] ? rows[i].name : id;
            const char*     display_desc = rows[i].desc[0] ? rows[i].desc : "-";

            fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stdout);
            printf("%s: %s - %s\n\n", id, display_name, display_desc);
            fputs(flow_color_code(FLOW_CLR_RESET), stdout);

            while (mode_cursor <= 100u) {
                memset(&mode_info, 0, sizeof(mode_info));
                if (!xpk_query_mode_info(id, mode_cursor, &mode_info)) {
                    if (first_mode_error == 0)
                        first_mode_error = mode_info.error_code;
                    break;
                }
                if (mode_info.upto < mode_cursor) {
                    mode_info.upto = mode_cursor;
                }
                if (mode_rows <
                    (uint32_t)(sizeof(mode_infos) / sizeof(mode_infos[0]))) {
                    mode_infos[mode_rows] = mode_info;
                    mode_starts[mode_rows] = mode_cursor;
                    mode_ends[mode_rows] = mode_info.upto;
                }
                mode_rows++;
                if (mode_info.upto >= 100u)
                    break;
                mode_cursor = mode_info.upto + 1u;
            }
            if (mode_rows == 0) {
                char        error_text[128];
                const char* detail = xpk_error_text_or_fallback(
                    first_mode_error, error_text, sizeof(error_text));
                if (detail) {
                    printf("Modes: unavailable (err=%d): %s\n", (int)first_mode_error,
                           detail);
                } else {
                    printf("Modes: unavailable (err=%d)\n", (int)first_mode_error);
                }
                if (first_mode_error != 0)
                    row_query_error[i] = 1u;
            } else {
                uint32_t printable_rows = mode_rows;
                uint32_t j;
                if (printable_rows >
                    (uint32_t)(sizeof(mode_infos) / sizeof(mode_infos[0]))) {
                    printable_rows =
                        (uint32_t)(sizeof(mode_infos) / sizeof(mode_infos[0]));
                }
                print_mode_table_header_verbose();
                for (j = 0; j < printable_rows; j++) {
                    print_mode_range_verbose(mode_starts[j], mode_ends[j],
                                             &mode_infos[j]);
                }
            }
            printf("\n");
        }
    }

    if (g_verbose_enabled && (query.error_code != 0 || info_fail > 0u)) {
        int any = 0;
        printf("Sub-libraries with query error:\n");
        for (i = 0; i < query.packer_count; i++) {
            if (row_query_error[i]) {
                const char* id = rows[i].id[0] ? rows[i].id : "<unnamed>";
                printf("- %s\n", id);
                any = 1;
            }
        }
        if (!any && query.error_code != 0) {
            printf("- <query>\n");
        }
    }

    (void)info_ok;
    (void)info_fail;

    return 0;
}
