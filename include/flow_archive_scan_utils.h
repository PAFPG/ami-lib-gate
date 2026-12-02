#ifndef FLOW_ARCHIVE_SCAN_UTILS_H
#define FLOW_ARCHIVE_SCAN_UTILS_H

#include "shim_api.h"

#include <stddef.h>

#define FLOW_ARCHIVE_ENTRY_FLAG_DIRECTORY (1u << 1)
#define FLOW_ARCHIVE_ENTRY_FLAG_DISK_IMAGE (1u << 2)

typedef struct
{
    double list_probe_ms;
    double list_fill_ms;
    double extract_total_ms;
    double scan_total_ms;
    double total_ms;
} flow_archive_scan_timing_t;

typedef struct
{
    int allow_file_unarchive;
    int allow_disk_unarchive;
} flow_archive_scan_options_t;

typedef int (*flow_archive_entry_process_cb_t)(
    const xad_file_entry_info_t* entry, uint32_t extracted_ptr,
    uint32_t extracted_len, int used_fallback_extract, void* user_ctx);

int flow_scan_archive_entries_via_xad(
    uint32_t source_ptr_68k, uint32_t source_len, const char* source_path,
    flow_archive_entry_process_cb_t process_cb, void* user_ctx,
    unsigned* out_scanned_files, unsigned* out_extract_errors,
    unsigned* out_scan_errors, flow_archive_scan_timing_t* out_timing);

int flow_scan_archive_entries_via_xad_ex(
    uint32_t source_ptr_68k, uint32_t source_len, const char* source_path,
    const flow_archive_scan_options_t* options,
    flow_archive_entry_process_cb_t process_cb, void* user_ctx,
    unsigned* out_scanned_files, unsigned* out_extract_errors,
    unsigned* out_scan_errors, flow_archive_scan_timing_t* out_timing);

int flow_scan_archive_entries_via_memory_ex(
    uint32_t source_ptr_68k, uint32_t source_len, const char* display_path,
    int force_adf_image, const flow_archive_scan_options_t* options,
    flow_archive_entry_process_cb_t process_cb, void* user_ctx,
    unsigned* out_scanned_files, unsigned* out_extract_errors,
    unsigned* out_scan_errors, flow_archive_scan_timing_t* out_timing);

int flow_scan_host_file_entries_via_xad_ex(
    const char* source_path, const flow_archive_scan_options_t* options,
    flow_archive_entry_process_cb_t process_cb, void* user_ctx,
    unsigned* out_scanned_files, unsigned* out_extract_errors,
    unsigned* out_scan_errors, flow_archive_scan_timing_t* out_timing);

int flow_archive_entry_is_disk_image(const xad_file_entry_info_t* entry);
int flow_archive_entry_is_probable_adf_image(const xad_file_entry_info_t* entry,
                                             uint32_t                     extracted_len);

#endif