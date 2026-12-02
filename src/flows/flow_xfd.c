#include "flow_archive_scan_utils.h"
#include "flow_library_summary.h"
#include "flow_output_utils.h"
#include "flow_path_utils.h"
#include "hunk_analysis.h"
#include "shim_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

#define XFD_SCAN_INPUT_ADDR EMU_FILE_INPUT_ADDR
#define XFD_SCAN_GAP_BYTES 0x00001000u
#define XFD_MULTI_PASS_MAX 16u
#define XFD_SCAN_EMBEDDED_MAX_MATCHES 1024u
#define XFD_SCAN_RECURSION_LIMIT 4u
#define XFD_XAD_DEPTH_HARD_LIMIT 16u

static int      g_xfd_tag_enabled = 0;
static uint32_t g_xfd_xad_depth = 1u;

typedef struct
{
    char     name[128];
    char     features[128];
    uint16_t packer_flags;
    uint8_t  has_recog_buffer;
    uint8_t  has_decrunch_buffer;
    uint8_t  has_recog_segment;
    uint8_t  has_decrunch_segment;
} xfd_slave_row_t;

enum
{
    XFDM_FIRST_SLAVE_OFF_0 = 0x2A,
    XFDM_FIRST_SLAVE_OFF_1 = 0x2C,
    XFDM_FIRST_SLAVE_OFF_2 = 0x28,

    XFDS_Next = 0,
    XFDS_Version = 4,
    XFDS_MasterVersion = 6,
    XFDS_PackerName = 8,
    XFDS_PackerFlags = 12,
    XFDS_RecogBuffer = 16,
    XFDS_DecrunchBuffer = 20,
    XFDS_RecogSegment = 24,
    XFDS_DecrunchSegment = 28,
    XFDS_SlaveID = 32,
    XFDS_SIZE = 40
};

enum
{
    XFDPFF_RELOC = 0x0001,
    XFDPFF_ADDR = 0x0002,
    XFDPFF_DATA = 0x0004,
    XFDPFF_PASSWORD = 0x0010,
    XFDPFF_RELMODE = 0x0020,
    XFDPFF_KEY16 = 0x0040,
    XFDPFF_KEY32 = 0x0080,
    XFDPFF_RECOGLEN = 0x0100,
    XFDPFF_USERTARGET = 0x0200,
    XFDPFF_EXTERN = 0x8000
};

static int is_nonempty_cstr_ptr(uint32_t ptr) {
    if (!ptr_in_ram_range(ptr, 1))
        return 0;
    return g_ram[ptr] != 0 ? 1 : 0;
}

static int xfd_is_plausible_slave(uint32_t slave_ptr) {
    uint32_t name_ptr;
    uint16_t version;
    if (!ptr_in_ram_range(slave_ptr, XFDS_SIZE))
        return 0;
    name_ptr = m68k_mem_rd32be_at(slave_ptr + XFDS_PackerName);
    if (!is_nonempty_cstr_ptr(name_ptr))
        return 0;
    version = m68k_mem_rd16be_at(slave_ptr + XFDS_Version);
    if (version == 0 || version > 16)
        return 0;
    return 1;
}

static uint32_t xfd_read_first_slave_ptr(uint32_t lib_base) {
    const uint32_t offsets[] = {XFDM_FIRST_SLAVE_OFF_0, XFDM_FIRST_SLAVE_OFF_1,
                                XFDM_FIRST_SLAVE_OFF_2};
    size_t         i;
    for (i = 0; i < (sizeof(offsets) / sizeof(offsets[0])); i++) {
        uint32_t off = offsets[i];
        uint32_t ptr;
        if (!ptr_in_ram_range(lib_base + off, 4))
            continue;
        ptr = m68k_mem_rd32be_at(lib_base + off);
        if (ptr == 0)
            continue;
        if (xfd_is_plausible_slave(ptr))
            return ptr;
    }
    return 0;
}

static const char* xfd_packer_type_label(uint16_t flags) {
    if (flags & XFDPFF_RELOC)
        return "reloc";
    if (flags & XFDPFF_ADDR)
        return "addr";
    if (flags & XFDPFF_DATA)
        return "data";
    return "unk";
}

static void xfd_format_features(uint16_t flags, char* out, size_t out_size) {
    char*  cursor;
    size_t remaining;
    int    first = 1;
    if (!out || out_size == 0)
        return;
    out[0] = 0;
    cursor = out;
    remaining = out_size;

    if (flags & XFDPFF_PASSWORD) {
        flow_append_delimited_token(&cursor, &remaining, ", ", "password", !first);
        first = 0;
    }
    if (flags & XFDPFF_KEY16) {
        flow_append_delimited_token(&cursor, &remaining, ", ", "key16", !first);
        first = 0;
    }
    if (flags & XFDPFF_KEY32) {
        flow_append_delimited_token(&cursor, &remaining, ", ", "key32", !first);
        first = 0;
    }
    if (flags & XFDPFF_RECOGLEN) {
        flow_append_delimited_token(&cursor, &remaining, ", ", "target-length",
                                    !first);
        first = 0;
    }
    if (flags & XFDPFF_USERTARGET) {
        flow_append_delimited_token(&cursor, &remaining, ", ", "user-target",
                                    !first);
        first = 0;
    }
    if (flags & XFDPFF_RELMODE) {
        flow_append_delimited_token(&cursor, &remaining, ", ", "relocation-mode",
                                    !first);
        first = 0;
    }
    if (flags & XFDPFF_EXTERN) {
        flow_append_delimited_token(&cursor, &remaining, ", ", "external", !first);
        first = 0;
    }

    if (first) {
        (void)snprintf(cursor, remaining, "-");
    }
}

static int compare_xfd_rows_by_name(const void* a, const void* b) {
    const xfd_slave_row_t* ra = (const xfd_slave_row_t*)a;
    const xfd_slave_row_t* rb = (const xfd_slave_row_t*)b;
    int                    c = _stricmp(ra->name, rb->name);
    if (c != 0)
        return c;
    return (int)ra->packer_flags - (int)rb->packer_flags;
}

static void print_xfd_table_rule(size_t name_width, size_t features_width) {
    size_t i;
    fputs(flow_color_code(flow_table_border_color()), stdout);
    putchar(FLOW_TABLE_COL_SEP);
    for (i = 0; i < name_width + 2; i++)
        putchar(FLOW_TABLE_RULE_DASH);
    printf("%c-----%c-----%c-----%c-----%c---------%c", FLOW_TABLE_RULE_CROSS,
           FLOW_TABLE_RULE_CROSS, FLOW_TABLE_RULE_CROSS, FLOW_TABLE_RULE_CROSS,
           FLOW_TABLE_RULE_CROSS, FLOW_TABLE_RULE_CROSS);
    for (i = 0; i < features_width + 2; i++)
        putchar(FLOW_TABLE_RULE_DASH);
    putchar(FLOW_TABLE_COL_SEP);
    putchar('\n');
    fputs(flow_color_code(FLOW_CLR_RESET), stdout);
}

static size_t
collect_xfd_slaves_from_library(xfd_slave_row_t* rows, size_t capacity,
                                unsigned* out_internal, unsigned* out_external,
                                unsigned* out_reloc, unsigned* out_addr,
                                unsigned* out_data, unsigned* out_truncated) {
    uint32_t slave_ptr;
    size_t   count = 0;
    size_t   total = 0;
    unsigned guard = 0;
    if (out_internal)
        *out_internal = 0;
    if (out_external)
        *out_external = 0;
    if (out_reloc)
        *out_reloc = 0;
    if (out_addr)
        *out_addr = 0;
    if (out_data)
        *out_data = 0;
    if (out_truncated)
        *out_truncated = 0;

    slave_ptr = xfd_read_first_slave_ptr(g_xfdmaster_base);
    if (slave_ptr == 0)
        return 0;

    while (slave_ptr && guard++ < FLOW_ITERATION_GUARD_LIMIT) {
        total++;

        uint32_t next_ptr;
        uint32_t name_ptr;
        uint16_t flags;
        if (!ptr_in_ram_range(slave_ptr, XFDS_SIZE))
            break;

        next_ptr = m68k_mem_rd32be_at(slave_ptr + XFDS_Next);
        name_ptr = m68k_mem_rd32be_at(slave_ptr + XFDS_PackerName);
        flags = m68k_mem_rd16be_at(slave_ptr + XFDS_PackerFlags);

        if (out_external) {
            if (flags & XFDPFF_EXTERN)
                (*out_external)++;
            else
                (*out_internal)++;
        }
        if (out_reloc && (flags & XFDPFF_RELOC))
            (*out_reloc)++;
        if (out_addr && (flags & XFDPFF_ADDR))
            (*out_addr)++;
        if (out_data && (flags & XFDPFF_DATA))
            (*out_data)++;

        if (rows && count < capacity) {
            xfd_slave_row_t* row = &rows[count++];
            memset(row, 0, sizeof(*row));
            read_68k_cstr_safe(name_ptr, row->name, sizeof(row->name));
            if (!row->name[0]) {
                snprintf(row->name, sizeof(row->name) - 1, "<unnamed@0x%08X>",
                         (unsigned)slave_ptr);
                row->name[sizeof(row->name) - 1] = 0;
            }
            row->packer_flags = flags;
            row->has_recog_buffer =
                m68k_mem_rd32be_at(slave_ptr + XFDS_RecogBuffer) ? 1 : 0;
            row->has_decrunch_buffer =
                m68k_mem_rd32be_at(slave_ptr + XFDS_DecrunchBuffer) ? 1 : 0;
            row->has_recog_segment =
                m68k_mem_rd32be_at(slave_ptr + XFDS_RecogSegment) ? 1 : 0;
            row->has_decrunch_segment =
                m68k_mem_rd32be_at(slave_ptr + XFDS_DecrunchSegment) ? 1 : 0;
        } else if (rows && out_truncated) {
            *out_truncated = 1;
        }

        if (next_ptr == slave_ptr)
            break;
        if (next_ptr && !ptr_in_ram_range(next_ptr, XFDS_SIZE))
            break;
        slave_ptr = next_ptr;
    }

    if (!rows)
        return total;
    return count;
}

int xfd_get_available_slave_breakdown(unsigned* out_total,
                                      unsigned* out_internal,
                                      unsigned* out_external,
                                      unsigned* out_reloc, unsigned* out_addr,
                                      unsigned* out_data);

int xfd_get_available_slave_count(size_t* out_count) {
    unsigned total = 0;
    unsigned internal = 0;
    unsigned external = 0;
    unsigned reloc = 0;
    unsigned addr = 0;
    unsigned data = 0;

    if (!out_count)
        return 0;
    if (!xfd_get_available_slave_breakdown(&total, &internal, &external, &reloc,
                                           &addr, &data)) {
        return 0;
    }
    *out_count = (size_t)total;
    return 1;
}

int xfd_get_available_slave_breakdown(unsigned* out_total,
                                      unsigned* out_internal,
                                      unsigned* out_external,
                                      unsigned* out_reloc, unsigned* out_addr,
                                      unsigned* out_data) {
    size_t total;

    if (!out_total || !out_internal || !out_external || !out_reloc || !out_addr ||
        !out_data) {
        return 0;
    }

    total = collect_xfd_slaves_from_library(NULL, 0, out_internal, out_external,
                                            out_reloc, out_addr, out_data, NULL);
    *out_total = (unsigned)total;
    return 1;
}

