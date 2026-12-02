#include "flow_archive_scan_utils.h"
#include "flow_library_summary.h"
#include "flow_output_utils.h"
#ifdef _WIN32
#include "flow_parallel_utils.h"
#endif
#include "flow_path_utils.h"
#include "shim_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

#define XVSLIST_BOOTVIRUSES 0x42
#define XVSLIST_DATAVIRUSES 0x44
#define XVSLIST_FILEVIRUSES 0x46
#define XVSLIST_LINKVIRUSES 0x4C
#define XVS_FILE_SCAN_ADDR EMU_FILE_INPUT_ADDR
#define XVS_SCAN_RECURSION_LIMIT 4
#define XVS_XAD_DEPTH_DEFAULT 1u
#define XVS_XAD_DEPTH_HARD_LIMIT 16u

/* Deklaracje */
int                          load_adf_bootblock(const char* adf_path, void* out1k);
typedef struct run_summary_t run_summary_t;
static int                   is_adf_path(const char* path);
static void                  xvs_print_colored_text(const char* color, const char* text);
static int                   scan_adf_buffer_core(const char* adf_path, unsigned char* adf_buf,
                                                  size_t adf_size, run_summary_t* summary,
                                                  int allow_fixed_output, int emit_clean_compact,
                                                  int allow_apply_tags, double read_file_ms,
                                                  int xad_depth);
static int
           scan_single_archive_buffer(const char* archive_path, uint32_t source_ptr_68k,
                                      uint32_t source_len, run_summary_t* summary,
                                      int recursion_depth, int emit_clean_compact);
static int scan_single_archive_file(const char*    archive_path,
                                    run_summary_t* summary);

uint32_t        g_xvs_base = 0;
int             g_repair_enabled = 0;
static int      g_xvs_enable_decrunch = 1;
static int      g_xvs_enable_unlink = 1;
static int      g_xvs_enable_unarchive = 1;
static int      g_xvs_enable_undisk = 1;
static int      g_xvs_deep_enabled = 0;
static uint32_t g_xvs_xad_depth = XVS_XAD_DEPTH_DEFAULT;
static int      g_brief_enabled = 0;
static int      g_xvs_tag_enabled = 0;
extern uint8_t* g_ram;

static const char* xvs_boot_code_description(int code) {
    switch (code) {
        case 0:
            return "unknown bootblock"; /* XVSBT_UNKNOWN */
        case 1:
            return "not DOS bootblock"; /* XVSBT_NOTDOS */
        case 2:
            return "standard DOS bootblock 1.3"; /* XVSBT_STANDARD13 */
        case 3:
            return "standard DOS bootblock 2.0"; /* XVSBT_STANDARD20 */
        case 4:
            return "virus bootblock"; /* XVSBT_VIRUS */
        case 5:
            return "uninstalled bootblock"; /* XVSBT_UNINSTALLED */
        default:
            return "unrecognized return code";
    }
}

static const char* bool_text(int value) { return value ? "true" : "false"; }

static const char* xvs_sector_code_description(int code) {
    switch (code) {
        case 0:
            return "unknown sector"; /* XVSST_UNKNOWN */
        case 1:
            return "destroyed sector"; /* XVSST_DESTROYED */
        case 2:
            return "infected sector"; /* XVSST_INFECTED */
        default:
            return "unrecognized sector code";
    }
}

static const char* xvs_sector_problem_title(int code) {
    switch (code) {
        case 1:
            return "Destroyed";
        case 2:
            return "Infected";
        default:
            return "Problematic";
    }
}

static void xvs_print_compact_repair_suffix(const char* color,
                                            const char* status_text) {
    if (!status_text || !status_text[0])
        return;

    printf(" - ");
    xvs_print_colored_text(color ? color : FLOW_CLR_GRAY, status_text);
}

static void xvs_print_bootsector_problem_line(int indent, const char* name,
                                              const char* repair_color,
                                              const char* repair_status) {
    int         i;
    const char* display_name =
        (name && name[0] && strcmp(name, "<empty>") != 0) ? name : NULL;

    for (i = 0; i < indent; i++)
        putchar(' ');

    printf("[bootsector] : Infected");
    if (display_name) {
        printf(" by ");
        xvs_print_colored_text(FLOW_CLR_BRIGHT_RED, display_name);
    }
    xvs_print_compact_repair_suffix(repair_color, repair_status);
    putchar('\n');
}

static void xvs_print_sector_problem_line(int           indent,
                                          unsigned long sector_index,
                                          int sector_type, const char* name,
                                          const char* repair_color,
                                          const char* repair_status) {
    int         i;
    const char* display_name =
        (name && name[0] && strcmp(name, "<empty>") != 0) ? name : NULL;

    for (i = 0; i < indent; i++)
        putchar(' ');

    printf("[sector %lu] : %s", sector_index,
           xvs_sector_problem_title(sector_type));
    if (display_name) {
        printf(" by ");
        xvs_print_colored_text(FLOW_CLR_BRIGHT_RED, display_name);
    }
    xvs_print_compact_repair_suffix(repair_color, repair_status);
    putchar('\n');
}

static const char* xvs_file_code_description(int code) {
    switch (code) {
        case 1:
            return "empty file"; /* XVSFT_EMPTYFILE */
        case 2:
            return "data file"; /* XVSFT_DATAFILE */
        case 3:
            return "executable file"; /* XVSFT_EXEFILE */
        case 4:
            return "data virus"; /* XVSFT_DATAVIRUS */
        case 5:
            return "file virus"; /* XVSFT_FILEVIRUS */
        case 6:
            return "link virus"; /* XVSFT_LINKVIRUS */
        default:
            return "unrecognized file code";
    }
}

static const char* xvs_repair_error_description(unsigned code) {
    switch (code) {
        case 1:
            return "Wrong type of file"; /* XVSERR_WRONGFILETYPE */
        case 2:
            return "File truncated"; /* XVSERR_FILETRUNCATED */
        case 3:
            return "Unsupported hunk"; /* XVSERR_UNSUPPORTEDHUNK */
        case 4:
            return "Unexpected data"; /* XVSERR_UNEXPECTEDDATA */
        case 5:
            return "Out of memory"; /* XVSERR_OUTOFMEMORY */
        case 6:
            return "Not implemented yet"; /* XVSERR_NOTIMPLEMENTED */
        default:
            return NULL;
    }
}

static const char* xvs_last_repair_error_text(void) {
    const char* fallback;

    if (g_last_file_report.name[0])
        return g_last_file_report.name;
    fallback = xvs_repair_error_description(g_last_file_report.error_code);
    return fallback;
}

struct run_summary_t
{
    unsigned files_total;
    unsigned adf_total;
    unsigned non_adf_total;
    unsigned boot_virus_total;
    unsigned data_virus_total;
    unsigned file_virus_total;
    unsigned link_virus_total;
    unsigned sectors_destroyed_total;
    unsigned sectors_infected_total;
    unsigned scan_errors_total;
    unsigned repaired_bootblocks_total;
    unsigned repaired_sectors_total;
    unsigned repaired_files_total;
    unsigned fixed_outputs_total;
};

typedef struct
{
    char    relative_path[384];
    char    virus_name[160];
    char    scan_mode[96];
    uint8_t file_type;
} xvs_adf_file_hit_t;

typedef struct
{
    double list_probe_ms;
    double list_fill_ms;
    double extract_total_ms;
    double scan_total_ms;
    double total_ms;
    double child_total_ms;
} xvs_adf_file_scan_timing_t;

typedef struct
{
    double read_file_ms;
    double bootblock_phase_ms;
    double sector_scan_ms;
    double adf_file_scan_ms;
    double total_ms;
} xvs_adf_scan_timing_t;

enum
{
    XVS_MAX_ADF_FILE_HITS = 256
};
enum
{
    XVS_MAX_ADF_SECTOR_HITS = 512
};

typedef struct
{
    unsigned long index;
    int           code;
    uint8_t       type;
    uint8_t       repaired;
    char          name[96];
} xvs_adf_sector_hit_t;

