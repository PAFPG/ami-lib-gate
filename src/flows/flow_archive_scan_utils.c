#include "flow_archive_scan_utils.h"

#include "adf_io.h"
#include "flow_path_utils.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

#define FLOW_XAD_AI_FLAG_FILEARCHIVE (1u << 2)
#define FLOW_XAD_AI_FLAG_DISKARCHIVE (1u << 3)

static double flow_archive_now_ms(void) {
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

static int flow_path_has_adf_extension(const char* path) {
    const char* dot;
    if (!path)
        return 0;
    dot = strrchr(path, '.');
    if (!dot)
        return 0;
    return _stricmp(dot, ".adf") == 0 ? 1 : 0;
}

static int flow_archive_is_disk_image_name(const char* name) {
    return name && name[0] && _stricmp(name, "<disk-image>") == 0;
}

int flow_archive_entry_is_disk_image(const xad_file_entry_info_t* entry) {
    if (!entry)
        return 0;
    return (entry->flags & FLOW_ARCHIVE_ENTRY_FLAG_DISK_IMAGE) != 0u ? 1 : 0;
}

int flow_archive_entry_is_probable_adf_image(const xad_file_entry_info_t* entry,
                                             uint32_t                     extracted_len) {
    if (extracted_len != 901120u && extracted_len != 1802240u)
        return 0;
    if (flow_archive_entry_is_disk_image(entry))
        return 1;
    if (!entry)
        return 0;
    return flow_path_has_adf_extension(entry->name);
}

typedef struct
{
    flow_archive_entry_process_cb_t process_cb;
    void*                           user_ctx;
    uint32_t                        scratch_ptr_68k;
    uint32_t                        entry_number;
} flow_adf_scan_bridge_ctx_t;

static int flow_process_adf_internal_entry(const char*    relative_path,
                                           const uint8_t* extracted_data,
                                           size_t         extracted_len,
                                           void*          user_ctx) {
    flow_adf_scan_bridge_ctx_t* ctx = (flow_adf_scan_bridge_ctx_t*)user_ctx;
    xad_file_entry_info_t       entry;

    if (!ctx || !ctx->process_cb || !extracted_data)
        return 0;
    if (extracted_len > 0u &&
        !ptr_in_ram_range(ctx->scratch_ptr_68k, (uint32_t)extracted_len)) {
        return 0;
    }

    if (extracted_len > 0u) {
        memcpy(&g_ram[ctx->scratch_ptr_68k], extracted_data, extracted_len);
    }

    memset(&entry, 0, sizeof(entry));
    ctx->entry_number++;
    entry.entry_number = ctx->entry_number;
    entry.flags = 0u;
    entry.size = (uint32_t)extracted_len;
    if (relative_path && relative_path[0]) {
        snprintf(entry.name, sizeof(entry.name) - 1, "%s", relative_path);
        entry.name[sizeof(entry.name) - 1] = 0;
    }

    return ctx->process_cb(&entry, ctx->scratch_ptr_68k, (uint32_t)extracted_len,
                           0, ctx->user_ctx);
}

int flow_scan_archive_entries_via_xad(
    uint32_t source_ptr_68k, uint32_t source_len, const char* source_path,
    flow_archive_entry_process_cb_t process_cb, void* user_ctx,
    unsigned* out_scanned_files, unsigned* out_extract_errors,
    unsigned* out_scan_errors, flow_archive_scan_timing_t* out_timing) {
    return flow_scan_archive_entries_via_xad_ex(
        source_ptr_68k, source_len, source_path, NULL, process_cb, user_ctx,
        out_scanned_files, out_extract_errors, out_scan_errors, out_timing);
}

static int flow_scan_archive_entries_impl(
    uint32_t source_ptr_68k, uint32_t source_len, const char* display_path,
    const char* probe_path, int force_adf_image,
    const flow_archive_scan_options_t* options,
    flow_archive_entry_process_cb_t process_cb, void* user_ctx,
    unsigned* out_scanned_files, unsigned* out_extract_errors,
    unsigned* out_scan_errors, flow_archive_scan_timing_t* out_timing) {
    xad_file_extract_session_t extract_session;
    xad_file_entry_info_t*     entries = NULL;
    size_t                     entries_total = 0;
    size_t                     i;
    double                     total_t0;
    unsigned                   processed_entries = 0u;
    int                        synthetic_disk_image_only = 0;
    int                        probed_disk_archive = 0;
    int                        allow_file_unarchive = 1;
    int                        allow_disk_unarchive = 1;
    int                        treat_as_adf_image = 0;

    if (out_scanned_files)
        *out_scanned_files = 0;
    if (out_extract_errors)
        *out_extract_errors = 0;
    if (out_scan_errors)
        *out_scan_errors = 0;
    if (out_timing) {
        memset(out_timing, 0, sizeof(*out_timing));
    }

    if (source_len == 0u || !process_cb)
        return 0;
    if (!ptr_in_ram_range(source_ptr_68k, source_len))
        return 0;

    total_t0 = flow_archive_now_ms();

    if (options) {
        allow_file_unarchive = options->allow_file_unarchive ? 1 : 0;
        allow_disk_unarchive = options->allow_disk_unarchive ? 1 : 0;
    }

    treat_as_adf_image =
        force_adf_image || flow_path_has_adf_extension(display_path);
    if (treat_as_adf_image) {
        allow_disk_unarchive = 1;
    }
    if (!allow_file_unarchive && !allow_disk_unarchive) {
        if (out_timing)
            out_timing->total_ms = 0.0;
        return 1;
    }

    if (!treat_as_adf_image) {
        xad_recog_result_t recog_result;
        double             t0 = flow_archive_now_ms();

        memset(&recog_result, 0, sizeof(recog_result));
        if (xad_recog_file(source_ptr_68k, source_len, &recog_result) &&
            recog_result.valid && recog_result.recognized &&
            (recog_result.flags & XADCF_DISKARCHIVER) != 0u &&
            (recog_result.flags & XADCF_FILEARCHIVER) == 0u) {
            probed_disk_archive = 1;
        }
        if (out_timing)
            out_timing->list_probe_ms += flow_archive_now_ms() - t0;
    }

    if (treat_as_adf_image) {
        flow_adf_scan_bridge_ctx_t adf_ctx;
        double                     list_fill_ms = 0.0;
        double                     extract_total_ms = 0.0;
        double                     total_ms = 0.0;
        unsigned                   scanned_files = 0u;
        unsigned                   extract_errors = 0u;
        unsigned                   scan_errors = 0u;

        memset(&adf_ctx, 0, sizeof(adf_ctx));
        adf_ctx.process_cb = process_cb;
        adf_ctx.user_ctx = user_ctx;
        adf_ctx.scratch_ptr_68k = source_ptr_68k;
        adf_ctx.entry_number = 0u;

        if (!adf_scan_files_via_internal_adf(
                &g_ram[source_ptr_68k], source_len, flow_process_adf_internal_entry,
                &adf_ctx, &scanned_files, &extract_errors, &scan_errors,
                &list_fill_ms, &extract_total_ms, &total_ms)) {
            return 0;
        }

        if (out_scanned_files)
            *out_scanned_files = scanned_files;
        if (out_extract_errors)
            *out_extract_errors = extract_errors;
        if (out_scan_errors)
            *out_scan_errors = scan_errors;
        if (out_timing) {
            out_timing->list_probe_ms = 0.0;
            out_timing->list_fill_ms = list_fill_ms;
            out_timing->extract_total_ms = extract_total_ms;
            out_timing->scan_total_ms = total_ms - (list_fill_ms + extract_total_ms);
            if (out_timing->scan_total_ms < 0.0)
                out_timing->scan_total_ms = 0.0;
            out_timing->total_ms = total_ms;
        }
        return 1;
    }

    if (probed_disk_archive) {
        xad_file_entry_info_t disk_entry;
        uint32_t              extracted_ptr = 0;
        uint32_t              extracted_len = 0;
        double                extract_t0;

        if (!allow_disk_unarchive)
            return 0;

        memset(&disk_entry, 0, sizeof(disk_entry));
        disk_entry.entry_number = 1u;
        disk_entry.flags = FLOW_ARCHIVE_ENTRY_FLAG_DISK_IMAGE;
        snprintf(disk_entry.name, sizeof(disk_entry.name), "<disk-image>");

        if (out_scanned_files)
            *out_scanned_files = 1u;

        extract_t0 = flow_archive_now_ms();
        if (!xad_extract_file_entry_to_memory(
                source_ptr_68k, source_len, probe_path, disk_entry.entry_number,
                &extracted_ptr, &extracted_len, NULL, 0)) {
            if (out_extract_errors)
                *out_extract_errors = 1u;
            if (out_timing)
                out_timing->extract_total_ms += flow_archive_now_ms() - extract_t0;
            if (out_timing)
                out_timing->total_ms = flow_archive_now_ms() - total_t0;
            return 1;
        }
        if (out_timing)
            out_timing->extract_total_ms += flow_archive_now_ms() - extract_t0;

        if (!ptr_in_ram_range(extracted_ptr, extracted_len)) {
            if (out_scan_errors)
                *out_scan_errors = 1u;
            if (out_timing)
                out_timing->total_ms = flow_archive_now_ms() - total_t0;
            return 1;
        }

        {
            double scan_t0 = flow_archive_now_ms();
            if (!process_cb(&disk_entry, extracted_ptr, extracted_len, 1, user_ctx)) {
                if (out_scan_errors)
                    *out_scan_errors = 1u;
            }
            if (out_timing)
                out_timing->scan_total_ms += flow_archive_now_ms() - scan_t0;
        }

        if (out_timing)
            out_timing->total_ms = flow_archive_now_ms() - total_t0;
        return 1;
    }

    memset(&extract_session, 0, sizeof(extract_session));

    if (!xad_init_library())
        return 0;

    {
        double t0 = flow_archive_now_ms();
        if (!xad_open_file_extract_session(source_ptr_68k, source_len, probe_path,
                                           &extract_session)) {
            return 0;
        }
        if (out_timing)
            out_timing->list_probe_ms = flow_archive_now_ms() - t0;
    }

    if ((extract_session.used_diskinfo != 0u && !allow_disk_unarchive) ||
        (extract_session.used_diskinfo == 0u && !allow_file_unarchive)) {
        xad_close_file_extract_session(&extract_session);
        return 0;
    }

    {
        double t0 = flow_archive_now_ms();
        if (!xad_list_file_entries_from_session(&extract_session, NULL, 0,
                                                &entries_total)) {
            xad_close_file_extract_session(&extract_session);
            return 0;
        }
        if (out_timing)
            out_timing->list_fill_ms += flow_archive_now_ms() - t0;
    }

    if (entries_total == 0) {
        if (extract_session.used_diskinfo != 0u) {
            entries_total = 1u;
            synthetic_disk_image_only = 1;
        } else {
            xad_decrunch_result_t disk_result;
            xad_file_entry_info_t fallback_entry;

            xad_close_file_extract_session(&extract_session);
            memset(&disk_result, 0, sizeof(disk_result));
            if (allow_disk_unarchive &&
                xad_decrunch_buffer(source_ptr_68k, source_len, probe_path, NULL, 1u,
                                    NULL, &disk_result) &&
                disk_result.success && disk_result.used_disk_unarc &&
                ptr_in_ram_range(disk_result.output_ptr_68k,
                                 disk_result.output_len)) {
                memset(&fallback_entry, 0, sizeof(fallback_entry));
                fallback_entry.entry_number = 1u;
                fallback_entry.flags = FLOW_ARCHIVE_ENTRY_FLAG_DISK_IMAGE;
                fallback_entry.size = disk_result.output_len;
                snprintf(fallback_entry.name, sizeof(fallback_entry.name),
                         "<disk-image>");

                if (out_scanned_files)
                    *out_scanned_files = 1u;

                {
                    double scan_t0 = flow_archive_now_ms();
                    if (!process_cb(&fallback_entry, disk_result.output_ptr_68k,
                                    disk_result.output_len, 1, user_ctx)) {
                        if (out_scan_errors)
                            *out_scan_errors = 1u;
                    }
                    if (out_timing)
                        out_timing->scan_total_ms += flow_archive_now_ms() - scan_t0;
                }
            }
            if (out_timing)
                out_timing->total_ms = flow_archive_now_ms() - total_t0;
            return 1;
        }
    }

    entries = (xad_file_entry_info_t*)calloc(entries_total, sizeof(*entries));
    if (!entries) {
        xad_close_file_extract_session(&extract_session);
        return 0;
    }

    if (!synthetic_disk_image_only) {
        double t0 = flow_archive_now_ms();
        if (!xad_list_file_entries_from_session(&extract_session, entries,
                                                entries_total, &entries_total)) {
            xad_close_file_extract_session(&extract_session);
            free(entries);
            return 0;
        }
        if (out_timing)
            out_timing->list_fill_ms += flow_archive_now_ms() - t0;
    } else {
        memset(&entries[0], 0, sizeof(entries[0]));
        entries[0].entry_number = 1u;
        entries[0].flags = FLOW_ARCHIVE_ENTRY_FLAG_DISK_IMAGE;
        snprintf(entries[0].name, sizeof(entries[0].name), "<disk-image>");
    }

    for (i = 0; i < entries_total; i++) {
        uint32_t extracted_ptr = 0;
        uint32_t extracted_len = 0;
        int      used_fallback_extract = 0;
        double   extract_t0;

        if (extract_session.used_diskinfo != 0u &&
            flow_archive_is_disk_image_name(entries[i].name)) {
            entries[i].flags |= FLOW_ARCHIVE_ENTRY_FLAG_DISK_IMAGE;
        }
        if ((entries[i].flags & FLOW_ARCHIVE_ENTRY_FLAG_DIRECTORY) != 0u)
            continue;
        if (out_scanned_files)
            (*out_scanned_files)++;
        processed_entries++;

        extract_t0 = flow_archive_now_ms();
        if (!xad_extract_file_entry_from_session(&extract_session,
                                                 entries[i].entry_number,
                                                 &extracted_ptr, &extracted_len)) {
            if (!xad_extract_file_entry_to_memory(
                    source_ptr_68k, source_len, probe_path, entries[i].entry_number,
                    &extracted_ptr, &extracted_len, NULL, 0)) {
                if (out_extract_errors)
                    (*out_extract_errors)++;
                continue;
            }
            used_fallback_extract = 1;
        }
        if (out_timing)
            out_timing->extract_total_ms += flow_archive_now_ms() - extract_t0;

        if (!ptr_in_ram_range(extracted_ptr, extracted_len)) {
            if (out_scan_errors)
                (*out_scan_errors)++;
            continue;
        }

        {
            double scan_t0 = flow_archive_now_ms();
            if (!process_cb(&entries[i], extracted_ptr, extracted_len,
                            used_fallback_extract, user_ctx)) {
                if (out_scan_errors)
                    (*out_scan_errors)++;
            }
            if (out_timing)
                out_timing->scan_total_ms += flow_archive_now_ms() - scan_t0;
        }
    }

    if (processed_entries == 0u && extract_session.used_diskinfo != 0u) {
        xad_file_entry_info_t fallback_entry;
        uint32_t              extracted_ptr = 0;
        uint32_t              extracted_len = 0;
        int                   used_fallback_extract = 0;
        double                extract_t0 = flow_archive_now_ms();

        memset(&fallback_entry, 0, sizeof(fallback_entry));
        fallback_entry.entry_number = 1u;
        fallback_entry.flags = FLOW_ARCHIVE_ENTRY_FLAG_DISK_IMAGE;
        snprintf(fallback_entry.name, sizeof(fallback_entry.name), "<disk-image>");

        if (out_scanned_files)
            (*out_scanned_files)++;

        if (!xad_extract_file_entry_from_session(&extract_session,
                                                 fallback_entry.entry_number,
                                                 &extracted_ptr, &extracted_len)) {
            if (!xad_extract_file_entry_to_memory(
                    source_ptr_68k, source_len, probe_path,
                    fallback_entry.entry_number, &extracted_ptr, &extracted_len, NULL,
                    0)) {
                if (out_extract_errors)
                    (*out_extract_errors)++;
            } else {
                used_fallback_extract = 1;
            }
        }
        if (out_timing)
            out_timing->extract_total_ms += flow_archive_now_ms() - extract_t0;

        if (ptr_in_ram_range(extracted_ptr, extracted_len)) {
            double scan_t0 = flow_archive_now_ms();
            if (!process_cb(&fallback_entry, extracted_ptr, extracted_len,
                            used_fallback_extract, user_ctx)) {
                if (out_scan_errors)
                    (*out_scan_errors)++;
            }
            if (out_timing)
                out_timing->scan_total_ms += flow_archive_now_ms() - scan_t0;
        } else if (extracted_len != 0u && out_scan_errors) {
            (*out_scan_errors)++;
        }
    }

    if (processed_entries == 0u && allow_disk_unarchive) {
        xad_decrunch_result_t disk_result;
        xad_file_entry_info_t fallback_entry;

        memset(&disk_result, 0, sizeof(disk_result));
        if (xad_decrunch_buffer(source_ptr_68k, source_len, probe_path, NULL, 1u,
                                NULL, &disk_result) &&
            disk_result.success && disk_result.used_disk_unarc &&
            ptr_in_ram_range(disk_result.output_ptr_68k, disk_result.output_len)) {
            memset(&fallback_entry, 0, sizeof(fallback_entry));
            fallback_entry.entry_number = 1u;
            fallback_entry.flags = FLOW_ARCHIVE_ENTRY_FLAG_DISK_IMAGE;
            fallback_entry.size = disk_result.output_len;
            snprintf(fallback_entry.name, sizeof(fallback_entry.name),
                     "<disk-image>");

            if (out_scanned_files)
                (*out_scanned_files)++;

            {
                double scan_t0 = flow_archive_now_ms();
                if (!process_cb(&fallback_entry, disk_result.output_ptr_68k,
                                disk_result.output_len, 1, user_ctx)) {
                    if (out_scan_errors)
                        (*out_scan_errors)++;
                }
                if (out_timing)
                    out_timing->scan_total_ms += flow_archive_now_ms() - scan_t0;
            }
        }
    }

    xad_close_file_extract_session(&extract_session);
    free(entries);
    if (out_timing)
        out_timing->total_ms = flow_archive_now_ms() - total_t0;
    return 1;
}

int flow_scan_archive_entries_via_xad_ex(
    uint32_t source_ptr_68k, uint32_t source_len, const char* source_path,
    const flow_archive_scan_options_t* options,
    flow_archive_entry_process_cb_t process_cb, void* user_ctx,
    unsigned* out_scanned_files, unsigned* out_extract_errors,
    unsigned* out_scan_errors, flow_archive_scan_timing_t* out_timing) {
    return flow_scan_archive_entries_impl(
        source_ptr_68k, source_len, source_path, source_path, 0, options,
        process_cb, user_ctx, out_scanned_files, out_extract_errors,
        out_scan_errors, out_timing);
}

int flow_scan_archive_entries_via_memory_ex(
    uint32_t source_ptr_68k, uint32_t source_len, const char* display_path,
    int force_adf_image, const flow_archive_scan_options_t* options,
    flow_archive_entry_process_cb_t process_cb, void* user_ctx,
    unsigned* out_scanned_files, unsigned* out_extract_errors,
    unsigned* out_scan_errors, flow_archive_scan_timing_t* out_timing) {
    return flow_scan_archive_entries_impl(
        source_ptr_68k, source_len, display_path, NULL, force_adf_image, options,
        process_cb, user_ctx, out_scanned_files, out_extract_errors,
        out_scan_errors, out_timing);
}

int flow_scan_host_file_entries_via_xad_ex(
    const char* source_path, const flow_archive_scan_options_t* options,
    flow_archive_entry_process_cb_t process_cb, void* user_ctx,
    unsigned* out_scanned_files, unsigned* out_extract_errors,
    unsigned* out_scan_errors, flow_archive_scan_timing_t* out_timing) {
    unsigned char* host_buf = NULL;
    size_t         host_size = 0u;
    uint32_t       usable_limit = m68k_get_usable_memory_limit();
    int            ok;

    if (!source_path || !source_path[0])
        return 0;
    if (!flow_read_host_file(source_path, &host_buf, &host_size))
        return 0;
    if (EMU_FILE_INPUT_ADDR >= usable_limit ||
        host_size > (size_t)(usable_limit - EMU_FILE_INPUT_ADDR)) {
        free(host_buf);
        return 0;
    }

    if (host_size > 0u) {
        memcpy(&g_ram[EMU_FILE_INPUT_ADDR], host_buf, host_size);
    }
    free(host_buf);

    ok = flow_scan_archive_entries_impl(
        EMU_FILE_INPUT_ADDR, (uint32_t)host_size, source_path, source_path, 0,
        options, process_cb, user_ctx, out_scanned_files, out_extract_errors,
        out_scan_errors, out_timing);
    return ok;
}