static int run_xfd_info_list(void) {
    enum
    {
        MAX_SLAVES = 4096
    };
    xfd_slave_row_t*   rows = NULL;
    uint16_t           ver = 0;
    uint16_t           rev = 0;
    size_t             shown_count;
    unsigned           internal_count = 0;
    unsigned           external_count = 0;
    unsigned           reloc_count = 0;
    unsigned           addr_count = 0;
    unsigned           data_count = 0;
    unsigned           truncated = 0;
    size_t             name_width = 4;
    size_t             features_width = 8;
    size_t             i;
    flow_metric_item_t metrics[5];

    rows = (xfd_slave_row_t*)calloc(MAX_SLAVES, sizeof(*rows));
    if (!rows) {
        return 1;
    }

    (void)m68k_lib_get_version_from_base(g_xfdmaster_base, &ver, &rev);
    shown_count = collect_xfd_slaves_from_library(
        rows, MAX_SLAVES, &internal_count, &external_count, &reloc_count,
        &addr_count, &data_count, &truncated);

    metrics[0].label = "internal";
    metrics[0].value = internal_count;
    metrics[1].label = "external";
    metrics[1].value = external_count;
    metrics[2].label = "reloc";
    metrics[2].value = reloc_count;
    metrics[3].label = "addr";
    metrics[3].value = addr_count;
    metrics[4].label = "data";
    metrics[4].value = data_count;

    fputs("  ", stdout);
    flow_print_library_identity_line(stdout, "xfdmaster", g_xfdmaster_base, ver,
                                     rev);
    flow_print_library_metric_line(stdout, 4, "Slaves",
                                   internal_count + external_count, metrics,
                                   sizeof(metrics) / sizeof(metrics[0]));

    if (shown_count == 0) {
        printf("- <none>\n");
        free(rows);
        return 0;
    }

    qsort(rows, shown_count, sizeof(rows[0]), compare_xfd_rows_by_name);

    for (i = 0; i < shown_count; i++) {
        size_t name_len;
        size_t features_len;
        xfd_format_features(rows[i].packer_flags, rows[i].features,
                            sizeof(rows[i].features));
        name_len = flow_text_display_width(rows[i].name);
        features_len = flow_text_display_width(rows[i].features);
        if (name_len > name_width)
            name_width = name_len;
        if (features_len > features_width)
            features_width = features_len;
    }

    flow_table_print_border_pipe();
    printf(" %-*s ", (int)name_width, "Name");
    flow_table_print_border_pipe();
    printf(" %-3s ", "Rec");
    flow_table_print_border_pipe();
    printf(" %-3s ", "Dec");
    flow_table_print_border_pipe();
    printf(" %-3s ", "Rec");
    flow_table_print_border_pipe();
    printf(" %-3s ", "Dec");
    flow_table_print_border_pipe();
    printf(" %-7s ", "Type");
    flow_table_print_border_pipe();
    printf(" %-*s ", (int)features_width, "Features");
    flow_table_print_border_pipe();
    putchar('\n');

    flow_table_print_border_pipe();
    printf(" %-*s ", (int)name_width, "");
    flow_table_print_border_pipe();
    printf(" %-3s ", "buf");
    flow_table_print_border_pipe();
    printf(" %-3s ", "buf");
    flow_table_print_border_pipe();
    printf(" %-3s ", "seg");
    flow_table_print_border_pipe();
    printf(" %-3s ", "seg");
    flow_table_print_border_pipe();
    printf(" %-7s ", "");
    flow_table_print_border_pipe();
    printf(" %-*s ", (int)features_width, "");
    flow_table_print_border_pipe();
    putchar('\n');
    print_xfd_table_rule(name_width, features_width);

    for (i = 0; i < shown_count; i++) {
        const char* recog_buf = rows[i].has_recog_buffer ? "+" : "-";
        const char* decr_buf = rows[i].has_decrunch_buffer ? "+" : "-";
        const char* recog_seg = rows[i].has_recog_segment ? "+" : "-";
        const char* decr_seg = rows[i].has_decrunch_segment ? "+" : "-";
        const char* type = xfd_packer_type_label(rows[i].packer_flags);

        flow_table_print_border_pipe();
        putchar(' ');
        flow_print_table_cell_left_colored(rows[i].name, (int)name_width,
                                           flow_table_name_color());
        putchar(' ');
        flow_table_print_border_pipe();
        putchar(' ');
        flow_print_table_cell_left_colored(recog_buf, 3,
                                           flow_table_semantic_color(recog_buf));
        putchar(' ');
        flow_table_print_border_pipe();
        putchar(' ');
        flow_print_table_cell_left_colored(decr_buf, 3,
                                           flow_table_semantic_color(decr_buf));
        putchar(' ');
        flow_table_print_border_pipe();
        putchar(' ');
        flow_print_table_cell_left_colored(recog_seg, 3,
                                           flow_table_semantic_color(recog_seg));
        putchar(' ');
        flow_table_print_border_pipe();
        putchar(' ');
        flow_print_table_cell_left_colored(decr_seg, 3,
                                           flow_table_semantic_color(decr_seg));
        putchar(' ');
        flow_table_print_border_pipe();
        putchar(' ');
        flow_print_table_cell_left_colored(type, 7,
                                           flow_table_semantic_color(type));
        putchar(' ');
        flow_table_print_border_pipe();
        putchar(' ');
        flow_print_table_cell_left(rows[i].features, (int)features_width);
        putchar(' ');
        flow_table_print_border_pipe();
        putchar('\n');
    }

    if (truncated) {
        printf("- ... truncated, shown %u entries\n", (unsigned)shown_count);
    }

    free(rows);

    return 0;
}

static void print_user_friendly_result(
    const char* input_path, const xfd_buffer_result_t* result,
    const char* err_txt, int decrunch_enabled, int decrunch_ok,
    const char* effective_output_path, const char* decrunch_err_txt,
    int test_hunk_enabled, int hunk_test_ran, int hunk_test_ok,
    const char* hunk_status_txt) {
    flow_print_named_result_line(
        input_path, result && result->recognized,
        (result && result->recognized && result->packer_name[0])
            ? result->packer_name
            : NULL,
        NULL, err_txt ? err_txt : "unknown format",
        decrunch_enabled && decrunch_ok, effective_output_path,
        (decrunch_enabled && test_hunk_enabled && hunk_test_ran && !hunk_test_ok)
            ? FLOW_CLR_RED
            : NULL,
        (decrunch_enabled && test_hunk_enabled && hunk_test_ran && !hunk_test_ok)
            ? "(!) hunk: "
            : NULL,
        (decrunch_enabled && test_hunk_enabled && hunk_test_ran && !hunk_test_ok)
            ? ((hunk_status_txt && hunk_status_txt[0]) ? hunk_status_txt
                                                       : "validation failed")
            : NULL);
    if (decrunch_enabled && !decrunch_ok)
        flow_print_detail_line("decrunch failed: ", decrunch_err_txt);
}

static void xfd_print_packer_name(const char* packer_name) {
    printf("%s", flow_color_code(FLOW_CLR_BRIGHT_BLUE));
    flow_print_converted_text((packer_name && packer_name[0]) ? packer_name
                                                              : "<none>");
    printf("%s", flow_color_code(FLOW_CLR_RESET));
}

static void xfd_apply_scan_tag_if_requested(const char*                input_path,
                                            const xfd_buffer_result_t* result) {
    const char* tags[1];
    char        tagged_path[MAX_PATH * 2];
    char        tag_err[128];
    size_t      tag_count = 0u;

    if (!g_xfd_tag_enabled || !input_path || !input_path[0])
        return;

    if (result && result->recognized && result->packer_name[0]) {
        tags[0] = result->packer_name;
        tag_count = 1u;
    }

    if (!flow_retag_scanned_file(input_path, 'p', tags, tag_count, tagged_path,
                                 sizeof(tagged_path), tag_err, sizeof(tag_err))) {
        fprintf(stderr, "[xfd] tag rename failed: %s\n",
                tag_err[0] ? tag_err : input_path);
    }
}

static const char* xfd_hunk_load_status_text(uint32_t status) {
    switch (status) {
        case HUNK_LOAD_STATUS_OK:
            return "ok";
        case HUNK_LOAD_STATUS_NOT_FOUND:
            return "not_found";
        case HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED:
            return "format_unsupported";
        case HUNK_LOAD_STATUS_IO_ERROR:
            return "io_error";
        case HUNK_LOAD_STATUS_LOAD_ERROR:
            return "load_error";
        default:
            return "none";
    }
}

static void xfd_copy_segment_result_to_buffer_result(
    const xfd_segment_result_t* segment_result,
    xfd_buffer_result_t*        buffer_result) {
    if (!segment_result || !buffer_result)
        return;

    memset(buffer_result, 0, sizeof(*buffer_result));
    buffer_result->valid = segment_result->valid;
    buffer_result->recognized = segment_result->recognized;
    buffer_result->error_code = segment_result->error_code;
    buffer_result->packer_flags = segment_result->packer_flags;
    snprintf(buffer_result->packer_name, sizeof(buffer_result->packer_name), "%s",
             segment_result->packer_name[0] ? segment_result->packer_name
                                            : "<none>");
}

static int xfd_recog_segment_file(const char*           input_path,
                                  xfd_segment_result_t* out_result,
                                  char* out_err_txt, size_t out_err_txt_size,
                                  uint32_t* out_load_status) {
    hunk_loader_state_t saved_loader_state;
    uint32_t            loaded_base = 0;

    if (!out_result || !out_err_txt || out_err_txt_size == 0u)
        return 0;

    memset(out_result, 0, sizeof(*out_result));
    out_err_txt[0] = 0;
    if (out_load_status)
        *out_load_status = HUNK_LOAD_STATUS_NONE;

    hunk_save_loader_state(&saved_loader_state);
    loaded_base = load_hunk_library_into_68k_lowmem(input_path);
    if (out_load_status)
        *out_load_status = hunk_get_last_load_status();

    if (loaded_base == 0u || g_xvs_seglist_bptr == 0u) {
        snprintf(out_err_txt, out_err_txt_size, "segment load failed: %s",
                 xfd_hunk_load_status_text(hunk_get_last_load_status()));
        hunk_restore_loader_state(&saved_loader_state);
        return 1;
    }

    (void)xfd_recog_segment(g_xvs_seglist_bptr, out_result);
    xfd_get_error_text(out_result->error_code, out_err_txt, out_err_txt_size);
    hunk_restore_loader_state(&saved_loader_state);
    return 1;
}

static int xfd_recog_segment_memory_buffer(
    uint32_t source_ptr_68k, uint32_t source_len, const char* trace_name,
    xfd_segment_result_t* out_result, char* out_err_txt,
    size_t out_err_txt_size, uint32_t* out_load_status) {
    hunk_loader_state_t saved_loader_state;
    uint32_t            loaded_base = 0;

    if (!out_result || !out_err_txt || out_err_txt_size == 0u)
        return 0;

    memset(out_result, 0, sizeof(*out_result));
    out_err_txt[0] = 0;
    if (out_load_status)
        *out_load_status = HUNK_LOAD_STATUS_NONE;

    if (source_ptr_68k >= RAM_SIZE || source_len == 0u ||
        source_len > (RAM_SIZE - source_ptr_68k)) {
        snprintf(out_err_txt, out_err_txt_size, "segment buffer out of range");
        if (out_load_status)
            *out_load_status = HUNK_LOAD_STATUS_LOAD_ERROR;
        return 1;
    }

    hunk_save_loader_state(&saved_loader_state);
    loaded_base = load_hunk_buffer_into_68k_lowmem(&g_ram[source_ptr_68k],
                                                   source_len, trace_name);
    if (out_load_status)
        *out_load_status = hunk_get_last_load_status();

    if (loaded_base == 0u || g_xvs_seglist_bptr == 0u) {
        snprintf(out_err_txt, out_err_txt_size, "segment load failed: %s",
                 xfd_hunk_load_status_text(hunk_get_last_load_status()));
        hunk_restore_loader_state(&saved_loader_state);
        return 1;
    }

    (void)xfd_recog_segment(g_xvs_seglist_bptr, out_result);
    xfd_get_error_text(out_result->error_code, out_err_txt, out_err_txt_size);
    hunk_restore_loader_state(&saved_loader_state);
    return 1;
}

static int xfd_decrunch_segment_file(const char*           input_path,
                                     xfd_segment_result_t* out_result,
                                     char* out_err_txt, size_t out_err_txt_size,
                                     uint32_t* out_load_status,
                                     uint8_t** out_host_buf,
                                     size_t*   out_host_buf_size) {
    hunk_loader_state_t saved_loader_state;
    uint32_t            loaded_base = 0;

    if (!out_result || !out_err_txt || out_err_txt_size == 0u || !out_host_buf ||
        !out_host_buf_size)
        return 0;

    memset(out_result, 0, sizeof(*out_result));
    out_err_txt[0] = 0;
    *out_host_buf = NULL;
    *out_host_buf_size = 0u;
    if (out_load_status)
        *out_load_status = HUNK_LOAD_STATUS_NONE;

    hunk_save_loader_state(&saved_loader_state);
    loaded_base = load_hunk_library_into_68k_lowmem(input_path);
    if (out_load_status)
        *out_load_status = hunk_get_last_load_status();

    if (loaded_base == 0u || g_xvs_seglist_bptr == 0u) {
        snprintf(out_err_txt, out_err_txt_size, "segment load failed: %s",
                 xfd_hunk_load_status_text(hunk_get_last_load_status()));
        hunk_restore_loader_state(&saved_loader_state);
        return 1;
    }

    if (!xfd_decrunch_segment(g_xvs_seglist_bptr, out_result) ||
        !out_result->valid || out_result->error_code != XFDERR_OK ||
        out_result->seglist_bptr == 0u) {
        xfd_get_error_text(out_result->error_code, out_err_txt, out_err_txt_size);
        if (out_err_txt[0] == 0 || strcmp(out_err_txt, "ok") == 0)
            snprintf(out_err_txt, out_err_txt_size, "segment decrunch failed");
        hunk_restore_loader_state(&saved_loader_state);
        return 1;
    }

    if (!hunk_build_loadseg_file_from_seglist(out_result->seglist_bptr,
                                              out_host_buf, out_host_buf_size) ||
        !*out_host_buf || *out_host_buf_size == 0u) {
        snprintf(out_err_txt, out_err_txt_size,
                 "cannot serialize decrunched segment list");
        hunk_restore_loader_state(&saved_loader_state);
        return 1;
    }

    xfd_get_error_text(out_result->error_code, out_err_txt, out_err_txt_size);
    hunk_restore_loader_state(&saved_loader_state);
    return 1;
}

typedef struct
{
    const char* archive_path;
    unsigned    scanned_entries;
    unsigned    recognized_entries;
    int         allow_unlink;
    int         allow_recog_segment;
    int         allow_file_unarchive;
    int         allow_disk_unarchive;
    uint32_t    recursion_depth;
    double      debug_child_total_ms;
} xfd_archive_scan_ctx_t;

static double xfd_debug_residual_ms(double total_ms, double accounted_ms) {
    double residual = total_ms - accounted_ms;

    if (residual < 0.01)
        return 0.0;
    return residual;
}

static uint32_t xfd_next_xad_depth_for_entry(const xad_file_entry_info_t* entry,
                                             uint32_t                     current_depth) {
    if (flow_archive_entry_is_disk_image(entry))
        return current_depth;
    return current_depth + 1u;
}

static int xfd_process_archive_entry(const xad_file_entry_info_t* entry,
                                     uint32_t                     extracted_ptr,
                                     uint32_t                     extracted_len,
                                     int used_fallback_extract, void* user_ctx);