static double xvs_now_ms(void) {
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

static double xvs_debug_residual_ms(double total_ms, double accounted_ms) {
    double residual = total_ms - accounted_ms;

    if (residual < 0.01)
        return 0.0;
    return residual;
}

static int xvs_file_type_is_virus(uint8_t file_type) {
    return file_type == 4u || file_type == 5u || file_type == 6u;
}

static void xvs_increment_file_virus_summary(run_summary_t* summary,
                                             uint8_t        file_type) {
    if (!summary)
        return;
    if (file_type == 4u)
        summary->data_virus_total++;
    if (file_type == 5u)
        summary->file_virus_total++;
    if (file_type == 6u)
        summary->link_virus_total++;
}

static const char* xvs_file_type_compact_label(uint8_t file_type) {
    switch (file_type) {
        case 4u:
            return "data-virus";
        case 5u:
            return "file-virus";
        case 6u:
            return "link-virus";
        case 3u:
            return "executable";
        case 2u:
            return "data";
        case 1u:
            return "empty";
        default:
            return "unknown";
    }
}

static const char* xvs_file_type_semantic_token(uint8_t file_type) {
    switch (file_type) {
        case 4u:
            return "data";
        case 5u:
            return "file";
        case 6u:
            return "link";
        default:
            return "unknown";
    }
}

static const char* xvs_scan_mode_packer_name(const char* scan_mode) {
    if (!scan_mode)
        return NULL;
    if (strncmp(scan_mode, "xfd:", 4) != 0)
        return NULL;
    if (scan_mode[4] == 0)
        return NULL;
    return scan_mode + 4;
}

static void xvs_print_colored_text(const char* color, const char* text) {
    fputs(flow_color_code(color ? color : ""), stdout);
    flow_print_converted_text(text ? text : "");
    fputs(flow_color_code(FLOW_CLR_RESET), stdout);
}

static int xvs_has_tag_name(const char* const* tags, size_t tag_count,
                            const char* name) {
    size_t i;

    if (!name || !name[0])
        return 1;

    for (i = 0; i < tag_count; i++) {
        if (tags[i] && _stricmp(tags[i], name) == 0)
            return 1;
    }
    return 0;
}

static void xvs_append_unique_tag_name(const char* const* tags,
                                       size_t* tag_count, size_t tag_capacity,
                                       const char* name) {
    if (!tags || !tag_count || *tag_count >= tag_capacity || !name || !name[0])
        return;
    if (xvs_has_tag_name(tags, *tag_count, name))
        return;
    ((const char**)tags)[*tag_count] = name;
    (*tag_count)++;
}

static void xvs_apply_scan_tag_if_requested(const char*        input_path,
                                            const char* const* tags,
                                            size_t             tag_count) {
    char tagged_path[MAX_PATH * 2];
    char tag_err[128];

    if (!g_xvs_tag_enabled || !input_path || !input_path[0])
        return;

    if (!flow_retag_scanned_file(input_path, 'v', tags, tag_count, tagged_path,
                                 sizeof(tagged_path), tag_err, sizeof(tag_err))) {
        fprintf(stderr, "[xvs] tag rename failed: %s\n",
                tag_err[0] ? tag_err : input_path);
    }
}

static void xvs_print_file_compact_detection_line(unsigned    indent_spaces,
                                                  const char* path,
                                                  const char* packer_name,
                                                  uint8_t     file_type,
                                                  const char* virus_name,
                                                  const char* repair_color,
                                                  const char* repair_status) {
    const char* type_label = xvs_file_type_compact_label(file_type);
    const char* display_path = (path && path[0]) ? path : "<unknown>";
    const char* display_virus_name =
        (virus_name && virus_name[0]) ? virus_name : "unknown";
    size_t i;

    for (i = 0; i < (size_t)indent_spaces; i++)
        putchar(' ');

    xvs_print_colored_text(FLOW_CLR_BRIGHT_YELLOW, display_path);
    printf(" : ");
    xvs_print_colored_text(FLOW_CLR_RED, type_label);
    printf(": ");
    xvs_print_colored_text(FLOW_CLR_BRIGHT_RED, display_virus_name);
    if (packer_name && packer_name[0]) {
        printf(" ");
        xvs_print_colored_text(FLOW_CLR_GRAY, "[crunched: ");
        xvs_print_colored_text(FLOW_CLR_BRIGHT_BLUE, packer_name);
        xvs_print_colored_text(FLOW_CLR_GRAY, "]");
    }
    xvs_print_compact_repair_suffix(repair_color, repair_status);
    putchar('\n');
}

static int xvs_path_has_archive_extension(const char* path) {
    static const char* const extensions[] = {
      ".7z", ".ace", ".arc", ".bz2", ".cab", ".dms", ".dsq", ".gz", ".lha",
      ".lzh", ".lzx", ".rar", ".tar", ".wrp", ".xz", ".zom", ".zip"};
    const char* dot;
    size_t      i;

    if (!path)
        return 0;

    dot = strrchr(path, '.');
    if (!dot)
        return 0;

    for (i = 0; i < sizeof(extensions) / sizeof(extensions[0]); i++) {
        if (_stricmp(dot, extensions[i]) == 0)
            return 1;
    }
    return 0;
}

static int xvs_next_xad_depth_for_entry(const xad_file_entry_info_t* entry,
                                        int                          current_depth) {
    if (flow_archive_entry_is_disk_image(entry))
        return current_depth;
    return current_depth + 1;
}

static int xvs_scan_nested_payload(const char*                  entry_path,
                                   const xad_file_entry_info_t* entry,
                                   uint32_t                     extracted_ptr,
                                   uint32_t                     extracted_len,
                                   run_summary_t* summary, int xad_depth) {
    int rc;

    if (xad_depth <= 0 || (uint32_t)xad_depth > g_xvs_xad_depth ||
        (uint32_t)xad_depth > XVS_XAD_DEPTH_HARD_LIMIT)
        return -1;

    if (flow_archive_entry_is_probable_adf_image(entry, extracted_len)) {
        return scan_adf_buffer_core(entry_path, &g_ram[extracted_ptr],
                                    (size_t)extracted_len, summary, 0, 0, 0, 0.0,
                                    xad_depth);
    }

    if (!g_xvs_deep_enabled && !xvs_path_has_archive_extension(entry_path))
        return -1;

    rc = scan_single_archive_buffer(entry_path, extracted_ptr, extracted_len,
                                    summary, xad_depth, 0);
    if (rc >= 0)
        return rc;

    return -1;
}

static int xvs_scan_memory_buffer(uint32_t source_ptr_68k, uint32_t source_len,
                                  int xfd_available, int* out_result_code,
                                  int* out_detected, uint8_t* out_file_type,
                                  char*  out_virus_name,
                                  size_t out_virus_name_size,
                                  char*  out_scan_mode,
                                  size_t out_scan_mode_size);

static int xvs_scan_memory_buffer_internal(
    uint32_t source_ptr_68k, uint32_t source_len, int xfd_available,
    int* out_result_code, int* out_detected, uint8_t* out_file_type,
    char* out_virus_name, size_t out_virus_name_size, char* out_scan_mode,
    size_t out_scan_mode_size, int recursion_depth);

static int xvs_scan_file_buffer(const char* file_path, int xfd_available,
                                int* out_result_code, int* out_detected,
                                uint8_t* out_file_type, char* out_virus_name,
                                size_t out_virus_name_size, char* out_scan_mode,
                                size_t out_scan_mode_size) {
    unsigned char* host_buf = NULL;
    size_t         size = 0;
    uint32_t       usable_limit = m68k_get_usable_memory_limit();

    if (!flow_read_host_file(file_path, &host_buf, &size))
        return 0;
    if (XVS_FILE_SCAN_ADDR >= usable_limit ||
        size > (size_t)(usable_limit - XVS_FILE_SCAN_ADDR)) {
        free(host_buf);
        return 0;
    }

    if (size > 0) {
        memcpy(&g_ram[XVS_FILE_SCAN_ADDR], host_buf, size);
    }
    free(host_buf);

    return xvs_scan_memory_buffer(
        XVS_FILE_SCAN_ADDR, (uint32_t)size, xfd_available, out_result_code,
        out_detected, out_file_type, out_virus_name, out_virus_name_size,
        out_scan_mode, out_scan_mode_size);
}

static int xvs_scan_memory_buffer_internal(
    uint32_t source_ptr_68k, uint32_t source_len, int xfd_available,
    int* out_result_code, int* out_detected, uint8_t* out_file_type,
    char* out_virus_name, size_t out_virus_name_size, char* out_scan_mode,
    size_t out_scan_mode_size, int recursion_depth) {
    int     rc;
    int     detected = 0;
    uint8_t file_type = 0;
    int     should_try_decrunch = 0;

    if (out_result_code)
        *out_result_code = 0;
    if (out_detected)
        *out_detected = 0;
    if (out_file_type)
        *out_file_type = 0;
    if (out_virus_name && out_virus_name_size > 0)
        out_virus_name[0] = 0;
    if (out_scan_mode && out_scan_mode_size > 0) {
        snprintf(out_scan_mode, out_scan_mode_size - 1, "%s", "raw");
        out_scan_mode[out_scan_mode_size - 1] = 0;
    }

    if (!ptr_in_ram_range(source_ptr_68k, source_len))
        return 0;

    rc = xvs_check_file(source_ptr_68k, source_len);
    if (out_result_code)
        *out_result_code = rc;
    if (g_last_file_report.valid) {
        file_type = g_last_file_report.file_type;
        detected = xvs_file_type_is_virus(file_type);
        if (out_virus_name && out_virus_name_size > 0) {
            const char* src = g_last_file_report.name[0]
                                  ? g_last_file_report.name
                                  : xvs_file_code_description(file_type);
            snprintf(out_virus_name, out_virus_name_size - 1, "%s",
                     src ? src : "unknown");
            out_virus_name[out_virus_name_size - 1] = 0;
        }
    } else {
        file_type = (uint8_t)rc;
        detected = xvs_file_type_is_virus(file_type);
        if (out_virus_name && out_virus_name_size > 0) {
            const char* src = xvs_file_code_description(file_type);
            snprintf(out_virus_name, out_virus_name_size - 1, "%s",
                     src ? src : "unknown");
            out_virus_name[out_virus_name_size - 1] = 0;
        }
    }

    should_try_decrunch = (!detected && (file_type == 3u || file_type == 0u));
    if (g_xvs_enable_decrunch && xfd_available && should_try_decrunch) {
        xfd_buffer_io_t     io;
        xfd_buffer_result_t unlink_result;
        xfd_buffer_result_t decr;
        uint32_t            target_ptr = source_ptr_68k + source_len + 0x1000u;
        uint32_t            usable_limit = m68k_get_usable_memory_limit();

        memset(&io, 0, sizeof(io));
        memset(&unlink_result, 0, sizeof(unlink_result));
        memset(&decr, 0, sizeof(decr));
        io.source_ptr_68k = source_ptr_68k;
        io.source_len = source_len;
        io.target_ptr_68k = target_ptr;
        if (target_ptr < usable_limit)
            io.target_len = usable_limit - target_ptr;
        io.mem_flags = 0x00010001u;

        if (g_xvs_enable_unlink && recursion_depth < XVS_SCAN_RECURSION_LIMIT &&
            io.target_len > 0 && xfd_unlink_buffer(&io, &unlink_result) &&
            unlink_result.valid && unlink_result.error_code == XFDERR_OK) {
            const uint32_t part_ptrs[2] = {unlink_result.unlink_part1_ptr_68k,
                                           unlink_result.unlink_part2_ptr_68k};
            const uint32_t part_lens[2] = {unlink_result.unlink_part1_len,
                                           unlink_result.unlink_part2_len};
            int            i;

            for (i = 0; i < 2; i++) {
                int     part_rc = 0;
                int     part_detected = 0;
                uint8_t part_file_type = 0;
                char    part_virus_name[160];
                char    part_scan_mode[96];

                if (part_ptrs[i] == 0 || part_lens[i] == 0)
                    continue;

                if (!xvs_scan_memory_buffer_internal(
                        part_ptrs[i], part_lens[i], xfd_available, &part_rc,
                        &part_detected, &part_file_type, part_virus_name,
                        sizeof(part_virus_name), part_scan_mode, sizeof(part_scan_mode),
                        recursion_depth + 1)) {
                    continue;
                }

                if (part_detected) {
                    rc = part_rc;
                    detected = part_detected;
                    file_type = part_file_type;

                    if (out_virus_name && out_virus_name_size > 0) {
                        snprintf(out_virus_name, out_virus_name_size - 1, "%s",
                                 part_virus_name[0] ? part_virus_name : "unknown");
                        out_virus_name[out_virus_name_size - 1] = 0;
                    }

                    if (out_scan_mode && out_scan_mode_size > 0) {
                        snprintf(out_scan_mode, out_scan_mode_size - 1, "%s",
                                 part_scan_mode[0] ? part_scan_mode : "xfd:linked");
                        out_scan_mode[out_scan_mode_size - 1] = 0;
                    }

                    if (out_result_code)
                        *out_result_code = rc;
                    if (out_detected)
                        *out_detected = detected;
                    if (out_file_type)
                        *out_file_type = file_type;
                    return 1;
                }
            }
        }

        if (io.target_len > 0 && xfd_decrunch_buffer(&io, &decr) && decr.valid &&
            decr.error_code == 0 && decr.target_len > 0) {
            rc = xvs_check_file(io.target_ptr_68k, decr.target_len);
            if (out_result_code)
                *out_result_code = rc;
            if (g_last_file_report.valid) {
                file_type = g_last_file_report.file_type;
                detected = xvs_file_type_is_virus(file_type);
                if (out_virus_name && out_virus_name_size > 0) {
                    const char* src = g_last_file_report.name[0]
                                          ? g_last_file_report.name
                                          : xvs_file_code_description(file_type);
                    snprintf(out_virus_name, out_virus_name_size - 1, "%s",
                             src ? src : "unknown");
                    out_virus_name[out_virus_name_size - 1] = 0;
                }
            } else {
                file_type = (uint8_t)rc;
                detected = xvs_file_type_is_virus(file_type);
                if (out_virus_name && out_virus_name_size > 0) {
                    const char* src = xvs_file_code_description(file_type);
                    snprintf(out_virus_name, out_virus_name_size - 1, "%s",
                             src ? src : "unknown");
                    out_virus_name[out_virus_name_size - 1] = 0;
                }
            }

            if (out_scan_mode && out_scan_mode_size > 0) {
                snprintf(out_scan_mode, out_scan_mode_size - 1, "xfd:%s",
                         decr.packer_name[0] ? decr.packer_name : "packed");
                out_scan_mode[out_scan_mode_size - 1] = 0;
            }
        }
    }

    if (out_detected)
        *out_detected = detected;
    if (out_file_type)
        *out_file_type = file_type;
    return 1;
}

static int xvs_scan_memory_buffer(uint32_t source_ptr_68k, uint32_t source_len,
                                  int xfd_available, int* out_result_code,
                                  int* out_detected, uint8_t* out_file_type,
                                  char*  out_virus_name,
                                  size_t out_virus_name_size,
                                  char*  out_scan_mode,
                                  size_t out_scan_mode_size) {
    return xvs_scan_memory_buffer_internal(
        source_ptr_68k, source_len, xfd_available, out_result_code, out_detected,
        out_file_type, out_virus_name, out_virus_name_size, out_scan_mode,
        out_scan_mode_size, 0);
}

typedef struct
{
    const char*    archive_path;
    run_summary_t* summary;
    int            recursion_depth;
    int            detected;
    double         debug_child_total_ms;
} xvs_archive_scan_ctx_t;

static int xvs_process_archive_entry(const xad_file_entry_info_t* entry,
                                     uint32_t                     extracted_ptr,
                                     uint32_t                     extracted_len,
                                     int                          used_fallback_extract,
                                     void*                        user_ctx) {
    xvs_archive_scan_ctx_t* ctx = (xvs_archive_scan_ctx_t*)user_ctx;
    char                    entry_path[1408];
    const char*             entry_name;
    int                     nested_rc;
    int                     xfd_available;
    int                     result_code = 0;
    int                     detected = 0;
    uint8_t                 file_type = 0;
    char                    virus_name[160];
    char                    scan_mode[96];
    double                  total_t0 = 0.0;
    double                  accounted_ms = 0.0;

    if (!ctx || !entry)
        return 0;

    entry_name = entry->name[0] ? entry->name : "<unknown>";
    snprintf(entry_path, sizeof(entry_path) - 1, "%s!%s",
             ctx->archive_path ? ctx->archive_path : "<archive>", entry_name);
    entry_path[sizeof(entry_path) - 1] = 0;

    if (g_debug_scan_enabled) {
        total_t0 = xvs_now_ms();
        flow_debug_scan_begin("xvs", entry_path, "archive-entry");
    }

    if (used_fallback_extract && g_verbose_enabled) {
        printf("- archive_entry_scan: %s => extract_mode=fallback\n", entry_path);
    }

    if (extracted_len == 0 ||
        XVS_FILE_SCAN_ADDR >= m68k_get_usable_memory_limit() ||
        extracted_len > (m68k_get_usable_memory_limit() - XVS_FILE_SCAN_ADDR)) {
        if (ctx->summary)
            ctx->summary->scan_errors_total++;
        if (g_verbose_enabled) {
            printf("- archive_entry_scan: %s => scan_input_range_error\n",
                   entry_path);
        }
        if (g_debug_scan_enabled) {
            flow_debug_scan_step("range-check", "invalid", xvs_now_ms() - total_t0);
            flow_debug_scan_done("xvs", entry_path, "archive-entry",
                                 xvs_now_ms() - total_t0);
            ctx->debug_child_total_ms += xvs_now_ms() - total_t0;
        }
        return 0;
    }

    if (g_debug_scan_enabled) {
        double nested_t0 = xvs_now_ms();
        nested_rc = xvs_scan_nested_payload(
            entry_path, entry, extracted_ptr, extracted_len, ctx->summary,
            xvs_next_xad_depth_for_entry(entry, ctx->recursion_depth));
        if (nested_rc >= 0) {
            accounted_ms += xvs_now_ms() - nested_t0;
        }
    } else {
        nested_rc = xvs_scan_nested_payload(
            entry_path, entry, extracted_ptr, extracted_len, ctx->summary,
            xvs_next_xad_depth_for_entry(entry, ctx->recursion_depth));
    }
    if (nested_rc >= 0) {
        if (nested_rc == 3)
            ctx->detected = 1;
        if (g_debug_scan_enabled) {
            double total_ms = xvs_now_ms() - total_t0;
            double residual_ms = xvs_debug_residual_ms(total_ms, accounted_ms);

            if (residual_ms > 0.0)
                flow_debug_scan_step("nested-dispatch", "xvs/xad", residual_ms);
            flow_debug_scan_done("xvs", entry_path, "archive-entry", total_ms);
            ctx->debug_child_total_ms += total_ms;
        }
        return 1;
    }

    xfd_available = g_xvs_enable_decrunch ? xfd_init_library() : 0;
    if (g_debug_scan_enabled) {
        double scan_t0 = xvs_now_ms();
        if (!xvs_scan_memory_buffer(extracted_ptr, extracted_len, xfd_available,
                                    &result_code, &detected, &file_type, virus_name,
                                    sizeof(virus_name), scan_mode,
                                    sizeof(scan_mode))) {
            if (ctx->summary)
                ctx->summary->scan_errors_total++;
            if (g_verbose_enabled) {
                printf("- archive_entry_scan: %s => scan_error\n", entry_path);
            }
            flow_debug_scan_step("buffer-scan", "scan-error", xvs_now_ms() - scan_t0);
            flow_debug_scan_done("xvs", entry_path, "archive-entry",
                                 xvs_now_ms() - total_t0);
            ctx->debug_child_total_ms += xvs_now_ms() - total_t0;
            return 0;
        }
        accounted_ms += xvs_now_ms() - scan_t0;
        flow_debug_scan_step("buffer-scan", scan_mode[0] ? scan_mode : "raw",
                             xvs_now_ms() - scan_t0);
    } else if (!xvs_scan_memory_buffer(extracted_ptr, extracted_len,
                                       xfd_available, &result_code, &detected,
                                       &file_type, virus_name, sizeof(virus_name),
                                       scan_mode, sizeof(scan_mode))) {
        if (ctx->summary)
            ctx->summary->scan_errors_total++;
        if (g_verbose_enabled) {
            printf("- archive_entry_scan: %s => scan_error\n", entry_path);
        }
        return 0;
    }

    if (g_verbose_enabled) {
        printf("- archive_entry_scan: %s => type=%s detected=%s mode=%s\n",
               entry_path, xvs_file_code_description(file_type),
               bool_text(detected), scan_mode[0] ? scan_mode : "raw");
    }

    if (detected && xvs_file_type_is_virus(file_type)) {
        const char* packer = xvs_scan_mode_packer_name(scan_mode);
        ctx->detected = 1;
        xvs_increment_file_virus_summary(ctx->summary, file_type);
        if (!g_verbose_enabled && !g_brief_enabled) {
            xvs_print_file_compact_detection_line(
                0, entry_path, packer, file_type,
                virus_name[0] ? virus_name : xvs_file_code_description(file_type),
                NULL, NULL);
        }
    }

    if (g_debug_scan_enabled) {
        double total_ms = xvs_now_ms() - total_t0;
        double residual_ms = xvs_debug_residual_ms(total_ms, accounted_ms);

        if (residual_ms > 0.0)
            flow_debug_scan_step("entry-overhead", "archive-entry", residual_ms);
        flow_debug_scan_done("xvs", entry_path, "archive-entry", total_ms);
        ctx->debug_child_total_ms += total_ms;
    }

    return 1;
}

typedef struct
{
    int                 xfd_available;
    const char*         container_path;
    int                 recursion_depth;
    xvs_adf_file_hit_t* hits;
    size_t              hits_capacity;
    size_t*             out_hit_count;
    run_summary_t*      summary;
    double              debug_child_total_ms;
} xvs_adf_archive_scan_ctx_t;

static int xvs_process_adf_archive_entry(const xad_file_entry_info_t* entry,
                                         uint32_t                     extracted_ptr,
                                         uint32_t                     extracted_len,
                                         int                          used_fallback_extract,
                                         void*                        user_ctx) {
    xvs_adf_archive_scan_ctx_t* ctx = (xvs_adf_archive_scan_ctx_t*)user_ctx;
    char                        entry_path[1408];
    const char*                 entry_name;
    int                         nested_rc;
    int                         result_code = 0;
    int                         detected = 0;
    uint8_t                     file_type = 0;
    char                        virus_name[160];
    char                        scan_mode[96];
    double                      total_t0 = 0.0;
    double                      accounted_ms = 0.0;

    if (!ctx || !entry)
        return 0;

    entry_name = entry->name[0] ? entry->name : "<unknown>";
    snprintf(entry_path, sizeof(entry_path) - 1, "%s!%s",
             ctx->container_path ? ctx->container_path : "<adf>", entry_name);
    entry_path[sizeof(entry_path) - 1] = 0;

    if (g_debug_scan_enabled) {
        total_t0 = xvs_now_ms();
        flow_debug_scan_begin("xvs", entry_path, "adf-entry");
    }

    if (used_fallback_extract && g_verbose_enabled) {
        printf("- adf_file_scan: %s => extract_mode=fallback\n", entry_name);
    }

    if (extracted_len == 0 ||
        XVS_FILE_SCAN_ADDR >= m68k_get_usable_memory_limit() ||
        extracted_len > (m68k_get_usable_memory_limit() - XVS_FILE_SCAN_ADDR)) {
        if (ctx->summary)
            ctx->summary->scan_errors_total++;
        if (g_verbose_enabled) {
            printf("- adf_file_scan: %s => scan_input_range_error\n", entry_name);
        }
        if (g_debug_scan_enabled) {
            flow_debug_scan_step("range-check", "invalid", xvs_now_ms() - total_t0);
            flow_debug_scan_done("xvs", entry_path, "adf-entry",
                                 xvs_now_ms() - total_t0);
            ctx->debug_child_total_ms += xvs_now_ms() - total_t0;
        }
        return 0;
    }

    if (g_debug_scan_enabled) {
        double nested_t0 = xvs_now_ms();
        nested_rc = xvs_scan_nested_payload(
            entry_path, entry, extracted_ptr, extracted_len, ctx->summary,
            xvs_next_xad_depth_for_entry(entry, ctx->recursion_depth));
        if (nested_rc >= 0)
            accounted_ms += xvs_now_ms() - nested_t0;
    } else {
        nested_rc = xvs_scan_nested_payload(
            entry_path, entry, extracted_ptr, extracted_len, ctx->summary,
            xvs_next_xad_depth_for_entry(entry, ctx->recursion_depth));
    }
    if (nested_rc >= 0) {
        if (g_debug_scan_enabled) {
            double total_ms = xvs_now_ms() - total_t0;
            double residual_ms = xvs_debug_residual_ms(total_ms, accounted_ms);

            if (residual_ms > 0.0)
                flow_debug_scan_step("nested-dispatch", "xvs/xad", residual_ms);
            flow_debug_scan_done("xvs", entry_path, "adf-entry", total_ms);
            ctx->debug_child_total_ms += total_ms;
        }
        return 1;
    }

    if (g_debug_scan_enabled) {
        double scan_t0 = xvs_now_ms();
        if (!xvs_scan_memory_buffer(extracted_ptr, extracted_len,
                                    ctx->xfd_available, &result_code, &detected,
                                    &file_type, virus_name, sizeof(virus_name),
                                    scan_mode, sizeof(scan_mode))) {
            if (ctx->summary)
                ctx->summary->scan_errors_total++;
            if (g_verbose_enabled) {
                printf("- adf_file_scan: %s => scan_error\n", entry_name);
            }
            flow_debug_scan_step("buffer-scan", "scan-error", xvs_now_ms() - scan_t0);
            flow_debug_scan_done("xvs", entry_path, "adf-entry",
                                 xvs_now_ms() - total_t0);
            ctx->debug_child_total_ms += xvs_now_ms() - total_t0;
            return 0;
        }
        accounted_ms += xvs_now_ms() - scan_t0;
        flow_debug_scan_step("buffer-scan", scan_mode[0] ? scan_mode : "raw",
                             xvs_now_ms() - scan_t0);
    } else if (!xvs_scan_memory_buffer(
                   extracted_ptr, extracted_len, ctx->xfd_available, &result_code,
                   &detected, &file_type, virus_name, sizeof(virus_name),
                   scan_mode, sizeof(scan_mode))) {
        if (ctx->summary)
            ctx->summary->scan_errors_total++;
        if (g_verbose_enabled) {
            printf("- adf_file_scan: %s => scan_error\n", entry_name);
        }
        return 0;
    }

    if (g_verbose_enabled) {
        printf("- adf_file_scan: %s => type=%s detected=%s mode=%s\n", entry_name,
               xvs_file_code_description(file_type), bool_text(detected),
               scan_mode[0] ? scan_mode : "raw");
    }

    if (detected && xvs_file_type_is_virus(file_type)) {
        xvs_increment_file_virus_summary(ctx->summary, file_type);
        if (ctx->out_hit_count && *ctx->out_hit_count < ctx->hits_capacity &&
            ctx->hits) {
            xvs_adf_file_hit_t* hit = &ctx->hits[*ctx->out_hit_count];
            snprintf(hit->relative_path, sizeof(hit->relative_path) - 1, "%s",
                     entry->name[0] ? entry->name : "<unknown>");
            hit->relative_path[sizeof(hit->relative_path) - 1] = 0;
            snprintf(hit->virus_name, sizeof(hit->virus_name) - 1, "%s",
                     virus_name[0] ? virus_name
                                   : xvs_file_code_description(file_type));
            hit->virus_name[sizeof(hit->virus_name) - 1] = 0;
            hit->scan_mode[0] = 0;
            if (scan_mode[0]) {
                snprintf(hit->scan_mode, sizeof(hit->scan_mode) - 1, "%s", scan_mode);
                hit->scan_mode[sizeof(hit->scan_mode) - 1] = 0;
            }
            hit->file_type = file_type;
            (*ctx->out_hit_count)++;
        }
    }

    if (g_debug_scan_enabled) {
        double total_ms = xvs_now_ms() - total_t0;
        double residual_ms = xvs_debug_residual_ms(total_ms, accounted_ms);

        if (residual_ms > 0.0)
            flow_debug_scan_step("entry-overhead", "adf-entry", residual_ms);
        flow_debug_scan_done("xvs", entry_path, "adf-entry", total_ms);
        ctx->debug_child_total_ms += total_ms;
    }

    return 1;
}

static int xvs_scan_adf_files_via_xad(
    const char* adf_path, uint32_t adf_ptr_68k, size_t adf_size,
    xvs_adf_file_hit_t* hits, size_t hits_capacity, size_t* out_hit_count,
    run_summary_t* summary, unsigned* out_scanned_files,
    unsigned* out_scan_errors, xvs_adf_file_scan_timing_t* out_timing,
    int xad_depth) {
    flow_archive_scan_timing_t  scan_timing;
    xvs_adf_archive_scan_ctx_t  ctx;
    unsigned                    scanned_files = 0;
    unsigned                    extract_errors = 0;
    unsigned                    scan_errors = 0;
    int                         ok = 0;
    int                         xfd_available = 0;
    flow_archive_scan_options_t scan_options;

    if (out_hit_count)
        *out_hit_count = 0;
    if (out_scanned_files)
        *out_scanned_files = 0;
    if (out_scan_errors)
        *out_scan_errors = 0;
    if (out_timing) {
        memset(out_timing, 0, sizeof(*out_timing));
    }
    memset(&scan_timing, 0, sizeof(scan_timing));
    memset(&ctx, 0, sizeof(ctx));
    memset(&scan_options, 0, sizeof(scan_options));
    if (!adf_path || adf_ptr_68k == 0 || adf_size == 0 || !out_hit_count)
        return 0;
    if (!ptr_in_ram_range(adf_ptr_68k, (uint32_t)adf_size))
        return 0;
    if (xad_depth <= 0 || (uint32_t)xad_depth > g_xvs_xad_depth ||
        (uint32_t)xad_depth > XVS_XAD_DEPTH_HARD_LIMIT)
        return 0;

    xfd_available = g_xvs_enable_decrunch ? xfd_init_library() : 0;

    ctx.xfd_available = xfd_available;
    ctx.container_path = adf_path;
    ctx.recursion_depth = xad_depth;
    ctx.hits = hits;
    ctx.hits_capacity = hits_capacity;
    ctx.out_hit_count = out_hit_count;
    ctx.summary = summary;
    scan_options.allow_file_unarchive = g_xvs_enable_unarchive ? 1 : 0;
    scan_options.allow_disk_unarchive =
        (g_xvs_enable_undisk || is_adf_path(adf_path)) ? 1 : 0;

    ok = flow_scan_archive_entries_via_memory_ex(
        adf_ptr_68k, (uint32_t)adf_size, adf_path, 1, &scan_options,
        xvs_process_adf_archive_entry, &ctx, &scanned_files, &extract_errors,
        &scan_errors, &scan_timing);

    if (summary && extract_errors > 0u) {
        summary->scan_errors_total += extract_errors;
    }
    if (g_verbose_enabled && extract_errors > 0u) {
        printf("- adf_file_scan: extract_errors=%u\n", extract_errors);
    }

    if (out_scanned_files)
        *out_scanned_files = scanned_files;
    if (out_scan_errors)
        *out_scan_errors = extract_errors + scan_errors;

    if (out_timing) {
        out_timing->list_probe_ms = scan_timing.list_probe_ms;
        out_timing->list_fill_ms = scan_timing.list_fill_ms;
        out_timing->extract_total_ms = scan_timing.extract_total_ms;
        out_timing->scan_total_ms = scan_timing.scan_total_ms;
        out_timing->total_ms = scan_timing.total_ms;
        out_timing->child_total_ms = ctx.debug_child_total_ms;
    }

    return ok;
}

static int
scan_single_archive_buffer(const char* archive_path, uint32_t source_ptr_68k,
                           uint32_t source_len, run_summary_t* summary,
                           int recursion_depth, int emit_clean_compact) {
    flow_archive_scan_timing_t  archive_timing;
    flow_archive_scan_options_t archive_scan_options;
    xvs_archive_scan_ctx_t      archive_ctx;
    unsigned                    archive_scanned_files = 0u;
    unsigned                    archive_extract_errors = 0u;
    unsigned                    archive_scan_errors = 0u;
    int                         archive_scan_available;

    if (recursion_depth <= 0 || (uint32_t)recursion_depth > g_xvs_xad_depth ||
        (uint32_t)recursion_depth > XVS_XAD_DEPTH_HARD_LIMIT)
        return -1;
    if (!g_xvs_enable_unarchive && !g_xvs_enable_undisk)
        return -1;

    memset(&archive_timing, 0, sizeof(archive_timing));
    memset(&archive_scan_options, 0, sizeof(archive_scan_options));
    memset(&archive_ctx, 0, sizeof(archive_ctx));
    archive_ctx.archive_path = archive_path;
    archive_ctx.summary = summary;
    archive_ctx.recursion_depth = recursion_depth;
    archive_scan_options.allow_file_unarchive = g_xvs_enable_unarchive ? 1 : 0;
    archive_scan_options.allow_disk_unarchive = g_xvs_enable_undisk ? 1 : 0;

    archive_scan_available = flow_scan_archive_entries_via_memory_ex(
        source_ptr_68k, source_len, archive_path, 0, &archive_scan_options,
        xvs_process_archive_entry, &archive_ctx, &archive_scanned_files,
        &archive_extract_errors, &archive_scan_errors, &archive_timing);
    if (!archive_scan_available)
        return -1;

    if (g_debug_scan_enabled) {
        double accounted_ms = 0.0;
        double residual_ms;

        if (archive_timing.list_probe_ms > 0.0) {
            flow_debug_scan_step("archive-list-probe", "xad",
                                 archive_timing.list_probe_ms);
            accounted_ms += archive_timing.list_probe_ms;
        }
        if (archive_timing.list_fill_ms > 0.0) {
            flow_debug_scan_step("archive-list-fill", "xad",
                                 archive_timing.list_fill_ms);
            accounted_ms += archive_timing.list_fill_ms;
        }
        if (archive_timing.extract_total_ms > 0.0) {
            flow_debug_scan_step("archive-extract", "xad",
                                 archive_timing.extract_total_ms);
            accounted_ms += archive_timing.extract_total_ms;
        }
        accounted_ms += archive_ctx.debug_child_total_ms;
        residual_ms = xvs_debug_residual_ms(archive_timing.total_ms, accounted_ms);
        if (residual_ms > 0.0) {
            flow_debug_scan_step("archive-overhead", "xad", residual_ms);
        }
    }

    if (summary)
        summary->scan_errors_total += archive_extract_errors + archive_scan_errors;

    if (g_verbose_enabled) {
        printf("Archive scan\n");
        printf("- input: %s\n", archive_path ? archive_path : "<archive>");
        printf("- unarchive_enabled: %s\n", bool_text(g_xvs_enable_unarchive));
        printf("- undisk_enabled: %s\n", bool_text(g_xvs_enable_undisk));
        printf("- archive_entries_scanned: %u\n", archive_scanned_files);
        printf("- archive_extract_errors: %u\n", archive_extract_errors);
        printf("- archive_scan_errors: %u\n", archive_scan_errors);
        printf("- archive_detected: %s\n", bool_text(archive_ctx.detected));
        printf("- archive_scan_total_ms: %.2f\n", archive_timing.total_ms);
        printf("- archive_scan_list_probe_ms: %.2f\n",
               archive_timing.list_probe_ms);
        printf("- archive_scan_list_fill_ms: %.2f\n", archive_timing.list_fill_ms);
        printf("- archive_scan_extract_ms: %.2f\n",
               archive_timing.extract_total_ms);
        printf("- archive_scan_xvs_ms: %.2f\n", archive_timing.scan_total_ms);
    } else if (!g_brief_enabled && emit_clean_compact && !archive_ctx.detected &&
               archive_extract_errors == 0u && archive_scan_errors == 0u) {
        flow_print_compact_line(archive_path, FLOW_CLR_GREEN, "OK");
    }

    if (archive_ctx.detected)
        return 3;
    if (archive_extract_errors != 0u || archive_scan_errors != 0u)
        return 1;
    return 0;
}

static int scan_single_archive_file(const char*    archive_path,
                                    run_summary_t* summary) {
    flow_archive_scan_timing_t  archive_timing;
    flow_archive_scan_options_t archive_scan_options;
    xvs_archive_scan_ctx_t      archive_ctx;
    unsigned                    archive_scanned_files = 0u;
    unsigned                    archive_extract_errors = 0u;
    unsigned                    archive_scan_errors = 0u;
    int                         archive_scan_available;
    unsigned char*              host_buf = NULL;
    size_t                      host_size = 0u;
    uint32_t                    usable_limit = m68k_get_usable_memory_limit();
    int                         rc;
    double                      total_t0 = 0.0;
    double                      accounted_ms = 0.0;

    if (g_xvs_xad_depth == 0u)
        return -1;
    if (!g_xvs_enable_unarchive && !g_xvs_enable_undisk)
        return -1;

    if (g_debug_scan_enabled) {
        total_t0 = xvs_now_ms();
        flow_debug_scan_begin("xvs", archive_path, "archive-probe");
    }

    memset(&archive_timing, 0, sizeof(archive_timing));
    memset(&archive_scan_options, 0, sizeof(archive_scan_options));
    memset(&archive_ctx, 0, sizeof(archive_ctx));
    archive_ctx.archive_path = archive_path;
    archive_ctx.summary = summary;
    archive_ctx.recursion_depth = 1;
    archive_scan_options.allow_file_unarchive = g_xvs_enable_unarchive ? 1 : 0;
    archive_scan_options.allow_disk_unarchive = g_xvs_enable_undisk ? 1 : 0;

    archive_scan_available = flow_scan_host_file_entries_via_xad_ex(
        archive_path, &archive_scan_options, xvs_process_archive_entry,
        &archive_ctx, &archive_scanned_files, &archive_extract_errors,
        &archive_scan_errors, &archive_timing);
    if (archive_scan_available) {
        if (g_debug_scan_enabled) {
            double residual_ms;

            if (archive_timing.list_probe_ms > 0.0) {
                flow_debug_scan_step("archive-list-probe", "xad-host",
                                     archive_timing.list_probe_ms);
                accounted_ms += archive_timing.list_probe_ms;
            }
            if (archive_timing.list_fill_ms > 0.0) {
                flow_debug_scan_step("archive-list-fill", "xad-host",
                                     archive_timing.list_fill_ms);
                accounted_ms += archive_timing.list_fill_ms;
            }
            if (archive_timing.extract_total_ms > 0.0) {
                flow_debug_scan_step("archive-extract", "xad-host",
                                     archive_timing.extract_total_ms);
                accounted_ms += archive_timing.extract_total_ms;
            }
            accounted_ms += archive_ctx.debug_child_total_ms;
            residual_ms =
                xvs_debug_residual_ms(archive_timing.total_ms, accounted_ms);
            if (residual_ms > 0.0)
                flow_debug_scan_step("archive-overhead", "xad-host", residual_ms);
            flow_debug_scan_done("xvs", archive_path, "archive-probe",
                                 xvs_now_ms() - total_t0);
        }

        if (summary)
            summary->scan_errors_total +=
                archive_extract_errors + archive_scan_errors;

        if (g_verbose_enabled) {
            printf("Archive scan\n");
            printf("- input: %s\n", archive_path ? archive_path : "<archive>");
            printf("- unarchive_enabled: %s\n", bool_text(g_xvs_enable_unarchive));
            printf("- undisk_enabled: %s\n", bool_text(g_xvs_enable_undisk));
            printf("- archive_entries_scanned: %u\n", archive_scanned_files);
            printf("- archive_extract_errors: %u\n", archive_extract_errors);
            printf("- archive_scan_errors: %u\n", archive_scan_errors);
            printf("- archive_detected: %s\n", bool_text(archive_ctx.detected));
            printf("- archive_scan_total_ms: %.2f\n", archive_timing.total_ms);
            printf("- archive_scan_list_probe_ms: %.2f\n",
                   archive_timing.list_probe_ms);
            printf("- archive_scan_list_fill_ms: %.2f\n",
                   archive_timing.list_fill_ms);
            printf("- archive_scan_extract_ms: %.2f\n",
                   archive_timing.extract_total_ms);
            printf("- archive_scan_xvs_ms: %.2f\n", archive_timing.scan_total_ms);
        } else if (!g_brief_enabled && !archive_ctx.detected &&
                   archive_extract_errors == 0u && archive_scan_errors == 0u) {
            flow_print_compact_line(archive_path, FLOW_CLR_GREEN, "OK");
        }

        if (archive_ctx.detected)
            return 3;
        if (archive_extract_errors != 0u || archive_scan_errors != 0u)
            return 1;
        return 0;
    }

    {
        double read_t0 = xvs_now_ms();
        if (!flow_read_host_file(archive_path, &host_buf, &host_size)) {
            if (g_debug_scan_enabled) {
                flow_debug_scan_step("read-host", "read-error", xvs_now_ms() - read_t0);
                flow_debug_scan_done("xvs", archive_path, "archive-probe",
                                     xvs_now_ms() - total_t0);
            }
            return -1;
        }
        if (g_debug_scan_enabled) {
            double read_ms = xvs_now_ms() - read_t0;
            flow_debug_scan_step("read-host", "fallback-buffer", read_ms);
            accounted_ms += read_ms;
        }
    }
    if (XVS_FILE_SCAN_ADDR >= usable_limit ||
        host_size > (size_t)(usable_limit - XVS_FILE_SCAN_ADDR)) {
        free(host_buf);
        if (g_debug_scan_enabled) {
            flow_debug_scan_step("range-check", "invalid", xvs_now_ms() - total_t0);
            flow_debug_scan_done("xvs", archive_path, "archive-probe",
                                 xvs_now_ms() - total_t0);
        }
        return -1;
    }

    if (host_size > 0u) {
        memcpy(&g_ram[XVS_FILE_SCAN_ADDR], host_buf, host_size);
    }
    free(host_buf);

    {
        double fallback_t0 = xvs_now_ms();
        rc = scan_single_archive_buffer(archive_path, XVS_FILE_SCAN_ADDR,
                                        (uint32_t)host_size, summary, 1, 1);
        if (g_debug_scan_enabled)
            accounted_ms += xvs_now_ms() - fallback_t0;
    }
    if (g_debug_scan_enabled) {
        double total_ms = xvs_now_ms() - total_t0;
        double residual_ms = xvs_debug_residual_ms(total_ms, accounted_ms);

        if (residual_ms > 0.0)
            flow_debug_scan_step("archive-overhead", "fallback", residual_ms);
        flow_debug_scan_done("xvs", archive_path, "archive-probe", total_ms);
    }
    return rc;
}

static void make_fixed_path(const char* src, char* dst, size_t dst_size) {
    if (!flow_resolve_default_output_path_from_input(src, "-fixed", 1, dst,
                                                     dst_size) &&
        dst_size) {
        dst[0] = 0;
    }
}

static int write_bytes_to_file(const char* path, const unsigned char* data,
                               size_t len) {
    FILE* f = fopen(path, "wb");
    if (!f)
        return 0;
    if (len && fwrite(data, 1, len, f) != len) {
        fclose(f);
        return 0;
    }
    fclose(f);
    return 1;
}

static int is_adf_path(const char* path) {
    const char* dot = strrchr(path, '.');
    if (!dot)
        return 0;
    return _stricmp(dot, ".adf") == 0;
}
static const char* virus_list_type_label(uint32_t list_type) {
    switch (list_type) {
        case XVSLIST_BOOTVIRUSES:
            return "boot";
        case XVSLIST_DATAVIRUSES:
            return "data";
        case XVSLIST_FILEVIRUSES:
            return "file";
        case XVSLIST_LINKVIRUSES:
            return "link";
        default:
            return "unknown";
    }
}

typedef struct
{
    char     name[160];
    uint32_t list_type;
} xvs_virus_row_t;

static void print_virus_list_table_header(void) {
    flow_table_print_border_pipe();
    printf(" %-34s ", "Name");
    flow_table_print_border_pipe();
    printf(" %-12s ", "Virus type");
    flow_table_print_border_pipe();
    putchar('\n');
    flow_table_print_border_rule(
        "|------------------------------------|--------------|");
}

static void print_virus_list_table_row(const char* name, const char* type) {
    const char* type_text = type && type[0] ? type : "unknown";
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left_colored(name && name[0] ? name : "<empty>", 34,
                                       flow_table_name_color());
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left_colored(type_text, 12,
                                       flow_table_semantic_color(type_text));
    putchar(' ');
    flow_table_print_border_pipe();
    putchar('\n');
}

static int compare_xvs_virus_rows_by_name(const void* lhs, const void* rhs) {
    const xvs_virus_row_t* a = (const xvs_virus_row_t*)lhs;
    const xvs_virus_row_t* b = (const xvs_virus_row_t*)rhs;
    int                    cmp = _stricmp(a->name, b->name);
    if (cmp != 0)
        return cmp;
    return _stricmp(virus_list_type_label(a->list_type),
                    virus_list_type_label(b->list_type));
}

static int collect_single_virus_list(uint32_t list_type, xvs_virus_row_t* rows,
                                     size_t rows_capacity, size_t* inout_count,
                                     unsigned* out_found_count,
                                     unsigned* out_declared_count) {
    enum
    {
        XVSLIST_OFF_TYPE = 12,
        XVSLIST_OFF_DECLARED_COUNT_V1 = 14,
        XVSLIST_OFF_DECLARED_COUNT_ALT0 = 12,
        XVSLIST_OFF_DECLARED_COUNT_ALT1 = 16,
        XVSLIST_MIN_SIZE = 18,
        XVSNODE_OFF_NEXT = 0,
        XVSNODE_OFF_NAME_PTR = 10,
        XVSNODE_OFF_NAME_PTR_ALT = 12,
        XVSNODE_MIN_SIZE = 14
    };
    uint32_t list_ptr = xvs_create_virus_list(list_type);
    uint32_t list_addr;
    unsigned found_count = 0;
    unsigned declared_count = 0;
    size_t   row_count = inout_count ? *inout_count : 0;
    int      error = 0;

    if (!list_ptr) {
        printf("- warning: xvsCreateVirusList failed for type=%s\n",
               virus_list_type_label(list_type));
        if (out_found_count)
            *out_found_count = 0;
        if (out_declared_count)
            *out_declared_count = 0;
        return 1;
    }

    list_addr = list_ptr;
    if (!(list_addr + XVSLIST_OFF_TYPE < RAM_SIZE &&
          g_ram[list_addr + XVSLIST_OFF_TYPE] == (uint8_t)list_type)) {
        uint32_t alt_addr = list_ptr << 2;
        if (alt_addr + XVSLIST_OFF_TYPE < RAM_SIZE &&
            g_ram[alt_addr + XVSLIST_OFF_TYPE] == (uint8_t)list_type) {
            list_addr = alt_addr;
        }
    }

    if (list_addr + XVSLIST_MIN_SIZE - 1u >= RAM_SIZE) {
        printf("- warning: invalid list pointer 0x%08X for type=%s\n", list_ptr,
               virus_list_type_label(list_type));
        xvs_free_virus_list(list_ptr);
        if (out_found_count)
            *out_found_count = 0;
        if (out_declared_count)
            *out_declared_count = 0;
        return 1;
    }

    {
        uint32_t node = m68k_mem_rd32be_at(list_addr + 0);
        uint32_t tail_sentinel = list_addr + 4;
        unsigned guard = 0;
        declared_count =
            m68k_mem_rd16be_at(list_addr + XVSLIST_OFF_DECLARED_COUNT_V1);
        if (declared_count == 0) {
            unsigned alt =
                m68k_mem_rd16be_at(list_addr + XVSLIST_OFF_DECLARED_COUNT_ALT0);
            if (alt)
                declared_count = alt;
        }
        if (declared_count == 0) {
            unsigned alt =
                m68k_mem_rd16be_at(list_addr + XVSLIST_OFF_DECLARED_COUNT_ALT1);
            if (alt)
                declared_count = alt;
        }

        while (node && node != tail_sentinel) {
            uint32_t next;
            uint32_t name_ptr;
            char     name[160];

            if (node + XVSNODE_MIN_SIZE - 1u >= RAM_SIZE) {
                printf("- warning: node pointer out of range: 0x%08X (type=%s)\n", node,
                       virus_list_type_label(list_type));
                error = 1;
                break;
            }

            next = m68k_mem_rd32be_at(node + XVSNODE_OFF_NEXT);
            name_ptr = m68k_mem_rd32be_at(node + XVSNODE_OFF_NAME_PTR);
            read_68k_cstr_safe(name_ptr, name, sizeof(name));
            if (!name[0]) {
                uint32_t alt_name_ptr =
                    m68k_mem_rd32be_at(node + XVSNODE_OFF_NAME_PTR_ALT);
                read_68k_cstr_safe(alt_name_ptr, name, sizeof(name));
            }

            found_count++;
            if (rows && row_count < rows_capacity) {
                xvs_virus_row_t* row = &rows[row_count++];
                memset(row, 0, sizeof(*row));
                snprintf(row->name, sizeof(row->name) - 1, "%s",
                         name[0] ? name : "<empty>");
                row->name[sizeof(row->name) - 1] = 0;
                row->list_type = list_type;
            }

            if (next == node) {
                printf("- warning: self-referential node at 0x%08X (type=%s)\n", node,
                       virus_list_type_label(list_type));
                error = 1;
                break;
            }

            node = next;
            guard++;
            if (declared_count && found_count >= declared_count) {
                break;
            }
            if (guard > FLOW_ITERATION_GUARD_LIMIT) {
                printf("- warning: list iteration guard exceeded (type=%s)\n",
                       virus_list_type_label(list_type));
                error = 1;
                break;
            }
        }

        if (found_count == 0 && declared_count) {
            uint32_t rev_node = m68k_mem_rd32be_at(list_addr + 8);
            uint32_t head_sentinel = list_addr;
            unsigned rev_guard = 0;

            while (rev_node && rev_node != head_sentinel) {
                uint32_t prev;
                uint32_t name_ptr = m68k_mem_rd32be_at(rev_node + 10);
                char     name[160];

                if (rev_node + 13 >= RAM_SIZE) {
                    printf(
                        "- warning: reverse node pointer out of range: 0x%08X "
                        "(type=%s)\n",
                        rev_node, virus_list_type_label(list_type));
                    error = 1;
                    break;
                }

                read_68k_cstr_safe(name_ptr, name, sizeof(name));
                if (!name[0]) {
                    uint32_t alt_name_ptr = m68k_mem_rd32be_at(rev_node + 12);
                    read_68k_cstr_safe(alt_name_ptr, name, sizeof(name));
                }
                found_count++;
                if (rows && row_count < rows_capacity) {
                    xvs_virus_row_t* row = &rows[row_count++];
                    memset(row, 0, sizeof(*row));
                    snprintf(row->name, sizeof(row->name) - 1, "%s",
                             name[0] ? name : "<empty>");
                    row->name[sizeof(row->name) - 1] = 0;
                    row->list_type = list_type;
                }

                prev = m68k_mem_rd32be_at(rev_node + 4);
                if (prev == rev_node) {
                    printf(
                        "- warning: self-referential reverse node at 0x%08X (type=%s)\n",
                        rev_node, virus_list_type_label(list_type));
                    error = 1;
                    break;
                }
                rev_node = prev;
                rev_guard++;
                if (declared_count && found_count >= declared_count) {
                    break;
                }
                if (rev_guard > FLOW_ITERATION_GUARD_LIMIT) {
                    printf("- warning: reverse list iteration guard exceeded (type=%s)\n",
                           virus_list_type_label(list_type));
                    error = 1;
                    break;
                }
            }
        }
    }

    xvs_free_virus_list(list_ptr);

    if (inout_count)
        *inout_count = row_count;
    if (out_found_count)
        *out_found_count = found_count;
    if (out_declared_count)
        *out_declared_count = declared_count;
    return error;
}

int xvs_get_available_virus_breakdown(unsigned* out_total, unsigned* out_boot,
                                      unsigned* out_data, unsigned* out_file,
                                      unsigned* out_link) {
    unsigned boot_count = 0;
    unsigned data_count = 0;
    unsigned file_count = 0;
    unsigned link_count = 0;
    unsigned declared = 0;
    int      had_error = 0;

    if (!out_total || !out_boot || !out_data || !out_file || !out_link)
        return 0;

    if (collect_single_virus_list(XVSLIST_BOOTVIRUSES, NULL, 0, NULL, &boot_count,
                                  &declared)) {
        had_error = 1;
    }
    if (collect_single_virus_list(XVSLIST_DATAVIRUSES, NULL, 0, NULL, &data_count,
                                  &declared)) {
        had_error = 1;
    }
    if (collect_single_virus_list(XVSLIST_FILEVIRUSES, NULL, 0, NULL, &file_count,
                                  &declared)) {
        had_error = 1;
    }
    if (collect_single_virus_list(XVSLIST_LINKVIRUSES, NULL, 0, NULL, &link_count,
                                  &declared)) {
        had_error = 1;
    }

    *out_boot = boot_count;
    *out_data = data_count;
    *out_file = file_count;
    *out_link = link_count;
    *out_total = boot_count + data_count + file_count + link_count;
    return had_error ? 0 : 1;
}

int xvs_get_available_virus_count(size_t* out_count) {
    unsigned total = 0;
    unsigned boot = 0;
    unsigned data = 0;
    unsigned file = 0;
    unsigned link = 0;

    if (!out_count)
        return 0;
    *out_count = 0;

    if (!xvs_get_available_virus_breakdown(&total, &boot, &data, &file, &link)) {
        return 0;
    }
    *out_count = (size_t)total;
    return 1;
}

static int print_virus_lists(void) {
    enum
    {
        MAX_VIRUS_ROWS = 4096
    };
    xvs_virus_row_t    rows[MAX_VIRUS_ROWS];
    size_t             row_count = 0;
    uint16_t           ver = 0;
    uint16_t           rev = 0;
    unsigned           boot_count = 0;
    unsigned           data_count = 0;
    unsigned           file_count = 0;
    unsigned           link_count = 0;
    unsigned           total_items = 0;
    int                error = 0;
    size_t             i;
    flow_metric_item_t metrics[4];

    (void)xvs_get_library_version(&ver, &rev);
    memset(rows, 0, sizeof(rows));

    error |= collect_single_virus_list(XVSLIST_BOOTVIRUSES, rows, MAX_VIRUS_ROWS,
                                       &row_count, &boot_count, NULL);
    error |= collect_single_virus_list(XVSLIST_DATAVIRUSES, rows, MAX_VIRUS_ROWS,
                                       &row_count, &data_count, NULL);
    error |= collect_single_virus_list(XVSLIST_FILEVIRUSES, rows, MAX_VIRUS_ROWS,
                                       &row_count, &file_count, NULL);
    error |= collect_single_virus_list(XVSLIST_LINKVIRUSES, rows, MAX_VIRUS_ROWS,
                                       &row_count, &link_count, NULL);

    total_items = boot_count + data_count + file_count + link_count;

    metrics[0].label = "boot";
    metrics[0].value = boot_count;
    metrics[1].label = "data";
    metrics[1].value = data_count;
    metrics[2].label = "file";
    metrics[2].value = file_count;
    metrics[3].label = "link";
    metrics[3].value = link_count;

    fputs("  ", stdout);
    flow_print_library_identity_line(stdout, "xvs", g_xvs_base, ver, rev);
    flow_print_library_metric_line(stdout, 4, "Viruses", total_items, metrics,
                                   sizeof(metrics) / sizeof(metrics[0]));

    if (row_count == 0) {
        printf("- <none>\n");
        return error ? 1 : 0;
    }

    qsort(rows, row_count, sizeof(rows[0]), compare_xvs_virus_rows_by_name);
    print_virus_list_table_header();
    for (i = 0; i < row_count; i++) {
        print_virus_list_table_row(rows[i].name,
                                   virus_list_type_label(rows[i].list_type));
    }

    if (total_items > row_count) {
        printf("- ... truncated, shown %u of %u entries\n", (unsigned)row_count,
               total_items);
    }

    return error ? 1 : 0;
}

static void print_usage(void) {
    flow_print_usage_banner(stderr);
    fprintf(stderr, "usage: ami-lib-gate xvs\n\n");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr,
            "XVS flow: detect and repair known virus signatures in files "
            "and disk images.\n\n");

    fprintf(stderr, "- List known viruses :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xvs list\n\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);

    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Scan input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xvs scan ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path> [--tag]\n\n");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Repair input file(s) :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  ");
    fputs(flow_color_code(FLOW_CLR_GREEN), stderr);
    fprintf(stderr, "ami-lib-gate xvs repair ");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_BLUE), stderr);
    fprintf(stderr, "<input_file|wildcard|path>\n\n");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Selective nested scanning controls :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  --tag          rename detected files with their virus tag\n");
    fprintf(stderr,
            "  --no-decrunch  do not decrunch crunched files (Imploder, "
            "StoneCracker, ...)\n");
    fprintf(stderr, "  --no-unlink    disable unlink for linked files\n");
    fprintf(stderr,
            "  --no-unarchive do not unarchive file archives (lha, zip, ...)\n");
    fprintf(stderr,
            "  --no-undisk    do not unarchive disk archives (dms, zom, ...)\n");
    fprintf(stderr,
            "  --depth N      limit XAD archive/image descent depth "
            "(default: %u; 0=host files only, 1=top-level contents, "
            "2+=deeper nesting)\n",
            XVS_XAD_DEPTH_DEFAULT);
    fprintf(stderr,
            "  --deep         try archive/disk recursion for all files, even "
            "without known archive extensions\n\n");
    fprintf(stderr, "  --recursive    scan wildcard and directory matches recursively\n");
    fprintf(stderr, "  --summary      print a scan summary\n");
    fprintf(stderr, "  --brief        print compact per-file results\n");
    fprintf(stderr, "  --progress [sec] show periodic wildcard batch progress\n\n");