static int xfd_scan_archive_buffer(const char* archive_path,
                                   uint32_t source_ptr_68k, uint32_t source_len,
                                   int                     force_adf_image,
                                   xfd_archive_scan_ctx_t* parent_ctx,
                                   uint32_t                xad_depth) {
    flow_archive_scan_options_t options;
    xfd_archive_scan_ctx_t      nested_ctx;

    if (!parent_ctx)
        return -1;
    if (xad_depth == 0u || xad_depth > g_xfd_xad_depth ||
        xad_depth > XFD_XAD_DEPTH_HARD_LIMIT)
        return -1;
    if (parent_ctx->recursion_depth >= XFD_SCAN_RECURSION_LIMIT)
        return -1;
    if (!parent_ctx->allow_file_unarchive && !parent_ctx->allow_disk_unarchive)
        return -1;

    memset(&options, 0, sizeof(options));
    options.allow_file_unarchive = parent_ctx->allow_file_unarchive ? 1 : 0;
    options.allow_disk_unarchive = parent_ctx->allow_disk_unarchive ? 1 : 0;

    nested_ctx = *parent_ctx;
    nested_ctx.archive_path = archive_path;
    nested_ctx.recursion_depth = xad_depth;

    if (!flow_scan_archive_entries_via_memory_ex(
            source_ptr_68k, source_len, archive_path, force_adf_image, &options,
            xfd_process_archive_entry, &nested_ctx, NULL, NULL, NULL, NULL)) {
        return -1;
    }
    return 0;
}

static int xfd_recog_unlinked_part(uint32_t source_ptr_68k, uint32_t source_len,
                                   xfd_buffer_result_t* out_result,
                                   char* out_err_txt, size_t out_err_txt_size) {
    xfd_buffer_io_t io;

    if (!out_result || !out_err_txt || out_err_txt_size == 0u)
        return 0;
    out_err_txt[0] = 0;
    memset(out_result, 0, sizeof(*out_result));

    if (source_ptr_68k >= RAM_SIZE || source_len == 0 ||
        source_len > (RAM_SIZE - source_ptr_68k)) {
        snprintf(out_err_txt, out_err_txt_size, "unlinked part range error");
        return 0;
    }

    memset(&io, 0, sizeof(io));
    io.source_ptr_68k = source_ptr_68k;
    io.source_len = source_len;

    xfd_recog_buffer(&io, out_result);
    xfd_get_error_text(out_result->error_code, out_err_txt, out_err_txt_size);
    return 1;
}

static int xfd_recog_memory_buffer(uint32_t source_ptr_68k, uint32_t source_len,
                                   xfd_buffer_result_t* out_result,
                                   char* out_err_txt, size_t out_err_txt_size,
                                   int allow_unlink, int* out_used_linker) {
    xfd_buffer_io_t     io;
    xfd_buffer_result_t linker_result;
    uint32_t            usable_limit = m68k_get_usable_memory_limit();

    if (!out_result || !out_err_txt || out_err_txt_size == 0u)
        return 0;
    if (out_used_linker)
        *out_used_linker = 0;
    out_err_txt[0] = 0;
    memset(out_result, 0, sizeof(*out_result));

    if (source_ptr_68k >= RAM_SIZE || source_len > (RAM_SIZE - source_ptr_68k) ||
        source_len + XFD_SCAN_GAP_BYTES > (RAM_SIZE - source_ptr_68k)) {
        snprintf(out_err_txt, out_err_txt_size, "buffer range error");
        return 0;
    }

    memset(&io, 0, sizeof(io));
    io.source_ptr_68k = source_ptr_68k;
    io.source_len = source_len;
    io.target_ptr_68k = source_ptr_68k + source_len + XFD_SCAN_GAP_BYTES;
    if (io.target_ptr_68k >= usable_limit) {
        snprintf(out_err_txt, out_err_txt_size,
                 "target buffer address out of range");
        return 0;
    }
    io.target_len = usable_limit - io.target_ptr_68k;
    io.mem_flags = 0x00010001u;

    if (allow_unlink) {
        xfd_buffer_result_t unlink_result;
        xfd_buffer_result_t part1_result;
        xfd_buffer_result_t part2_result;
        char                part1_err[128];
        char                part2_err[128];
        int                 part1_scanned = 0;
        int                 part2_scanned = 0;
        int                 part1_recognized = 0;
        int                 part2_recognized = 0;

        memset(&linker_result, 0, sizeof(linker_result));
        xfd_recog_linker(&io, &linker_result);
        if (linker_result.recognized) {
            memset(&unlink_result, 0, sizeof(unlink_result));
            if (xfd_unlink_buffer(&io, &unlink_result)) {
                if (unlink_result.unlink_part1_ptr_68k != 0u &&
                    unlink_result.unlink_part1_len != 0u) {
                    part1_scanned = xfd_recog_unlinked_part(
                        unlink_result.unlink_part1_ptr_68k,
                        unlink_result.unlink_part1_len, &part1_result, part1_err,
                        sizeof(part1_err));
                    part1_recognized = part1_scanned ? part1_result.recognized : 0;
                }
                if (unlink_result.unlink_part2_ptr_68k != 0u &&
                    unlink_result.unlink_part2_len != 0u) {
                    part2_scanned = xfd_recog_unlinked_part(
                        unlink_result.unlink_part2_ptr_68k,
                        unlink_result.unlink_part2_len, &part2_result, part2_err,
                        sizeof(part2_err));
                    part2_recognized = part2_scanned ? part2_result.recognized : 0;
                }

                print_trace(
                    "[XFD] linker split scan: part1=%u/%u recog=%u err='%s' "
                    "part2=%u/%u recog=%u err='%s'\n",
                    (unsigned)unlink_result.unlink_part1_ptr_68k,
                    (unsigned)unlink_result.unlink_part1_len,
                    (unsigned)part1_recognized,
                    part1_scanned ? part1_err : "not-scanned",
                    (unsigned)unlink_result.unlink_part2_ptr_68k,
                    (unsigned)unlink_result.unlink_part2_len,
                    (unsigned)part2_recognized,
                    part2_scanned ? part2_err : "not-scanned");

                if (part1_recognized || part2_recognized) {
                    const char* part1_name =
                        (part1_recognized && part1_result.packer_name[0])
                            ? part1_result.packer_name
                            : "unknown";
                    const char* part2_name =
                        (part2_recognized && part2_result.packer_name[0])
                            ? part2_result.packer_name
                            : "unknown";

                    *out_result = part1_recognized ? part1_result : part2_result;
                    snprintf(out_result->packer_name, sizeof(out_result->packer_name),
                             "[linked] %s / %s", part1_name, part2_name);
                    if (out_used_linker)
                        *out_used_linker = 1;
                    xfd_get_error_text(out_result->error_code, out_err_txt,
                                       out_err_txt_size);
                    return 1;
                }
            }

            *out_result = linker_result;
            snprintf(out_result->packer_name, sizeof(out_result->packer_name),
                     "[linked] unknown / unknown");
            if (out_used_linker)
                *out_used_linker = 1;
            xfd_get_error_text(out_result->error_code, out_err_txt, out_err_txt_size);
            return 1;
        }
    }

    xfd_recog_buffer(&io, out_result);
    xfd_get_error_text(out_result->error_code, out_err_txt, out_err_txt_size);
    return 1;
}

static int xfd_process_archive_entry(const xad_file_entry_info_t* entry,
                                     uint32_t                     extracted_ptr,
                                     uint32_t                     extracted_len,
                                     int                          used_fallback_extract,
                                     void*                        user_ctx) {
    xfd_archive_scan_ctx_t* ctx = (xfd_archive_scan_ctx_t*)user_ctx;
    xfd_buffer_result_t     result;
    xfd_segment_result_t    segment_result;
    char                    err_txt[128];
    char                    segment_err_txt[128];
    char                    entry_path[1408];
    const char*             entry_name;
    const char*             recognition_mode = "buffer";
    int                     used_linker = 0;
    int                     segment_probe_attempted = 0;
    uint32_t                segment_load_status = HUNK_LOAD_STATUS_NONE;
    double                  total_t0 = 0.0;
    double                  accounted_ms = 0.0;

    if (!ctx || !entry)
        return 0;
    entry_name = entry->name[0] ? entry->name : "<unknown>";
    ctx->scanned_entries++;
    memset(&segment_result, 0, sizeof(segment_result));
    segment_err_txt[0] = 0;

    snprintf(entry_path, sizeof(entry_path) - 1, "%s!%s",
             ctx->archive_path ? ctx->archive_path : "<archive>", entry_name);
    entry_path[sizeof(entry_path) - 1] = 0;

    if (g_debug_scan_enabled) {
        total_t0 = flow_debug_scan_now_ms();
        flow_debug_scan_begin("xfd", entry_path, "archive-entry");
    }

    if (g_verbose_enabled && used_fallback_extract) {
        printf("- archive_entry: %s extract_mode=fallback\n", entry_name);
    }

    {
        double nested_t0 = flow_debug_scan_now_ms();
        if (xfd_scan_archive_buffer(
                entry_path, extracted_ptr, extracted_len,
                flow_archive_entry_is_probable_adf_image(entry, extracted_len), ctx,
                xfd_next_xad_depth_for_entry(entry, ctx->recursion_depth)) == 0) {
            if (g_debug_scan_enabled) {
                double total_ms = flow_debug_scan_now_ms() - total_t0;

                accounted_ms += flow_debug_scan_now_ms() - nested_t0;
                if (xfd_debug_residual_ms(total_ms, accounted_ms) > 0.0) {
                    flow_debug_scan_step("nested-dispatch", "xad",
                                         xfd_debug_residual_ms(total_ms, accounted_ms));
                }
                flow_debug_scan_done("xfd", entry_path, "archive-entry", total_ms);
                ctx->debug_child_total_ms += total_ms;
            }
            return 1;
        }
    }

    {
        double scan_t0 = flow_debug_scan_now_ms();
        if (!xfd_recog_memory_buffer(extracted_ptr, extracted_len, &result, err_txt,
                                     sizeof(err_txt), ctx->allow_unlink,
                                     &used_linker)) {
            if (g_verbose_enabled) {
                printf("- archive_entry: %s scan_error\n", entry_name);
            }
            if (g_debug_scan_enabled) {
                flow_debug_scan_step("buffer-recognition", "scan-error",
                                     flow_debug_scan_now_ms() - scan_t0);
                flow_debug_scan_done("xfd", entry_path, "archive-entry",
                                     flow_debug_scan_now_ms() - total_t0);
                ctx->debug_child_total_ms += flow_debug_scan_now_ms() - total_t0;
            }
            return 0;
        }
        if (used_linker)
            recognition_mode = "linker";
        if (g_debug_scan_enabled) {
            double scan_ms = flow_debug_scan_now_ms() - scan_t0;
            accounted_ms += scan_ms;
            flow_debug_scan_step("buffer-recognition", recognition_mode, scan_ms);
        }
    }

    if (!g_debug_scan_enabled && used_linker)
        recognition_mode = "linker";

    if (!result.recognized && ctx->allow_recog_segment) {
        double segment_t0 = flow_debug_scan_now_ms();
        segment_probe_attempted = xfd_recog_segment_memory_buffer(
            extracted_ptr, extracted_len, entry_path, &segment_result,
            segment_err_txt, sizeof(segment_err_txt), &segment_load_status);
        if (segment_result.recognized) {
            xfd_copy_segment_result_to_buffer_result(&segment_result, &result);
            if (segment_err_txt[0]) {
                snprintf(err_txt, sizeof(err_txt), "%s", segment_err_txt);
            }
            recognition_mode = "segment";
        }
        if (g_debug_scan_enabled) {
            double segment_ms = flow_debug_scan_now_ms() - segment_t0;

            accounted_ms += segment_ms;
            flow_debug_scan_step(
                "segment-recognition",
                segment_result.recognized ? "segment" : "not-segment", segment_ms);
        }
    }

    if (result.recognized)
        ctx->recognized_entries++;

    if (g_verbose_enabled) {
        printf("- archive_entry: %s recognized=%s mode=%s packer=", entry_name,
               result.recognized ? "true" : "false", recognition_mode);
        xfd_print_packer_name(result.packer_name);
        printf(" error_code=%u\n", (unsigned)result.error_code);
        if (ctx->allow_recog_segment && segment_probe_attempted) {
            printf("- archive_entry_segment: %s load_status=%s recognized=%s",
                   entry_name, xfd_hunk_load_status_text(segment_load_status),
                   segment_result.recognized ? "true" : "false");
            if (segment_result.valid) {
                printf(" error_code=%u seglist_bptr=0x%08X",
                       (unsigned)segment_result.error_code,
                       (unsigned)segment_result.seglist_bptr);
            }
            if (segment_err_txt[0]) {
                printf(" error_text=");
                flow_print_converted_text(segment_err_txt);
            }
            printf("\n");
        }
    } else {
        print_user_friendly_result(entry_path, &result, err_txt, 0, 0, NULL, NULL,
                                   0, 0, 0, NULL);
    }

    if (g_debug_scan_enabled) {
        double total_ms = flow_debug_scan_now_ms() - total_t0;
        double residual_ms = xfd_debug_residual_ms(total_ms, accounted_ms);

        if (residual_ms > 0.0)
            flow_debug_scan_step("entry-overhead", "archive-entry", residual_ms);
        flow_debug_scan_done("xfd", entry_path, "archive-entry", total_ms);
        ctx->debug_child_total_ms += total_ms;
    }

    return 1;
}

static uint32_t xfd_embedded_match_offset(const xfd_buffer_io_t*      io,
                                          const xfd_scan_node_info_t* match) {
    if (!io || !match)
        return 0u;
    if (match->data_ptr_68k < io->source_ptr_68k)
        return 0u;
    if (match->data_ptr_68k > io->source_ptr_68k + io->source_len)
        return 0u;
    return match->data_ptr_68k - io->source_ptr_68k;
}

static void print_xfd_embedded_match_line(const xfd_buffer_io_t*      io,
                                          const xfd_scan_node_info_t* match) {
    printf("  @0x%08X len %u : ", (unsigned)xfd_embedded_match_offset(io, match),
           (unsigned)match->data_len);
    xfd_print_packer_name(match->packer_name);
    printf("\n");
}

typedef struct
{
    const char* input_path;
    uint32_t    source_ptr_68k;
    uint32_t    source_len;
    uint32_t    last_reported_percent;
    uint32_t    last_match_node;
    uint32_t    last_rendered_scanned_bytes;
    uint32_t    last_render_tick_ms;
    int         final_render_emitted;
    int         started;
} xfd_scan_progress_ctx_t;

static void xfd_render_scan_progress(const xfd_scan_progress_ctx_t* ctx,
                                     uint32_t                       scanned_bytes,
                                     uint32_t                       total_bytes,
                                     int                            include_found_count,
                                     uint32_t                       found_count) {
    enum
    {
        BAR_WIDTH = 20
    };
    char     bar[BAR_WIDTH + 1];
    uint32_t percent;
    uint32_t bar_fill;
    unsigned i;

    if (!ctx || total_bytes == 0u)
        return;

    percent =
        (uint32_t)(((uint64_t)scanned_bytes * 100u) / (uint64_t)total_bytes);
    if (percent > 100u)
        percent = 100u;

    bar_fill = (percent * BAR_WIDTH) / 100u;
    if (bar_fill > BAR_WIDTH)
        bar_fill = BAR_WIDTH;
    for (i = 0; i < BAR_WIDTH; i++)
        bar[i] = (i < bar_fill) ? 'o' : '.';
    bar[BAR_WIDTH] = 0;

    if (include_found_count) {
        fprintf(stderr, "xfd: [%s] %3u%% | (%u/%u bytes, %u%% done, %u found)...\n",
                bar, (unsigned)percent, (unsigned)scanned_bytes,
                (unsigned)total_bytes, (unsigned)percent, (unsigned)found_count);
    } else {
        fprintf(stderr, "xfd: [%s] %3u%% | (%u/%u bytes, %u%% done)...\n", bar,
                (unsigned)percent, (unsigned)scanned_bytes, (unsigned)total_bytes,
                (unsigned)percent);
    }
}

static int xfd_cpu_supports_scan_odd(void) {
    const char* cpu_name = m68k_get_cpu_name();
    unsigned    cpu_model = 0u;

    if (!cpu_name)
        return 0;
    if (sscanf(cpu_name, "%u", &cpu_model) != 1) {
        return 0;
    }
    return cpu_model >= 68020u ? 1 : 0;
}

static void xfd_format_scan_flags(uint16_t scan_flags, char* out,
                                  size_t out_size) {
    int    first = 1;
    char*  cursor = out;
    size_t remaining = out_size;

    if (!out || out_size == 0u)
        return;
    out[0] = 0;

    if (scan_flags & XFDSDF_USEEXTERN) {
        flow_append_delimited_token(&cursor, &remaining, ", ", "useextern", !first);
        first = 0;
    }
    if (scan_flags & XFDSDF_SCANODD) {
        flow_append_delimited_token(&cursor, &remaining, ", ", "scanodd", !first);
        first = 0;
    }
    if (first) {
        snprintf(out, out_size, "none");
        out[out_size - 1] = 0;
    }
}

static int xfd_scan_progress_callback(const xfd_scan_hook_event_t* event,
                                      void*                        user_ctx) {
    enum
    {
        XFD_PROGRESS_HEARTBEAT_MS = 2000u
    };
    xfd_scan_progress_ctx_t* ctx = (xfd_scan_progress_ctx_t*)user_ctx;
    uint32_t                 scanned_bytes;
    uint32_t                 percent;
    uint32_t                 now_ms;
    int                      should_render = 0;

    if (!event || !ctx || event->total_bytes == 0u)
        return 1;

    if (!ctx->started) {
        fprintf(stderr, "xfd: Scanning %s for compressed regions\n",
                (ctx->input_path && ctx->input_path[0]) ? ctx->input_path
                                                        : "<buffer>");
        ctx->started = 1;
    }

    scanned_bytes = event->total_bytes - event->remaining_bytes;
    percent = (uint32_t)(((uint64_t)scanned_bytes * 100u) /
                         (uint64_t)event->total_bytes);
    now_ms = GetTickCount();
    if (percent > 100u)
        percent = 100u;

    if (event->latest_match_valid &&
        event->latest_match.node_ptr_68k != ctx->last_match_node) {
        ctx->last_match_node = event->latest_match.node_ptr_68k;
    }

    if (percent > ctx->last_reported_percent &&
        (percent >= ctx->last_reported_percent + 10u || percent == 100u)) {
        ctx->last_reported_percent = percent;
        should_render = 1;
    }

    if (ctx->last_rendered_scanned_bytes == 0u && scanned_bytes > 0u &&
        percent > 0u && percent < 100u) {
        should_render = 1;
    }

    if (!should_render && percent < 100u &&
        scanned_bytes > ctx->last_rendered_scanned_bytes &&
        ctx->last_render_tick_ms != 0u &&
        (now_ms - ctx->last_render_tick_ms) >= XFD_PROGRESS_HEARTBEAT_MS) {
        should_render = 1;
    }

    if (should_render && percent < 100u &&
        scanned_bytes != ctx->last_rendered_scanned_bytes) {
        xfd_render_scan_progress(ctx, scanned_bytes, event->total_bytes, 0, 0u);
        ctx->last_rendered_scanned_bytes = scanned_bytes;
        ctx->last_render_tick_ms = now_ms;
    }

    return 1;
}

static int write_xfd_embedded_outputs(const char*                 output_base,
                                      const xfd_scan_node_info_t* matches,
                                      size_t                      shown_count) {
    size_t      i;
    const char* base_name =
        (output_base && output_base[0]) ? output_base : "ScannedFile";

    for (i = 0; i < shown_count; i++) {
        char default_name[1024];
        char output_path[1024];
        char err_txt[128];

        if (matches[i].data_ptr_68k == 0u || matches[i].data_len == 0u ||
            matches[i].data_ptr_68k + matches[i].data_len > RAM_SIZE) {
            fprintf(stderr, "[xfd] invalid embedded region %u\n", (unsigned)i);
            return 0;
        }

        snprintf(default_name, sizeof(default_name), "%s.%02u", base_name,
                 (unsigned)i);
        default_name[sizeof(default_name) - 1] = 0;

        if (!flow_resolve_default_output_path(default_name, output_path,
                                              sizeof(output_path))) {
            fprintf(stderr, "[xfd] cannot prepare embedded output path: %s\n",
                    default_name);
            return 0;
        }

        if (!flow_write_host_output_file(
                output_path, &g_ram[matches[i].data_ptr_68k],
                (size_t)matches[i].data_len, err_txt, sizeof(err_txt))) {
            fprintf(stderr, "[xfd] cannot write embedded output %s: %s\n",
                    output_path, err_txt[0] ? err_txt : "write error");
            return 0;
        }

        if (g_verbose_enabled) {
            printf("- embedded_output: %s\n", output_path);
        }
    }

    return 1;
}

static void xfd_begin_scan_progress(xfd_scan_progress_ctx_t* ctx,
                                    uint32_t                 total_bytes) {
    if (!ctx || ctx->started)
        return;

    fprintf(stderr, "xfd: Scanning %s for compressed regions\n",
            (ctx->input_path && ctx->input_path[0]) ? ctx->input_path
                                                    : "<buffer>");
    xfd_render_scan_progress(ctx, 0u, total_bytes, 0, 0u);
    ctx->started = 1;
    ctx->last_rendered_scanned_bytes = 0u;
    ctx->last_render_tick_ms = GetTickCount();
}

static int run_xfd_scan_embedded(const char* input_path,
                                 const char* output_base, int use_extern,
                                 int scan_odd, unsigned* out_match_count) {
    size_t                  size;
    unsigned char*          host_buf;
    xfd_buffer_io_t         io;
    xfd_scan_node_info_t    matches[XFD_SCAN_EMBEDDED_MAX_MATCHES];
    xfd_scan_data_result_t  scan_result;
    xfd_scan_progress_ctx_t progress_ctx;
    char                    err_txt[128];
    char                    scan_flags_txt[64];
    size_t                  shown_count;
    size_t                  i;
    uint16_t                scan_flags = 0u;
    uint16_t                initial_scan_flags = 0u;
    int                     retried_internal_only = 0;
    uint32_t                usable_limit = m68k_get_usable_memory_limit();
    double                  debug_total_t0 = 0.0;
    double                  debug_accounted_ms = 0.0;

    if (g_debug_scan_enabled) {
        debug_total_t0 = flow_debug_scan_now_ms();
        flow_debug_scan_begin("xfd", input_path, "scan-embedded");
    }

    if (out_match_count)
        *out_match_count = 0u;

    if (use_extern)
        scan_flags |= XFDSDF_USEEXTERN;
    if (scan_odd)
        scan_flags |= XFDSDF_SCANODD;
    initial_scan_flags = scan_flags;

    {
        double read_t0 = flow_debug_scan_now_ms();
        if (!flow_read_host_file(input_path, &host_buf, &size)) {
            fprintf(stderr, "[xfd] cannot read input: %s\n", input_path);
            if (g_debug_scan_enabled) {
                flow_debug_scan_step("read-host", "read-error",
                                     flow_debug_scan_now_ms() - read_t0);
                flow_debug_scan_done("xfd", input_path, "scan-embedded",
                                     flow_debug_scan_now_ms() - debug_total_t0);
            }
            return 1;
        }
        if (g_debug_scan_enabled) {
            double read_ms = flow_debug_scan_now_ms() - read_t0;

            flow_debug_scan_step("read-host", "host-file", read_ms);
            debug_accounted_ms += read_ms;
        }
    }

    if (XFD_SCAN_INPUT_ADDR >= usable_limit ||
        size + XFD_SCAN_GAP_BYTES >
            (size_t)(usable_limit - XFD_SCAN_INPUT_ADDR)) {
        double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
        double residual_ms = xfd_debug_residual_ms(total_ms, debug_accounted_ms);

        free(host_buf);
        fprintf(stderr, "[xfd] invalid input size: %u\n", (unsigned)size);
        if (g_debug_scan_enabled) {
            if (residual_ms > 0.0) {
                flow_debug_scan_step("range-check", "invalid", residual_ms);
            }
            flow_debug_scan_done("xfd", input_path, "scan-embedded", total_ms);
        }
        return 1;
    }

    memcpy(&g_ram[XFD_SCAN_INPUT_ADDR], host_buf, size);
    free(host_buf);

    memset(&io, 0, sizeof(io));
    io.source_ptr_68k = XFD_SCAN_INPUT_ADDR;
    io.source_len = (uint32_t)size;

    memset(&progress_ctx, 0, sizeof(progress_ctx));
    progress_ctx.input_path = input_path;
    progress_ctx.source_ptr_68k = io.source_ptr_68k;
    progress_ctx.source_len = io.source_len;

    xfd_begin_scan_progress(&progress_ctx, io.source_len);

    memset(&scan_result, 0, sizeof(scan_result));
    {
        double   scan_t0 = flow_debug_scan_now_ms();
        uint16_t attempt_flags = scan_flags;

        if (!xfd_scan_data(&io, scan_flags, matches, XFD_SCAN_EMBEDDED_MAX_MATCHES,
                           &scan_result, xfd_scan_progress_callback,
                           &progress_ctx)) {
            if (g_debug_scan_enabled) {
                double scan_ms = flow_debug_scan_now_ms() - scan_t0;

                xfd_format_scan_flags(attempt_flags, scan_flags_txt,
                                      sizeof(scan_flags_txt));
                flow_debug_scan_step("embedded-scan", scan_flags_txt, scan_ms);
                debug_accounted_ms += scan_ms;
            }
            if (scan_result.error_code == XFDERR_NOTSUPPORTED &&
                (scan_flags & XFDSDF_USEEXTERN) != 0u) {
                scan_flags &= (uint16_t)(~XFDSDF_USEEXTERN);
                retried_internal_only = 1;
                memset(&scan_result, 0, sizeof(scan_result));
                scan_t0 = flow_debug_scan_now_ms();
                if (!xfd_scan_data(&io, scan_flags, matches,
                                   XFD_SCAN_EMBEDDED_MAX_MATCHES, &scan_result,
                                   xfd_scan_progress_callback, &progress_ctx)) {
                    xfd_get_error_text(scan_result.error_code, err_txt, sizeof(err_txt));
                    fprintf(stderr, "[xfd] embedded scan failed: %s (code=%u)\n", err_txt,
                            (unsigned)scan_result.error_code);
                    if (g_debug_scan_enabled) {
                        double retry_ms = flow_debug_scan_now_ms() - scan_t0;
                        double total_ms;
                        double residual_ms;

                        xfd_format_scan_flags(scan_flags, scan_flags_txt,
                                              sizeof(scan_flags_txt));
                        flow_debug_scan_step("embedded-scan-retry", scan_flags_txt,
                                             retry_ms);
                        debug_accounted_ms += retry_ms;
                        total_ms = flow_debug_scan_now_ms() - debug_total_t0;
                        residual_ms = xfd_debug_residual_ms(total_ms, debug_accounted_ms);
                        if (residual_ms > 0.0) {
                            flow_debug_scan_step("scan-overhead", "xfd", residual_ms);
                        }
                        flow_debug_scan_done("xfd", input_path, "scan-embedded", total_ms);
                    }
                    return 1;
                }
                if (g_debug_scan_enabled) {
                    double retry_ms = flow_debug_scan_now_ms() - scan_t0;

                    xfd_format_scan_flags(scan_flags, scan_flags_txt,
                                          sizeof(scan_flags_txt));
                    flow_debug_scan_step("embedded-scan-retry", scan_flags_txt, retry_ms);
                    debug_accounted_ms += retry_ms;
                }
            } else {
                xfd_get_error_text(scan_result.error_code, err_txt, sizeof(err_txt));
                fprintf(stderr, "[xfd] embedded scan failed: %s (code=%u)\n", err_txt,
                        (unsigned)scan_result.error_code);
                if (g_debug_scan_enabled) {
                    double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
                    double residual_ms =
                        xfd_debug_residual_ms(total_ms, debug_accounted_ms);

                    if (residual_ms > 0.0) {
                        flow_debug_scan_step("scan-overhead", "xfd", residual_ms);
                    }
                    flow_debug_scan_done("xfd", input_path, "scan-embedded", total_ms);
                }
                return 1;
            }
        } else if (g_debug_scan_enabled) {
            double scan_ms = flow_debug_scan_now_ms() - scan_t0;

            xfd_format_scan_flags(attempt_flags, scan_flags_txt,
                                  sizeof(scan_flags_txt));
            flow_debug_scan_step("embedded-scan", scan_flags_txt, scan_ms);
            debug_accounted_ms += scan_ms;
        }
    }

    shown_count = scan_result.match_count;
    if (shown_count > XFD_SCAN_EMBEDDED_MAX_MATCHES)
        shown_count = XFD_SCAN_EMBEDDED_MAX_MATCHES;
    if (out_match_count)
        *out_match_count = (unsigned)scan_result.match_count;

    xfd_get_error_text(scan_result.error_code, err_txt, sizeof(err_txt));
    xfd_format_scan_flags(scan_flags, scan_flags_txt, sizeof(scan_flags_txt));

    if (progress_ctx.started && !progress_ctx.final_render_emitted) {
        xfd_render_scan_progress(&progress_ctx, io.source_len, io.source_len, 1,
                                 scan_result.match_count);
        progress_ctx.final_render_emitted = 1;
    }

    if (shown_count > 0u) {
        double write_t0 = flow_debug_scan_now_ms();

        if (!write_xfd_embedded_outputs(output_base, matches, shown_count)) {
            if (g_debug_scan_enabled) {
                double write_ms = flow_debug_scan_now_ms() - write_t0;
                double total_ms;
                double residual_ms;

                flow_debug_scan_step("write-output", "write-error", write_ms);
                debug_accounted_ms += write_ms;
                total_ms = flow_debug_scan_now_ms() - debug_total_t0;
                residual_ms = xfd_debug_residual_ms(total_ms, debug_accounted_ms);
                if (residual_ms > 0.0) {
                    flow_debug_scan_step("scan-overhead", "xfd", residual_ms);
                }
                flow_debug_scan_done("xfd", input_path, "scan-embedded", total_ms);
            }
            return 1;
        }
        if (g_debug_scan_enabled) {
            double write_ms = flow_debug_scan_now_ms() - write_t0;

            flow_debug_scan_step("write-output", "embedded-matches", write_ms);
            debug_accounted_ms += write_ms;
        }
    }

    if (g_verbose_enabled) {
        printf("XFD embedded scan\n");
        printf("- input: %s\n", input_path);
        printf("- xfdmaster_base: 0x%08X\n", g_xfdmaster_base);
        printf("- scan_flags: %s\n", scan_flags_txt);
        printf("- scan_requested_flags: ");
        xfd_format_scan_flags(initial_scan_flags, scan_flags_txt,
                              sizeof(scan_flags_txt));
        printf("%s\n", scan_flags_txt);
        printf("- scan_retried_internal_only: %s\n",
               retried_internal_only ? "true" : "false");
        printf("- error_code: %u\n", (unsigned)scan_result.error_code);
        printf("- error_text: ");
        flow_print_converted_text(err_txt);
        printf("\n");
        printf("- embedded_regions_found: %u\n", (unsigned)scan_result.match_count);
        printf("- embedded_regions_truncated: %s\n",
               scan_result.truncated ? "true" : "false");
        for (i = 0; i < shown_count; i++) {
            printf("- embedded_region: offset=0x%08X length=%u packer=",
                   (unsigned)xfd_embedded_match_offset(&io, &matches[i]),
                   (unsigned)matches[i].data_len);
            flow_print_converted_text(
                matches[i].packer_name[0] ? matches[i].packer_name : "<none>");
            printf("\n");
        }
    } else {
        if (scan_result.match_count == 0u) {
            printf("%s : no embedded crunched data\n", input_path);
        } else {
            printf("%s : %u embedded region%s\n", input_path,
                   (unsigned)scan_result.match_count,
                   (scan_result.match_count == 1u) ? "" : "s");
            for (i = 0; i < shown_count; i++) {
                print_xfd_embedded_match_line(&io, &matches[i]);
            }
            if (scan_result.truncated) {
                printf("  ... truncated, shown %u regions\n", (unsigned)shown_count);
            }
        }
    }

    if (g_debug_scan_enabled) {
        double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
        double residual_ms = xfd_debug_residual_ms(total_ms, debug_accounted_ms);

        if (residual_ms > 0.0) {
            flow_debug_scan_step("scan-overhead", "xfd", residual_ms);
        }
        flow_debug_scan_done("xfd", input_path, "scan-embedded", total_ms);
    }

    return 0;
}