#ifdef _WIN32
    fprintf(stderr,
            "  --jobs N       spawn up to N child ami_lib_gate worker "
            "processes for wildcard/path batches\n\n");
#endif

    flow_print_common_usage_options(stderr);
    flow_print_missing_libraries(stderr, "xvs");
    fputs(flow_color_code(FLOW_CLR_BRIGHT_WHITE), stderr);
    fprintf(stderr, "- Exit codes :\n");
    fputs(flow_color_code(FLOW_CLR_RESET), stderr);
    fprintf(stderr, "  0: success, no virus detected\n");
    fprintf(stderr, "  1: runtime error or scan failure\n");
    fprintf(stderr, "  2: invalid arguments or usage error\n");
    fprintf(stderr, "  3: virus detected\n");
}

typedef struct
{
    run_summary_t*         summary;
    int*                   any_detected;
    int*                   any_error;
    flow_batch_progress_t* progress;
} xvs_wildcard_ctx_t;

typedef struct
{
    run_summary_t* summary;
    int            any_detected;
    int            any_error;
} xvs_manifest_scan_ctx_t;

static int scan_single_path(const char* input_path, run_summary_t* summary);
static int init_xvs_runtime(void);

#ifdef _WIN32
static void xvs_scan_manifest_path_cb(const char* path, void* user_ctx) {
    xvs_manifest_scan_ctx_t* ctx = (xvs_manifest_scan_ctx_t*)user_ctx;
    int                      rc;

    if (!ctx || !path)
        return;

    if (g_verbose_enabled) {
        printf("=== file: %s ===\n", path);
    }
    if (!init_xvs_runtime()) {
        ctx->any_error = 1;
        return;
    }
    rc = scan_single_path(path, ctx->summary);
    if (rc == 3)
        ctx->any_detected = 1;
    if (rc == 1)
        ctx->any_error = 1;
}