static int run_xfd_single(const char* input_path, const char* output_path,
                          int decrunch_enabled, int allow_file_unarchive,
                          int allow_disk_unarchive, int allow_unlink,
                          int allow_recog_segment, int test_hunk_enabled,
                          int cpu_check_enabled) {
    size_t                      size;
    uint32_t                    min_buf_size;
    unsigned char*              host_buf;
    xfd_buffer_io_t             io;
    xfd_buffer_result_t         result;
    xfd_buffer_result_t         decrunch_result;
    xfd_segment_result_t        segment_result;
    xfd_segment_result_t        segment_decrunch_result;
    char                        err_txt[128];
    char                        decrunch_err_txt[128];
    char                        hunk_err_txt[128];
    char                        segment_err_txt[128];
    char                        auto_output_path[1024];
    char                        cleaned_input_path[MAX_PATH * 2];
    char                        cleaned_input_err[128];
    int                         archive_scan_available = 0;
    unsigned                    archive_scanned_files = 0;
    unsigned                    archive_extract_errors = 0;
    unsigned                    archive_scan_errors = 0;
    flow_archive_scan_timing_t  archive_timing;
    flow_archive_scan_options_t archive_scan_options;
    xfd_archive_scan_ctx_t      archive_ctx;
    const char*                 effective_output_path = output_path;
    const char*                 recognition_mode = "none";
    const char*                 decrunch_mode = "decrunch";
    int                         recognized_by_linker = 0;
    int                         segment_probe_attempted = 0;
    int                         segment_probe_recognized = 0;
    uint16_t                    hunk_error_code = XFDERR_OK;
    int                         hunk_test_ran = 0;
    int                         hunk_test_ok = 0;
    uint32_t                    segment_load_status = HUNK_LOAD_STATUS_NONE;
    uint8_t*                    segment_output_buf = NULL;
    size_t                      segment_output_size = 0u;
    uint32_t                    decrunched_size = 0u;
    int                         decrunch_succeeded = 0;
    uint32_t                    usable_limit = m68k_get_usable_memory_limit();
    double                      debug_total_t0 = 0.0;
    double                      debug_accounted_ms = 0.0;

    if (g_debug_scan_enabled && !decrunch_enabled) {
        debug_total_t0 = flow_debug_scan_now_ms();
        flow_debug_scan_begin("xfd", input_path, "scan");
    }

    cleaned_input_path[0] = 0;
    cleaned_input_err[0] = 0;
    if (!flow_build_retagged_path(input_path, 'p', NULL, 0, cleaned_input_path,
                                  sizeof(cleaned_input_path), cleaned_input_err,
                                  sizeof(cleaned_input_err)) ||
        !cleaned_input_path[0]) {
        snprintf(cleaned_input_path, sizeof(cleaned_input_path), "%s",
                 input_path ? input_path : "output");
        cleaned_input_path[sizeof(cleaned_input_path) - 1] = 0;
    }

    if (decrunch_enabled && !effective_output_path) {
        const char* input_name = flow_path_basename_ptr(cleaned_input_path);
        char        default_name[512];
        snprintf(default_name, sizeof(default_name) - 1, "%s.decrunched",
                 input_name && input_name[0] ? input_name : "output");
        default_name[sizeof(default_name) - 1] = 0;
        if (!flow_resolve_default_output_path(default_name, auto_output_path,
                                              sizeof(auto_output_path))) {
            fprintf(stderr, "[xfd] cannot prepare output path\n");
            return 1;
        }
        effective_output_path = auto_output_path;
    }

    {
        double read_t0 = flow_debug_scan_now_ms();
        if (!flow_read_host_file(input_path, &host_buf, &size)) {
            fprintf(stderr, "[xfd] cannot read input: %s\n", input_path);
            if (g_debug_scan_enabled && !decrunch_enabled) {
                flow_debug_scan_step("read-host", "read-error",
                                     flow_debug_scan_now_ms() - read_t0);
                flow_debug_scan_done("xfd", input_path, "scan",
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

    min_buf_size = xfd_get_min_buffer_size();
    if (min_buf_size < 64)
        min_buf_size = 64;
    if (XFD_SCAN_INPUT_ADDR >= usable_limit ||
        size + XFD_SCAN_GAP_BYTES >
            (size_t)(usable_limit - XFD_SCAN_INPUT_ADDR)) {
        double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
        double residual_ms = xfd_debug_residual_ms(total_ms, debug_accounted_ms);

        free(host_buf);
        fprintf(stderr, "[xfd] invalid input size: %u\n", (unsigned)size);
        if (g_debug_scan_enabled && !decrunch_enabled) {
            if (residual_ms > 0.0) {
                flow_debug_scan_step("range-check", "invalid", residual_ms);
            }
            flow_debug_scan_done("xfd", input_path, "scan", total_ms);
        }
        return 1;
    }

    memcpy(&g_ram[XFD_SCAN_INPUT_ADDR], host_buf, size);
    free(host_buf);

    memset(&io, 0, sizeof(io));
    io.source_ptr_68k = XFD_SCAN_INPUT_ADDR;
    io.source_len = (uint32_t)size;
    io.target_ptr_68k = XFD_SCAN_INPUT_ADDR + (uint32_t)size + XFD_SCAN_GAP_BYTES;
    if (io.target_ptr_68k >= usable_limit) {
        fprintf(stderr, "[xfd] target buffer address out of range\n");
        if (g_debug_scan_enabled && !decrunch_enabled) {
            double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
            double residual_ms = xfd_debug_residual_ms(total_ms, debug_accounted_ms);

            if (residual_ms > 0.0) {
                flow_debug_scan_step("buffer-layout", "invalid", residual_ms);
            }
            flow_debug_scan_done("xfd", input_path, "scan", total_ms);
        }
        return 1;
    }
    io.target_len = usable_limit - io.target_ptr_68k;
    io.mem_flags = 0x00010001u;

    {
        double recog_t0 = flow_debug_scan_now_ms();
        if (!xfd_recog_memory_buffer(io.source_ptr_68k, io.source_len, &result,
                                     err_txt, sizeof(err_txt), allow_unlink,
                                     &recognized_by_linker)) {
            fprintf(stderr, "[xfd] internal recognition failed\n");
            if (g_debug_scan_enabled && !decrunch_enabled) {
                flow_debug_scan_step("buffer-recognition", "internal-error",
                                     flow_debug_scan_now_ms() - recog_t0);
                flow_debug_scan_done("xfd", input_path, "scan",
                                     flow_debug_scan_now_ms() - debug_total_t0);
            }
            return 1;
        }
        if (g_debug_scan_enabled && !decrunch_enabled) {
            double recog_ms = flow_debug_scan_now_ms() - recog_t0;
            debug_accounted_ms += recog_ms;
            flow_debug_scan_step(
                "buffer-recognition",
                recognized_by_linker
                    ? "linker"
                    : (result.recognized ? "buffer" : "not-recognized"),
                recog_ms);
        }
    }
    if (recognized_by_linker) {
        recognition_mode = "linker";
        decrunch_mode = "unlink";
    } else if (result.recognized) {
        recognition_mode = "buffer";
        decrunch_mode = "decrunch";
    }

    memset(&segment_result, 0, sizeof(segment_result));
    memset(&segment_decrunch_result, 0, sizeof(segment_decrunch_result));
    segment_err_txt[0] = 0;
    if (allow_recog_segment && !result.recognized) {
        double segment_t0 = flow_debug_scan_now_ms();
        segment_probe_attempted =
            xfd_recog_segment_file(input_path, &segment_result, segment_err_txt,
                                   sizeof(segment_err_txt), &segment_load_status);
        if (segment_result.recognized) {
            xfd_copy_segment_result_to_buffer_result(&segment_result, &result);
            if (segment_err_txt[0]) {
                snprintf(err_txt, sizeof(err_txt), "%s", segment_err_txt);
            }
            segment_probe_recognized = 1;
            recognition_mode = "segment";
            decrunch_mode = "segment-decrunch";
        }
        if (g_debug_scan_enabled && !decrunch_enabled) {
            double segment_ms = flow_debug_scan_now_ms() - segment_t0;

            debug_accounted_ms += segment_ms;
            flow_debug_scan_step(
                "segment-recognition",
                segment_result.recognized ? "segment" : "not-segment", segment_ms);
        }
    }

    memset(&archive_timing, 0, sizeof(archive_timing));
    memset(&archive_scan_options, 0, sizeof(archive_scan_options));
    memset(&archive_ctx, 0, sizeof(archive_ctx));
    archive_ctx.archive_path = input_path;
    archive_ctx.allow_unlink = allow_unlink ? 1 : 0;
    archive_ctx.allow_recog_segment = allow_recog_segment ? 1 : 0;
    archive_ctx.allow_file_unarchive = allow_file_unarchive ? 1 : 0;
    archive_ctx.allow_disk_unarchive = allow_disk_unarchive ? 1 : 0;
    archive_ctx.recursion_depth = 1u;
    archive_scan_options.allow_file_unarchive = allow_file_unarchive ? 1 : 0;
    archive_scan_options.allow_disk_unarchive = allow_disk_unarchive ? 1 : 0;

    memset(&decrunch_result, 0, sizeof(decrunch_result));
    decrunch_err_txt[0] = 0;
    hunk_err_txt[0] = 0;
    if (decrunch_enabled) {
        if (!result.recognized) {
            snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                     "input not recognized as crunched");
        } else if (strcmp(recognition_mode, "segment") == 0) {
            if (!xfd_decrunch_segment_file(input_path, &segment_decrunch_result,
                                           decrunch_err_txt, sizeof(decrunch_err_txt),
                                           NULL, &segment_output_buf,
                                           &segment_output_size)) {
                snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                         "segment decrunch dispatch failed");
            } else if (!segment_output_buf || segment_output_size == 0u) {
                if (decrunch_err_txt[0] == 0)
                    snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                             "segment decrunch failed");
            } else {
                if (test_hunk_enabled) {
                    hunk_test_ran = 1;
                    if (segment_output_size > io.target_len) {
                        snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                                 "decrunched segment snapshot exceeds target buffer");
                    } else {
                        memcpy(&g_ram[io.target_ptr_68k], segment_output_buf,
                               segment_output_size);
                        if (!xfd_test_hunk_structure_new(io.target_ptr_68k,
                                                         (uint32_t)segment_output_size,
                                                         &hunk_error_code)) {
                            xfd_get_error_text(hunk_error_code, hunk_err_txt,
                                               sizeof(hunk_err_txt));
                            snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                                     "hunk validation failed: %s (code=%u)", hunk_err_txt,
                                     (unsigned)hunk_error_code);
                        } else {
                            hunk_test_ok = 1;
                        }
                    }
                }

                if (decrunch_err_txt[0] == 0 || strcmp(decrunch_err_txt, "ok") == 0) {
                    decrunch_err_txt[0] = 0;
                    if (!flow_write_host_output_file(
                            effective_output_path, segment_output_buf,
                            segment_output_size, decrunch_err_txt,
                            sizeof(decrunch_err_txt))) {
                        decrunch_err_txt[sizeof(decrunch_err_txt) - 1] = 0;
                    } else {
                        decrunch_succeeded = 1;
                        decrunched_size = (uint32_t)segment_output_size;
                    }
                }
            }
        } else {
            if (recognized_by_linker ? !xfd_unlink_buffer(&io, &decrunch_result)
                                     : !xfd_decrunch_buffer(&io, &decrunch_result)) {
                xfd_get_error_text(decrunch_result.error_code, decrunch_err_txt,
                                   sizeof(decrunch_err_txt));
            } else {
                if (test_hunk_enabled) {
                    hunk_test_ran = 1;
                    if (!xfd_test_hunk_structure_new(io.target_ptr_68k,
                                                     decrunch_result.target_len,
                                                     &hunk_error_code)) {
                        xfd_get_error_text(hunk_error_code, hunk_err_txt,
                                           sizeof(hunk_err_txt));
                        snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                                 "hunk validation failed: %s (code=%u)", hunk_err_txt,
                                 (unsigned)hunk_error_code);
                    } else {
                        hunk_test_ok = 1;
                    }
                }

                if (decrunch_err_txt[0] == 0) {
                    if (!flow_write_host_output_file(
                            effective_output_path, &g_ram[io.target_ptr_68k],
                            decrunch_result.target_len, decrunch_err_txt,
                            sizeof(decrunch_err_txt))) {
                        decrunch_err_txt[sizeof(decrunch_err_txt) - 1] = 0;
                    } else {
                        decrunch_succeeded = 1;
                        decrunched_size = decrunch_result.target_len;
                    }
                }
            }
        }
    }

    if (g_verbose_enabled) {
        printf("XFD recognition\n");
        printf("- input: %s\n", input_path);
        printf("- xfdmaster_base: 0x%08X\n", g_xfdmaster_base);
        printf("- recognized: %s\n", result.recognized ? "true" : "false");
        printf("- unlink_enabled: %s\n", allow_unlink ? "true" : "false");
        printf("- linker_recognized: %s\n",
               recognized_by_linker ? "true" : "false");
        printf("- recog_segment_enabled: %s\n",
               allow_recog_segment ? "true" : "false");
        printf("- recognition_mode: %s\n", recognition_mode);
        if (allow_recog_segment) {
            printf("- segment_probe_attempted: %s\n",
                   segment_probe_attempted ? "true" : "false");
            if (segment_probe_attempted) {
                printf("- segment_load_status: %s\n",
                       xfd_hunk_load_status_text(segment_load_status));
                printf("- segment_recognized: %s\n",
                       segment_probe_recognized ? "true" : "false");
                if (segment_result.valid) {
                    printf("- segment_error_code: %u\n",
                           (unsigned)segment_result.error_code);
                    printf("- segment_seglist_bptr: 0x%08X\n",
                           (unsigned)segment_result.seglist_bptr);
                }
                if (segment_err_txt[0]) {
                    printf("- segment_error_text: ");
                    flow_print_converted_text(segment_err_txt);
                    printf("\n");
                }
            }
        }
        printf("- packer_name: ");
        xfd_print_packer_name(result.packer_name);
        printf("\n");
        printf("- error_code: %u\n", (unsigned)result.error_code);
        printf("- error_text: ");
        flow_print_converted_text(err_txt);
        printf("\n");
        if (decrunch_enabled) {
            printf("- test_hunk_enabled: %s\n", test_hunk_enabled ? "true" : "false");
        }
    }
    if (!decrunch_enabled) {
        if (!result.recognized && g_xfd_xad_depth != 0u) {
            double archive_t0 = flow_debug_scan_now_ms();
            double archive_accounted_ms = 0.0;
            double archive_residual_ms;

            archive_scan_available = flow_scan_host_file_entries_via_xad_ex(
                input_path, &archive_scan_options, xfd_process_archive_entry,
                &archive_ctx, &archive_scanned_files, &archive_extract_errors,
                &archive_scan_errors, &archive_timing);
            if (!archive_scan_available) {
                archive_scan_available = flow_scan_archive_entries_via_memory_ex(
                    XFD_SCAN_INPUT_ADDR, (uint32_t)size, input_path, 0,
                    &archive_scan_options, xfd_process_archive_entry, &archive_ctx,
                    &archive_scanned_files, &archive_extract_errors,
                    &archive_scan_errors, &archive_timing);
            }
            if (archive_scan_available && archive_scanned_files == 0u &&
                allow_disk_unarchive) {
                xad_decrunch_result_t disk_result;
                xad_file_entry_info_t disk_entry;
                unsigned char*        fallback_buf = NULL;
                size_t                fallback_size = 0u;
                uint32_t              usable_limit = m68k_get_usable_memory_limit();

                memset(&disk_result, 0, sizeof(disk_result));
                if (flow_read_host_file(input_path, &fallback_buf, &fallback_size) &&
                    XFD_SCAN_INPUT_ADDR < usable_limit &&
                    fallback_size <= (size_t)(usable_limit - XFD_SCAN_INPUT_ADDR)) {
                    if (fallback_size > 0u) {
                        memcpy(&g_ram[XFD_SCAN_INPUT_ADDR], fallback_buf, fallback_size);
                    }
                }
                free(fallback_buf);
                if (xad_decrunch_buffer(XFD_SCAN_INPUT_ADDR, (uint32_t)fallback_size,
                                        input_path, NULL, 1u, NULL, &disk_result) &&
                    disk_result.success && disk_result.used_disk_unarc &&
                    g_xfd_xad_depth >= 1u &&
                    ptr_in_ram_range(disk_result.output_ptr_68k,
                                     disk_result.output_len)) {
                    memset(&disk_entry, 0, sizeof(disk_entry));
                    disk_entry.entry_number = 1u;
                    disk_entry.flags = FLOW_ARCHIVE_ENTRY_FLAG_DISK_IMAGE;
                    disk_entry.size = disk_result.output_len;
                    snprintf(disk_entry.name, sizeof(disk_entry.name), "<disk-image>");
                    archive_scanned_files = 1u;
                    if (!xfd_process_archive_entry(
                            &disk_entry, disk_result.output_ptr_68k,
                            disk_result.output_len, 1, &archive_ctx)) {
                        archive_scan_errors++;
                    }
                }
            }

            if (g_debug_scan_enabled) {
                double archive_total_ms = flow_debug_scan_now_ms() - archive_t0;

                if (archive_scan_available) {
                    if (archive_timing.list_probe_ms > 0.0) {
                        flow_debug_scan_step("archive-list-probe", "xad",
                                             archive_timing.list_probe_ms);
                        archive_accounted_ms += archive_timing.list_probe_ms;
                    }
                    if (archive_timing.list_fill_ms > 0.0) {
                        flow_debug_scan_step("archive-list-fill", "xad",
                                             archive_timing.list_fill_ms);
                        archive_accounted_ms += archive_timing.list_fill_ms;
                    }
                    if (archive_timing.extract_total_ms > 0.0) {
                        flow_debug_scan_step("archive-extract", "xad",
                                             archive_timing.extract_total_ms);
                        archive_accounted_ms += archive_timing.extract_total_ms;
                    }
                    archive_accounted_ms += archive_ctx.debug_child_total_ms;
                    archive_residual_ms =
                        xfd_debug_residual_ms(archive_total_ms, archive_accounted_ms);
                    if (archive_residual_ms > 0.0) {
                        flow_debug_scan_step("archive-overhead", "xad",
                                             archive_residual_ms);
                        archive_accounted_ms += archive_residual_ms;
                    }
                    debug_accounted_ms += archive_accounted_ms;
                } else {
                    flow_debug_scan_step("archive-probe", "not-archive",
                                         archive_total_ms);
                    debug_accounted_ms += archive_total_ms;
                }
            }
        } else if (g_debug_scan_enabled && g_xfd_xad_depth == 0u) {
            flow_debug_scan_step("archive-probe", "depth=0-disabled", 0.0);
        } else if (g_debug_scan_enabled && result.recognized) {
            flow_debug_scan_step("archive-probe", "recognized-skip", 0.0);
        }
        if (g_verbose_enabled) {
            printf("- decrunch_status: not_requested\n");
            printf("Archive scan\n");
            printf("- archive_scan_available: %s\n",
                   archive_scan_available ? "true" : "false");
            printf("- archive_scan_skipped: %s\n",
                   result.recognized ? "true" : "false");
            printf("- archive_entries_scanned: %u\n", archive_scanned_files);
            printf("- archive_entries_recognized: %u\n",
                   archive_ctx.recognized_entries);
            printf("- archive_extract_errors: %u\n", archive_extract_errors);
            printf("- archive_scan_errors: %u\n", archive_scan_errors);
            if (archive_scan_available) {
                printf("- archive_scan_total_ms: %.2f\n", archive_timing.total_ms);
                printf("- archive_scan_list_probe_ms: %.2f\n",
                       archive_timing.list_probe_ms);
                printf("- archive_scan_list_fill_ms: %.2f\n",
                       archive_timing.list_fill_ms);
                printf("- archive_scan_extract_ms: %.2f\n",
                       archive_timing.extract_total_ms);
                printf("- archive_scan_xfd_ms: %.2f\n", archive_timing.scan_total_ms);
            }
        } else {
            print_user_friendly_result(input_path, &result, err_txt, decrunch_enabled,
                                       0, effective_output_path, decrunch_err_txt,
                                       test_hunk_enabled, 0, 0, hunk_err_txt);
        }
        if (g_debug_scan_enabled) {
            double total_ms = flow_debug_scan_now_ms() - debug_total_t0;
            double residual_ms = xfd_debug_residual_ms(total_ms, debug_accounted_ms);

            if (residual_ms > 0.0)
                flow_debug_scan_step("scan-overhead", "xfd", residual_ms);
            flow_debug_scan_done("xfd", input_path, "scan", total_ms);
        }
    } else if (result.recognized && decrunch_succeeded &&
               decrunch_err_txt[0] == 0) {
        if (g_verbose_enabled) {
            printf("- output: %s\n", effective_output_path);
            printf("- decrunched_size: %u\n", (unsigned)decrunched_size);
            printf("- decrunch_mode: %s\n", decrunch_mode);
            printf("- decrunch_status: ok\n");
            if (test_hunk_enabled) {
                printf("- hunk_test_status: ok\n");
            }
        } else {
            print_user_friendly_result(input_path, &result, err_txt, decrunch_enabled,
                                       1, effective_output_path, decrunch_err_txt,
                                       test_hunk_enabled, hunk_test_ran, hunk_test_ok,
                                       hunk_err_txt);
        }
    } else {
        if (decrunch_result.valid) {
            if (decrunch_err_txt[0] == 0) {
                xfd_get_error_text(decrunch_result.error_code, decrunch_err_txt,
                                   sizeof(decrunch_err_txt));
            }
        }
        if (decrunch_err_txt[0] == 0) {
            snprintf(decrunch_err_txt, sizeof(decrunch_err_txt), "decrunch failed");
        }
        if (g_verbose_enabled) {
            printf("- decrunch_status: failed\n");
            printf("- decrunch_error: ");
            flow_print_converted_text(decrunch_err_txt);
            printf("\n");
        } else {
            print_user_friendly_result(input_path, &result, err_txt, decrunch_enabled,
                                       0, effective_output_path, decrunch_err_txt,
                                       test_hunk_enabled, hunk_test_ran, hunk_test_ok,
                                       hunk_err_txt[0] ? hunk_err_txt
                                                       : decrunch_err_txt);
        }
        if (xfd_was_decrunch_budget_exhausted()) {
            printf("- hint: decrunch cycle budget exhausted, try --max-cycles > %u\n",
                   (unsigned)xfd_get_decrunch_max_cycles());
        }
        free(segment_output_buf);
        return 1;
    }

    if (!decrunch_enabled) {
        xfd_apply_scan_tag_if_requested(input_path, &result);
    }

    free(segment_output_buf);
    if (decrunch_succeeded && cpu_check_enabled &&
        hunk_report_cpu_requirements(effective_output_path) != 0)
        return 1;
    return 0;
}