static int xvs_scan_manifest_range(const char* manifest_path,
                                   uint32_t worker_start, uint32_t worker_count,
                                   run_summary_t* summary,
                                   int* out_any_detected, int* out_any_error,
                                   int* out_matched) {
    xvs_manifest_scan_ctx_t ctx;
    int                     matched = 0;

    memset(&ctx, 0, sizeof(ctx));
    ctx.summary = summary;

    if (out_any_detected)
        *out_any_detected = 0;
    if (out_any_error)
        *out_any_error = 0;
    if (out_matched)
        *out_matched = 0;

    if (!flow_for_each_manifest_path(manifest_path, worker_start, worker_count,
                                     xvs_scan_manifest_path_cb, &ctx, &matched)) {
        return 0;
    }

    if (out_any_detected)
        *out_any_detected = ctx.any_detected;
    if (out_any_error)
        *out_any_error = ctx.any_error;
    if (out_matched)
        *out_matched = matched;
    return 1;
}

static int xvs_run_parallel_batch(int argc, char** argv, int input_arg_index,
                                  const char* effective_input, int recursive,
                                  unsigned jobs, int progress_enabled,
                                  double progress_interval_seconds,
                                  int color_enabled, int* out_matched,
                                  int* out_any_detected, int* out_any_error) {
    flow_path_list_t       path_list;
    flow_worker_process_t* workers = NULL;
    flow_batch_progress_t  progress;
    char                   manifest_path[MAX_PATH * 2];
    char                   exe_path[MAX_PATH * 2];
    unsigned               logical_cpu_count;
    unsigned               worker_count = 0u;
    unsigned               started_workers = 0u;
    unsigned               max_parallel = jobs;
    int                    matched = 0;
    int                    any_detected = 0;
    int                    any_error = 0;
    unsigned               i;

    if (out_matched)
        *out_matched = 0;
    if (out_any_detected)
        *out_any_detected = 0;
    if (out_any_error)
        *out_any_error = 0;

    if (!effective_input || !effective_input[0] || !argv || argc <= 0)
        return 0;

    memset(&path_list, 0, sizeof(path_list));
    memset(&progress, 0, sizeof(progress));
    manifest_path[0] = 0;

    if (flow_expand_wildcard_matches_ex(effective_input,
                                        flow_collect_input_path_cb, &path_list,
                                        &matched, recursive) != 0 ||
        matched == 0) {
        flow_path_list_free(&path_list);
        return 0;
    }

    if (!flow_get_current_executable_path(exe_path, sizeof(exe_path))) {
        flow_path_list_free(&path_list);
        return 0;
    }

    logical_cpu_count = flow_get_logical_processor_count();
    if (max_parallel == 0u)
        max_parallel = flow_choose_auto_jobs(path_list.count);
    if (max_parallel > MAXIMUM_WAIT_OBJECTS)
        max_parallel = MAXIMUM_WAIT_OBJECTS;
    if ((size_t)max_parallel > path_list.count)
        max_parallel = (unsigned)path_list.count;
    worker_count = max_parallel;

    fprintf(stderr, "xvs: Logical processors available: %u\n", logical_cpu_count);
    fprintf(stderr, "xvs: Running with %u parallel jobs\n", worker_count);

    if (!flow_write_path_manifest(&path_list, manifest_path,
                                  sizeof(manifest_path))) {
        flow_path_list_free(&path_list);
        return 0;
    }

    workers = (flow_worker_process_t*)calloc(worker_count, sizeof(*workers));
    if (!workers) {
        DeleteFileA(manifest_path);
        flow_path_list_free(&path_list);
        return 0;
    }

    if (progress_enabled) {
        flow_batch_progress_begin(&progress, "xvs", "files", "detected",
                                  (unsigned)path_list.count,
                                  progress_interval_seconds, 0u);
    }

    for (i = 0u; i < worker_count; i++) {
        uint32_t start_index;
        uint32_t end_index;
        uint32_t range_count;
        char     command_line[16384];

        start_index =
            (uint32_t)((((unsigned long long)path_list.count) * i) / worker_count);
        end_index = (uint32_t)((((unsigned long long)path_list.count) * (i + 1u)) /
                               worker_count);
        range_count = end_index - start_index;
        if (range_count == 0u)
            continue;

        if (!flow_build_worker_command_line(
                command_line, sizeof(command_line), exe_path, argc, argv,
                input_arg_index, "--jobs", "--worker-manifest", "--worker-start",
                "--worker-count", manifest_path, start_index, range_count,
                color_enabled)) {
            fprintf(stderr,
                    "[MAIN] failed to build worker command line for range %lu..%lu\n",
                    (unsigned long)start_index,
                    (unsigned long)(start_index + range_count));
            any_error = 1;
            continue;
        }

        if (!flow_start_worker_process(&workers[started_workers], manifest_path,
                                       command_line)) {
            fprintf(stderr, "[MAIN] failed to start worker for range %lu..%lu\n",
                    (unsigned long)start_index,
                    (unsigned long)(start_index + range_count));
            any_error = 1;
            continue;
        }
        started_workers++;
    }

    while (started_workers > 0u) {
        HANDLE   wait_handles[MAXIMUM_WAIT_OBJECTS];
        DWORD    wait_rc;
        unsigned finished_index;
        DWORD    exit_code = 1u;

        for (i = 0u; i < started_workers; i++) {
            wait_handles[i] = workers[i].process_handle;
        }

        wait_rc =
            WaitForMultipleObjects(started_workers, wait_handles, FALSE, INFINITE);
        if (wait_rc < WAIT_OBJECT_0 ||
            wait_rc >= (WAIT_OBJECT_0 + started_workers)) {
            fprintf(stderr, "[MAIN] worker wait failed\n");
            any_error = 1;
            break;
        }

        finished_index = (unsigned)(wait_rc - WAIT_OBJECT_0);
        if (!GetExitCodeProcess(workers[finished_index].process_handle,
                                &exit_code)) {
            exit_code = 1u;
        }

        flow_replay_worker_output(workers[finished_index].output_path);
        if (exit_code == 3u) {
            any_detected = 1;
        } else if (exit_code != 0u) {
            any_error = 1;
        }

        flow_cleanup_worker_process(&workers[finished_index]);
        if (finished_index + 1u < started_workers) {
            memmove(&workers[finished_index], &workers[finished_index + 1u],
                    (size_t)(started_workers - (finished_index + 1u)) *
                        sizeof(workers[0]));
        }
        started_workers--;

        if (progress_enabled) {
            flow_batch_progress_advance(&progress, 0u);
        }
    }

    if (progress_enabled) {
        flow_batch_progress_finish(&progress, 0u);
    }

    while (started_workers > 0u) {
        started_workers--;
        flow_cleanup_worker_process(&workers[started_workers]);
    }
    free(workers);
    if (manifest_path[0])
        DeleteFileA(manifest_path);
    flow_path_list_free(&path_list);

    if (out_matched)
        *out_matched = matched;
    if (out_any_detected)
        *out_any_detected = any_detected;
    if (out_any_error)
        *out_any_error = any_error;
    return 1;
}

#endif

static unsigned xvs_summary_detected_total(const run_summary_t* summary) {
    if (!summary)
        return 0u;
    return summary->boot_virus_total + summary->data_virus_total +
           summary->file_virus_total + summary->link_virus_total;
}

static int init_xvs_runtime(void) {
    g_xvs_base = 0;
    g_xfdmaster_base = 0;
    g_xadmaster_base = 0;
    g_xpkmaster_base = 0;
    m68k_embed_init();
    print_trace("[MAIN] M68K environment initialized\n");

    print_trace("[MAIN] Loading xvs library: amiga/libs/xvs.library\n");
    g_xvs_base = load_hunk_library_into_68k("amiga/libs/xvs.library");
    if (!g_xvs_base) {
        fprintf(stderr, "[MAIN] xvs load failed (status=%s)\n",
                hunk_get_last_load_status_text());
        return 0;
    }
    print_trace("[MAIN] xvs library loaded, base=0x%08X\n", g_xvs_base);

    if (!xvs_init_library()) {
        fprintf(stderr,
                "[MAIN][ERR] xvs init failed (strict mode), aborting scan\n");
        return 0;
    }

    return 1;
}

static void print_xvs_compact_result(const char* input_path, int highlighted,
                                     const char* text) {
    flow_print_compact_line(input_path,
                            highlighted ? FLOW_CLR_GREEN : FLOW_CLR_GRAY,
                            text ? text : "unknown");
}

static int scan_single_path_wildcard_cb(const char* full_path, void* user_ctx) {
    xvs_wildcard_ctx_t* ctx = (xvs_wildcard_ctx_t*)user_ctx;
    int                 rc;
    if (!ctx || !ctx->summary || !ctx->any_detected || !ctx->any_error) {
        return 1;
    }

    if (g_verbose_enabled) {
        printf("=== file: %s ===\n", full_path);
    }
    if (!init_xvs_runtime()) {
        *ctx->any_error = 1;
        return 0;
    }
    rc = scan_single_path(full_path, ctx->summary);
    if (rc == 3)
        *ctx->any_detected = 1;
    if (rc == 1)
        *ctx->any_error = 1;
    if (ctx->progress) {
        flow_batch_progress_advance(ctx->progress,
                                    xvs_summary_detected_total(ctx->summary));
    }
    return 0;
}