static int run_xfd_single_multi_pass(const char* input_path,
                                     const char* output_path,
                                     int         test_hunk_enabled,
                                     int         cpu_check_enabled) {
    size_t              initial_size;
    uint32_t            min_buf_size;
    unsigned char*      initial_host_buf;
    unsigned char*      current_buf = NULL;
    size_t              current_size = 0;
    unsigned char*      current_alloc = NULL;
    unsigned char*      final_output_buf = NULL;
    size_t              final_output_size = 0;
    xfd_buffer_io_t     io;
    xfd_buffer_result_t first_result;
    xfd_buffer_result_t last_result;
    xfd_buffer_result_t decrunch_result;
    int                 has_first_result = 0;
    int                 any_decrunch_success = 0;
    unsigned            pass_count = 0;
    int                 reached_pass_limit = 0;
    int                 reached_stable_output = 0;
    char                err_txt[128];
    char                decrunch_err_txt[128];
    char                hunk_err_txt[128];
    char                packer_chain[512];
    char                auto_output_path[1024];
    char                cleaned_input_path[MAX_PATH * 2];
    char                cleaned_input_err[128];
    const char*         effective_output_path = output_path;
    int                 rc = 1;
    unsigned char*      pass_output_buf = NULL;
    size_t              pass_output_size = 0;
    uint16_t            hunk_error_code = XFDERR_OK;
    int                 hunk_test_ran = 0;
    int                 hunk_test_ok = 0;
    uint32_t            usable_limit = m68k_get_usable_memory_limit();

    cleaned_input_path[0] = 0;
    cleaned_input_err[0] = 0;
    if (!flow_build_retagged_path(input_path, 'p', NULL, 0, cleaned_input_path,
                                  sizeof(cleaned_input_path), cleaned_input_err,
                                  sizeof(cleaned_input_err)) ||
        !cleaned_input_path[0]) {
        snprintf(cleaned_input_path, sizeof(cleaned_input_path), "%s",
                 input_path ? input_path : "output");
        cleaned_input_path[sizeof(cleaned_input_path) - 1] = 0;
    }

    if (!effective_output_path) {
        const char* input_name = flow_path_basename_ptr(cleaned_input_path);
        char        default_name[512];
        snprintf(default_name, sizeof(default_name) - 1, "%s.decrunched",
                 input_name && input_name[0] ? input_name : "output");
        default_name[sizeof(default_name) - 1] = 0;
        if (!flow_resolve_default_output_path(default_name, auto_output_path,
                                              sizeof(auto_output_path))) {
            fprintf(stderr, "[xfd] cannot prepare output path\n");
            return 1;
        }
        effective_output_path = auto_output_path;
    }

    if (!flow_read_host_file(input_path, &initial_host_buf, &initial_size)) {
        fprintf(stderr, "[xfd] cannot read input: %s\n", input_path);
        return 1;
    }

    min_buf_size = xfd_get_min_buffer_size();
    if (min_buf_size < 64)
        min_buf_size = 64;
    if (XFD_SCAN_INPUT_ADDR >= usable_limit ||
        initial_size + XFD_SCAN_GAP_BYTES >
            (size_t)(usable_limit - XFD_SCAN_INPUT_ADDR)) {
        free(initial_host_buf);
        fprintf(stderr, "[xfd] invalid input size: %u\n", (unsigned)initial_size);
        return 1;
    }

    current_buf = initial_host_buf;
    current_size = initial_size;
    memset(&first_result, 0, sizeof(first_result));
    memset(&last_result, 0, sizeof(last_result));
    memset(&decrunch_result, 0, sizeof(decrunch_result));
    decrunch_err_txt[0] = 0;
    hunk_err_txt[0] = 0;
    packer_chain[0] = 0;

    while (pass_count < XFD_MULTI_PASS_MAX) {
        if (XFD_SCAN_INPUT_ADDR >= usable_limit ||
            current_size + XFD_SCAN_GAP_BYTES >
                (size_t)(usable_limit - XFD_SCAN_INPUT_ADDR)) {
            snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                     "input too large for emulated RAM in pass %u", pass_count + 1u);
            break;
        }

        memcpy(&g_ram[XFD_SCAN_INPUT_ADDR], current_buf, current_size);

        memset(&io, 0, sizeof(io));
        io.source_ptr_68k = XFD_SCAN_INPUT_ADDR;
        io.source_len = (uint32_t)current_size;
        io.target_ptr_68k =
            XFD_SCAN_INPUT_ADDR + (uint32_t)current_size + XFD_SCAN_GAP_BYTES;
        if (io.target_ptr_68k >= usable_limit) {
            snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                     "target buffer address out of range");
            break;
        }
        io.target_len = usable_limit - io.target_ptr_68k;
        io.mem_flags = 0x00010001u;

        xfd_recog_buffer(&io, &last_result);
        if (!has_first_result) {
            first_result = last_result;
            has_first_result = 1;
        }

        if (!last_result.recognized) {
            if (!any_decrunch_success) {
                snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                         "input not recognized as crunched");
            }
            break;
        }

        if (!xfd_decrunch_buffer(&io, &decrunch_result) || !decrunch_result.valid ||
            decrunch_result.error_code != XFDERR_OK ||
            decrunch_result.target_len == 0) {
            if (decrunch_result.valid) {
                xfd_get_error_text(decrunch_result.error_code, decrunch_err_txt,
                                   sizeof(decrunch_err_txt));
            } else {
                snprintf(decrunch_err_txt, sizeof(decrunch_err_txt), "decrunch failed");
            }
            break;
        }

        pass_output_size = (size_t)decrunch_result.target_len;
        pass_output_buf = (unsigned char*)malloc(pass_output_size);
        if (!pass_output_buf) {
            snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                     "cannot allocate host buffer for decrunch output");
            break;
        }
        memcpy(pass_output_buf, &g_ram[io.target_ptr_68k], pass_output_size);

        any_decrunch_success = 1;
        pass_count++;

        if (decrunch_result.packer_name[0]) {
            if (packer_chain[0]) {
                size_t used = strlen(packer_chain);
                if (used < sizeof(packer_chain) - 1) {
                    snprintf(packer_chain + used, sizeof(packer_chain) - used, " -> %s",
                             decrunch_result.packer_name);
                }
            } else {
                snprintf(packer_chain, sizeof(packer_chain), "%s",
                         decrunch_result.packer_name);
            }
        }

        if (final_output_buf) {
            free(final_output_buf);
            final_output_buf = NULL;
            final_output_size = 0;
        }
        final_output_buf = pass_output_buf;
        final_output_size = pass_output_size;
        pass_output_buf = NULL;
        pass_output_size = 0;

        if (pass_count >= XFD_MULTI_PASS_MAX) {
            reached_pass_limit = 1;
            break;
        }

        if (final_output_size == current_size &&
            memcmp(final_output_buf, current_buf, current_size) == 0) {
            reached_stable_output = 1;
            break;
        }

        if (current_alloc) {
            free(current_alloc);
            current_alloc = NULL;
        }
        current_alloc = (unsigned char*)malloc(final_output_size);
        if (!current_alloc) {
            snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                     "cannot allocate next-pass input buffer");
            break;
        }
        memcpy(current_alloc, final_output_buf, final_output_size);
        current_buf = current_alloc;
        current_size = final_output_size;
    }

    if (!has_first_result) {
        memset(&first_result, 0, sizeof(first_result));
        first_result.error_code = XFDERR_NOTSUPPORTED;
    }
    xfd_get_error_text(first_result.error_code, err_txt, sizeof(err_txt));

    if (any_decrunch_success && final_output_buf && final_output_size > 0) {
        if (test_hunk_enabled) {
            hunk_test_ran = 1;
            if (XFD_SCAN_INPUT_ADDR >= usable_limit ||
                final_output_size > (size_t)(usable_limit - XFD_SCAN_INPUT_ADDR)) {
                snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                         "hunk validation failed: output too large");
                snprintf(hunk_err_txt, sizeof(hunk_err_txt), "output too large");
            } else {
                memcpy(&g_ram[XFD_SCAN_INPUT_ADDR], final_output_buf,
                       final_output_size);
                if (!xfd_test_hunk_structure_new(XFD_SCAN_INPUT_ADDR,
                                                 (uint32_t)final_output_size,
                                                 &hunk_error_code)) {
                    xfd_get_error_text(hunk_error_code, hunk_err_txt,
                                       sizeof(hunk_err_txt));
                    snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                             "hunk validation failed: %s (code=%u)", hunk_err_txt,
                             (unsigned)hunk_error_code);
                } else {
                    hunk_test_ok = 1;
                }
            }
        }

        if (decrunch_err_txt[0] == 0) {
            FILE*  out_f = fopen(effective_output_path, "wb");
            size_t written;
            if (!out_f) {
                snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                         "cannot open output file");
            } else {
                written = fwrite(final_output_buf, 1, final_output_size, out_f);
                fclose(out_f);
                if (written != final_output_size) {
                    snprintf(decrunch_err_txt, sizeof(decrunch_err_txt),
                             "short write to output file");
                } else {
                    rc = 0;
                }
            }
        }
    }

    if (g_verbose_enabled) {
        printf("XFD recognition\n");
        printf("- input: %s\n", input_path);
        printf("- xfdmaster_base: 0x%08X\n", g_xfdmaster_base);
        printf("- recognized: %s\n", first_result.recognized ? "true" : "false");
        printf("- packer_name: ");
        xfd_print_packer_name(first_result.packer_name);
        printf("\n");
        printf("- error_code: %u\n", (unsigned)first_result.error_code);
        printf("- error_text: ");
        flow_print_converted_text(err_txt);
        printf("\n");
        printf("- multi_pass: true\n");
        printf("- test_hunk_enabled: %s\n", test_hunk_enabled ? "true" : "false");
        printf("- decrunch_passes: %u\n", pass_count);
        if (packer_chain[0]) {
            printf("- decrunch_chain: ");
            flow_print_converted_text(packer_chain);
            printf("\n");
        }
        if (rc == 0) {
            printf("- output: %s\n", effective_output_path);
            printf("- decrunched_size: %u\n", (unsigned)final_output_size);
            printf("- decrunch_status: ok\n");
            if (test_hunk_enabled) {
                printf("- hunk_test_status: ok\n");
            }
            if (reached_stable_output) {
                printf("- multi_pass_stop_reason: stable_output\n");
            } else if (reached_pass_limit) {
                printf("- multi_pass_stop_reason: pass_limit\n");
            } else {
                printf("- multi_pass_stop_reason: not_recognized_next_pass\n");
            }
        } else {
            if (decrunch_err_txt[0] == 0) {
                snprintf(decrunch_err_txt, sizeof(decrunch_err_txt), "decrunch failed");
            }
            printf("- decrunch_status: failed\n");
            printf("- decrunch_error: ");
            flow_print_converted_text(decrunch_err_txt);
            printf("\n");
        }
    } else {
        if (rc == 0 && packer_chain[0]) {
            flow_print_named_result_line(input_path, 1, packer_chain,
                                         FLOW_CLR_BRIGHT_BLUE, NULL, 1,
                                         effective_output_path, NULL, NULL, NULL);
        } else {
            print_user_friendly_result(
                input_path, &first_result, err_txt, 1, rc == 0, effective_output_path,
                decrunch_err_txt, test_hunk_enabled, hunk_test_ran, hunk_test_ok,
                hunk_err_txt[0] ? hunk_err_txt : decrunch_err_txt);
        }
    }

    if (rc != 0 && xfd_was_decrunch_budget_exhausted()) {
        printf("- hint: decrunch cycle budget exhausted, try --max-cycles > %u\n",
               (unsigned)xfd_get_decrunch_max_cycles());
    }

    if (rc == 0 && cpu_check_enabled &&
        hunk_report_cpu_requirements(effective_output_path) != 0)
        rc = 1;

    if (pass_output_buf)
        free(pass_output_buf);
    if (final_output_buf)
        free(final_output_buf);
    if (current_alloc)
        free(current_alloc);
    free(initial_host_buf);
    return rc;
}

typedef struct
{
    int                    any_error;
    unsigned               scanned_files;
    unsigned               recognized_files;
    int                    decrunch_enabled;
    int                    multi_pass_enabled;
    int                    allow_file_unarchive;
    int                    allow_disk_unarchive;
    int                    allow_unlink;
    int                    allow_recog_segment;
    int                    test_hunk_enabled;
    int                    cpu_check_enabled;
    flow_batch_progress_t* progress;
} xfd_wildcard_ctx_t;

static int init_xfd_runtime(uint32_t max_cycles) {
    g_xfdmaster_base = 0;
    if (!m68k_embed_init()) {
        fprintf(stderr, "[xfd] m68k init failed\n");
        return 0;
    }
    xfd_set_decrunch_max_cycles(max_cycles);
    if (!xfd_init_library()) {
        fprintf(stderr, "[xfd] xfdmaster init failed\n");
        return 0;
    }
    return 1;
}

static int run_xfd_wildcard_cb(const char* full_path, void* user_ctx) {
    xfd_wildcard_ctx_t* ctx = (xfd_wildcard_ctx_t*)user_ctx;
    int                 rc;
    if (ctx && ctx->decrunch_enabled &&
        flow_path_ends_with_decrunched(full_path)) {
        return 0;
    }
    if (g_verbose_enabled) {
        printf("=== file: %s ===\n", full_path);
    }
    if (ctx && ctx->decrunch_enabled && ctx->multi_pass_enabled) {
        rc = run_xfd_single_multi_pass(full_path, NULL, ctx->test_hunk_enabled,
                                       ctx->cpu_check_enabled);
    } else {
        rc = run_xfd_single(
            full_path, NULL, ctx ? ctx->decrunch_enabled : 0,
            ctx ? ctx->allow_file_unarchive : 1,
            ctx ? ctx->allow_disk_unarchive : 1, ctx ? ctx->allow_unlink : 1,
            ctx ? ctx->allow_recog_segment : 0, ctx ? ctx->test_hunk_enabled : 0,
            ctx ? ctx->cpu_check_enabled : 0);
    }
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
    fprintf(stderr, "usage: ami-lib-gate xfd\n\n");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(
        stderr,
        "XFD flow: detect and decrunch packed inputs via xfdmaster.library.\n\n");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- List available decompressors :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xfd list\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Scan input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xfd scan ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr,
            " [--no-unarchive] [--no-undisk] [--depth N] [--unlink] "
            "[--recog-segment] [--summary] [--tag]\n\n");
    fprintf(stderr, "  --no-unarchive  do not inspect archive files through XAD\n");
    fprintf(stderr, "  --no-undisk     do not inspect disk archives through XAD\n");
    fprintf(stderr,
            "  --depth N        limit XAD archive/image descent depth "
            "(0=host file only, 1=top-level contents, 2+=deeper nesting)\n\n");
    fprintf(stderr, "  --unlink        enable linker recognition and unlinking\n");
    fprintf(stderr, "  --recog-segment recognize packed segments in executables\n");
    fprintf(stderr, "  --summary       print a scan summary\n");
    fprintf(stderr, "  --tag           rename recognized files with their packer tag\n");
    fprintf(stderr, "  --recursive     scan wildcard and directory matches recursively\n");
    fprintf(stderr, "  --progress [sec] show periodic wildcard batch progress\n\n");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Scan embedded crunched areas :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xfd scan-embedded ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, " [output_base] [--no-extern] [--scan-odd]\n\n");
    fprintf(stderr, "  --no-extern  do not use external decompressor libraries\n");
    fprintf(stderr, "  --scan-odd   scan odd-byte offsets for embedded data\n\n");

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Unpack input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xfd unpack ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr,
            " [output_file] [--multi-pass] [--pass <password>] "
            "[--test-hunk] [--cpu-check] [--unlink] "
            "[--recog-segment]\n\n");
    fprintf(stderr,
            "  --multi-pass: iteratively decrunch until next pass is not "
            "recognized or pass limit is reached\n");
    fprintf(stderr,
            "  --test-hunk: run xfdTestHunkStructureNew on decrunched "
            "output and fail on invalid hunk\n");
    fprintf(stderr,
            "  --cpu-check: report 68020/68030/68040 opcodes in the "
            "decrunched executable\n");
    fprintf(
        stderr,
        "  --unlink: enable linker recognition/unlink path (default: off)\n\n");

    flow_print_common_usage_options(stderr);
    flow_print_missing_libraries(stderr, "xfd");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Exit codes :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  0=success, 1=runtime/scan error, 2=invalid arguments\n");
}