static int scan_adf_buffer_core(const char* adf_path, unsigned char* adf_buf,
                                size_t adf_size, run_summary_t* summary,
                                int allow_fixed_output, int emit_clean_compact,
                                int allow_apply_tags, double read_file_ms,
                                int xad_depth) {
    int                        rc;
    int                        detected_before;
    int                        detected;
    unsigned long              destroyed_count = 0;
    unsigned long              infected_count = 0;
    unsigned long              repaired_count = 0;
    unsigned long              sector_count = 0;
    int                        changed = 0;
    int                        repair_write_failed = 0;
    int                        fixed_output_written = 0;
    int                        input_guard_added = 0;
    xvs_adf_file_hit_t         file_hits[XVS_MAX_ADF_FILE_HITS];
    xvs_adf_sector_hit_t       sector_hits[XVS_MAX_ADF_SECTOR_HITS];
    const char*                tag_names[1 + XVS_MAX_ADF_SECTOR_HITS + XVS_MAX_ADF_FILE_HITS];
    size_t                     tag_count = 0;
    size_t                     sector_hit_count = 0;
    int                        sector_hit_overflow = 0;
    size_t                     file_hit_count = 0;
    int                        file_scan_available = 0;
    unsigned                   file_scanned_total = 0;
    unsigned                   file_scan_errors = 0;
    xvs_adf_file_scan_timing_t file_scan_timing;
    xvs_adf_scan_timing_t      adf_timing;
    double                     total_t0;
    double                     stage_t0;
    char                       fixed_path[MAX_PATH * 2];
    char                       detected_boot_name[160];
    char                       installed_boot_name[160];

    memset(&file_scan_timing, 0, sizeof(file_scan_timing));
    memset(&adf_timing, 0, sizeof(adf_timing));
    fixed_path[0] = 0;
    detected_boot_name[0] = 0;
    installed_boot_name[0] = 0;
    total_t0 = xvs_now_ms();
    adf_timing.read_file_ms = read_file_ms;

    if (adf_size < ADF_BOOTBLOCK_SIZE_BYTES) {
        if (!g_verbose_enabled && !g_brief_enabled)
            print_xvs_compact_result(adf_path, 0, "scan error");
        if (summary)
            summary->scan_errors_total++;
        return 1;
    }

    if (XVS_FILE_SCAN_ADDR >= m68k_get_usable_memory_limit() ||
        adf_size >
            (size_t)(m68k_get_usable_memory_limit() - XVS_FILE_SCAN_ADDR)) {
        if (!g_verbose_enabled && !g_brief_enabled)
            print_xvs_compact_result(adf_path, 0, "scan error");
        if (summary)
            summary->scan_errors_total++;
        return 1;
    }

    memmove(&g_ram[XVS_FILE_SCAN_ADDR], adf_buf, adf_size);
    if (!exec_heap_guard_add(XVS_FILE_SCAN_ADDR, (uint32_t)adf_size,
                             "xvs.scan.input")) {
        if (!g_verbose_enabled && !g_brief_enabled)
            print_xvs_compact_result(adf_path, 0, "scan error");
        if (summary)
            summary->scan_errors_total++;
        return 1;
    }
    input_guard_added = 1;

    stage_t0 = xvs_now_ms();
    print_trace("[MAIN] Bootblock read OK, first bytes: %02X %02X %02X %02X\n",
                adf_buf[0], adf_buf[1], adf_buf[2], adf_buf[3]);
    print_trace("[MAIN] ADF copied to RAM @0x%08X (%u bytes)\n",
                XVS_FILE_SCAN_ADDR, (unsigned)adf_size);

    print_trace("[MAIN] Invoking XVS recognize (A0=0x%08X, D0=%u, A6=0x%08X)\n",
                XVS_FILE_SCAN_ADDR, ADF_BOOTBLOCK_SIZE_BYTES, g_xvs_base);
    rc = xvs_recognize_bootblock(XVS_FILE_SCAN_ADDR, ADF_BOOTBLOCK_SIZE_BYTES);
    detected_before = (rc == 4); /* XVSBT_VIRUS */
    if (detected_before && g_last_boot_report.valid && g_last_boot_report.name[0]) {
        snprintf(detected_boot_name, sizeof(detected_boot_name), "%s",
                 g_last_boot_report.name);
        detected_boot_name[sizeof(detected_boot_name) - 1] = 0;
    }
    if (summary && detected_before) {
        summary->boot_virus_total++;
    }

    if (g_repair_enabled && g_last_boot_report.valid &&
        g_last_boot_report.boot_type == 4) {
        uint32_t dos_type = g_last_boot_report.dos_type;
        xvs_install_bootblock(XVS_FILE_SCAN_ADDR, 2, dos_type);
        rc = xvs_recognize_bootblock(XVS_FILE_SCAN_ADDR, ADF_BOOTBLOCK_SIZE_BYTES);
        if (rc == 4) {
            xvs_install_bootblock(XVS_FILE_SCAN_ADDR, 3, dos_type);
            rc =
                xvs_recognize_bootblock(XVS_FILE_SCAN_ADDR, ADF_BOOTBLOCK_SIZE_BYTES);
        }
        if (rc != 4) {
            if (g_last_boot_report.valid && g_last_boot_report.name[0]) {
                snprintf(installed_boot_name, sizeof(installed_boot_name), "%s",
                         g_last_boot_report.name);
                installed_boot_name[sizeof(installed_boot_name) - 1] = 0;
            }
            memcpy(adf_buf, &g_ram[XVS_FILE_SCAN_ADDR], ADF_BOOTBLOCK_SIZE_BYTES);
            changed = 1;
            if (summary)
                summary->repaired_bootblocks_total++;
        }
    }

    print_trace("[MAIN] XVS returned code=%d (%s)\n", rc,
                xvs_boot_code_description(rc));

    detected = (rc == 4);
    adf_timing.bootblock_phase_ms = xvs_now_ms() - stage_t0;

    if (g_verbose_enabled) {
        printf("Scan result\n");
        printf("- detected: %s\n", bool_text(detected));
        if (g_repair_enabled) {
            printf("- detected_before_repair: %s\n", bool_text(detected_before));
        }
        printf("- result_code: %d\n", rc);
        printf("- result_description: %s\n", xvs_boot_code_description(rc));

        if (g_last_boot_report.valid) {
            printf("- boot_type: %u\n", (unsigned)g_last_boot_report.boot_type);
            printf("- boot_type_description: %s\n",
                   xvs_boot_code_description(g_last_boot_report.boot_type));
            printf("- dos_type: %u\n", (unsigned)g_last_boot_report.dos_type);
            printf("- dos_label: DOS/%u\n", (unsigned)g_last_boot_report.dos_type);
            printf("- checksum_ok: %s\n", bool_text(g_last_boot_report.checksum_ok));
            printf("- name_ptr: 0x%08X\n", g_last_boot_report.name_ptr);
            printf("- name: ");
            flow_print_converted_text(
                g_last_boot_report.name[0] ? g_last_boot_report.name : "<empty>");
            printf("\n");
        } else {
            printf("- bootinfo: unavailable\n");
        }
    }

    {
        enum
        {
            SECTOR_SIZE = ADF_SECTOR_SIZE_BYTES
        };
        unsigned long sector_index = 0;

        stage_t0 = xvs_now_ms();
        if (g_verbose_enabled)
            printf("Sector scan\n");
        while ((sector_index + 1u) * SECTOR_SIZE <= adf_size) {
            size_t   off = (size_t)sector_index * SECTOR_SIZE;
            uint32_t sector_ptr = XVS_FILE_SCAN_ADDR + (uint32_t)off;
            int      src;

            src = xvs_check_sector(sector_ptr, (uint32_t)sector_index);
            sector_count++;

            if (g_last_sector_report.valid) {
                int problematic = (g_last_sector_report.sector_type != 0);
                int sector_repaired = 0;
                if (g_last_sector_report.sector_type == 1)
                    destroyed_count++;
                if (g_last_sector_report.sector_type == 2) {
                    infected_count++;
                    xvs_append_unique_tag_name(
                        tag_names, &tag_count, sizeof(tag_names) / sizeof(tag_names[0]),
                        g_last_sector_report.name[0] ? g_last_sector_report.name : NULL);
                }
                if (g_repair_enabled && g_last_sector_report.sector_type == 2) {
                    if (xvs_repair_sector()) {
                        memcpy(&adf_buf[off], &g_ram[sector_ptr], SECTOR_SIZE);
                        repaired_count++;
                        changed = 1;
                        sector_repaired = 1;
                    }
                }
                if (problematic && !g_brief_enabled) {
                    if (g_verbose_enabled) {
                        xvs_print_sector_problem_line(
                            0, sector_index, (int)g_last_sector_report.sector_type,
                            g_last_sector_report.name[0] ? g_last_sector_report.name : NULL,
                            NULL, NULL);
                    } else if (sector_hit_count < XVS_MAX_ADF_SECTOR_HITS) {
                        xvs_adf_sector_hit_t* hit = &sector_hits[sector_hit_count++];
                        hit->index = sector_index;
                        hit->code = src;
                        hit->type = (uint8_t)g_last_sector_report.sector_type;
                        hit->repaired = sector_repaired ? 1u : 0u;
                        snprintf(hit->name, sizeof(hit->name) - 1, "%s",
                                 g_last_sector_report.name[0] ? g_last_sector_report.name
                                                              : "<empty>");
                        hit->name[sizeof(hit->name) - 1] = 0;
                    } else {
                        sector_hit_overflow = 1;
                    }
                }
            } else {
                if (g_verbose_enabled) {
                    printf("- sector[%lu]: code=%d report=unavailable\n", sector_index,
                           src);
                }
            }

            sector_index++;
        }

        if (g_verbose_enabled) {
            printf("- scanned_sectors: %lu\n", sector_count);
            printf("- destroyed_sectors: %lu\n", destroyed_count);
            printf("- infected_sectors: %lu\n", infected_count);
            if (destroyed_count > 0) {
                printf("- repair_not_supported_destroyed_sectors: true\n");
            }
            if (g_repair_enabled) {
                printf("- repaired_sectors: %lu\n", repaired_count);
            }
        }
        if (summary) {
            summary->sectors_destroyed_total += (unsigned)destroyed_count;
            summary->sectors_infected_total += (unsigned)infected_count;
            summary->repaired_sectors_total += (unsigned)repaired_count;
        }
        adf_timing.sector_scan_ms = xvs_now_ms() - stage_t0;
    }

    stage_t0 = xvs_now_ms();
    file_scan_available = xvs_scan_adf_files_via_xad(
        adf_path, XVS_FILE_SCAN_ADDR, adf_size, file_hits, XVS_MAX_ADF_FILE_HITS,
        &file_hit_count, summary, &file_scanned_total, &file_scan_errors,
        &file_scan_timing, xad_depth);
    adf_timing.adf_file_scan_ms = xvs_now_ms() - stage_t0;
    adf_timing.total_ms = xvs_now_ms() - total_t0;

    if (g_debug_scan_enabled) {
        double accounted_ms = 0.0;
        double adf_accounted_ms;
        double residual_ms;

        if (adf_timing.bootblock_phase_ms > 0.0) {
            flow_debug_scan_step("bootblock-scan", "xvs",
                                 adf_timing.bootblock_phase_ms);
            accounted_ms += adf_timing.bootblock_phase_ms;
        }
        if (adf_timing.sector_scan_ms > 0.0) {
            flow_debug_scan_step("sector-scan", "xvs", adf_timing.sector_scan_ms);
            accounted_ms += adf_timing.sector_scan_ms;
        }
        if (file_scan_timing.list_probe_ms > 0.0) {
            flow_debug_scan_step("adf-list-probe", "internal-adf",
                                 file_scan_timing.list_probe_ms);
            accounted_ms += file_scan_timing.list_probe_ms;
        }
        if (file_scan_timing.list_fill_ms > 0.0) {
            flow_debug_scan_step("adf-list-fill", "internal-adf",
                                 file_scan_timing.list_fill_ms);
            accounted_ms += file_scan_timing.list_fill_ms;
        }
        if (file_scan_timing.extract_total_ms > 0.0) {
            flow_debug_scan_step("adf-extract", "internal-adf",
                                 file_scan_timing.extract_total_ms);
            accounted_ms += file_scan_timing.extract_total_ms;
        }
        accounted_ms += file_scan_timing.child_total_ms;
        adf_accounted_ms = accounted_ms;
        residual_ms = xvs_debug_residual_ms(adf_timing.total_ms, adf_accounted_ms);
        if (residual_ms > 0.0)
            flow_debug_scan_step("adf-overhead", "xvs", residual_ms);
    }

    if (g_verbose_enabled) {
        printf("ADF filesystem file scan\n");
        printf("- adf_file_scan_mode: internal-adf(shared)\n");
        printf("- decrunch_enabled: %s\n", bool_text(g_xvs_enable_decrunch));
        printf("- unlink_enabled: %s\n", bool_text(g_xvs_enable_unlink));
        printf("- unarchive_enabled: %s\n", bool_text(g_xvs_enable_unarchive));
        printf("- undisk_enabled: %s\n", bool_text(g_xvs_enable_undisk));
        printf("- adf_file_scan_available: %s\n", bool_text(file_scan_available));
        printf("- adf_files_scanned: %u\n", file_scanned_total);
        printf("- adf_file_scan_errors: %u\n", file_scan_errors);
        printf("- adf_file_viruses_found: %u\n", (unsigned)file_hit_count);
        printf("Timing breakdown (ms)\n");
        printf("- total: %.2f\n", adf_timing.total_ms);
        printf("- read_file: %.2f\n", adf_timing.read_file_ms);
        printf("- bootblock_phase: %.2f\n", adf_timing.bootblock_phase_ms);
        printf("- sector_scan: %.2f\n", adf_timing.sector_scan_ms);
        printf("- adf_file_scan_total: %.2f\n", adf_timing.adf_file_scan_ms);
        printf("- adf_file_scan_list_probe: %.2f\n",
               file_scan_timing.list_probe_ms);
        printf("- adf_file_scan_list_fill: %.2f\n", file_scan_timing.list_fill_ms);
        printf("- adf_file_scan_extract_total: %.2f\n",
               file_scan_timing.extract_total_ms);
        printf("- adf_file_scan_xvs_total: %.2f\n", file_scan_timing.scan_total_ms);
        printf("- adf_file_scan_other: %.2f\n",
               file_scan_timing.total_ms -
                   (file_scan_timing.list_probe_ms + file_scan_timing.list_fill_ms +
                    file_scan_timing.extract_total_ms +
                    file_scan_timing.scan_total_ms));
    }

    if (allow_fixed_output && g_repair_enabled && changed) {
        make_fixed_path(adf_path, fixed_path, sizeof(fixed_path));
        if (fixed_path[0] && write_bytes_to_file(fixed_path, adf_buf, adf_size)) {
            fixed_output_written = 1;
            if (g_verbose_enabled)
                printf("- fixed_output: %s\n", fixed_path);
            if (summary)
                summary->fixed_outputs_total++;
        } else {
            repair_write_failed = 1;
            if (g_verbose_enabled)
                printf("- fixed_output: <write failed>\n");
            if (summary)
                summary->scan_errors_total++;
        }
    }

    if (!g_verbose_enabled && !g_brief_enabled) {
        int         has_detail = 0;
        size_t      i;
        const char* desc =
            (g_last_boot_report.valid)
                ? xvs_boot_code_description(g_last_boot_report.boot_type)
                : xvs_boot_code_description(rc);

        if (emit_clean_compact && !detected_before && infected_count == 0 &&
            destroyed_count == 0 && file_hit_count == 0) {
            flow_print_compact_line(adf_path, FLOW_CLR_GREEN, "OK");
        } else if (detected_before || infected_count > 0 || destroyed_count > 0 ||
                   file_hit_count > 0) {
            char display_path[1024];
            int  bootblock_repaired = detected_before && !detected;
            flow_format_display_path(adf_path, display_path, sizeof(display_path));
            printf("%s : ", display_path);
            xvs_print_colored_text(FLOW_CLR_RED, "infected");
            if (!g_repair_enabled && detected_before) {
                const char* boot_name =
                    detected_boot_name[0] ? detected_boot_name
                    : (g_last_boot_report.valid && g_last_boot_report.name[0])
                        ? g_last_boot_report.name
                        : desc;
                printf(": boot=");
                xvs_print_colored_text(FLOW_CLR_BRIGHT_RED,
                                       boot_name ? boot_name : "unknown");
                has_detail = 1;
            }
            if (infected_count > 0) {
                printf("%ssectors_infected=%lu", has_detail ? ", " : ": ",
                       infected_count);
                has_detail = 1;
            }
            if (destroyed_count > 0) {
                printf("%ssectors_destroyed=%lu", has_detail ? ", " : ": ",
                       destroyed_count);
                has_detail = 1;
            }
            if (file_hit_count > 0) {
                printf("%sfiles=%u", has_detail ? ", " : ": ",
                       (unsigned)file_hit_count);
            }
            putchar('\n');

            if (detected_before) {
                const char* boot_name =
                    detected_boot_name[0] ? detected_boot_name
                    : (g_last_boot_report.valid && g_last_boot_report.name[0])
                        ? g_last_boot_report.name
                        : desc;
                const char* boot_repair_color = NULL;
                const char* boot_repair_status = NULL;
                char        boot_repair_status_buffer[256];

                boot_repair_status_buffer[0] = 0;

                if (g_repair_enabled) {
                    if (bootblock_repaired && fixed_output_written) {
                        boot_repair_color = FLOW_CLR_GREEN;
                        if (installed_boot_name[0]) {
                            snprintf(boot_repair_status_buffer,
                                     sizeof(boot_repair_status_buffer),
                                     "repaired by installing %s", installed_boot_name);
                            boot_repair_status = boot_repair_status_buffer;
                        } else {
                            boot_repair_status = "repaired";
                        }
                    } else if (bootblock_repaired && repair_write_failed) {
                        boot_repair_color = FLOW_CLR_YELLOW;
                        boot_repair_status = "repair failed";
                    } else {
                        boot_repair_color = FLOW_CLR_YELLOW;
                        boot_repair_status = "not repaired";
                    }
                }

                xvs_print_bootsector_problem_line(2, boot_name, boot_repair_color,
                                                  boot_repair_status);
            }

            for (i = 0; i < sector_hit_count; i++) {
                const char* sector_repair_color = NULL;
                const char* sector_repair_status = NULL;

                if (g_repair_enabled) {
                    if (sector_hits[i].type == 1u) {
                        sector_repair_color = FLOW_CLR_YELLOW;
                        sector_repair_status = "not repairable";
                    } else if (sector_hits[i].repaired && fixed_output_written) {
                        sector_repair_color = FLOW_CLR_GREEN;
                        sector_repair_status = "repaired";
                    } else if (sector_hits[i].repaired && repair_write_failed) {
                        sector_repair_color = FLOW_CLR_YELLOW;
                        sector_repair_status = "repair failed";
                    } else {
                        sector_repair_color = FLOW_CLR_YELLOW;
                        sector_repair_status = "not repaired";
                    }
                }

                xvs_print_sector_problem_line(2, sector_hits[i].index,
                                              (int)sector_hits[i].type,
                                              sector_hits[i].name,
                                              sector_repair_color,
                                              sector_repair_status);
            }
            if (sector_hit_overflow) {
                printf("  - additional problematic sectors omitted (limit reached)\n");
            }

            if (file_hit_count > 0) {
                for (i = 0; i < file_hit_count; i++) {
                    const char* relative_path = file_hits[i].relative_path[0]
                                                    ? file_hits[i].relative_path
                                                    : "<unknown>";
                    const char* packer =
                        xvs_scan_mode_packer_name(file_hits[i].scan_mode);
                    xvs_print_file_compact_detection_line(
                        2, relative_path, packer, file_hits[i].file_type,
                        file_hits[i].virus_name,
                        g_repair_enabled ? FLOW_CLR_YELLOW : NULL,
                        g_repair_enabled ? "not repairable" : NULL);
                }
            }
        }
    }

    if (detected_before) {
        const char* boot_name =
            detected_boot_name[0] ? detected_boot_name
            : (g_last_boot_report.valid && g_last_boot_report.name[0])
                ? g_last_boot_report.name
                : xvs_boot_code_description(4);
        xvs_append_unique_tag_name(tag_names, &tag_count,
                                   sizeof(tag_names) / sizeof(tag_names[0]),
                                   boot_name);
    }
    {
        size_t i;
        for (i = 0; i < sector_hit_count; i++) {
            if (sector_hits[i].type == 2u) {
                xvs_append_unique_tag_name(tag_names, &tag_count,
                                           sizeof(tag_names) / sizeof(tag_names[0]),
                                           sector_hits[i].name);
            }
        }
        for (i = 0; i < file_hit_count; i++) {
            xvs_append_unique_tag_name(tag_names, &tag_count,
                                       sizeof(tag_names) / sizeof(tag_names[0]),
                                       file_hits[i].virus_name);
        }
    }
    if (allow_apply_tags) {
        xvs_apply_scan_tag_if_requested(adf_path, tag_names, tag_count);
    }

    if (input_guard_added)
        exec_heap_guard_remove(XVS_FILE_SCAN_ADDR, (uint32_t)adf_size);

    return (detected_before || file_hit_count > 0) ? 3 : 0;
}

static int scan_single_adf(const char* adf_path, run_summary_t* summary) {
    size_t         adf_size = 0u;
    unsigned char* adf_buf = NULL;
    double         total_t0;
    double         stage_t0;
    double         read_file_ms;
    int            rc;

    if (g_debug_scan_enabled) {
        flow_debug_scan_begin("xvs", adf_path, "adf-file");
    }
    total_t0 = xvs_now_ms();

    stage_t0 = xvs_now_ms();
    if (!flow_read_host_file(adf_path, &adf_buf, &adf_size)) {
        print_trace("[MAIN] read adf failed\n");
        if (!g_verbose_enabled && !g_brief_enabled)
            print_xvs_compact_result(adf_path, 0, "scan error");
        if (summary)
            summary->scan_errors_total++;
        if (g_debug_scan_enabled) {
            flow_debug_scan_step("read-host", "read-error", xvs_now_ms() - stage_t0);
            flow_debug_scan_done("xvs", adf_path, "adf-file",
                                 xvs_now_ms() - stage_t0);
        }
        return 1;
    }
    read_file_ms = xvs_now_ms() - stage_t0;
    if (g_debug_scan_enabled) {
        flow_debug_scan_step("read-host", "host-file", read_file_ms);
    }
    rc = scan_adf_buffer_core(adf_path, adf_buf, adf_size, summary, 1, 1, 1,
                              read_file_ms, 1);
    free(adf_buf);
    if (g_debug_scan_enabled) {
        flow_debug_scan_done("xvs", adf_path, "adf-file", xvs_now_ms() - total_t0);
    }
    return rc;
}

static int scan_single_file(const char* file_path, run_summary_t* summary) {
    int         rc;
    int         detected_before;
    int         detected;
    int         changed = 0;
    int         repair_attempted = 0;
    int         repair_write_failed = 0;
    int         xfd_available = 0;
    uint8_t     file_type = 0;
    char        virus_name[160];
    char        scan_mode[96];
    const char* tag_names[1];
    size_t      tag_count = 0;
    double      total_t0 = 0.0;
    double      scan_ms = 0.0;

    if (g_debug_scan_enabled) {
        total_t0 = xvs_now_ms();
        flow_debug_scan_begin("xvs", file_path, "file-scan");
    }

    xfd_available = g_xvs_enable_decrunch ? xfd_init_library() : 0;

    {
        double scan_t0 = xvs_now_ms();
        if (!xvs_scan_file_buffer(file_path, xfd_available, &rc, &detected,
                                  &file_type, virus_name, sizeof(virus_name),
                                  scan_mode, sizeof(scan_mode))) {
            if (g_verbose_enabled) {
                printf("File scan\n");
                printf("- error: cannot read input file\n");
            } else {
                if (!g_brief_enabled)
                    print_xvs_compact_result(file_path, 0, "scan error");
            }
            if (summary)
                summary->scan_errors_total++;
            if (g_debug_scan_enabled) {
                flow_debug_scan_step("file-buffer-scan", "scan-error",
                                     xvs_now_ms() - scan_t0);
                flow_debug_scan_done("xvs", file_path, "file-scan",
                                     xvs_now_ms() - total_t0);
            }
            return 1;
        }
        scan_ms = xvs_now_ms() - scan_t0;
    }
    if (g_debug_scan_enabled) {
        flow_debug_scan_step("file-buffer-scan", scan_mode[0] ? scan_mode : "raw",
                             scan_ms);
    }

    detected_before = (rc == 4 || rc == 5 || rc == 6);
    if (summary) {
        if (rc == 4)
            summary->data_virus_total++;
        if (rc == 5)
            summary->file_virus_total++;
        if (rc == 6)
            summary->link_virus_total++;
    }

    detected = (g_last_file_report.valid && (g_last_file_report.file_type == 4 ||
                                             g_last_file_report.file_type == 5 ||
                                             g_last_file_report.file_type == 6))
                   ? 1
                   : detected;
    if (g_verbose_enabled) {
        printf("File scan\n");
        printf("- detected: %s\n", bool_text(detected));
        if (g_repair_enabled) {
            printf("- detected_before_repair: %s\n", bool_text(detected_before));
        }
        printf("- result_code: %d\n", rc);

        if (g_last_file_report.valid) {
            const char* result_desc = xvs_file_code_description(rc);
            const char* type_desc =
                xvs_file_code_description(g_last_file_report.file_type);
            if (strcmp(result_desc, type_desc) != 0) {
                printf("- result_description: %s\n", result_desc);
            }
            printf("- file_type: %u\n", (unsigned)g_last_file_report.file_type);
            printf("- file_type_description: %s\n", type_desc);
            printf("- scan_mode: %s\n", scan_mode[0] ? scan_mode : "raw");
            printf("- decrunch_enabled: %s\n", bool_text(g_xvs_enable_decrunch));
            printf("- unlink_enabled: %s\n", bool_text(g_xvs_enable_unlink));
            printf("- modified_flag: %s\n",
                   bool_text(g_last_file_report.modified_flag));
            printf("- repair_error_code: %u\n",
                   (unsigned)g_last_file_report.error_code);
            printf("- file_len: %u\n", g_last_file_report.file_len);
            printf("- name_ptr: 0x%08X\n", g_last_file_report.name_ptr);
            printf("- name: ");
            flow_print_converted_text(
                g_last_file_report.name[0] ? g_last_file_report.name : "<empty>");
            printf("\n");
            printf("- fixed_ptr: 0x%08X\n", g_last_file_report.fixed_ptr);
            printf("- fixed_len: %u\n", g_last_file_report.fixed_len);
            if (g_repair_enabled) {
                if (g_last_file_report.file_type == 4 ||
                    g_last_file_report.file_type == 5) {
                    printf(
                        "- repair_not_supported: true (xvsRepairFile supports "
                        "linkvirus only)\n");
                } else {
                    printf("- repair_not_supported: false\n");
                }
            }
        } else {
            printf("- result_description: %s\n", xvs_file_code_description(rc));
            printf("- fileinfo: unavailable\n");
        }
    }

    if (g_repair_enabled && g_last_file_report.valid &&
        g_last_file_report.file_type == 6) {
        repair_attempted = 1;
        if (xvs_repair_file() && g_last_file_report.fixed_ptr &&
            g_last_file_report.fixed_len) {
            char fixed_path[MAX_PATH * 2];
            make_fixed_path(file_path, fixed_path, sizeof(fixed_path));
            if (g_last_file_report.fixed_ptr + g_last_file_report.fixed_len <=
                    RAM_SIZE &&
                fixed_path[0] &&
                write_bytes_to_file(fixed_path, &g_ram[g_last_file_report.fixed_ptr],
                                    g_last_file_report.fixed_len)) {
                changed = 1;
                if (summary) {
                    summary->repaired_files_total++;
                    summary->fixed_outputs_total++;
                }
            } else {
                repair_write_failed = 1;
                if (summary)
                    summary->scan_errors_total++;
            }
        }
    }

    if (g_repair_enabled && !changed && g_last_file_report.valid &&
        g_last_file_report.file_type == 6) {
        if (g_verbose_enabled) {
            const char* repair_text = xvs_last_repair_error_text();
            printf("- repair_attempted: %s\n", bool_text(repair_attempted));
            printf("- repair_succeeded: false\n");
            if (repair_attempted) {
                printf("- repair_error_code_after: %u\n",
                       (unsigned)g_last_file_report.error_code);
                if (repair_text && repair_text[0]) {
                    printf("- repair_error_text: ");
                    flow_print_converted_text(repair_text);
                    printf("\n");
                }
            }
            printf("- fixed_output: %s\n",
                   repair_write_failed ? "<write failed>" : "<not repaired>");
        }
    } else if (g_verbose_enabled && repair_attempted && changed) {
        char fixed_path[MAX_PATH * 2];
        make_fixed_path(file_path, fixed_path, sizeof(fixed_path));
        printf("- repair_attempted: true\n");
        printf("- repair_succeeded: true\n");
        printf("- fixed_output: %s\n", fixed_path);
    }

    if (!g_verbose_enabled && !g_brief_enabled) {
        const char* file_desc = "unknown file";
        const char* file_name = "unknown file";
        const char* packer = xvs_scan_mode_packer_name(scan_mode);
        const char* display_name = "unknown";
        const char* repair_text = NULL;
        uint8_t     display_type = 0;

        file_desc = (g_last_file_report.valid)
                        ? xvs_file_code_description(g_last_file_report.file_type)
                        : xvs_file_code_description(rc);
        file_name = (g_last_file_report.valid && g_last_file_report.name[0])
                        ? g_last_file_report.name
                        : file_desc;
        display_name = (virus_name[0]) ? virus_name : file_name;
        display_type =
            (g_last_file_report.valid) ? g_last_file_report.file_type : (uint8_t)rc;
        if (detected_before) {
            xvs_print_file_compact_detection_line(
                0, file_path, packer, display_type,
                display_name && display_name[0] ? display_name : "unknown", NULL,
                NULL);
            if (g_repair_enabled && (display_type == 4u || display_type == 5u)) {
                printf("repair not supported - delete file manually\n");
            } else if (g_repair_enabled && display_type == 6u && !changed) {
                repair_text = xvs_last_repair_error_text();
                if (repair_write_failed) {
                    printf("repair failed: fixed output could not be written\n");
                } else if (repair_text && repair_text[0]) {
                    printf("repair failed: ");
                    flow_print_converted_text(repair_text);
                    if (g_last_file_report.error_code != 0) {
                        printf(" (code=%u)", (unsigned)g_last_file_report.error_code);
                    }
                    printf("\n");
                } else if (repair_attempted) {
                    printf("repair failed\n");
                }
            }
        } else {
            flow_print_compact_line(file_path, FLOW_CLR_GREEN, "OK");
        }
    }

    if (detected_before) {
        const char* tag_name = virus_name[0] ? virus_name : NULL;
        if (!tag_name && g_last_file_report.valid && g_last_file_report.name[0])
            tag_name = g_last_file_report.name;
        if (!tag_name)
            tag_name = xvs_file_code_description((int)file_type);
        xvs_append_unique_tag_name(tag_names, &tag_count,
                                   sizeof(tag_names) / sizeof(tag_names[0]),
                                   tag_name);
    }
    xvs_apply_scan_tag_if_requested(file_path, tag_names, tag_count);

    if (g_debug_scan_enabled) {
        double total_ms = xvs_now_ms() - total_t0;
        double residual_ms = xvs_debug_residual_ms(total_ms, scan_ms);

        if (residual_ms > 0.0)
            flow_debug_scan_step("file-overhead", "xvs", residual_ms);
        flow_debug_scan_done("xvs", file_path, "file-scan", total_ms);
    }

    return detected_before ? 3 : 0;
}