int run_xfd_flow(int argc, char** argv) {
    const char* command = NULL;
    const char* input_path = NULL;
    char        input_pattern[MAX_PATH * 2];
    const char* effective_input = NULL;
    int         input_is_wildcard = 0;
    int         recursive = 0;
    int         allow_file_unarchive = 1;
    int         allow_disk_unarchive = 1;
    int         allow_unlink = 0;
    int         allow_recog_segment = 0;
    const char* output_path = NULL;
    uint32_t    max_cycles = g_max_cycles_override ? g_max_cycles_override
                                                   : xfd_get_decrunch_max_cycles();
    int         decrunch_enabled = 0;
    int         scan_embedded_enabled = 0;
    int         multi_pass_enabled = 0;
    int         test_hunk_enabled = 0;
    int         cpu_check_enabled = 0;
    int         list_info_enabled = 0;
    int         summary_enabled = 0;
    int         progress_enabled = 0;
    int         scan_use_extern = 1;
    int         scan_odd_enabled = 0;
    int         tag_enabled = 0;
    const char* pass_value = NULL;
    int         color_enabled = flow_auto_detect_color_enabled();
    double      progress_interval_seconds = 5.0;
    int         argi;

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();
    g_xfd_xad_depth = 1u;

    for (argi = 1; argi < argc; argi++) {
        int runtime_option_rc =
            flow_try_handle_runtime_option(argc, argv, &argi, "xfd");
        int         common_option_rc;
        const char* arg = argv[argi];
        if (runtime_option_rc < 0) {
            return 2;
        }
        if (runtime_option_rc > 0) {
            continue;
        }
        common_option_rc = flow_try_handle_common_flow_option(
            argc, argv, &argi, "xfd", &color_enabled, &max_cycles);
        if (common_option_rc < 0) {
            return 2;
        }
        if (common_option_rc > 0) {
            continue;
        }
        arg = argv[argi];
        if (strcmp(arg, "--multi-pass") == 0) {
            multi_pass_enabled = 1;
            continue;
        }
        if (strcmp(arg, "--test-hunk") == 0) {
            test_hunk_enabled = 1;
            continue;
        }
        if (strcmp(arg, "--cpu-check") == 0) {
            cpu_check_enabled = 1;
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
        if (strcmp(arg, "--no-unarchive") == 0) {
            allow_file_unarchive = 0;
            continue;
        }
        if (strcmp(arg, "--no-undisk") == 0) {
            allow_disk_unarchive = 0;
            continue;
        }
        if (strcmp(arg, "--depth") == 0) {
            uint32_t parsed_depth = 0u;
            if ((argi + 1) >= argc ||
                !flow_parse_u32_value(argv[argi + 1], &parsed_depth, 1) ||
                parsed_depth > XFD_XAD_DEPTH_HARD_LIMIT) {
                print_usage();
                return 2;
            }
            g_xfd_xad_depth = parsed_depth;
            argi++;
            continue;
        }
        if (strcmp(arg, "--unlink") == 0) {
            allow_unlink = 1;
            continue;
        }
        if (strcmp(arg, "--recog-segment") == 0) {
            allow_recog_segment = 1;
            continue;
        }
        if (strcmp(arg, "--summary") == 0) {
            summary_enabled = 1;
            continue;
        }
        if (strcmp(arg, "--tag") == 0) {
            tag_enabled = 1;
            continue;
        }
        {
            int progress_option_rc = flow_try_handle_progress_option(
                argc, argv, &argi, "xfd", &progress_enabled,
                &progress_interval_seconds);
            if (progress_option_rc < 0) {
                return 2;
            }
            if (progress_option_rc > 0) {
                continue;
            }
        }
        if (strcmp(arg, "--no-extern") == 0) {
            scan_use_extern = 0;
            continue;
        }
        if (strcmp(arg, "--scan-odd") == 0) {
            scan_odd_enabled = 1;
            continue;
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

    if (!command) {
        print_usage();
        return 2;
    }

    if (strcmp(command, "list") == 0) {
        list_info_enabled = 1;
        if (input_path || output_path) {
            print_usage();
            return 2;
        }
    } else if (strcmp(command, "scan") == 0) {
        if (!input_path || output_path) {
            print_usage();
            return 2;
        }
    } else if (strcmp(command, "scan-embedded") == 0) {
        scan_embedded_enabled = 1;
        if (!input_path) {
            print_usage();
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

    if (output_path && !decrunch_enabled && !scan_embedded_enabled) {
        fprintf(stderr, "[xfd] output_file requires unpack command\n");
        return 2;
    }
    if (multi_pass_enabled && !decrunch_enabled) {
        fprintf(stderr, "[xfd] --multi-pass requires unpack command\n");
        return 2;
    }
    if (pass_value && !decrunch_enabled) {
        fprintf(stderr, "[xfd] --pass requires unpack command\n");
        return 2;
    }
    if (test_hunk_enabled && !decrunch_enabled) {
        fprintf(stderr, "[xfd] --test-hunk requires unpack command\n");
        return 2;
    }
    if (cpu_check_enabled && !decrunch_enabled) {
        fprintf(stderr, "[xfd] --cpu-check requires unpack command\n");
        return 2;
    }
    if (progress_enabled &&
        (decrunch_enabled || scan_embedded_enabled || list_info_enabled)) {
        fprintf(stderr, "[xfd] --progress is supported only with scan command\n");
        return 2;
    }
    if (tag_enabled &&
        (decrunch_enabled || scan_embedded_enabled || list_info_enabled)) {
        fprintf(stderr, "[xfd] --tag is supported only with scan command\n");
        return 2;
    }
    if ((allow_file_unarchive == 0 || allow_disk_unarchive == 0) &&
        (list_info_enabled || decrunch_enabled || scan_embedded_enabled)) {
        fprintf(stderr,
                "[xfd] --no-unarchive/--no-undisk are supported only with "
                "scan command\n");
        return 2;
    }
    if (allow_unlink && (list_info_enabled || scan_embedded_enabled)) {
        fprintf(stderr,
                "[xfd] --unlink is supported only with scan/unpack commands\n");
        return 2;
    }
    if (allow_recog_segment && (list_info_enabled || scan_embedded_enabled)) {
        fprintf(
            stderr,
            "[xfd] --recog-segment is supported only with scan/unpack commands\n");
        return 2;
    }
    if ((scan_use_extern == 0 || scan_odd_enabled) && !scan_embedded_enabled) {
        fprintf(stderr,
                "[xfd] --no-extern/--scan-odd are supported only with "
                "scan-embedded command\n");
        return 2;
    }
    if (scan_odd_enabled && !xfd_cpu_supports_scan_odd()) {
        fprintf(stderr, "[xfd] --scan-odd requires CPU 68020 or newer\n");
        return 2;
    }

    if (!list_info_enabled) {
        if (!flow_prepare_input_pattern(input_path, input_pattern,
                                        sizeof(input_pattern),
                                        &input_is_wildcard)) {
            fprintf(stderr, "[xfd] invalid input path: %s\n",
                    input_path ? input_path : "<none>");
            return 2;
        }
        effective_input = input_pattern;
    }

    if (scan_embedded_enabled && input_is_wildcard) {
        fprintf(stderr, "[xfd] scan-embedded requires a single input file\n");
        return 2;
    }

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();
    g_xfd_tag_enabled = tag_enabled ? 1 : 0;

    g_max_cycles_override = max_cycles;

    if (!init_xfd_runtime(max_cycles)) {
        return 1;
    }
    xfd_set_password(pass_value);

    if (list_info_enabled) {
        return run_xfd_info_list();
    }

    if (scan_embedded_enabled) {
        unsigned embedded_match_count = 0;
        int      rc;
        double   scan_started_ms = 0.0;
        double   scan_elapsed_ms = 0.0;

        if (summary_enabled)
            scan_started_ms = flow_summary_now_ms();
        rc = run_xfd_scan_embedded(effective_input, output_path, scan_use_extern,
                                   scan_odd_enabled, &embedded_match_count);
        if (summary_enabled) {
            flow_metric_item_t summary_items[3];
            scan_elapsed_ms = flow_summary_now_ms() - scan_started_ms;
            summary_items[0].label = "files";
            summary_items[0].value = 1u;
            summary_items[1].label = "recognized";
            summary_items[1].value = embedded_match_count > 0u ? 1u : 0u;
            summary_items[2].label = "errors";
            summary_items[2].value = (rc == 0) ? 0u : 1u;
            flow_print_scan_summary_line(
                stdout, 2, summary_items,
                sizeof(summary_items) / sizeof(summary_items[0]), scan_elapsed_ms);
        }
        return rc;
    }

    if (input_is_wildcard) {
        xfd_wildcard_ctx_t    ctx;
        flow_batch_progress_t progress;
        int                   matched = 0;
        int                   rc = 0;
        double                scan_started_ms = 0.0;
        double                scan_elapsed_ms = 0.0;
        if (output_path) {
            fprintf(stderr,
                    "[xfd] wildcard input does not support output_file argument\n");
            return 2;
        }
        memset(&ctx, 0, sizeof(ctx));
        memset(&progress, 0, sizeof(progress));
        ctx.decrunch_enabled = decrunch_enabled;
        ctx.multi_pass_enabled = multi_pass_enabled;
        ctx.allow_file_unarchive = allow_file_unarchive;
        ctx.allow_disk_unarchive = allow_disk_unarchive;
        ctx.allow_unlink = allow_unlink;
        ctx.allow_recog_segment = allow_recog_segment;
        ctx.test_hunk_enabled = test_hunk_enabled;
        ctx.cpu_check_enabled = cpu_check_enabled;
        ctx.progress = progress_enabled ? &progress : NULL;
        if (progress_enabled) {
            if (flow_batch_progress_prepare_for_wildcard(
                    &progress, "xfd", "files", "recognized", effective_input,
                    recursive, progress_interval_seconds, 0u) < 0) {
                fprintf(stderr, "[xfd] wildcard matched no files: %s\n",
                        effective_input);
                return 1;
            }
        }
        if (!decrunch_enabled)
            scan_started_ms = flow_summary_now_ms();
        if (flow_expand_wildcard_matches_ex(effective_input, run_xfd_wildcard_cb,
                                            &ctx, &matched, recursive) != 0 ||
            matched == 0) {
            fprintf(stderr, "[xfd] wildcard matched no files: %s\n", effective_input);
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

    if (decrunch_enabled && multi_pass_enabled) {
        return run_xfd_single_multi_pass(effective_input, output_path,
                                         test_hunk_enabled, cpu_check_enabled);
    }
    {
        int    rc;
        double scan_started_ms = 0.0;
        double scan_elapsed_ms = 0.0;
        if (!decrunch_enabled)
            scan_started_ms = flow_summary_now_ms();
        rc = run_xfd_single(effective_input, output_path, decrunch_enabled,
                            allow_file_unarchive, allow_disk_unarchive,
                            allow_unlink, allow_recog_segment, test_hunk_enabled,
                            cpu_check_enabled);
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