static void print_brief_result(const char* input_path, int rc) {
    char display_path[1024];
    flow_format_display_path(input_path, display_path, sizeof(display_path));
    if (rc == 3) {
        printf("%s : %sinfected%s\n", display_path, flow_color_code(FLOW_CLR_RED),
               flow_color_code(FLOW_CLR_RESET));
    } else if (rc == 1) {
        printf("%s : %serror%s\n", display_path, flow_color_code(FLOW_CLR_YELLOW),
               flow_color_code(FLOW_CLR_RESET));
    } else {
        printf("%s : %sOK%s\n", display_path, flow_color_code(FLOW_CLR_GREEN),
               flow_color_code(FLOW_CLR_RESET));
    }
}

static int scan_single_path(const char* input_path, run_summary_t* summary) {
    int    rc;
    double total_t0 = 0.0;
    double child_total_ms = 0.0;

    if (g_debug_scan_enabled) {
        total_t0 = xvs_now_ms();
        flow_debug_scan_begin("xvs", input_path,
                              is_adf_path(input_path) ? "top-level-adf"
                                                      : "top-level-file");
    }
    if (summary) {
        summary->files_total++;
    }
    if (is_adf_path(input_path)) {
        if (summary)
            summary->adf_total++;
        {
            double child_t0 = xvs_now_ms();
            rc = scan_single_adf(input_path, summary);
            if (g_debug_scan_enabled)
                child_total_ms += xvs_now_ms() - child_t0;
        }
        xvs_release_cached_objects();
    } else {
        if (summary)
            summary->non_adf_total++;
        rc = -1;
        if (g_xvs_deep_enabled || xvs_path_has_archive_extension(input_path)) {
            double child_t0 = xvs_now_ms();
            rc = scan_single_archive_file(input_path, summary);
            if (g_debug_scan_enabled)
                child_total_ms += xvs_now_ms() - child_t0;
        }
        if (rc < 0) {
            double child_t0 = xvs_now_ms();
            rc = scan_single_file(input_path, summary);
            if (g_debug_scan_enabled)
                child_total_ms += xvs_now_ms() - child_t0;
        }
        xvs_release_cached_objects();
    }
    if (g_debug_scan_enabled) {
        double total_ms = xvs_now_ms() - total_t0;
        double residual_ms = xvs_debug_residual_ms(total_ms, child_total_ms);

        if (residual_ms > 0.0)
            flow_debug_scan_step("dispatch-overhead", "xvs", residual_ms);
        flow_debug_scan_done(
            "xvs", input_path,
            is_adf_path(input_path) ? "top-level-adf" : "top-level-file", total_ms);
    }
    if (g_brief_enabled)
        print_brief_result(input_path, rc);
    return rc;
}
int run_xvs_flow(int argc, char** argv) {
    const char* command = NULL;
    const char* adf_input = NULL;
    const char* worker_manifest_path = NULL;
    char        adf_input_pattern[MAX_PATH * 2];
    const char* effective_input = NULL;
    int         input_is_wildcard = 0;
    int         recursive = 0;
    int         progress_enabled = 0;
    int         virus_list_enabled = 0;
    int         summary_enabled = 0;
    int         tag_enabled = 0;
    int         worker_mode = 0;
    unsigned    jobs = 0u;
    int         color_enabled = flow_auto_detect_color_enabled();
    double      progress_interval_seconds = 5.0;
    uint32_t    max_cycles = g_max_cycles_override;
    uint32_t    worker_start = 0u;
    uint32_t    worker_count = 0u;
    int         adf_input_arg_index = -1;
    int         argi;

    g_xvs_enable_decrunch = 1;
    g_xvs_enable_unlink = 1;
    g_xvs_enable_unarchive = 1;
    g_xvs_enable_undisk = 1;
    g_xvs_deep_enabled = 0;
    g_xvs_xad_depth = XVS_XAD_DEPTH_DEFAULT;

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();

    for (argi = 1; argi < argc; argi++) {
        int runtime_option_rc =
            flow_try_handle_runtime_option(argc, argv, &argi, "xvs");
        int         common_option_rc;
        const char* arg = argv[argi];
        if (runtime_option_rc < 0) {
            return 2;
        }
        if (runtime_option_rc > 0) {
            continue;
        }
        common_option_rc = flow_try_handle_common_flow_option(
            argc, argv, &argi, "xvs", &color_enabled, &max_cycles);
        if (common_option_rc < 0) {
            return 2;
        }
        if (common_option_rc > 0) {
            continue;
        }
        arg = argv[argi];
        if (strcmp(arg, "--brief") == 0) {
            g_brief_enabled = 1;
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
#ifdef _WIN32
        if (strcmp(arg, "--jobs") == 0) {
            if ((argi + 1) >= argc || !flow_parse_jobs_value(argv[argi + 1], &jobs)) {
                print_usage();
                return 2;
            }
            argi++;
            continue;
        }
        if (strcmp(arg, "--worker-manifest") == 0) {
            if ((argi + 1) >= argc || !argv[argi + 1][0]) {
                return 2;
            }
            worker_manifest_path = argv[argi + 1];
            worker_mode = 1;
            argi++;
            continue;
        }
        if (strcmp(arg, "--worker-start") == 0) {
            if ((argi + 1) >= argc ||
                !flow_parse_u32_value(argv[argi + 1], &worker_start, 1)) {
                return 2;
            }
            worker_mode = 1;
            argi++;
            continue;
        }
        if (strcmp(arg, "--worker-count") == 0) {
            if ((argi + 1) >= argc ||
                !flow_parse_u32_value(argv[argi + 1], &worker_count, 0)) {
                return 2;
            }
            worker_mode = 1;
            argi++;
            continue;
        }
#else
        if (strcmp(arg, "--jobs") == 0 || strncmp(arg, "--worker-", 9) == 0) {
            fprintf(stderr, "[xvs] parallel workers are not available on Linux\n");
            return 2;
        }
#endif
        {
            int progress_option_rc = flow_try_handle_progress_option(
                argc, argv, &argi, "xvs", &progress_enabled,
                &progress_interval_seconds);
            if (progress_option_rc < 0) {
                return 2;
            }
            if (progress_option_rc > 0) {
                continue;
            }
        }
        if (strcmp(arg, "--recursive") == 0) {
            recursive = 1;
            continue;
        }
        if (strcmp(arg, "--no-decrunch") == 0) {
            g_xvs_enable_decrunch = 0;
            continue;
        }
        if (strcmp(arg, "--no-unlink") == 0) {
            g_xvs_enable_unlink = 0;
            continue;
        }
        if (strcmp(arg, "--no-unarchive") == 0) {
            g_xvs_enable_unarchive = 0;
            continue;
        }
        if (strcmp(arg, "--no-undisk") == 0) {
            g_xvs_enable_undisk = 0;
            continue;
        }
        if (strcmp(arg, "--depth") == 0) {
            uint32_t parsed_depth = 0u;
            if ((argi + 1) >= argc ||
                !flow_parse_u32_value(argv[argi + 1], &parsed_depth, 1) ||
                parsed_depth > XVS_XAD_DEPTH_HARD_LIMIT) {
                print_usage();
                return 2;
            }
            g_xvs_xad_depth = parsed_depth;
            argi++;
            continue;
        }
        if (strcmp(arg, "--deep") == 0) {
            g_xvs_deep_enabled = 1;
            continue;
        }
        if (arg[0] == '-' && arg[1] == '-') {
            print_usage();
            return 2;
        }
        if (!command) {
            command = arg;
            continue;
        }
        if (!adf_input) {
            adf_input = arg;
            adf_input_arg_index = argi;
            continue;
        }
        print_usage();
        return 2;
    }

    g_max_cycles_override = max_cycles;

    if (!command) {
        print_usage();
        return 2;
    }

    if (strcmp(command, "list") == 0) {
        virus_list_enabled = 1;
        if (adf_input) {
            print_usage();
            return 2;
        }
    } else if (strcmp(command, "scan") == 0) {
        if (!adf_input && !worker_mode) {
            print_usage();
            return 2;
        }
    } else if (strcmp(command, "repair") == 0) {
        if (!adf_input && !worker_mode) {
            print_usage();
            return 2;
        }
        g_repair_enabled = 1;
    } else {
        print_usage();
        return 2;
    }

    if (tag_enabled && strcmp(command, "scan") != 0) {
        fprintf(stderr, "[xvs] --tag is supported only with scan command\n");
        return 2;
    }

    if (worker_mode && (!worker_manifest_path || worker_count == 0u)) {
        return 2;
    }

    if (!virus_list_enabled && !worker_mode) {
        if (!flow_prepare_input_pattern(adf_input, adf_input_pattern,
                                        sizeof(adf_input_pattern),
                                        &input_is_wildcard)) {
            fprintf(stderr, "[MAIN] invalid input path: %s\n",
                    adf_input ? adf_input : "<none>");
            return 2;
        }
        effective_input = adf_input_pattern;
    }

    print_trace("[MAIN] Starting ami-lib-gate xvs flow\n");
    print_trace("[MAIN] Input ADF: %s\n",
                effective_input ? effective_input
                                : (adf_input ? adf_input : "<none>"));

    flow_set_color_enabled(color_enabled);
    flow_enable_ansi_colors();
    g_xvs_tag_enabled = tag_enabled ? 1 : 0;

    {
        int list_rc = 0;
        if (virus_list_enabled) {
            if (!init_xvs_runtime()) {
                return 1;
            }
            list_rc = print_virus_lists();
            return list_rc ? 1 : 0;
        }

        run_summary_t run_summary;
        int           any_detected = 0;
        int           any_error = 0;
        int           matched = 0;
        double        scan_started_ms = xvs_now_ms();
        double        scan_elapsed_ms = 0.0;

        memset(&run_summary, 0, sizeof(run_summary));

#ifdef _WIN32
        if (worker_mode) {
            if (!xvs_scan_manifest_range(worker_manifest_path, worker_start,
                                         worker_count, &run_summary, &any_detected,
                                         &any_error, &matched)) {
                fprintf(stderr, "[MAIN] worker manifest scan failed: %s\n",
                        worker_manifest_path ? worker_manifest_path : "<none>");
                return 1;
            }
        } else if (input_is_wildcard && jobs > 1u) {
            if (!xvs_run_parallel_batch(
                    argc, argv, adf_input_arg_index, effective_input, recursive, jobs,
                    progress_enabled, progress_interval_seconds, color_enabled,
                    &matched, &any_detected, &any_error)) {
                fprintf(stderr, "[MAIN] wildcard matched no files: %s\n",
                        effective_input ? effective_input : "<none>");
                return 1;
            }
        } else
#endif
        if (input_is_wildcard) {
            xvs_wildcard_ctx_t    ctx;
            flow_batch_progress_t progress;
            if (!effective_input) {
                fprintf(stderr, "[MAIN] wildcard matched no files: <none>\n");
                return 1;
            }
            memset(&progress, 0, sizeof(progress));
            if (progress_enabled) {
                if (flow_batch_progress_prepare_for_wildcard(
                        &progress, "xvs", "files", "detected", effective_input,
                        recursive, progress_interval_seconds,
                        xvs_summary_detected_total(&run_summary)) < 0) {
                    fprintf(stderr, "[MAIN] wildcard matched no files: %s\n",
                            effective_input);
                    return 1;
                }
            }
            ctx.summary = &run_summary;
            ctx.any_detected = &any_detected;
            ctx.any_error = &any_error;
            ctx.progress = progress_enabled ? &progress : NULL;
            if (flow_expand_wildcard_matches_ex(effective_input,
                                                scan_single_path_wildcard_cb, &ctx,
                                                &matched, recursive) != 0) {
                fprintf(stderr, "[MAIN] wildcard matched no files: %s\n",
                        effective_input);
                return 1;
            }
            if (progress_enabled) {
                flow_batch_progress_finish(&progress,
                                           xvs_summary_detected_total(&run_summary));
            }
        } else {
            if (!init_xvs_runtime()) {
                return 1;
            }
            int rc = scan_single_path(effective_input, &run_summary);
            matched = 1;
            if (rc == 3)
                any_detected = 1;
            if (rc == 1)
                any_error = 1;
        }

        if (matched == 0) {
            fprintf(stderr, "[MAIN] wildcard matched no files: %s\n",
                    effective_input ? effective_input : "<none>");
            return 1;
        }

        scan_elapsed_ms = xvs_now_ms() - scan_started_ms;

        print_trace("[MAIN] Scan summary: files=%d detected=%s\n", matched,
                    any_detected ? "yes" : "no");
        print_trace(
            "[MAIN] Runtime summary: trap15_hits=%u openlibrary_calls=%u "
            "openlibrary_success=%u\n",
            g_trap15_hits, g_openlibrary_calls, g_openlibrary_success);
        print_trace("[MAIN] Full report emitted to stdout\n");

        if (g_verbose_enabled && !(input_is_wildcard && jobs > 1u)) {
            printf("Run summary\n");
            printf("- files_total: %u\n", run_summary.files_total);
            printf("- adf_total: %u\n", run_summary.adf_total);
            printf("- non_adf_total: %u\n", run_summary.non_adf_total);
            printf("- boot_virus_total: %u\n", run_summary.boot_virus_total);
            printf("- data_virus_total: %u\n", run_summary.data_virus_total);
            printf("- file_virus_total: %u\n", run_summary.file_virus_total);
            printf("- link_virus_total: %u\n", run_summary.link_virus_total);
            printf("- sectors_destroyed_total: %u\n",
                   run_summary.sectors_destroyed_total);
            printf("- sectors_infected_total: %u\n",
                   run_summary.sectors_infected_total);
            printf("- scan_errors_total: %u\n", run_summary.scan_errors_total);
            printf("- repaired_bootblocks_total: %u\n",
                   run_summary.repaired_bootblocks_total);
            printf("- repaired_sectors_total: %u\n",
                   run_summary.repaired_sectors_total);
            printf("- repaired_files_total: %u\n", run_summary.repaired_files_total);
            printf("- fixed_outputs_total: %u\n", run_summary.fixed_outputs_total);
        }

        if (summary_enabled && !(input_is_wildcard && jobs > 1u)) {
            flow_metric_item_t summary_items[3];
            unsigned           detected_total =
                run_summary.boot_virus_total + run_summary.data_virus_total +
                run_summary.file_virus_total + run_summary.link_virus_total;
            summary_items[0].label = "files";
            summary_items[0].value = run_summary.files_total;
            summary_items[1].label = "detected";
            summary_items[1].value = detected_total;
            summary_items[2].label = "errors";
            summary_items[2].value = run_summary.scan_errors_total;
            flow_print_scan_summary_line(
                stdout, 2, summary_items,
                sizeof(summary_items) / sizeof(summary_items[0]), scan_elapsed_ms);
        }

        if (any_detected)
            return 3;
        if (any_error)
            return 1;
        return list_rc ? 1 : 0;
    }
}
