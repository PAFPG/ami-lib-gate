#include "host_platform.h"
#include "bridge_utils.h"
#include "flow_output_utils.h"
#include "flow_path_utils.h"
#include "m68k.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

#include <stdio.h>
#include <string.h>

int32_t    svc_openlibrary(uint32_t name_68k, uint32_t ver);
int32_t    svc_allocmem(uint32_t size, uint32_t flags);
int32_t    svc_freemem(uint32_t addr);
static int call_xad_lvo(int32_t lvo, uint32_t d0, uint32_t d1, uint32_t a0,
                        uint32_t a1, uint32_t a2, uint32_t* out_d0,
                        uint32_t* out_a0);
int        xad_get_error_text(uint32_t err_code, char* out, size_t out_size);

uint32_t    g_xadmaster_base = 0;
static char g_xad_active_password[128];

void xad_set_password(const char* password) {
    size_t i = 0;
    g_xad_active_password[0] = 0;
    if (!password || !password[0])
        return;
    while (password[i] && i + 1 < sizeof(g_xad_active_password)) {
        g_xad_active_password[i] = password[i];
        i++;
    }
    g_xad_active_password[i] = 0;
}

enum
{
    XAD_UNARC_OUTPUT_LIMIT = 0x00200000u,
    TAG_USER = 0x80000000u,
    TAG_DONE = 0u,
    XAD_INSIZE = TAG_USER + 1u,
    XAD_INFILENAME = TAG_USER + 2u,
    XAD_INMEMORY = TAG_USER + 4u,
    XAD_INDISKARCHIVE = TAG_USER + 7u,
    XAD_PASSWORD = TAG_USER + 51u,
    XAD_OUTMEMORY = TAG_USER + 13u,
    XAD_OUTSIZE = TAG_USER + 10u,
    XAD_OUTFILEHANDLE = TAG_USER + 12u,
    XAD_OUTFILENAME = TAG_USER + 11u,
    XAD_ENTRYNUMBER = TAG_USER + 52u,
    XAD_LOWCYLINDER = TAG_USER + 57u,
    XAD_HIGHCYLINDER = TAG_USER + 58u,
    XAD_PROGRESSHOOK = TAG_USER + 53u,
    XAD_STARTCLIENT = TAG_USER + 180u,
    XAD_OVERWRITE = TAG_USER + 54u,
    XADOBJ_ARCHIVEINFO = 0x0001u
};

enum
{
    XAD_DUMP_SOURCE_NAME_ADDR = 0x00014980u,
    XAD_DUMP_SOURCE_NAME_CAPACITY = 0x100u,
    XAD_GETINFO_SOURCE_NAME_ADDR = 0x00014590u,
    XAD_GETINFO_SOURCE_NAME_CAPACITY = 0x70u,
    XAD_EXTRACT_PASSWORD_ADDR = 0x00014C80u,
    XAD_EXTRACT_PASSWORD_CAPACITY = 128u,
    XAD_PROBE_SOURCE_NAME_ADDR = 0x00014880u,
    XAD_PROBE_SOURCE_NAME_CAPACITY = 0xA0u,
    XAD_PROBE_PASSWORD_ADDR = 0x00014920u,
    XAD_PROBE_PASSWORD_CAPACITY = 128u,
    XAD_DISK_PASSWORD_ADDR = 0x000147C0u,
    XAD_DISK_PASSWORD_CAPACITY = 0x40u,
    XAD_DISK_SOURCE_NAME_ADDR = 0x00014720u,
    XAD_DISK_SOURCE_NAME_CAPACITY = 0xA0u
};

enum
{
    XADAI_OFF_FLAGS = 12,
    XADAI_OFF_INPOS = 24,
    XADAI_OFF_INSIZE = 28,
    XADAI_OFF_OUTPOS = 32,
    XADAI_OFF_OUTSIZE = 36,
    XADAI_OFF_FILEINFO = 40,
    XADAI_OFF_DISKINFO = 44,
    XADAI_OFF_CURFILE = 48,
    XADAI_OFF_CURDISK = 52,
    XADFI_OFF_NEXT = 0,
    XADFI_OFF_ENTRYNUMBER = 4,
    XADFI_OFF_FLAGS = 16,
    XADFI_OFF_FILENAME = 20,
    XADFI_OFF_PROTECTION = 28,
    XADFI_OFF_SIZE = 48,
    XADFI_OFF_CRUNCHSIZE = 56,
    XADFI_OFF_DATE = 64,
    XADDI_OFF_NEXT = 0,
    XADDI_OFF_ENTRYNUMBER = 4,
    XADDI_OFF_ENTRYINFO = 8,
    XADDI_OFF_FLAGS = 16,
    XADDI_OFF_SECTORSIZE = 20,
    XADDI_OFF_TOTALSECTORS = 24,
    XADDI_OFF_CYLINDERS = 28,
    XADDI_OFF_CYLSECTORS = 32,
    XADDI_OFF_HEADS = 36,
    XADDI_OFF_TRACKSECTORS = 40,
    XADDI_OFF_LOWCYL = 44,
    XADDI_OFF_HIGHCYL = 48,
    XADDI_OFF_DATAPOS = 64,
    XADCLIENT_OFF_NEXT = 0,
    XADDATE_OFF_MICROS = 0,
    XADDATE_OFF_YEAR = 4,
    XADDATE_OFF_MONTH = 8,
    XADDATE_OFF_DAY = 10,
    XADDATE_OFF_HOUR = 11,
    XADDATE_OFF_MINUTE = 12,
    XADDATE_OFF_SECOND = 13,
    XADFIF_CRYPTED = (1u << 0),
    XADFIF_DIRECTORY = (1u << 1),
    XADFIF_LINK = (1u << 2),
    XADFIF_INFOTEXT = (1u << 3),
    XADFIF_NODATE = (1u << 6),
    XADFIF_DELETED = (1u << 7),
    XADFIF_PARTIALFILE = (1u << 11),
    XADDIF_CRYPTED = (1u << 0),
    XADDIF_SECTORLABELS = (1u << 2),
    XADDIF_ENTRYMAYCHANGE = (1u << 4),
    XADAIF_FILEARCHIVE = (1u << 2),
    XADAIF_DISKARCHIVE = (1u << 3)
};

static uint32_t xad_align_down_4k(uint32_t value) { return value & ~0xFFFu; }

static uint32_t xad_align_up_4k(uint32_t value) {
    return (value + 0xFFFu) & ~0xFFFu;
}

static void xad_consider_output_window(uint32_t  window_base,
                                       uint32_t  window_limit,
                                       uint32_t  requested_size,
                                       uint32_t* best_addr,
                                       uint32_t* best_size) {
    uint32_t aligned_base;
    uint32_t aligned_limit;
    uint32_t available;
    uint32_t chosen_size;
    uint32_t chosen_addr;

    if (!best_addr || !best_size)
        return;

    aligned_base = xad_align_up_4k(window_base);
    aligned_limit = xad_align_down_4k(window_limit);
    if (aligned_limit <= aligned_base)
        return;

    available = aligned_limit - aligned_base;
    if (available == 0)
        return;

    chosen_size = requested_size;
    if (chosen_size == 0 || chosen_size > available)
        chosen_size = available;

    chosen_addr = aligned_limit - chosen_size;
    if (!m68k_is_legal_memory_range(chosen_addr, chosen_size))
        return;

    if (chosen_size > *best_size) {
        *best_addr = chosen_addr;
        *best_size = chosen_size;
    }
}

static int xad_choose_output_buffer(uint32_t source_ptr_68k,
                                    uint32_t source_len,
                                    uint32_t requested_size, uint32_t* out_addr,
                                    uint32_t* out_size) {
    uint32_t usable_limit;
    uint32_t reserved_floor;
    uint32_t best_addr = 0;
    uint32_t best_size = 0;
    uint64_t source_end_64;
    uint32_t source_end;

    if (!out_addr || !out_size || requested_size == 0)
        return 0;

    usable_limit = m68k_get_usable_memory_limit();
    if (usable_limit <= AMIGA_PRIMARY_AUTOCONFIG_BASE)
        return 0;

    reserved_floor = m68k_get_heap_end();
    if (g_hunk_load_end > reserved_floor)
        reserved_floor = g_hunk_load_end;
    if (reserved_floor < AMIGA_PRIMARY_AUTOCONFIG_BASE)
        reserved_floor = AMIGA_PRIMARY_AUTOCONFIG_BASE;
    reserved_floor = xad_align_up_4k(reserved_floor);

    if (source_ptr_68k != 0 && source_len != 0 &&
        m68k_is_legal_memory_range(source_ptr_68k, source_len)) {
        source_end_64 = (uint64_t)source_ptr_68k + (uint64_t)source_len;
        source_end =
            (source_end_64 > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)source_end_64;

        if (source_end < usable_limit) {
            xad_consider_output_window(source_end, usable_limit, requested_size,
                                       &best_addr, &best_size);
        }
        if (source_ptr_68k > reserved_floor) {
            xad_consider_output_window(reserved_floor, source_ptr_68k, requested_size,
                                       &best_addr, &best_size);
        }
    } else {
        xad_consider_output_window(reserved_floor, usable_limit, requested_size,
                                   &best_addr, &best_size);
    }

    if (best_size == 0)
        return 0;

    *out_addr = best_addr;
    *out_size = best_size;
    return 1;
}

static void xad_append_attr_token(char* out, size_t out_size,
                                  const char* token) {
    size_t len;
    if (!out || out_size == 0 || !token || !token[0])
        return;
    len = strlen(out);
    if (len > 0 && len + 1 < out_size) {
        out[len++] = ',';
        out[len] = 0;
    }
    if (len < out_size - 1) {
        snprintf(out + len, out_size - len, "%s", token);
    }
}

static const char* xad_entry_attr_color(const char* attrs) {
    if (!attrs || !attrs[0])
        return "";
    if (strstr(attrs, "disk") != NULL)
        return FLOW_CLR_BLUE;
    if (strstr(attrs, "dir") != NULL)
        return FLOW_CLR_GREEN;
    if (strstr(attrs, "lnk") != NULL)
        return FLOW_CLR_MAGENTA;
    if (strstr(attrs, "enc") != NULL)
        return FLOW_CLR_YELLOW;
    return flow_table_semantic_color(attrs);
}

static void xad_format_amiga_protection(uint32_t protection, char* out,
                                        size_t out_size) {
    if (!out || out_size == 0)
        return;
    if (out_size < 9) {
        out[0] = 0;
        return;
    }

    /* Amiga protection uses direct bits for HSPA, but inverted bits for RWED. */
    out[0] = (protection & (1u << 7)) != 0u ? 'H' : '-';
    out[1] = (protection & (1u << 6)) != 0u ? 'S' : '-';
    out[2] = (protection & (1u << 5)) != 0u ? 'P' : '-';
    out[3] = (protection & (1u << 4)) != 0u ? 'A' : '-';
    out[4] = (protection & (1u << 3)) == 0u ? 'R' : '-';
    out[5] = (protection & (1u << 2)) == 0u ? 'W' : '-';
    out[6] = (protection & (1u << 1)) == 0u ? 'E' : '-';
    out[7] = (protection & (1u << 0)) == 0u ? 'D' : '-';
    out[8] = 0;
}

static void xad_format_date(uint32_t xad_date_ptr, char* out, size_t out_size) {
    uint32_t micros;
    int32_t  year;
    uint8_t  month;
    uint8_t  day;
    uint8_t  hour;
    uint8_t  minute;
    uint8_t  second;
    if (!out || out_size == 0)
        return;
    out[0] = 0;
    if (!ptr_in_ram_range(xad_date_ptr, 14)) {
        snprintf(out, out_size, "-");
        return;
    }
    micros = m68k_mem_rd32be_at(xad_date_ptr + XADDATE_OFF_MICROS);
    year = (int32_t)m68k_mem_rd32be_at(xad_date_ptr + XADDATE_OFF_YEAR);
    month = g_ram[xad_date_ptr + XADDATE_OFF_MONTH];
    day = g_ram[xad_date_ptr + XADDATE_OFF_DAY];
    hour = g_ram[xad_date_ptr + XADDATE_OFF_HOUR];
    minute = g_ram[xad_date_ptr + XADDATE_OFF_MINUTE];
    second = g_ram[xad_date_ptr + XADDATE_OFF_SECOND];
    if (micros > 999999u || year <= 0 || month == 0 || month > 12 || day == 0 ||
        day > 31 || hour > 23 || minute > 59 || second > 59) {
        snprintf(out, out_size, "-");
        return;
    }
    snprintf(out, out_size, "%04d-%02u-%02u %02u:%02u:%02u", (int)year,
             (unsigned)month, (unsigned)day, (unsigned)hour, (unsigned)minute,
             (unsigned)second);
}

static void xad_print_entries_table_header(const char* title) {
    if (title && title[0])
        printf("%s\n", title);
    flow_table_print_border_pipe();
    printf(" %-8s ", "EntryID");
    flow_table_print_border_pipe();
    printf(" %-44s ", "Name");
    flow_table_print_border_pipe();
    printf(" %-12s ", "Size");
    flow_table_print_border_pipe();
    printf(" %-18s ", "Attributes");
    flow_table_print_border_pipe();
    printf(" %-19s ", "Date");
    flow_table_print_border_pipe();
    putchar('\n');
    flow_table_print_border_rule(
        "|----------|----------------------------------------------|--"
        "------------|--------------------|---------------------|");
}

static void xad_print_entries_table_row(const char* entry_id, const char* name,
                                        const char* attrs, const char* size_txt,
                                        const char* date_txt) {
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left_colored(entry_id ? entry_id : "-", 8,
                                       FLOW_CLR_BRIGHT_BLUE);
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left_colored(name ? name : "<none>", 44,
                                       flow_table_name_color());
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left_colored(size_txt ? size_txt : "-", 12,
                                       FLOW_CLR_GRAY);
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left_colored(attrs ? attrs : "-", 18,
                                       xad_entry_attr_color(attrs));
    putchar(' ');
    flow_table_print_border_pipe();
    putchar(' ');
    flow_print_table_cell_left_colored(date_txt ? date_txt : "-", 19,
                                       FLOW_CLR_GRAY);
    putchar(' ');
    flow_table_print_border_pipe();
    putchar('\n');
}

static uint32_t xad_print_file_entries_table(uint32_t    file_info_ptr,
                                             const char* title) {
    uint32_t node = file_info_ptr;
    uint32_t file_count = 0;
    unsigned guard = 0;
    int      header_printed = 0;

    while (ptr_in_ram_range(node, 60) && guard < 4096u) {
        uint32_t next = m68k_mem_rd32be_at(node + XADFI_OFF_NEXT);
        uint32_t entry = m68k_mem_rd32be_at(node + XADFI_OFF_ENTRYNUMBER);
        uint32_t flags = m68k_mem_rd32be_at(node + XADFI_OFF_FLAGS);
        uint32_t protection = m68k_mem_rd32be_at(node + XADFI_OFF_PROTECTION);
        uint32_t size = m68k_mem_rd32be_at(node + XADFI_OFF_SIZE);
        uint32_t fname_ptr = m68k_mem_rd32be_at(node + XADFI_OFF_FILENAME);
        uint32_t date_ptr = node + XADFI_OFF_DATE;
        char     fname[192];
        char     attrs[96];
        char     entry_id[16];
        char     date_txt[32];
        char     size_txt[32];

        fname[0] = 0;
        attrs[0] = 0;
        if (ptr_in_ram_range(fname_ptr, 1)) {
            read_68k_cstr_safe(fname_ptr, fname, sizeof(fname));
        }

        if ((flags & XADFIF_LINK) != 0u)
            xad_append_attr_token(attrs, sizeof(attrs), "lnk");
        if ((flags & XADFIF_CRYPTED) != 0u)
            xad_append_attr_token(attrs, sizeof(attrs), "enc");
        if ((flags & XADFIF_DELETED) != 0u)
            xad_append_attr_token(attrs, sizeof(attrs), "del");
        if ((flags & XADFIF_PARTIALFILE) != 0u)
            xad_append_attr_token(attrs, sizeof(attrs), "part");
        if ((flags & XADFIF_INFOTEXT) != 0u)
            xad_append_attr_token(attrs, sizeof(attrs), "info");
        {
            char prot[16];
            xad_format_amiga_protection(protection, prot, sizeof(prot));
            xad_append_attr_token(attrs, sizeof(attrs), prot);
        }

        if (!header_printed) {
            xad_print_entries_table_header(title);
            header_printed = 1;
        }

        if ((flags & XADFIF_NODATE) != 0u) {
            snprintf(date_txt, sizeof(date_txt), "-");
        } else {
            xad_format_date(date_ptr, date_txt, sizeof(date_txt));
        }
        snprintf(entry_id, sizeof(entry_id), "%u", (unsigned)entry);
        if ((flags & XADFIF_DIRECTORY) != 0u) {
            snprintf(size_txt, sizeof(size_txt), "<DIR>");
        } else {
            snprintf(size_txt, sizeof(size_txt), "%u", (unsigned)size);
        }
        xad_print_entries_table_row(entry_id, fname[0] ? fname : "<none>", attrs,
                                    size_txt, date_txt);

        file_count++;

        if (next == 0 || next == node)
            break;
        node = next;
        guard++;
    }

    return file_count;
}

static uint32_t xad_print_disk_entries_table(uint32_t    disk_info_ptr,
                                             const char* title) {
    uint32_t node = disk_info_ptr;
    uint32_t disk_count = 0;
    unsigned guard = 0;
    int      header_printed = 0;

    while (ptr_in_ram_range(node, 68) && guard < 1024u) {
        uint32_t next = m68k_mem_rd32be_at(node + XADDI_OFF_NEXT);
        uint32_t entry = m68k_mem_rd32be_at(node + XADDI_OFF_ENTRYNUMBER);
        uint32_t flags = m68k_mem_rd32be_at(node + XADDI_OFF_FLAGS);
        uint32_t sector_size = m68k_mem_rd32be_at(node + XADDI_OFF_SECTORSIZE);
        uint32_t total_sectors = m68k_mem_rd32be_at(node + XADDI_OFF_TOTALSECTORS);
        uint32_t entry_info_ptr = m68k_mem_rd32be_at(node + XADDI_OFF_ENTRYINFO);
        uint64_t total_size = (uint64_t)sector_size * (uint64_t)total_sectors;
        char     attrs[96];
        char     entry_id[16];
        char     size_txt[32];
        char     entry_name[192];

        attrs[0] = 0;
        entry_name[0] = 0;
        if (ptr_in_ram_range(entry_info_ptr, 1)) {
            read_68k_cstr_safe(entry_info_ptr, entry_name, sizeof(entry_name));
        }

        xad_append_attr_token(attrs, sizeof(attrs), "disk");
        if ((flags & XADDIF_CRYPTED) != 0u)
            xad_append_attr_token(attrs, sizeof(attrs), "enc");
        if ((flags & XADDIF_SECTORLABELS) != 0u)
            xad_append_attr_token(attrs, sizeof(attrs), "labels");
        if ((flags & XADDIF_ENTRYMAYCHANGE) != 0u)
            xad_append_attr_token(attrs, sizeof(attrs), "chg");

        if (!header_printed) {
            xad_print_entries_table_header(title);
            header_printed = 1;
        }

        snprintf(entry_id, sizeof(entry_id), "%u", (unsigned)entry);
        snprintf(size_txt, sizeof(size_txt), "%llu",
                 (unsigned long long)total_size);
        xad_print_entries_table_row(entry_id,
                                    entry_name[0] ? entry_name : "<disk-image>",
                                    attrs, size_txt, "-");

        disk_count++;
        if (next == 0 || next == node)
            break;
        node = next;
        guard++;
    }

    return disk_count;
}

int xad_dump_archive_info(uint32_t source_ptr_68k, uint32_t source_len,
                          const char* source_path, int verbose_output) {
    uint32_t ai_ptr = 0;
    uint32_t getinfo_rc = 0xFFFFFFFFu;
    uint32_t diskinfo_rc = 0xFFFFFFFFu;
    uint32_t tags_ptr = 0x00014900u;
    uint32_t disk_select_tags_ptr = 0x00014A80u;
    uint32_t diskinfo_tags_ptr = 0x00014AC0u;
    uint32_t source_name_ptr = 0;
    uint32_t ai_flags = 0;
    uint32_t file_info_ptr = 0;
    uint32_t disk_info_ptr = 0;
    uint32_t ai_client_ptr = 0;
    char     err_txt[128];
    uint32_t file_count = 0;
    uint32_t disk_count = 0;
    int      info_loaded = 0;

    err_txt[0] = 0;

    if (source_ptr_68k == 0 || source_len == 0 ||
        !ptr_in_ram_range(source_ptr_68k, source_len)) {
        fprintf(stderr, "[xad][info] invalid input range\n");
        return 0;
    }

    if (!g_xadmaster_base && !xad_init_library()) {
        fprintf(stderr, "[xad][info] xadmaster init failed\n");
        return 0;
    }

    if (!call_xad_lvo(XAD_LVO_ALLOC_OBJECT, XADOBJ_ARCHIVEINFO, 0, 0, 0, 0,
                      &ai_ptr, NULL) ||
        !ptr_in_ram_range(ai_ptr, 64)) {
        fprintf(stderr, "[xad][info] xadAllocObject failed\n");
        return 0;
    }

    if (!ptr_in_ram_range(tags_ptr, 40) ||
        !ptr_in_ram_range(disk_select_tags_ptr, 40) ||
        !ptr_in_ram_range(diskinfo_tags_ptr, 40)) {
        (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
        fprintf(stderr, "[xad][info] internal tags range invalid\n");
        return 0;
    }

    if (source_path && source_path[0]) {
        source_name_ptr = write_68k_cstr_limited(
            XAD_DUMP_SOURCE_NAME_ADDR, XAD_DUMP_SOURCE_NAME_CAPACITY, source_path);
    }

    if (source_name_ptr) {
        m68k_mem_wr32be_at(tags_ptr + 0, XAD_INFILENAME);
        m68k_mem_wr32be_at(tags_ptr + 4, source_name_ptr);
        m68k_mem_wr32be_at(tags_ptr + 8, TAG_DONE);
        m68k_mem_wr32be_at(tags_ptr + 12, 0);
    } else {
        m68k_mem_wr32be_at(tags_ptr + 0, XAD_INMEMORY);
        m68k_mem_wr32be_at(tags_ptr + 4, source_ptr_68k);
        m68k_mem_wr32be_at(tags_ptr + 8, XAD_INSIZE);
        m68k_mem_wr32be_at(tags_ptr + 12, source_len);
        m68k_mem_wr32be_at(tags_ptr + 16, TAG_DONE);
        m68k_mem_wr32be_at(tags_ptr + 20, 0);
    }

    if (!call_xad_lvo(XAD_LVO_GET_INFO, 0, 0, ai_ptr, tags_ptr, 0, &getinfo_rc,
                      NULL)) {
        (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
        fprintf(stderr, "[xad][info] xadGetInfo transport failed\n");
        return 0;
    }

    if (getinfo_rc != 0) {
        if (verbose_output) {
            if (xad_get_error_text(getinfo_rc, err_txt, sizeof(err_txt)) &&
                err_txt[0]) {
                fprintf(stderr,
                        "[xad][info] xadGetInfo failed: %s (trying xadGetDiskInfo)\n",
                        err_txt);
            } else {
                fprintf(
                    stderr,
                    "[xad][info] xadGetInfo failed: rc=%u (trying xadGetDiskInfo)\n",
                    (unsigned)getinfo_rc);
            }
        }

        (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
        ai_ptr = 0;

        if (!call_xad_lvo(XAD_LVO_ALLOC_OBJECT, XADOBJ_ARCHIVEINFO, 0, 0, 0, 0,
                          &ai_ptr, NULL) ||
            !ptr_in_ram_range(ai_ptr, 64)) {
            fprintf(stderr,
                    "[xad][info] xadAllocObject failed for diskinfo fallback\n");
            return 0;
        }

        if (!call_xad_lvo(XAD_LVO_GET_DISK_INFO, 0, 0, ai_ptr, tags_ptr, 0,
                          &diskinfo_rc, NULL)) {
            (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
            fprintf(stderr, "[xad][info] xadGetDiskInfo transport failed\n");
            return 0;
        }

        if (diskinfo_rc != 0) {
            if (xad_get_error_text(diskinfo_rc, err_txt, sizeof(err_txt)) &&
                err_txt[0]) {
                fprintf(stderr, "[xad][info] xadGetDiskInfo failed: %s\n", err_txt);
            } else {
                fprintf(stderr, "[xad][info] xadGetDiskInfo failed: rc=%u\n",
                        (unsigned)diskinfo_rc);
            }
            (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
            return 0;
        }

        info_loaded = 1;
    } else {
        info_loaded = 1;
    }

    ai_flags = m68k_mem_rd32be_at(ai_ptr + XADAI_OFF_FLAGS);
    file_info_ptr = m68k_mem_rd32be_at(ai_ptr + XADAI_OFF_FILEINFO);
    disk_info_ptr = m68k_mem_rd32be_at(ai_ptr + XADAI_OFF_DISKINFO);
    ai_client_ptr = m68k_mem_rd32be_at(ai_ptr + 0);

    if (verbose_output) {
        printf("XAD info\n");
        printf("- ai: 0x%08X\n", (unsigned)ai_ptr);
        printf("- ai_client: 0x%08X\n", (unsigned)ai_client_ptr);
        printf("- ai_flags: 0x%08X\n", (unsigned)ai_flags);
        printf("- ai_fileinfo: 0x%08X\n", (unsigned)file_info_ptr);
        printf("- ai_diskinfo: 0x%08X\n", (unsigned)disk_info_ptr);
    }

    disk_count = xad_print_disk_entries_table(
        disk_info_ptr, verbose_output ? "Disk entries" : NULL);
    file_count = xad_print_file_entries_table(
        file_info_ptr, verbose_output ? "File entries" : NULL);

    if (getinfo_rc != 0 && ptr_in_ram_range(file_info_ptr, 8)) {
        uint32_t first_client_ptr = ai_client_ptr;
        uint32_t start_client = 0;
        uint32_t fs_guard = 0;
        uint32_t fs_file_total = file_count;
        uint32_t fs_total = 1;
        uint32_t fs_extra_found = 0;

        if (first_client_ptr && !ptr_in_ram_range(first_client_ptr, 28) &&
            first_client_ptr < (RAM_SIZE >> 2)) {
            uint32_t aptr = first_client_ptr << 2;
            if (ptr_in_ram_range(aptr, 28))
                first_client_ptr = aptr;
        }
        if (ptr_in_ram_range(first_client_ptr, 28)) {
            start_client = m68k_mem_rd32be_at(first_client_ptr + XADCLIENT_OFF_NEXT);
        }

        while (start_client && fs_guard < 16u) {
            uint32_t fs_ai = 0;
            uint32_t fs_diskinfo_rc = 0xFFFFFFFFu;
            uint32_t fs_client_ptr = 0;
            uint32_t fs_next_client_ptr = 0;
            uint32_t fs_file_info_ptr = 0;
            uint32_t fs_file_count = 0;
            uint32_t fs_name_ptr = 0;
            char     fs_name[192];
            char     section_title[256];

            if (source_name_ptr) {
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 0, XAD_INFILENAME);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 4, source_name_ptr);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 8, XAD_STARTCLIENT);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 12, start_client);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 16, TAG_DONE);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 20, 0);
            } else {
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 0, XAD_INMEMORY);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 4, source_ptr_68k);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 8, XAD_INSIZE);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 12, source_len);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 16, XAD_STARTCLIENT);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 20, start_client);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 24, TAG_DONE);
                m68k_mem_wr32be_at(diskinfo_tags_ptr + 28, 0);
            }

            if (!call_xad_lvo(XAD_LVO_ALLOC_OBJECT, XADOBJ_ARCHIVEINFO, 0, 0, 0, 0,
                              &fs_ai, NULL) ||
                !ptr_in_ram_range(fs_ai, 64)) {
                break;
            }

            if (!call_xad_lvo(XAD_LVO_GET_DISK_INFO, 0, 0, fs_ai, diskinfo_tags_ptr,
                              0, &fs_diskinfo_rc, NULL)) {
                (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, fs_ai, 0, 0, NULL, NULL);
                break;
            }

            if (fs_diskinfo_rc != 0) {
                (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, fs_ai, 0, 0, NULL, NULL);
                break;
            }

            if (!fs_extra_found) {
                printf("Additional filesystem contents\n");
            }
            fs_extra_found = 1;

            fs_client_ptr = m68k_mem_rd32be_at(fs_ai + 0);
            fs_file_info_ptr = m68k_mem_rd32be_at(fs_ai + XADAI_OFF_FILEINFO);
            if (fs_client_ptr && !ptr_in_ram_range(fs_client_ptr, 28) &&
                fs_client_ptr < (RAM_SIZE >> 2)) {
                uint32_t aptr = fs_client_ptr << 2;
                if (ptr_in_ram_range(aptr, 28))
                    fs_client_ptr = aptr;
            }

            fs_name[0] = 0;
            if (ptr_in_ram_range(fs_client_ptr, 28)) {
                fs_name_ptr = m68k_mem_rd32be_at(fs_client_ptr + 24);
                if (ptr_in_ram_range(fs_name_ptr, 1)) {
                    read_68k_cstr_safe(fs_name_ptr, fs_name, sizeof(fs_name));
                }
                fs_next_client_ptr =
                    m68k_mem_rd32be_at(fs_client_ptr + XADCLIENT_OFF_NEXT);
            }

            printf("- fs[%u] client=0x%08X name=%s\n", (unsigned)fs_total,
                   (unsigned)fs_client_ptr, fs_name[0] ? fs_name : "<filesystem>");

            snprintf(section_title, sizeof(section_title),
                     "Filesystem [%u] entries: %s", (unsigned)fs_total,
                     fs_name[0] ? fs_name : "<filesystem>");
            fs_file_count =
                xad_print_file_entries_table(fs_file_info_ptr, section_title);
            fs_file_total += fs_file_count;
            fs_total++;

            (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, fs_ai, 0, 0, NULL, NULL);
            (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, fs_ai, 0, 0, NULL, NULL);

            if (fs_next_client_ptr == 0 || fs_next_client_ptr == start_client ||
                fs_next_client_ptr == fs_client_ptr) {
                break;
            }
            start_client = fs_next_client_ptr;
            fs_guard++;
        }

        if (fs_extra_found) {
            printf("- filesystems_total: %u\n", (unsigned)fs_total);
            printf("- filesystem_file_entries_total: %u\n", (unsigned)fs_file_total);
        }
    }

    if (disk_count > 0) {
        uint32_t disk_node = disk_info_ptr;
        uint32_t disk_guard = 0;
        uint32_t fs_file_total = 0;
        uint32_t fs_count = 0;

        printf("Disk filesystem contents\n");
        while (ptr_in_ram_range(disk_node, 68) && disk_guard < 1024u) {
            uint32_t disk_entry =
                m68k_mem_rd32be_at(disk_node + XADDI_OFF_ENTRYNUMBER);
            uint32_t disk_next = m68k_mem_rd32be_at(disk_node + XADDI_OFF_NEXT);
            uint32_t start_client = 0;
            uint32_t fs_guard = 0;

            if (source_name_ptr) {
                m68k_mem_wr32be_at(disk_select_tags_ptr + 0, XAD_INFILENAME);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 4, source_name_ptr);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 8, XAD_ENTRYNUMBER);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 12, disk_entry);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 16, TAG_DONE);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 20, 0);
            } else {
                m68k_mem_wr32be_at(disk_select_tags_ptr + 0, XAD_INMEMORY);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 4, source_ptr_68k);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 8, XAD_INSIZE);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 12, source_len);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 16, XAD_ENTRYNUMBER);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 20, disk_entry);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 24, TAG_DONE);
                m68k_mem_wr32be_at(disk_select_tags_ptr + 28, 0);
            }

            while (fs_guard < 16u) {
                uint32_t fs_ai = 0;
                uint32_t diskinfo_rc = 0xFFFFFFFFu;
                uint32_t fs_client_ptr = 0;
                uint32_t fs_next_client_ptr = 0;
                uint32_t fs_file_info_ptr = 0;
                char     fs_name[192];
                uint32_t fs_name_ptr = 0;
                uint32_t fs_file_count = 0;
                char     section_title[256];

                if (start_client) {
                    m68k_mem_wr32be_at(diskinfo_tags_ptr + 0, XAD_INDISKARCHIVE);
                    m68k_mem_wr32be_at(diskinfo_tags_ptr + 4, disk_select_tags_ptr);
                    m68k_mem_wr32be_at(diskinfo_tags_ptr + 8, XAD_STARTCLIENT);
                    m68k_mem_wr32be_at(diskinfo_tags_ptr + 12, start_client);
                    m68k_mem_wr32be_at(diskinfo_tags_ptr + 16, TAG_DONE);
                    m68k_mem_wr32be_at(diskinfo_tags_ptr + 20, 0);
                } else {
                    m68k_mem_wr32be_at(diskinfo_tags_ptr + 0, XAD_INDISKARCHIVE);
                    m68k_mem_wr32be_at(diskinfo_tags_ptr + 4, disk_select_tags_ptr);
                    m68k_mem_wr32be_at(diskinfo_tags_ptr + 8, TAG_DONE);
                    m68k_mem_wr32be_at(diskinfo_tags_ptr + 12, 0);
                }

                if (!call_xad_lvo(XAD_LVO_ALLOC_OBJECT, XADOBJ_ARCHIVEINFO, 0, 0, 0, 0,
                                  &fs_ai, NULL) ||
                    !ptr_in_ram_range(fs_ai, 64)) {
                    break;
                }

                if (!call_xad_lvo(XAD_LVO_GET_DISK_INFO, 0, 0, fs_ai, diskinfo_tags_ptr,
                                  0, &diskinfo_rc, NULL)) {
                    (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, fs_ai, 0, 0, NULL,
                                       NULL);
                    break;
                }

                if (diskinfo_rc != 0) {
                    (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, fs_ai, 0, 0, NULL,
                                       NULL);
                    if (fs_guard == 0u) {
                        printf("- disk_entry=%u filesystem=<none>\n", (unsigned)disk_entry);
                    }
                    break;
                }

                fs_client_ptr = m68k_mem_rd32be_at(fs_ai + 0);
                fs_file_info_ptr = m68k_mem_rd32be_at(fs_ai + XADAI_OFF_FILEINFO);
                if (fs_client_ptr && !ptr_in_ram_range(fs_client_ptr, 28) &&
                    fs_client_ptr < (RAM_SIZE >> 2)) {
                    uint32_t aptr = fs_client_ptr << 2;
                    if (ptr_in_ram_range(aptr, 28))
                        fs_client_ptr = aptr;
                }

                fs_name[0] = 0;
                if (ptr_in_ram_range(fs_client_ptr, 28)) {
                    fs_name_ptr = m68k_mem_rd32be_at(fs_client_ptr + 24);
                    if (ptr_in_ram_range(fs_name_ptr, 1)) {
                        read_68k_cstr_safe(fs_name_ptr, fs_name, sizeof(fs_name));
                    }
                    fs_next_client_ptr =
                        m68k_mem_rd32be_at(fs_client_ptr + XADCLIENT_OFF_NEXT);
                }

                snprintf(section_title, sizeof(section_title),
                         "Disk entry %u, filesystem %u: %s", (unsigned)disk_entry,
                         (unsigned)fs_guard, fs_name[0] ? fs_name : "<filesystem>");
                fs_file_count =
                    xad_print_file_entries_table(fs_file_info_ptr, section_title);
                fs_file_total += fs_file_count;
                fs_count++;

                (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, fs_ai, 0, 0, NULL, NULL);
                (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, fs_ai, 0, 0, NULL, NULL);

                if (fs_next_client_ptr == 0 || fs_next_client_ptr == start_client ||
                    fs_next_client_ptr == fs_client_ptr) {
                    break;
                }
                start_client = fs_next_client_ptr;
                fs_guard++;
            }

            if (disk_next == 0 || disk_next == disk_node)
                break;
            disk_node = disk_next;
            disk_guard++;
        }

        printf("- disk_filesystems_total: %u\n", (unsigned)fs_count);
        printf("- disk_fs_file_entries_total: %u\n", (unsigned)fs_file_total);
    }

    if (info_loaded) {
        (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai_ptr, 0, 0, NULL, NULL);
    }
    (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
    return 1;
}

static int call_xad_lvo(int32_t lvo, uint32_t d0, uint32_t d1, uint32_t a0,
                        uint32_t a1, uint32_t a2, uint32_t* out_d0,
                        uint32_t* out_a0) {
    uint32_t          exec_at = EXEC_TRAMPOLINE_XAD_LVO;
    uint8_t*          p = &g_ram[exec_at];
    bridge_ctrl_ctx_t saved;
    bridge_stop_ctx_t outer_stop;
    int16_t           disp = (int16_t)lvo;
    unsigned          cycles_per_step = BRIDGE_CYCLES_PER_STEP_DEFAULT;
    int               is_unarc_lvo = (lvo == XAD_LVO_DISK_UNARC || lvo == XAD_LVO_FILE_UNARC ||
                        lvo == XAD_LVO_DISK_FILE_UNARC);
    int               is_diskinfo_lvo = (lvo == XAD_LVO_GET_DISK_INFO);
    unsigned          max_steps = (lvo == XAD_LVO_RECOG_FILE) ? BRIDGE_MAX_STEPS_XAD_RECOG
                                  : is_diskinfo_lvo           ? BRIDGE_MAX_STEPS_XAD_DISKINFO
                                  : is_unarc_lvo              ? BRIDGE_MAX_STEPS_XAD_UNARC_IDLE
                                                              : BRIDGE_MAX_STEPS_XAD_DEFAULT;
    unsigned          idle_steps = 0;
    uint32_t          progress_heartbeat = g_xad_progress_heartbeat;
    uint32_t          activity_epoch;
    unsigned          step;

    max_steps = bridge_steps_from_override_or_steps(g_max_cycles_override,
                                                    max_steps, cycles_per_step);

    p[0] = 0x4E;
    p[1] = 0xAE;
    p[2] = (disp >> 8) & 0xFF;
    p[3] = disp & 0xFF;
    bridge_write_stop_marker(p, 4u);
    bridge_save_stop_ctx(&outer_stop);

    g_exec_stop_pc = exec_at + 4;
    g_exec_stop_hits = 0;
    g_exec_stop_last_hit_pc = 0;

    bridge_save_ctrl_ctx(&saved);

    m68k_set_reg(M68K_REG_D0, d0);
    m68k_set_reg(M68K_REG_D1, d1);
    m68k_set_reg(M68K_REG_A0, a0);
    m68k_set_reg(M68K_REG_A1, a1);
    m68k_set_reg(M68K_REG_A2, a2);
    m68k_set_reg(M68K_REG_A6, g_xadmaster_base);
    if (!bridge_set_call_context_for_call(EXEC_CALL_SP_OTHER, outer_stop.pc,
                                          NULL)) {
        bridge_restore_ctrl_ctx(&saved);
        bridge_restore_stop_ctx(&outer_stop);
        return 0;
    }
    m68k_set_reg(M68K_REG_PC, exec_at);
    activity_epoch = bridge_get_activity_epoch();

    for (step = 0;; step++) {
        uint32_t pc;
        m68k_execute(cycles_per_step);
        pc = m68k_get_reg(NULL, M68K_REG_PC);
        if (bridge_activity_changed(&activity_epoch)) {
            if (is_unarc_lvo)
                idle_steps = 0;
            else
                step = 0;
        }
        if (bridge_stop_marker_hit(exec_at + 4u))
            break;
        if (pc == 0 || pc >= RAM_SIZE)
            break;
        if (is_unarc_lvo) {
            uint32_t hb = g_xad_progress_heartbeat;
            if (hb != progress_heartbeat) {
                progress_heartbeat = hb;
                idle_steps = 0;
            } else {
                idle_steps++;
                if (max_steps > 0u && idle_steps >= max_steps)
                    break;
            }
            if (step >= BRIDGE_MAX_STEPS_XAD_UNARC_HARD_CAP)
                break;
        } else if (max_steps > 0u && step >= max_steps) {
            break;
        }
    }

    if (out_d0)
        *out_d0 = m68k_get_reg(NULL, M68K_REG_D0);
    if (out_a0)
        *out_a0 = m68k_get_reg(NULL, M68K_REG_A0);
    bridge_restore_ctrl_ctx(&saved);
    {
        int returned = bridge_stop_marker_hit(exec_at + 4u);
        if (!returned) {
            print_trace(
                "[XAD][WARN] LVO %d did not return (PC=0x%08X D0=0x%08X "
                "lastPC=0x%08X prevPC=0x%08X)\n",
                lvo, m68k_get_reg(NULL, M68K_REG_PC),
                m68k_get_reg(NULL, M68K_REG_D0), g_last_exec_pc,
                g_prev_exec_pc);
        }
        bridge_restore_stop_ctx(&outer_stop);
        return returned;
    }
}

static uint32_t resolve_lvo_target(uint32_t lib_base, int32_t lvo) {
    uint32_t vec_pc;
    uint8_t  op0;
    uint8_t  op1;

    if (lib_base == 0)
        return 0;
    vec_pc = (uint32_t)((int32_t)lib_base + lvo);
    if (vec_pc + 5 >= RAM_SIZE)
        return 0;

    op0 = g_ram[vec_pc + 0];
    op1 = g_ram[vec_pc + 1];

    if (op0 == 0x4E && op1 == 0xF9) {
        uint32_t target = m68k_mem_rd32be_at(vec_pc + 2);
        if (target < RAM_SIZE)
            return target;
    }

    if (op0 == 0x4E && op1 == 0xFA) {
        int16_t  disp = (int16_t)m68k_mem_rd16be_at(vec_pc + 2);
        uint32_t target = vec_pc + 2 + (uint32_t)disp;
        if (target < RAM_SIZE)
            return target;
    }

    return 0;
}

static void trace_xad_vectors(void) {
    const int32_t lvos[] = {-6, -30, -42, -48, -72};
    unsigned      i;
    for (i = 0; i < (sizeof(lvos) / sizeof(lvos[0])); i++) {
        int32_t  lvo = lvos[i];
        uint32_t vec = (uint32_t)((int32_t)g_xadmaster_base + lvo);
        uint32_t target = resolve_lvo_target(g_xadmaster_base, lvo);
        if (vec + 5 < RAM_SIZE) {
            print_trace(
                "[XAD] vec LVO %d @0x%08X bytes=%02X %02X %02X %02X %02X "
                "%02X target=0x%08X\n",
                lvo, vec, g_ram[vec + 0], g_ram[vec + 1], g_ram[vec + 2],
                g_ram[vec + 3], g_ram[vec + 4], g_ram[vec + 5], target);
        }
    }
}

static int call_abs_with_regs_ex(uint32_t target, uint32_t d0, uint32_t d1,
                                 uint32_t a0, uint32_t a1, uint32_t a6,
                                 uint32_t* out_d0, uint32_t* out_a0) {
    return bridge_call_abs_with_regs_ex(0x00000500u, EXEC_CALL_SP_OTHER, 200000u,
                                        128u, target, d0, d1, a0, a1, a6, out_d0,
                                        out_a0);
}

static int call_abs_with_stack3_ex(uint32_t target, uint32_t arg0,
                                   uint32_t arg1, uint32_t arg2, uint32_t d0,
                                   uint32_t a0, uint32_t a6, uint32_t* out_d0,
                                   uint32_t* out_a0) {
    return bridge_call_abs_with_stack3_ex(
        EXEC_TRAMPOLINE_XFD_LVO, EXEC_CALL_SP_OTHER, 200000u, 128u, target, arg0,
        arg1, arg2, d0, a0, a6, out_d0, out_a0);
}

static int is_runtime_base_candidate(uint32_t base) {
    if (base == 0 || (base & 1u) != 0 || base >= RAM_SIZE)
        return 0;
    if (base >= g_hunk_load_start && base < g_hunk_load_end)
        return 1;
    if (m68k_is_heap_address(base))
        return 1;
    return 0;
}

static int is_plausible_libbase(uint32_t base) {
    if (base == 0 || (base & 1u))
        return 0;
    if (base >= RAM_SIZE)
        return 0;
    if (base + 31u >= RAM_SIZE)
        return 0;
    return 1;
}

static int looks_plausible_client_ptr(uint32_t client_ptr,
                                      uint32_t source_ptr) {
    uint16_t client_ver;
    uint16_t master_ver;
    uint16_t arch_ver;
    uint32_t name_ptr;
    char     name[96];
    size_t   i;

    if (!ptr_in_ram_range(client_ptr, 32))
        return 0;
    if (client_ptr == source_ptr)
        return 0;

    client_ver = m68k_mem_rd16be_at(client_ptr + 4);
    master_ver = m68k_mem_rd16be_at(client_ptr + 6);
    arch_ver = m68k_mem_rd16be_at(client_ptr + 8);
    if (client_ver == 0 || client_ver > 32)
        return 0;
    if (master_ver == 0 || master_ver > 255)
        return 0;
    if (arch_ver > 4096)
        return 0;

    name_ptr = m68k_mem_rd32be_at(client_ptr + 24);
    if (!ptr_in_ram_range(name_ptr, 2))
        return 0;

    read_68k_cstr_safe(name_ptr, name, sizeof(name));
    if (name[0] == 0)
        return 0;

    for (i = 0; name[i]; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 32 || c > 126)
            return 0;
    }

    return 1;
}

enum
{
    XADMB_SYSBASE_OFF = 0x22,
    XADMB_DOSBASE_OFF = 0x26,
    XADMB_UTILITYBASE_OFF = 0x2A,
    XADMB_RECOGSIZE_OFF = 0x2E
};

static uint32_t xad_normalize_list_ptr(uint32_t ptr, uint32_t min_size);

static void xad_init_master_base_links(void) {
    uint32_t dos_name = write_68k_cstr_limited(
        HOST_SCRATCH_DOS_LIB_NAME, HOST_SCRATCH_LIB_NAME_CAPACITY, "dos.library");
    uint32_t util_name = write_68k_cstr_limited(HOST_SCRATCH_UTILITY_LIB_NAME,
                                                HOST_SCRATCH_LIB_NAME_CAPACITY,
                                                "utility.library");
    uint32_t dos_base = (uint32_t)svc_openlibrary(dos_name, 37);
    uint32_t utility_base = (uint32_t)svc_openlibrary(util_name, 37);

    if (!ptr_in_ram_range(g_xadmaster_base + XADMB_SYSBASE_OFF, 12)) {
        return;
    }

    m68k_mem_wr32be_at(g_xadmaster_base + XADMB_SYSBASE_OFF, EXEC_FAKE_BASE);
    m68k_mem_wr32be_at(g_xadmaster_base + XADMB_DOSBASE_OFF,
                       dos_base ? dos_base : DOS_FAKE_BASE);
    m68k_mem_wr32be_at(g_xadmaster_base + XADMB_UTILITYBASE_OFF,
                       utility_base ? utility_base : UTILITY_FAKE_BASE);

    print_trace(
        "[XAD] base links SysBase=0x%08X DOSBase=0x%08X UtilityBase=0x%08X\n",
        m68k_mem_rd32be_at(g_xadmaster_base + XADMB_SYSBASE_OFF),
        m68k_mem_rd32be_at(g_xadmaster_base + XADMB_DOSBASE_OFF),
        m68k_mem_rd32be_at(g_xadmaster_base + XADMB_UTILITYBASE_OFF));
    print_trace(
        "[XAD] xmb_RecogSize=%u\n",
        (unsigned)m68k_mem_rd32be_at(g_xadmaster_base + XADMB_RECOGSIZE_OFF));
}

static void xad_trace_base_links(const char* tag) {
    if (!ptr_in_ram_range(g_xadmaster_base + XADMB_SYSBASE_OFF, 12))
        return;
    print_trace(
        "[XAD] %s SysBase=0x%08X DOSBase=0x%08X UtilityBase=0x%08X "
        "RecogSize=%u\n",
        tag, m68k_mem_rd32be_at(g_xadmaster_base + XADMB_SYSBASE_OFF),
        m68k_mem_rd32be_at(g_xadmaster_base + XADMB_DOSBASE_OFF),
        m68k_mem_rd32be_at(g_xadmaster_base + XADMB_UTILITYBASE_OFF),
        (unsigned)m68k_mem_rd32be_at(g_xadmaster_base + XADMB_RECOGSIZE_OFF));
}

int xad_init_library(void) {
    uint32_t loaded_base;
    uint32_t rt_d0 = 0;
    uint32_t rt_a0 = 0;
    uint32_t rt2_d0 = 0;
    uint32_t rt2_a0 = 0;
    uint32_t open_d0 = 0;

    if (g_xadmaster_base) {
        return 1;
    }

    loaded_base = load_hunk_library_into_68k("amiga/libs/xadmaster.library");
    if (!loaded_base) {
        uint32_t load_status = hunk_get_last_load_status();
        uint32_t name_ptr = write_68k_cstr_limited(
            HOST_SCRATCH_XAD_LIB_NAME, HOST_SCRATCH_LIB_NAME_CAPACITY,
            "xadmaster.library");
        int32_t lib = svc_openlibrary(name_ptr, 12);
        if (lib <= 0) {
            print_trace("[XAD] xadmaster load failed status=%s\n",
                        hunk_get_last_load_status_text());
            return 0;
        }
        if (load_status == HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED) {
            print_trace(
                "[XAD] fallback OpenLibrary used after unsupported hunk format\n");
        }
        g_xadmaster_base = (uint32_t)lib;
        return 1;
    }

    if (!(g_xvs_rt_init_addr && g_xvs_rt_init_addr < RAM_SIZE) ||
        g_xvs_seglist_bptr == 0) {
        g_xadmaster_base = loaded_base;
        return 1;
    }

    if ((g_xvs_resident_flags & 0x80) != 0) {
        uint32_t init_addr = g_xvs_rt_init_addr;
        uint32_t data_size;
        uint32_t func_table;
        uint32_t data_tab;
        uint32_t init_func;
        uint32_t alloc_addr;
        uint32_t neg_reserve = LIB_NEG_RESERVE;
        int      installed_vectors = 0;

        if (init_addr + 15 >= RAM_SIZE) {
            g_xadmaster_base = loaded_base;
            return 1;
        }

        data_size = m68k_mem_rd32be_at(init_addr + 0);
        func_table = m68k_mem_rd32be_at(init_addr + 4);
        data_tab = m68k_mem_rd32be_at(init_addr + 8);
        init_func = m68k_mem_rd32be_at(init_addr + 12);

        if (data_size < 256)
            data_size = 256;
        alloc_addr = (uint32_t)svc_allocmem(data_size + neg_reserve + 64u, 0x10001);
        if (alloc_addr) {
            g_xadmaster_base = alloc_addr + neg_reserve;
        } else {
            g_xadmaster_base = loaded_base;
        }

        bridge_apply_simple_data_init(g_xadmaster_base, data_tab);
        installed_vectors = bridge_install_autoinit_vectors(
            g_xadmaster_base, func_table, 1, 128, 0, 0);
        if (ptr_in_ram_range(g_xadmaster_base + 18, 2)) {
            uint16_t neg_size = (uint16_t)((installed_vectors + 1) * 6u);
            if (neg_size < 0x24u)
                neg_size = 0x24u;
            if (neg_size > neg_reserve)
                neg_size = (uint16_t)neg_reserve;
            m68k_mem_wr16be_at(g_xadmaster_base + 16, neg_size);
            m68k_mem_wr16be_at(g_xadmaster_base + 18, (uint16_t)data_size);
        }

        if (ptr_in_ram_range(g_xadmaster_base, 32)) {
            uint8_t rt_type = g_xvs_resident_flags & 0x0Fu;
            if (rt_type == 0)
                rt_type = 0x09u;
            g_ram[g_xadmaster_base + 8] = rt_type;
            g_ram[g_xadmaster_base + 9] = 0;
            m68k_mem_wr16be_at(g_xadmaster_base + 30, 0);
        }

        if (init_func && init_func < RAM_SIZE) {
            if (init_func + 15 < RAM_SIZE) {
                print_trace(
                    "[XAD] rt_Init target @0x%08X bytes=%02X %02X %02X %02X "
                    "%02X %02X %02X %02X\n",
                    init_func, g_ram[init_func + 0], g_ram[init_func + 1],
                    g_ram[init_func + 2], g_ram[init_func + 3],
                    g_ram[init_func + 4], g_ram[init_func + 5],
                    g_ram[init_func + 6], g_ram[init_func + 7]);
            }

            call_abs_with_stack3_ex(
                init_func, g_xadmaster_base, g_xvs_seglist_bptr, EXEC_FAKE_BASE,
                g_xadmaster_base, g_xvs_seglist_bptr, EXEC_FAKE_BASE, &rt_d0, &rt_a0);
            print_trace(
                "[XAD] rt_Init stack-call(BPTR seglist) -> D0=0x%08X A0=0x%08X\n",
                rt_d0, rt_a0);

            if (!is_plausible_libbase(rt_d0)) {
                call_abs_with_stack3_ex(init_func, g_xadmaster_base,
                                        (g_xvs_seglist_bptr << 2), EXEC_FAKE_BASE,
                                        g_xadmaster_base, (g_xvs_seglist_bptr << 2),
                                        EXEC_FAKE_BASE, &rt2_d0, &rt2_a0);
                print_trace(
                    "[XAD] rt_Init stack-call(APTR seglist) -> D0=0x%08X A0=0x%08X\n",
                    rt2_d0, rt2_a0);
                if (is_plausible_libbase(rt2_d0)) {
                    rt_d0 = rt2_d0;
                    rt_a0 = rt2_a0;
                }
            }
        }

        xad_init_master_base_links();

        (void)call_xad_lvo(-6, 12, 0, 0, 0, 0, &open_d0, NULL);
        print_trace("[XAD] Open(-6) returned D0=0x%08X\n", open_d0);
        xad_trace_base_links("post-open");
        {
            uint32_t open_target = resolve_lvo_target(g_xadmaster_base, -6);
            if (open_target && open_target + 7 < RAM_SIZE) {
                print_trace(
                    "[XAD] Open target @0x%08X bytes=%02X %02X %02X %02X %02X "
                    "%02X %02X %02X\n",
                    open_target, g_ram[open_target + 0], g_ram[open_target + 1],
                    g_ram[open_target + 2], g_ram[open_target + 3],
                    g_ram[open_target + 4], g_ram[open_target + 5],
                    g_ram[open_target + 6], g_ram[open_target + 7]);
            }
        }
        trace_xad_vectors();

        print_trace("[XAD] xadmaster.library ready, base=0x%08X (autoinit)\n",
                    g_xadmaster_base);
        return 1;
    }

    call_abs_with_regs_ex(g_xvs_rt_init_addr, 0, 0, g_xvs_seglist_bptr, 0,
                          EXEC_FAKE_BASE, &rt_d0, &rt_a0);

    if (is_runtime_base_candidate(rt_d0)) {
        g_xadmaster_base = rt_d0;
    } else if (is_runtime_base_candidate(rt_a0)) {
        g_xadmaster_base = rt_a0;
    } else {
        g_xadmaster_base = loaded_base;
    }

    xad_init_master_base_links();

    (void)call_xad_lvo(-6, 12, 0, 0, 0, 0, &open_d0, NULL);
    print_trace("[XAD] Open(-6) returned D0=0x%08X\n", open_d0);
    xad_trace_base_links("post-open");
    trace_xad_vectors();

    print_trace("[XAD] xadmaster.library ready, base=0x%08X\n", g_xadmaster_base);
    return 1;
}

int xad_get_error_text(uint32_t err_code, char* out, size_t out_size) {
    uint32_t ret_d0 = 0;
    if (!out || out_size == 0)
        return 0;
    out[0] = 0;

    if (!g_xadmaster_base && !xad_init_library()) {
        return 0;
    }

    if (!call_xad_lvo(XAD_LVO_GET_ERROR_TEXT, err_code, 0, 0, 0, 0, &ret_d0,
                      NULL)) {
        return 0;
    }

    read_68k_cstr_safe(ret_d0, out, out_size);
    return out[0] ? 1 : 0;
}

int xad_get_client_list(xad_client_info_t* out, size_t capacity,
                        size_t* out_count) {
    uint32_t ret_d0 = 0;
    uint32_t ret_a0 = 0;
    uint32_t client_ptr;
    size_t   total = 0;
    size_t   written = 0;
    unsigned guard;

    if (out_count)
        *out_count = 0;
    if (capacity && !out)
        return 0;

    if (!g_xadmaster_base && !xad_init_library()) {
        return 0;
    }

    if (!call_xad_lvo(XAD_LVO_GET_CLIENT_INFO, 0, 0, 0, 0, 0, &ret_d0, &ret_a0)) {
        return 0;
    }

    print_trace("[XAD] xadGetClientInfo raw D0=0x%08X A0=0x%08X\n", ret_d0,
                ret_a0);

    client_ptr = ret_d0 ? ret_d0 : ret_a0;
    if (client_ptr && !ptr_in_ram_range(client_ptr, 28) &&
        client_ptr < (RAM_SIZE >> 2)) {
        uint32_t aptr_candidate = client_ptr << 2;
        if (ptr_in_ram_range(aptr_candidate, 28)) {
            client_ptr = aptr_candidate;
            print_trace("[XAD] xadGetClientInfo BPTR->APTR head=0x%08X\n",
                        client_ptr);
        }
    }
    if (client_ptr == 0) {
        if (out_count)
            *out_count = 0;
        return 1;
    }

    for (guard = 0; guard < 1024 && client_ptr; guard++) {
        uint32_t next_ptr;
        if (!ptr_in_ram_range(client_ptr, 28))
            break;

        if (written < capacity) {
            xad_client_info_t* item = &out[written];
            uint32_t           name_ptr;
            memset(item, 0, sizeof(*item));
            item->address = client_ptr;
            item->next = m68k_mem_rd32be_at(client_ptr + 0);
            item->version = m68k_mem_rd16be_at(client_ptr + 4);
            item->master_version = m68k_mem_rd16be_at(client_ptr + 6);
            item->client_version = m68k_mem_rd16be_at(client_ptr + 8);
            item->client_revision = m68k_mem_rd16be_at(client_ptr + 10);
            item->recog_size = m68k_mem_rd32be_at(client_ptr + 12);
            item->flags = m68k_mem_rd32be_at(client_ptr + 16);
            item->identifier = m68k_mem_rd32be_at(client_ptr + 20);
            name_ptr = m68k_mem_rd32be_at(client_ptr + 24);
            read_68k_cstr_safe(name_ptr, item->archiver_name,
                               sizeof(item->archiver_name));
            written++;
        }

        total++;
        next_ptr = m68k_mem_rd32be_at(client_ptr + 0);
        if (next_ptr == client_ptr)
            break;
        client_ptr = next_ptr;
    }

    if (out_count)
        *out_count = total;
    return 1;
}

static int xad_open_archive_for_files(uint32_t    source_ptr_68k,
                                      uint32_t    source_len,
                                      const char* source_path, uint32_t* out_ai,
                                      uint32_t* out_file_info_ptr,
                                      int*      out_used_diskinfo) {
    uint32_t ai = 0;
    uint32_t getinfo_tags = 0x00014500u;
    uint32_t getdiskinfo_tags = 0x00014540u;
    uint32_t source_name_ptr = 0;
    uint32_t getinfo_rc = 0xFFFFFFFFu;
    uint32_t diskinfo_rc = 0xFFFFFFFFu;
    uint32_t file_info_ptr = 0;
    uint32_t disk_info_ptr = 0;

    if (out_ai)
        *out_ai = 0;
    if (out_file_info_ptr)
        *out_file_info_ptr = 0;
    if (out_used_diskinfo)
        *out_used_diskinfo = 0;

    if (!ptr_in_ram_range(source_ptr_68k, source_len))
        return 0;
    if (!ptr_in_ram_range(getinfo_tags, 40) ||
        !ptr_in_ram_range(getdiskinfo_tags, 40))
        return 0;

    if (!g_xadmaster_base && !xad_init_library())
        return 0;

    if (!call_xad_lvo(XAD_LVO_ALLOC_OBJECT, XADOBJ_ARCHIVEINFO, 0, 0, 0, 0, &ai,
                      NULL) ||
        !ptr_in_ram_range(ai, 64)) {
        return 0;
    }

    if (source_path && source_path[0]) {
        source_name_ptr = write_68k_cstr_limited(
            XAD_GETINFO_SOURCE_NAME_ADDR, XAD_GETINFO_SOURCE_NAME_CAPACITY,
            source_path);
    }

    if (source_name_ptr) {
        m68k_mem_wr32be_at(getinfo_tags + 0, XAD_INFILENAME);
        m68k_mem_wr32be_at(getinfo_tags + 4, source_name_ptr);
        m68k_mem_wr32be_at(getinfo_tags + 8, TAG_DONE);
        m68k_mem_wr32be_at(getinfo_tags + 12, 0);
    } else {
        m68k_mem_wr32be_at(getinfo_tags + 0, XAD_INMEMORY);
        m68k_mem_wr32be_at(getinfo_tags + 4, source_ptr_68k);
        m68k_mem_wr32be_at(getinfo_tags + 8, XAD_INSIZE);
        m68k_mem_wr32be_at(getinfo_tags + 12, source_len);
        m68k_mem_wr32be_at(getinfo_tags + 16, TAG_DONE);
        m68k_mem_wr32be_at(getinfo_tags + 20, 0);
    }

    if (source_name_ptr) {
        m68k_mem_wr32be_at(getdiskinfo_tags + 0, XAD_INFILENAME);
        m68k_mem_wr32be_at(getdiskinfo_tags + 4, source_name_ptr);
        m68k_mem_wr32be_at(getdiskinfo_tags + 8, TAG_DONE);
        m68k_mem_wr32be_at(getdiskinfo_tags + 12, 0);
    } else {
        m68k_mem_wr32be_at(getdiskinfo_tags + 0, XAD_INMEMORY);
        m68k_mem_wr32be_at(getdiskinfo_tags + 4, source_ptr_68k);
        m68k_mem_wr32be_at(getdiskinfo_tags + 8, XAD_INSIZE);
        m68k_mem_wr32be_at(getdiskinfo_tags + 12, source_len);
        m68k_mem_wr32be_at(getdiskinfo_tags + 16, TAG_DONE);
        m68k_mem_wr32be_at(getdiskinfo_tags + 20, 0);
    }

    if (!call_xad_lvo(XAD_LVO_GET_INFO, 0, 0, ai, getinfo_tags, 0, &getinfo_rc,
                      NULL)) {
        (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai, 0, 0, NULL, NULL);
        return 0;
    }

    if (getinfo_rc == 0) {
        file_info_ptr =
            xad_normalize_list_ptr(m68k_mem_rd32be_at(ai + XADAI_OFF_FILEINFO), 8);
        if (file_info_ptr == 0u) {
            if (!call_xad_lvo(XAD_LVO_GET_DISK_INFO, 0, 0, ai, getdiskinfo_tags, 0,
                              &diskinfo_rc, NULL)) {
                (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai, 0, 0, NULL, NULL);
                (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai, 0, 0, NULL, NULL);
                return 0;
            }
            if (diskinfo_rc == 0u) {
                file_info_ptr = xad_normalize_list_ptr(
                    m68k_mem_rd32be_at(ai + XADAI_OFF_FILEINFO), 8);
                disk_info_ptr = xad_normalize_list_ptr(
                    m68k_mem_rd32be_at(ai + XADAI_OFF_DISKINFO), 8);
                if (disk_info_ptr != 0u) {
                    if (out_used_diskinfo)
                        *out_used_diskinfo = 1;
                }
            }
        } else {
            disk_info_ptr = xad_normalize_list_ptr(
                m68k_mem_rd32be_at(ai + XADAI_OFF_DISKINFO), 8);
            if (disk_info_ptr != 0u && out_used_diskinfo)
                *out_used_diskinfo = 1;
        }

        if (file_info_ptr == 0u) {
            disk_info_ptr = xad_normalize_list_ptr(
                m68k_mem_rd32be_at(ai + XADAI_OFF_DISKINFO), 8);
            if (disk_info_ptr != 0u && out_used_diskinfo) {
                *out_used_diskinfo = 1;
            }
        }

        if (xad_normalize_list_ptr(m68k_mem_rd32be_at(ai + XADAI_OFF_DISKINFO),
                                   8) != 0u &&
            out_used_diskinfo) {
            if (file_info_ptr == 0u)
                *out_used_diskinfo = 1;
        }

        if (out_ai)
            *out_ai = ai;
        if (out_file_info_ptr)
            *out_file_info_ptr = file_info_ptr;
        return 1;
    }

    (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai, 0, 0, NULL, NULL);
    if (!call_xad_lvo(XAD_LVO_GET_DISK_INFO, 0, 0, ai, getdiskinfo_tags, 0,
                      &diskinfo_rc, NULL)) {
        (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai, 0, 0, NULL, NULL);
        return 0;
    }
    if (diskinfo_rc == 0) {
        file_info_ptr = xad_normalize_list_ptr(
            m68k_mem_rd32be_at(ai + XADAI_OFF_FILEINFO), 8);
        disk_info_ptr = xad_normalize_list_ptr(
            m68k_mem_rd32be_at(ai + XADAI_OFF_DISKINFO), 8);
        if (out_used_diskinfo)
            *out_used_diskinfo = disk_info_ptr != 0u ? 1 : 0;
        if (out_ai)
            *out_ai = ai;
        if (out_file_info_ptr)
            *out_file_info_ptr = file_info_ptr;
        return 1;
    }

    (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai, 0, 0, NULL, NULL);
    (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai, 0, 0, NULL, NULL);
    return 0;
}

static int xad_extract_entry_from_ai(uint32_t ai, int used_diskinfo,
                                     uint32_t* in_out_last_outpos,
                                     uint32_t  start_client_ptr,
                                     uint32_t  entry_number,
                                     uint32_t* out_ptr_68k, uint32_t* out_len) {
    xad_decrunch_result_t disk_result;
    uint32_t              unarc_tags = 0x00014640u;
    uint32_t              out_addr = 0;
    uint32_t              out_size_limit = 0;
    uint32_t              unarc_rc = 0xFFFFFFFFu;
    uint32_t              out_size = 0;
    uint32_t              out_pos = 0;
    uint32_t              last_outpos = 0;
    uint32_t              out_data_ptr = out_addr;
    int                   used_outpos_delta = 0;
    uint32_t              unarc_lvo =
        used_diskinfo ? XAD_LVO_DISK_FILE_UNARC : XAD_LVO_FILE_UNARC;
    uint32_t source_ptr = 0;
    uint32_t source_len = 0;

    if (out_ptr_68k)
        *out_ptr_68k = 0;
    if (out_len)
        *out_len = 0;
    if (entry_number == 0)
        return 0;
    if (!ptr_in_ram_range(ai, 64))
        return 0;

    if (used_diskinfo) {
        memset(&disk_result, 0, sizeof(disk_result));
        if (!xad_decrunch_buffer(m68k_mem_rd32be_at(ai + XADAI_OFF_INPOS),
                                 m68k_mem_rd32be_at(ai + XADAI_OFF_INSIZE), NULL,
                                 NULL, entry_number, NULL, &disk_result)) {
            return 0;
        }
        if (!disk_result.success ||
            !ptr_in_ram_range(disk_result.output_ptr_68k, disk_result.output_len)) {
            return 0;
        }
        if (out_ptr_68k)
            *out_ptr_68k = disk_result.output_ptr_68k;
        if (out_len)
            *out_len = disk_result.output_len;
        return disk_result.output_len > 0 ? 1 : 0;
    }

    if (!ptr_in_ram_range(unarc_tags, 40))
        return 0;

    source_ptr = m68k_mem_rd32be_at(ai + XADAI_OFF_INPOS);
    source_len = m68k_mem_rd32be_at(ai + XADAI_OFF_INSIZE);
    if (!xad_choose_output_buffer(source_ptr, source_len, XAD_UNARC_OUTPUT_LIMIT,
                                  &out_addr, &out_size_limit))
        return 0;

    out_data_ptr = out_addr;

    m68k_mem_wr32be_at(unarc_tags + 0, XAD_ENTRYNUMBER);
    m68k_mem_wr32be_at(unarc_tags + 4, entry_number);
    m68k_mem_wr32be_at(unarc_tags + 8, XAD_OUTMEMORY);
    m68k_mem_wr32be_at(unarc_tags + 12, out_addr);
    m68k_mem_wr32be_at(unarc_tags + 16, XAD_OUTSIZE);
    m68k_mem_wr32be_at(unarc_tags + 20, out_size_limit);
    if (start_client_ptr != 0u) {
        m68k_mem_wr32be_at(unarc_tags + 24, XAD_STARTCLIENT);
        m68k_mem_wr32be_at(unarc_tags + 28, start_client_ptr);
        m68k_mem_wr32be_at(unarc_tags + 32, TAG_DONE);
        m68k_mem_wr32be_at(unarc_tags + 36, 0);
    } else {
        m68k_mem_wr32be_at(unarc_tags + 24, TAG_DONE);
        m68k_mem_wr32be_at(unarc_tags + 28, 0);
        m68k_mem_wr32be_at(unarc_tags + 32, 0);
        m68k_mem_wr32be_at(unarc_tags + 36, 0);
    }

    if (!call_xad_lvo((int32_t)unarc_lvo, 0, 0, ai, unarc_tags, 0, &unarc_rc,
                      NULL)) {
        return 0;
    }

    out_size = m68k_mem_rd32be_at(ai + XADAI_OFF_OUTSIZE);
    out_pos = m68k_mem_rd32be_at(ai + XADAI_OFF_OUTPOS);
    if (in_out_last_outpos)
        last_outpos = *in_out_last_outpos;
    if (out_size == 0) {
        if (out_pos >= last_outpos) {
            out_size = out_pos - last_outpos;
            out_data_ptr = out_addr + last_outpos;
            used_outpos_delta = 1;
        } else {
            out_size = out_pos;
            out_data_ptr = out_addr;
            used_outpos_delta = 1;
        }
    }
    if (in_out_last_outpos)
        *in_out_last_outpos = out_pos;
    if (used_outpos_delta) {
        if (out_data_ptr < out_addr || out_data_ptr >= out_addr + out_size_limit)
            return 0;
    }
    if (out_size > out_size_limit)
        out_size = out_size_limit;
    if (out_data_ptr + out_size > out_addr + out_size_limit)
        return 0;
    if (unarc_rc != 0 && out_size == 0)
        return 0;

    if (out_ptr_68k)
        *out_ptr_68k = out_data_ptr;
    if (out_len)
        *out_len = out_size;
    return out_size > 0 ? 1 : 0;
}

int xad_open_file_extract_session(uint32_t source_ptr_68k, uint32_t source_len,
                                  const char*                 source_path,
                                  xad_file_extract_session_t* out_session) {
    uint32_t ai = 0;
    uint32_t disk_info_ptr = 0;
    uint32_t file_info_ptr = 0;
    int      used_diskinfo = 0;

    if (!out_session)
        return 0;
    memset(out_session, 0, sizeof(*out_session));

    if (!xad_open_archive_for_files(source_ptr_68k, source_len, source_path, &ai,
                                    &file_info_ptr, &used_diskinfo)) {
        return 0;
    }

    disk_info_ptr =
        xad_normalize_list_ptr(m68k_mem_rd32be_at(ai + XADAI_OFF_DISKINFO), 8);
    if (!used_diskinfo && disk_info_ptr != 0u) {
        used_diskinfo = 1;
    }

    out_session->ai_ptr = ai;
    out_session->file_info_ptr = file_info_ptr;
    out_session->last_outpos = 0;
    out_session->start_client_ptr = m68k_mem_rd32be_at(ai + 0);
    out_session->used_diskinfo = used_diskinfo ? 1u : 0u;
    return 1;
}

int xad_list_file_entries_from_session(
    const xad_file_extract_session_t* session, xad_file_entry_info_t* out,
    size_t capacity, size_t* out_count) {
    uint32_t disk_info_ptr;
    uint32_t node;
    unsigned guard = 0;
    size_t   total = 0;

    if (out_count)
        *out_count = 0;
    if (capacity > 0 && !out)
        return 0;
    if (!session || session->ai_ptr == 0)
        return 0;

    node = xad_normalize_list_ptr(session->file_info_ptr, 8);
    while (ptr_in_ram_range(node, 60) && guard < 4096u) {
        uint32_t next = m68k_mem_rd32be_at(node + XADFI_OFF_NEXT);
        uint32_t entry = m68k_mem_rd32be_at(node + XADFI_OFF_ENTRYNUMBER);
        uint32_t flags = m68k_mem_rd32be_at(node + XADFI_OFF_FLAGS);
        uint32_t size = m68k_mem_rd32be_at(node + XADFI_OFF_SIZE);
        uint32_t fname_ptr = m68k_mem_rd32be_at(node + XADFI_OFF_FILENAME);

        if (entry == 0u)
            entry = (uint32_t)(guard + 1u);

        if (total < capacity && out) {
            xad_file_entry_info_t* item = &out[total];
            memset(item, 0, sizeof(*item));
            item->entry_number = entry;
            item->flags = flags;
            item->size = size;
            if (ptr_in_ram_range(fname_ptr, 1)) {
                read_68k_cstr_safe(fname_ptr, item->name, sizeof(item->name));
            }
        }
        total++;

        if (next == 0 || next == node)
            break;
        node = next;
        guard++;
    }

    disk_info_ptr = xad_normalize_list_ptr(
        m68k_mem_rd32be_at(session->ai_ptr + XADAI_OFF_DISKINFO), 8);
    node = disk_info_ptr;
    guard = 0;
    while (total == 0u && session->used_diskinfo != 0u &&
           ptr_in_ram_range(node, 52) && guard < 4096u) {
        uint32_t next = m68k_mem_rd32be_at(node + XADDI_OFF_NEXT);
        uint32_t entry = m68k_mem_rd32be_at(node + XADDI_OFF_ENTRYNUMBER);
        uint32_t flags = m68k_mem_rd32be_at(node + XADDI_OFF_FLAGS);
        uint32_t sector_size = m68k_mem_rd32be_at(node + XADDI_OFF_SECTORSIZE);
        uint32_t total_sectors = m68k_mem_rd32be_at(node + XADDI_OFF_TOTALSECTORS);
        uint32_t entry_info_ptr = m68k_mem_rd32be_at(node + XADDI_OFF_ENTRYINFO);
        uint64_t total_size = (uint64_t)sector_size * (uint64_t)total_sectors;

        if (entry == 0u)
            entry = (uint32_t)(guard + 1u);

        if (total < capacity && out) {
            xad_file_entry_info_t* item = &out[total];
            memset(item, 0, sizeof(*item));
            item->entry_number = entry;
            item->flags = flags;
            item->size =
                (total_size > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)total_size;
            if (ptr_in_ram_range(entry_info_ptr, 1)) {
                read_68k_cstr_safe(entry_info_ptr, item->name, sizeof(item->name));
            }
            if (item->name[0] == 0) {
                snprintf(item->name, sizeof(item->name), "<disk-image>");
            }
        }
        total++;

        if (next == 0 || next == node)
            break;
        node = next;
        guard++;
    }

    if (out_count)
        *out_count = total;
    return 1;
}

int xad_extract_file_entry_from_session(xad_file_extract_session_t* session,
                                        uint32_t                    entry_number,
                                        uint32_t*                   out_ptr_68k,
                                        uint32_t*                   out_len) {
    if (!session || session->ai_ptr == 0)
        return 0;
    return xad_extract_entry_from_ai(
        session->ai_ptr, session->used_diskinfo != 0u, &session->last_outpos,
        session->start_client_ptr, entry_number, out_ptr_68k, out_len);
}

void xad_close_file_extract_session(xad_file_extract_session_t* session) {
    if (!session || session->ai_ptr == 0)
        return;
    (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, session->ai_ptr, 0, 0, NULL,
                       NULL);
    (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, session->ai_ptr, 0, 0, NULL,
                       NULL);
    memset(session, 0, sizeof(*session));
}

int xad_list_file_entries(uint32_t source_ptr_68k, uint32_t source_len,
                          const char* source_path, xad_file_entry_info_t* out,
                          size_t capacity, size_t* out_count) {
    uint32_t ai = 0;
    uint32_t disk_info_ptr = 0;
    uint32_t file_info_ptr = 0;
    uint32_t node;
    unsigned guard = 0;
    size_t   total = 0;

    if (out_count)
        *out_count = 0;
    if (capacity > 0 && !out)
        return 0;

    if (!xad_open_archive_for_files(source_ptr_68k, source_len, source_path, &ai,
                                    &file_info_ptr, NULL)) {
        return 0;
    }

    node = xad_normalize_list_ptr(file_info_ptr, 8);
    while (ptr_in_ram_range(node, 60) && guard < 4096u) {
        uint32_t next = m68k_mem_rd32be_at(node + XADFI_OFF_NEXT);
        uint32_t entry = m68k_mem_rd32be_at(node + XADFI_OFF_ENTRYNUMBER);
        uint32_t flags = m68k_mem_rd32be_at(node + XADFI_OFF_FLAGS);
        uint32_t size = m68k_mem_rd32be_at(node + XADFI_OFF_SIZE);
        uint32_t fname_ptr = m68k_mem_rd32be_at(node + XADFI_OFF_FILENAME);

        if (entry == 0u)
            entry = (uint32_t)(guard + 1u);

        if (total < capacity && out) {
            xad_file_entry_info_t* item = &out[total];
            memset(item, 0, sizeof(*item));
            item->entry_number = entry;
            item->flags = flags;
            item->size = size;
            if (ptr_in_ram_range(fname_ptr, 1)) {
                read_68k_cstr_safe(fname_ptr, item->name, sizeof(item->name));
            }
        }
        total++;

        if (next == 0 || next == node)
            break;
        node = next;
        guard++;
    }

    disk_info_ptr =
        xad_normalize_list_ptr(m68k_mem_rd32be_at(ai + XADAI_OFF_DISKINFO), 8);
    node = disk_info_ptr;
    guard = 0;
    while (total == 0u && ptr_in_ram_range(node, 52) && guard < 4096u) {
        uint32_t next = m68k_mem_rd32be_at(node + XADDI_OFF_NEXT);
        uint32_t entry = m68k_mem_rd32be_at(node + XADDI_OFF_ENTRYNUMBER);
        uint32_t flags = m68k_mem_rd32be_at(node + XADDI_OFF_FLAGS);
        uint32_t sector_size = m68k_mem_rd32be_at(node + XADDI_OFF_SECTORSIZE);
        uint32_t total_sectors = m68k_mem_rd32be_at(node + XADDI_OFF_TOTALSECTORS);
        uint32_t entry_info_ptr = m68k_mem_rd32be_at(node + XADDI_OFF_ENTRYINFO);
        uint64_t total_size = (uint64_t)sector_size * (uint64_t)total_sectors;

        if (entry == 0u)
            entry = (uint32_t)(guard + 1u);

        if (total < capacity && out) {
            xad_file_entry_info_t* item = &out[total];
            memset(item, 0, sizeof(*item));
            item->entry_number = entry;
            item->flags = flags;
            item->size =
                (total_size > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)total_size;
            if (ptr_in_ram_range(entry_info_ptr, 1)) {
                read_68k_cstr_safe(entry_info_ptr, item->name, sizeof(item->name));
            }
            if (item->name[0] == 0) {
                snprintf(item->name, sizeof(item->name), "<disk-image>");
            }
        }
        total++;

        if (next == 0 || next == node)
            break;
        node = next;
        guard++;
    }

    if (out_count)
        *out_count = total;
    (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai, 0, 0, NULL, NULL);
    (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai, 0, 0, NULL, NULL);
    return 1;
}

int xad_extract_file_entry_to_memory(uint32_t    source_ptr_68k,
                                     uint32_t    source_len,
                                     const char* source_path,
                                     uint32_t    entry_number,
                                     uint32_t* out_ptr_68k, uint32_t* out_len,
                                     char* out_name, size_t out_name_size) {
    uint32_t ai = 0;
    uint32_t disk_info_ptr = 0;
    uint32_t file_info_ptr = 0;
    int      used_diskinfo = 0;
    uint32_t node;
    unsigned guard = 0;
    uint32_t selected_entry = 0;
    uint32_t selected_name_ptr = 0;
    uint32_t out_ptr_local = 0;
    uint32_t out_len_local = 0;

    if (out_ptr_68k)
        *out_ptr_68k = 0;
    if (out_len)
        *out_len = 0;
    if (out_name && out_name_size > 0)
        out_name[0] = 0;
    if (entry_number == 0)
        return 0;

    if (!xad_open_archive_for_files(source_ptr_68k, source_len, source_path, &ai,
                                    &file_info_ptr, &used_diskinfo)) {
        return 0;
    }

    disk_info_ptr =
        xad_normalize_list_ptr(m68k_mem_rd32be_at(ai + XADAI_OFF_DISKINFO), 8);

    node = xad_normalize_list_ptr(file_info_ptr, 8);
    while (ptr_in_ram_range(node, 60) && guard < 4096u) {
        uint32_t next = m68k_mem_rd32be_at(node + XADFI_OFF_NEXT);
        uint32_t entry = m68k_mem_rd32be_at(node + XADFI_OFF_ENTRYNUMBER);
        if (entry == 0u)
            entry = (uint32_t)(guard + 1u);
        if (entry == entry_number) {
            selected_entry = entry;
            selected_name_ptr = m68k_mem_rd32be_at(node + XADFI_OFF_FILENAME);
            break;
        }
        if (next == 0 || next == node)
            break;
        node = next;
        guard++;
    }

    if (selected_entry == 0u && used_diskinfo &&
        ptr_in_ram_range(disk_info_ptr, 8)) {
        node = disk_info_ptr;
        guard = 0;
        while (ptr_in_ram_range(node, 52) && guard < 4096u) {
            uint32_t next = m68k_mem_rd32be_at(node + XADDI_OFF_NEXT);
            uint32_t entry = m68k_mem_rd32be_at(node + XADDI_OFF_ENTRYNUMBER);
            if (entry == 0u)
                entry = (uint32_t)(guard + 1u);
            if (entry == entry_number) {
                selected_entry = entry;
                selected_name_ptr = m68k_mem_rd32be_at(node + XADDI_OFF_ENTRYINFO);
                break;
            }
            if (next == 0 || next == node)
                break;
            node = next;
            guard++;
        }
    }

    if (selected_entry == 0u) {
        (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai, 0, 0, NULL, NULL);
        (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai, 0, 0, NULL, NULL);
        return 0;
    }

    {
        uint32_t temp_last_outpos = 0;
        if (!xad_extract_entry_from_ai(ai, used_diskinfo, &temp_last_outpos, 0,
                                       selected_entry, &out_ptr_local,
                                       &out_len_local)) {
            (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai, 0, 0, NULL, NULL);
            (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai, 0, 0, NULL, NULL);
            return 0;
        }
    }

    if (out_ptr_68k)
        *out_ptr_68k = out_ptr_local;
    if (out_len)
        *out_len = out_len_local;
    if (out_name && out_name_size > 0 && ptr_in_ram_range(selected_name_ptr, 1)) {
        read_68k_cstr_safe(selected_name_ptr, out_name, out_name_size);
    } else if (out_name && out_name_size > 0 && used_diskinfo) {
        snprintf(out_name, out_name_size, "<disk-image>");
        out_name[out_name_size - 1] = 0;
    }

    (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai, 0, 0, NULL, NULL);
    (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai, 0, 0, NULL, NULL);
    return out_len_local > 0 ? 1 : 0;
}

static int xad_try_recog_disk_filesystem(uint32_t            source_ptr_68k,
                                         uint32_t            source_len,
                                         xad_recog_result_t* out) {
    uint32_t ai_ptr = 0;
    uint32_t tags_ptr = 0x00014A80;
    uint32_t diskinfo_rc = 0xFFFFFFFFu;
    uint32_t file_info_ptr = 0;
    uint32_t disk_info_ptr = 0;
    uint32_t client_ptr = 0;

    if (!out)
        return 0;
    if (!ptr_in_ram_range(source_ptr_68k, source_len))
        return 0;
    if (!ptr_in_ram_range(tags_ptr, 24))
        return 0;

    if (!call_xad_lvo(XAD_LVO_ALLOC_OBJECT, XADOBJ_ARCHIVEINFO, 0, 0, 0, 0,
                      &ai_ptr, NULL) ||
        !ptr_in_ram_range(ai_ptr, 64)) {
        return 0;
    }

    m68k_mem_wr32be_at(tags_ptr + 0, XAD_INMEMORY);
    m68k_mem_wr32be_at(tags_ptr + 4, source_ptr_68k);
    m68k_mem_wr32be_at(tags_ptr + 8, XAD_INSIZE);
    m68k_mem_wr32be_at(tags_ptr + 12, source_len);
    m68k_mem_wr32be_at(tags_ptr + 16, TAG_DONE);
    m68k_mem_wr32be_at(tags_ptr + 20, 0);

    if (!call_xad_lvo(XAD_LVO_GET_DISK_INFO, 0, 0, ai_ptr, tags_ptr, 0,
                      &diskinfo_rc, NULL)) {
        (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
        return 0;
    }

    if (diskinfo_rc == 0) {
        client_ptr = m68k_mem_rd32be_at(ai_ptr + 0);
        file_info_ptr = m68k_mem_rd32be_at(ai_ptr + XADAI_OFF_FILEINFO);
        disk_info_ptr = m68k_mem_rd32be_at(ai_ptr + XADAI_OFF_DISKINFO);
        if (client_ptr && !ptr_in_ram_range(client_ptr, 28) &&
            client_ptr < (RAM_SIZE >> 2)) {
            uint32_t aptr = client_ptr << 2;
            if (ptr_in_ram_range(aptr, 28))
                client_ptr = aptr;
        }
        if ((ptr_in_ram_range(file_info_ptr, 8) ||
             ptr_in_ram_range(disk_info_ptr, 8)) &&
            looks_plausible_client_ptr(client_ptr, source_ptr_68k)) {
            uint32_t name_ptr = m68k_mem_rd32be_at(client_ptr + 24);
            out->recognized = 1;
            out->client_ptr = client_ptr;
            out->client_version = m68k_mem_rd16be_at(client_ptr + 4);
            out->master_version = m68k_mem_rd16be_at(client_ptr + 6);
            out->archiver_version = m68k_mem_rd16be_at(client_ptr + 8);
            out->archiver_revision = m68k_mem_rd16be_at(client_ptr + 10);
            out->recog_size = m68k_mem_rd32be_at(client_ptr + 12);
            out->flags = m68k_mem_rd32be_at(client_ptr + 16);
            out->identifier = m68k_mem_rd32be_at(client_ptr + 20);
            read_68k_cstr_safe(name_ptr, out->archiver_name,
                               sizeof(out->archiver_name));
            if (out->archiver_name[0] == 0) {
                strcpy(out->archiver_name, "<filesystem>");
            }
        }
    }

    (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai_ptr, 0, 0, NULL, NULL);
    (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);

    if (!out->recognized) {
        out->error_code = diskinfo_rc;
        return 0;
    }
    return 1;
}

static uint32_t xad_normalize_list_ptr(uint32_t ptr, uint32_t min_size) {
    if (ptr != 0u && !ptr_in_ram_range(ptr, min_size) && ptr < (RAM_SIZE >> 2)) {
        uint32_t aptr = ptr << 2;
        if (ptr_in_ram_range(aptr, min_size)) {
            return aptr;
        }
    }
    return ptr;
}

static int xad_extract_file_entries(
    uint32_t ai, uint32_t file_info_ptr, uint32_t unarc_lvo,
    int use_output_filename, uint32_t unarc_tags, uint32_t unarc_out_addr,
    uint32_t unarc_out_size, uint32_t progress_hook_addr,
    const char* file_root_output, uint32_t selected_entry,
    const char* selected_file, xad_decrunch_result_t* out) {
    uint32_t node = file_info_ptr;
    uint32_t guard = 0;
    uint32_t file_written_bytes = 0;
    uint32_t file_written_entries = 0;
    uint32_t last_error = 0;
    uint32_t selected_entry_found = 0;
    uint32_t selected_file_found = 0;
    char     err_txt[128];
    char     file_name_raw[384];
    char     file_name_rel[384];
    char     file_output_path[1024];
    char     selected_file_norm[384];
    uint32_t password_ptr = 0;

    selected_file_norm[0] = 0;
    if (selected_file && selected_file[0]) {
        normalize_archive_entry_lookup_path(selected_file, selected_file_norm,
                                            sizeof(selected_file_norm));
    }

    if (!ptr_in_ram_range(node, 8) || !out)
        return 0;
    if (!file_root_output || !file_root_output[0])
        return 0;
    if (!ensure_directory_recursive_host(file_root_output))
        return 0;
    if (g_xad_active_password[0]) {
        password_ptr = write_68k_cstr_limited(
            XAD_EXTRACT_PASSWORD_ADDR, XAD_EXTRACT_PASSWORD_CAPACITY,
            g_xad_active_password);
        if (!password_ptr)
            return 0;
    }

    err_txt[0] = 0;
    file_name_raw[0] = 0;
    file_name_rel[0] = 0;
    file_output_path[0] = 0;

    while (ptr_in_ram_range(node, 60) && guard < 4096u) {
        uint32_t next = m68k_mem_rd32be_at(node + XADFI_OFF_NEXT);
        uint32_t entry_num_local = m68k_mem_rd32be_at(node + XADFI_OFF_ENTRYNUMBER);
        uint32_t file_flags = m68k_mem_rd32be_at(node + XADFI_OFF_FLAGS);
        uint32_t file_size_hint = m68k_mem_rd32be_at(node + XADFI_OFF_SIZE);
        uint32_t file_name_ptr = m68k_mem_rd32be_at(node + XADFI_OFF_FILENAME);
        uint32_t unarc_rc = 0xFFFFFFFFu;
        uint32_t out_size = 0;
        uint32_t host_written_size = 0;
        uint32_t output_handle = 0;
        int      treat_as_directory = 0;
        int      host_output_ready = 0;
        FILE*    out_f;
        size_t   written;

        if (entry_num_local == 0)
            entry_num_local = guard + 1u;
        if (selected_entry > 0 && entry_num_local != selected_entry) {
            if (next == 0 || next == node)
                break;
            node = next;
            guard++;
            continue;
        }
        if (selected_entry > 0 && entry_num_local == selected_entry) {
            selected_entry_found = 1;
        }
        file_name_raw[0] = 0;
        if (ptr_in_ram_range(file_name_ptr, 1)) {
            read_68k_cstr_safe(file_name_ptr, file_name_raw, sizeof(file_name_raw));
        }

        if (selected_file_norm[0]) {
            char file_name_lookup[384];
            normalize_archive_entry_lookup_path(file_name_raw, file_name_lookup,
                                                sizeof(file_name_lookup));
            if (_stricmp(file_name_lookup, selected_file_norm) != 0) {
                if (next == 0 || next == node)
                    break;
                node = next;
                guard++;
                continue;
            }
            selected_file_found = 1;
        }

        sanitize_relative_archive_path(file_name_raw, file_name_rel,
                                       sizeof(file_name_rel));
        if (file_name_rel[0] == 0) {
            snprintf(file_name_rel, sizeof(file_name_rel) - 1, "entry_%u.bin",
                     (unsigned)entry_num_local);
            file_name_rel[sizeof(file_name_rel) - 1] = 0;
        }

        snprintf(file_output_path, sizeof(file_output_path) - 1, "%s" HOST_SEP_STR "%s",
                 file_root_output, file_name_rel);
        file_output_path[sizeof(file_output_path) - 1] = 0;

        {
            size_t rel_len = strlen(file_name_rel);
            if (rel_len > 0) {
                char last = file_name_rel[rel_len - 1];
                if (last == '/' || last == '\\')
                    treat_as_directory = 1;
            }
        }
        if ((file_flags & XADFIF_DIRECTORY) != 0u)
            treat_as_directory = 1;

        if (treat_as_directory) {
            if (!ensure_directory_recursive_host(file_output_path)) {
                out->error_code = 0xFFFFFFFFu;
                out->output_len = file_written_bytes;
                out->output_entries = file_written_entries;
                return 0;
            }
            if (next == 0 || next == node)
                break;
            node = next;
            guard++;
            continue;
        }

        if (!ensure_parent_directories_host(file_output_path)) {
            out->error_code = 0xFFFFFFFFu;
            out->output_len = file_written_bytes;
            out->output_entries = file_written_entries;
            return 0;
        }
        if (use_output_filename) {
            (void)remove(file_output_path);
            output_handle = dos_open_host_output(file_output_path);
            if (output_handle == 0) {
                out->error_code = 0xFFFFFFFFu;
                out->output_len = file_written_bytes;
                out->output_entries = file_written_entries;
                return 0;
            }
        }

        m68k_mem_wr32be_at(unarc_tags + 0, XAD_ENTRYNUMBER);
        m68k_mem_wr32be_at(unarc_tags + 4, entry_num_local);
        if (use_output_filename) {
            m68k_mem_wr32be_at(unarc_tags + 8, XAD_OUTFILEHANDLE);
            m68k_mem_wr32be_at(unarc_tags + 12, output_handle);
            m68k_mem_wr32be_at(unarc_tags + 24, XAD_PROGRESSHOOK);
            m68k_mem_wr32be_at(unarc_tags + 28, progress_hook_addr);
            if (password_ptr) {
                m68k_mem_wr32be_at(unarc_tags + 32, XAD_PASSWORD);
                m68k_mem_wr32be_at(unarc_tags + 36, password_ptr);
                m68k_mem_wr32be_at(unarc_tags + 40, TAG_DONE);
                m68k_mem_wr32be_at(unarc_tags + 44, 0);
            } else {
                m68k_mem_wr32be_at(unarc_tags + 32, TAG_DONE);
                m68k_mem_wr32be_at(unarc_tags + 36, 0);
            }
        } else {
            m68k_mem_wr32be_at(unarc_tags + 8, XAD_OUTMEMORY);
            m68k_mem_wr32be_at(unarc_tags + 12, unarc_out_addr);
            m68k_mem_wr32be_at(unarc_tags + 16, XAD_OUTSIZE);
            m68k_mem_wr32be_at(unarc_tags + 20, unarc_out_size);
            m68k_mem_wr32be_at(unarc_tags + 24, XAD_PROGRESSHOOK);
            m68k_mem_wr32be_at(unarc_tags + 28, progress_hook_addr);
            if (password_ptr) {
                m68k_mem_wr32be_at(unarc_tags + 32, XAD_PASSWORD);
                m68k_mem_wr32be_at(unarc_tags + 36, password_ptr);
                m68k_mem_wr32be_at(unarc_tags + 40, TAG_DONE);
                m68k_mem_wr32be_at(unarc_tags + 44, 0);
            } else {
                m68k_mem_wr32be_at(unarc_tags + 32, TAG_DONE);
                m68k_mem_wr32be_at(unarc_tags + 36, 0);
            }
        }

        print_trace("[XAD][DEC][3f] lvo=%d entry=%u name='%s' out=0x%08X size=%u\n",
                    (int)unarc_lvo, (unsigned)entry_num_local, file_name_rel,
                    (unsigned)unarc_out_addr, (unsigned)unarc_out_size);

        if (!call_xad_lvo((int32_t)unarc_lvo, 0, 0, ai, unarc_tags, 0, &unarc_rc,
                          NULL)) {
            if (output_handle != 0) {
                (void)dos_close_host_file(output_handle);
                output_handle = 0;
            }
            if (use_output_filename) {
                last_error = 0xFFFFFFFFu;
                if (next == 0 || next == node)
                    break;
                node = next;
                guard++;
                continue;
            }
            out->error_code = 0xFFFFFFFFu;
            out->output_len = file_written_bytes;
            out->output_entries = file_written_entries;
            return 0;
        }

        out_size = m68k_mem_rd32be_at(ai + XADAI_OFF_OUTSIZE);
        if (out_size == 0)
            out_size = m68k_mem_rd32be_at(ai + XADAI_OFF_OUTPOS);
        if (!use_output_filename && out_size > unarc_out_size)
            out_size = unarc_out_size;

        if (output_handle != 0) {
            (void)dos_close_host_file(output_handle);
            output_handle = 0;
        }

        if (use_output_filename) {
            FILE* probe = fopen(file_output_path, "rb");
            if (probe) {
                if (fseek(probe, 0, SEEK_END) == 0) {
                    long sz = ftell(probe);
                    if (sz > 0) {
                        host_written_size = (uint32_t)sz;
                    }
                }
                fclose(probe);
                host_output_ready = 1;
            }
        }

        if (unarc_rc != 0) {
            err_txt[0] = 0;
            if (xad_get_error_text(unarc_rc, err_txt, sizeof(err_txt)) &&
                err_txt[0]) {
                print_trace("[XAD][DEC][3f] lvo=%d errtxt='%s'\n", (int)unarc_lvo,
                            err_txt);
            }
            if (use_output_filename || out_size == 0 ||
                !ptr_in_ram_range(unarc_out_addr, out_size)) {
                out->error_code = unarc_rc;
                out->output_len = file_written_bytes;
                out->output_entries = file_written_entries;
                return 0;
            }
            print_trace(
                "[XAD][DEC][3f] lvo=%d accepted non-zero rc after "
                "memory output entry=%u size=%u\n",
                (int)unarc_lvo, (unsigned)entry_num_local,
                (unsigned)out_size);
        }

        if (use_output_filename) {
            if (!host_output_ready) {
                out->error_code = 0xFFFFFFFFu;
                out->output_len = file_written_bytes;
                out->output_entries = file_written_entries;
                return 0;
            }
            out_size = host_written_size;
        }

        if (!use_output_filename) {
            out_f = fopen(file_output_path, "wb");
            if (!out_f) {
                out->error_code = 0xFFFFFFFFu;
                out->output_len = file_written_bytes;
                out->output_entries = file_written_entries;
                return 0;
            }
            written = fwrite(&g_ram[unarc_out_addr], 1, out_size, out_f);
            fclose(out_f);
            if (written != out_size) {
                out->error_code = 0xFFFFFFFFu;
                out->output_len = file_written_bytes;
                out->output_entries = file_written_entries;
                return 0;
            }
        }

        file_written_bytes += out_size;
        file_written_entries++;
        out->output_len = file_written_bytes;
        out->output_entries = file_written_entries;

        if (next == 0 || next == node)
            break;
        node = next;
        guard++;
    }

    if (file_written_entries == 0) {
        out->success = 0;
        out->error_code = last_error ? last_error : 0xFFFFFFFFu;
        out->output_len = 0;
        out->output_entries =
            (selected_entry_found || selected_file_found) ? 1u : 0u;
        if (selected_entry > 0 && !selected_entry_found) {
            out->error_code = 0xFFFFFFFFu;
        }
        if (selected_file_norm[0] && !selected_file_found) {
            out->error_code = 0xFFFFFFFFu;
        }
        return 0;
    }

    out->success = 1;
    out->error_code = 0;
    return 1;
}

int xad_recog_file(uint32_t source_ptr_68k, uint32_t source_len,
                   xad_recog_result_t* out) {
    uint32_t ret_d0 = 0;
    uint32_t ret_a0 = 0;
    uint32_t client_ptr = 0;
    uint32_t name_ptr;
    uint32_t recog_input_len = source_len;

    if (!out)
        return 0;
    memset(out, 0, sizeof(*out));

    if (source_ptr_68k == 0 || source_len == 0 ||
        source_ptr_68k + source_len >= RAM_SIZE) {
        strcpy(out->archiver_name, "<invalid-input>");
        return 0;
    }

    if (!g_xadmaster_base && !xad_init_library()) {
        strcpy(out->archiver_name, "<init-failed>");
        return 0;
    }

    if (ptr_in_ram_range(g_xadmaster_base + XADMB_RECOGSIZE_OFF, 4)) {
        uint32_t recog_size =
            m68k_mem_rd32be_at(g_xadmaster_base + XADMB_RECOGSIZE_OFF);
        if (recog_size > 0 && recog_size < recog_input_len) {
            recog_input_len = recog_size;
        }
    }

    if (call_xad_lvo(XAD_LVO_RECOG_FILE, recog_input_len, 0, source_ptr_68k, 0, 0,
                     &ret_d0, &ret_a0)) {
        client_ptr = ret_d0;
        if (!looks_plausible_client_ptr(client_ptr, source_ptr_68k) &&
            looks_plausible_client_ptr(ret_a0, source_ptr_68k)) {
            client_ptr = ret_a0;
        }
        if (!looks_plausible_client_ptr(client_ptr, source_ptr_68k) && ret_d0 &&
            ret_d0 < (RAM_SIZE >> 2)) {
            uint32_t bptr_candidate = ret_d0 << 2;
            if (looks_plausible_client_ptr(bptr_candidate, source_ptr_68k)) {
                client_ptr = bptr_candidate;
            }
        }
        print_trace(
            "[XAD] xadRecogFileA returns D0=0x%08X A0=0x%08X resolved=0x%08X\n",
            ret_d0, ret_a0, client_ptr);
    } else {
        out->error_code = 0xFFFFFFFFu;
        strcpy(out->archiver_name, "<call-failed>");
        return 0;
    }

    out->valid = 1;
    out->recognized =
        looks_plausible_client_ptr(client_ptr, source_ptr_68k) ? 1 : 0;
    out->client_ptr = client_ptr;

    if (!looks_plausible_client_ptr(client_ptr, source_ptr_68k)) {
        client_ptr = 0;
    }

    if (!out->recognized) {
        if (!xad_try_recog_disk_filesystem(source_ptr_68k, source_len, out)) {
            strcpy(out->archiver_name, "<none>");
            return 0;
        }
        return 1;
    }

    out->client_version = m68k_mem_rd16be_at(client_ptr + 4);
    out->master_version = m68k_mem_rd16be_at(client_ptr + 6);
    out->archiver_version = m68k_mem_rd16be_at(client_ptr + 8);
    out->archiver_revision = m68k_mem_rd16be_at(client_ptr + 10);
    out->recog_size = m68k_mem_rd32be_at(client_ptr + 12);
    out->flags = m68k_mem_rd32be_at(client_ptr + 16);
    out->identifier = m68k_mem_rd32be_at(client_ptr + 20);

    name_ptr = m68k_mem_rd32be_at(client_ptr + 24);
    read_68k_cstr_safe(name_ptr, out->archiver_name, sizeof(out->archiver_name));
    if (out->archiver_name[0] == 0) {
        strcpy(out->archiver_name, "<none>");
    }

    return 1;
}

int xad_probe_getinfo(uint32_t source_ptr_68k, uint32_t source_len,
                      const char*                 source_path,
                      xad_getinfo_probe_result_t* out) {
    uint32_t ai_ptr = 0;
    uint32_t getinfo_rc = 0;
    uint32_t tags_ptr = 0x00014800;
    uint32_t ai_flags = 0;
    uint32_t file_info_ptr = 0;
    uint32_t disk_info_ptr = 0;
    uint32_t client_ptr = 0;
    uint32_t source_name_ptr = 0;
    uint32_t password_ptr = 0;

    if (!out)
        return 0;
    memset(out, 0, sizeof(*out));

    if (source_ptr_68k == 0 || source_len == 0 ||
        !ptr_in_ram_range(source_ptr_68k, source_len)) {
        out->error_code = 0xFFFFFFFFu;
        return 0;
    }

    if (!g_xadmaster_base && !xad_init_library()) {
        out->error_code = 0xFFFFFFFFu;
        return 0;
    }

    if (!call_xad_lvo(XAD_LVO_ALLOC_OBJECT, XADOBJ_ARCHIVEINFO, 0, 0, 0, 0,
                      &ai_ptr, NULL) ||
        !ptr_in_ram_range(ai_ptr, 64)) {
        out->error_code = 0xFFFFFFFFu;
        return 0;
    }

    if (!ptr_in_ram_range(tags_ptr, 40)) {
        out->error_code = 0xFFFFFFFFu;
        (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
        return 0;
    }

    if (source_path && source_path[0]) {
        source_name_ptr = write_68k_cstr_limited(
            XAD_PROBE_SOURCE_NAME_ADDR, XAD_PROBE_SOURCE_NAME_CAPACITY,
            source_path);
        if (!source_name_ptr) {
            out->error_code = 0xFFFFFFFFu;
            (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
            return 0;
        }
    }
    if (g_xad_active_password[0]) {
        password_ptr = write_68k_cstr_limited(
            XAD_PROBE_PASSWORD_ADDR, XAD_PROBE_PASSWORD_CAPACITY,
            g_xad_active_password);
        if (!password_ptr) {
            out->error_code = 0xFFFFFFFFu;
            (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
            return 0;
        }
    }

    if (source_name_ptr) {
        m68k_mem_wr32be_at(tags_ptr + 0, XAD_INFILENAME);
        m68k_mem_wr32be_at(tags_ptr + 4, source_name_ptr);
        if (password_ptr) {
            m68k_mem_wr32be_at(tags_ptr + 8, XAD_PASSWORD);
            m68k_mem_wr32be_at(tags_ptr + 12, password_ptr);
            m68k_mem_wr32be_at(tags_ptr + 16, TAG_DONE);
            m68k_mem_wr32be_at(tags_ptr + 20, 0);
        } else {
            m68k_mem_wr32be_at(tags_ptr + 8, TAG_DONE);
            m68k_mem_wr32be_at(tags_ptr + 12, 0);
        }
    } else {
        m68k_mem_wr32be_at(tags_ptr + 0, XAD_INMEMORY);
        m68k_mem_wr32be_at(tags_ptr + 4, source_ptr_68k);
        m68k_mem_wr32be_at(tags_ptr + 8, XAD_INSIZE);
        m68k_mem_wr32be_at(tags_ptr + 12, source_len);
        if (password_ptr) {
            m68k_mem_wr32be_at(tags_ptr + 16, XAD_PASSWORD);
            m68k_mem_wr32be_at(tags_ptr + 20, password_ptr);
            m68k_mem_wr32be_at(tags_ptr + 24, TAG_DONE);
            m68k_mem_wr32be_at(tags_ptr + 28, 0);
        } else {
            m68k_mem_wr32be_at(tags_ptr + 16, TAG_DONE);
            m68k_mem_wr32be_at(tags_ptr + 20, 0);
        }
    }

    if (!call_xad_lvo(XAD_LVO_GET_INFO, 0, 0, ai_ptr, tags_ptr, 0, &getinfo_rc,
                      NULL)) {
        out->error_code = 0xFFFFFFFFu;
        (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
        return 0;
    }

    out->valid = 1;
    out->error_code = getinfo_rc;
    if (getinfo_rc == 0) {
        ai_flags = m68k_mem_rd32be_at(ai_ptr + XADAI_OFF_FLAGS);
        file_info_ptr = m68k_mem_rd32be_at(ai_ptr + XADAI_OFF_FILEINFO);
        disk_info_ptr = m68k_mem_rd32be_at(ai_ptr + XADAI_OFF_DISKINFO);
        client_ptr = m68k_mem_rd32be_at(ai_ptr + 0);
        print_trace(
            "[XAD][GI] ai=0x%08X client(raw)=0x%08X flags=0x%08X "
            "file(raw)=0x%08X disk(raw)=0x%08X\n",
            ai_ptr, client_ptr, ai_flags, file_info_ptr, disk_info_ptr);
        out->ai_flags = ai_flags;

        if (file_info_ptr && !ptr_in_ram_range(file_info_ptr, 8) &&
            file_info_ptr < (RAM_SIZE >> 2)) {
            uint32_t file_aptr = file_info_ptr << 2;
            if (ptr_in_ram_range(file_aptr, 8))
                file_info_ptr = file_aptr;
        }
        if (disk_info_ptr && !ptr_in_ram_range(disk_info_ptr, 8) &&
            disk_info_ptr < (RAM_SIZE >> 2)) {
            uint32_t disk_aptr = disk_info_ptr << 2;
            if (ptr_in_ram_range(disk_aptr, 8))
                disk_info_ptr = disk_aptr;
        }

        if (client_ptr && !ptr_in_ram_range(client_ptr, 28) &&
            client_ptr < (RAM_SIZE >> 2)) {
            uint32_t client_aptr = client_ptr << 2;
            if (ptr_in_ram_range(client_aptr, 28))
                client_ptr = client_aptr;
        }
        if (looks_plausible_client_ptr(client_ptr, source_ptr_68k)) {
            uint32_t name_ptr = m68k_mem_rd32be_at(client_ptr + 24);
            out->client_flags = m68k_mem_rd32be_at(client_ptr + 16);
            read_68k_cstr_safe(name_ptr, out->client_name, sizeof(out->client_name));
        }
        print_trace(
            "[XAD][GI] client(resolved)=0x%08X file(resolved)=0x%08X "
            "disk(resolved)=0x%08X name=%s cflags=0x%08X\n",
            client_ptr, file_info_ptr, disk_info_ptr,
            out->client_name[0] ? out->client_name : "<none>",
            out->client_flags);

        out->recognized =
            ((ai_flags & (XADAIF_FILEARCHIVE | XADAIF_DISKARCHIVE)) != 0u) ||
            ptr_in_ram_range(file_info_ptr, 8) ||
            ptr_in_ram_range(disk_info_ptr, 8);

        (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai_ptr, 0, 0, NULL, NULL);
    }

    (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai_ptr, 0, 0, NULL, NULL);
    return 1;
}

int xad_decrunch_buffer(uint32_t source_ptr_68k, uint32_t source_len,
                        const char* source_path, const char* output_path,
                        uint32_t selected_entry, const char* selected_file,
                        xad_decrunch_result_t* out) {
    uint32_t    ai = 0;
    uint32_t    getinfo_rc = 0xFFFFFFFFu;
    uint32_t    diskinfo_rc = 0xFFFFFFFFu;
    uint32_t    unarc_rc = 0xFFFFFFFFu;
    uint32_t    getinfo_tags = 0x00014600u;
    uint32_t    getdiskinfo_tags = 0x00014680u;
    uint32_t    unarc_tags = 0x00014640u;
    uint32_t    unarc_out_addr = 0;
    uint32_t    unarc_out_size = 0;
    uint32_t    ai_flags = 0;
    uint32_t    file_info_ptr = 0;
    uint32_t    disk_info_ptr = 0;
    uint32_t    entry_num = 1;
    uint32_t    entry_index = 0;
    uint32_t    disk_iter = 0;
    uint32_t    assembled_out_size = 0;
    uint32_t    final_target_size = 0;
    uint32_t    use_cyl_placement = 0;
    uint32_t    disk_sector_size = 0;
    uint32_t    disk_cyl_sectors = 0;
    uint32_t    disk_cylinders = 0;
    uint32_t    chunk_offset = 0;
    uint32_t    entry_low_cyl = 0;
    uint32_t    entry_high_cyl = 0;
    uint32_t    entry_range_bytes = 0;
    uint32_t    unarc_write_addr;
    uint32_t    unarc_write_size;
    uint32_t    disk_entry_count = 0;
    uint32_t    out_size = 0;
    uint32_t    progress_stub_addr = 0x00016000u;
    uint32_t    progress_hook_addr = 0x00016010u;
    char        err_txt[128];
    const char* file_root_output = output_path;
    uint32_t    source_name_ptr = 0;
    uint32_t    password_ptr = 0;
    uint32_t    selected_disk_entry_found = 0;
    char        selected_file_norm[384];

    selected_file_norm[0] = 0;
    if (selected_file && selected_file[0]) {
        normalize_archive_entry_lookup_path(selected_file, selected_file_norm,
                                            sizeof(selected_file_norm));
    }

    if (!out)
        return 0;
    memset(out, 0, sizeof(*out));

    if (source_ptr_68k == 0 || source_len == 0 ||
        !ptr_in_ram_range(source_ptr_68k, source_len)) {
        out->error_code = 0xFFFFFFFFu;
        return 0;
    }
    (void)source_path;

    if (!g_xadmaster_base && !xad_init_library()) {
        out->error_code = 0xFFFFFFFFu;
        return 0;
    }

    if (!ptr_in_ram_range(getinfo_tags, 40) ||
        !ptr_in_ram_range(getdiskinfo_tags, 40) ||
        !ptr_in_ram_range(unarc_tags, 48)) {
        out->error_code = 0xFFFFFFFFu;
        return 0;
    }

    if (!xad_choose_output_buffer(source_ptr_68k, source_len,
                                  XAD_UNARC_OUTPUT_LIMIT, &unarc_out_addr,
                                  &unarc_out_size)) {
        out->error_code = 0xFFFFFFFFu;
        return 0;
    }

    print_trace(
        "[XAD][DEC] output scratch addr=0x%08X size=%u source=0x%08X "
        "len=%u hunk_end=0x%08X\n",
        (unsigned)unarc_out_addr, (unsigned)unarc_out_size,
        (unsigned)source_ptr_68k, (unsigned)source_len,
        (unsigned)g_hunk_load_end);

    if (g_xad_active_password[0]) {
        password_ptr = write_68k_cstr_limited(
            XAD_DISK_PASSWORD_ADDR, XAD_DISK_PASSWORD_CAPACITY,
            g_xad_active_password);
        if (!password_ptr) {
            out->error_code = 0xFFFFFFFFu;
            return 0;
        }
    }

    if (!ptr_in_ram_range(progress_stub_addr, 6) ||
        !ptr_in_ram_range(progress_hook_addr, 20)) {
        out->error_code = 0xFFFFFFFFu;
        return 0;
    }

    memset(&g_ram[progress_hook_addr], 0, 20);
    g_ram[progress_stub_addr + 0] = 0x70;
    g_ram[progress_stub_addr + 1] = 0x01;
    g_ram[progress_stub_addr + 2] = 0x48;
    g_ram[progress_stub_addr + 3] = 0x40;
    g_ram[progress_stub_addr + 4] = 0x4E;
    g_ram[progress_stub_addr + 5] = 0x75;
    m68k_mem_wr32be_at(progress_hook_addr + 8, progress_stub_addr);

    err_txt[0] = 0;

    /* Step 1: allocate fresh xadArchiveInfo */
    if (!call_xad_lvo(XAD_LVO_ALLOC_OBJECT, XADOBJ_ARCHIVEINFO, 0, 0, 0, 0, &ai,
                      NULL) ||
        !ptr_in_ram_range(ai, 64)) {
        out->error_code = 0xFFFFFFFFu;
        return 0;
    }

    /* Step 2a: xadGetInfo — identifies format and fills xai_Client/flags.
       For disk archivers like SuperDuper3 the disk-entry list may be empty
       here; that is documented behaviour ("the structure may contain empty
       lists"). We proceed to DiskUnArc regardless. */
    m68k_mem_wr32be_at(getinfo_tags + 0, XAD_INMEMORY);
    m68k_mem_wr32be_at(getinfo_tags + 4, source_ptr_68k);
    m68k_mem_wr32be_at(getinfo_tags + 8, XAD_INSIZE);
    m68k_mem_wr32be_at(getinfo_tags + 12, source_len);
    if (password_ptr) {
        m68k_mem_wr32be_at(getinfo_tags + 16, XAD_PASSWORD);
        m68k_mem_wr32be_at(getinfo_tags + 20, password_ptr);
        m68k_mem_wr32be_at(getinfo_tags + 24, TAG_DONE);
        m68k_mem_wr32be_at(getinfo_tags + 28, 0);
    } else {
        m68k_mem_wr32be_at(getinfo_tags + 16, TAG_DONE);
        m68k_mem_wr32be_at(getinfo_tags + 20, 0);
    }

    print_trace("[XAD][DEC][2a] tags @0x%08X\n", getinfo_tags);
    print_trace("[XAD][DEC][2a] tag0=0x%08X val0=0x%08X\n",
                m68k_mem_rd32be_at(getinfo_tags + 0),
                m68k_mem_rd32be_at(getinfo_tags + 4));
    print_trace("[XAD][DEC][2a] tag1=0x%08X val1=0x%08X\n",
                m68k_mem_rd32be_at(getinfo_tags + 8),
                m68k_mem_rd32be_at(getinfo_tags + 12));
    print_trace("[XAD][DEC][2a] tag2=0x%08X val2=0x%08X\n",
                m68k_mem_rd32be_at(getinfo_tags + 16),
                m68k_mem_rd32be_at(getinfo_tags + 20));

    if (!call_xad_lvo(XAD_LVO_GET_INFO, 0, 0, ai, getinfo_tags, 0, &getinfo_rc,
                      NULL)) {
        print_trace("[XAD][DEC][2a] xadGetInfo call transport failed\n");
        out->error_code = 0xFFFFFFFFu;
        goto cleanup;
    }

    out->valid = 1;

    ai_flags = m68k_mem_rd32be_at(ai + XADAI_OFF_FLAGS);
    file_info_ptr = m68k_mem_rd32be_at(ai + XADAI_OFF_FILEINFO);
    disk_info_ptr = m68k_mem_rd32be_at(ai + XADAI_OFF_DISKINFO);
    print_trace("[XAD][DEC][2a] xadGetInfo rc=0x%08X\n", getinfo_rc);
    print_trace(
        "[XAD][DEC][2a] ai @0x%08X client=0x%08X privClient=0x%08X "
        "passwd=0x%08X\n",
        ai, m68k_mem_rd32be_at(ai + 0), m68k_mem_rd32be_at(ai + 4),
        m68k_mem_rd32be_at(ai + 8));
    print_trace("[XAD][DEC][2a] ai flags=0x%08X lowCyl=0x%08X highCyl=0x%08X\n",
                m68k_mem_rd32be_at(ai + 12), m68k_mem_rd32be_at(ai + 16),
                m68k_mem_rd32be_at(ai + 20));
    print_trace(
        "[XAD][DEC][2a] ai inPos=0x%08X inSize=0x%08X outPos=0x%08X "
        "outSize=0x%08X\n",
        m68k_mem_rd32be_at(ai + 24), m68k_mem_rd32be_at(ai + 28),
        m68k_mem_rd32be_at(ai + 32), m68k_mem_rd32be_at(ai + 36));
    print_trace(
        "[XAD][DEC][2a] ai fileInfo=0x%08X diskInfo=0x%08X "
        "curFile=0x%08X curDisk=0x%08X\n",
        file_info_ptr, disk_info_ptr, m68k_mem_rd32be_at(ai + 48),
        m68k_mem_rd32be_at(ai + 52));

    if (getinfo_rc != 0) {
        if (xad_get_error_text(getinfo_rc, err_txt, sizeof(err_txt)) &&
            err_txt[0]) {
            print_trace("[XAD][DEC][2a] xadGetInfo errtxt='%s'\n", err_txt);
        }

        (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai, 0, 0, NULL, NULL);
        ai = 0;
        if (!call_xad_lvo(XAD_LVO_ALLOC_OBJECT, XADOBJ_ARCHIVEINFO, 0, 0, 0, 0, &ai,
                          NULL) ||
            !ptr_in_ram_range(ai, 64)) {
            out->error_code = 0xFFFFFFFFu;
            goto cleanup;
        }

        if (source_path && source_path[0]) {
            source_name_ptr = write_68k_cstr_limited(
                XAD_DISK_SOURCE_NAME_ADDR, XAD_DISK_SOURCE_NAME_CAPACITY,
                source_path);
        }
        if (source_name_ptr) {
            m68k_mem_wr32be_at(getdiskinfo_tags + 0, XAD_INFILENAME);
            m68k_mem_wr32be_at(getdiskinfo_tags + 4, source_name_ptr);
            if (password_ptr) {
                m68k_mem_wr32be_at(getdiskinfo_tags + 8, XAD_PASSWORD);
                m68k_mem_wr32be_at(getdiskinfo_tags + 12, password_ptr);
                m68k_mem_wr32be_at(getdiskinfo_tags + 16, TAG_DONE);
                m68k_mem_wr32be_at(getdiskinfo_tags + 20, 0);
            } else {
                m68k_mem_wr32be_at(getdiskinfo_tags + 8, TAG_DONE);
                m68k_mem_wr32be_at(getdiskinfo_tags + 12, 0);
            }
        } else {
            m68k_mem_wr32be_at(getdiskinfo_tags + 0, XAD_INMEMORY);
            m68k_mem_wr32be_at(getdiskinfo_tags + 4, source_ptr_68k);
            m68k_mem_wr32be_at(getdiskinfo_tags + 8, XAD_INSIZE);
            m68k_mem_wr32be_at(getdiskinfo_tags + 12, source_len);
            if (password_ptr) {
                m68k_mem_wr32be_at(getdiskinfo_tags + 16, XAD_PASSWORD);
                m68k_mem_wr32be_at(getdiskinfo_tags + 20, password_ptr);
                m68k_mem_wr32be_at(getdiskinfo_tags + 24, TAG_DONE);
                m68k_mem_wr32be_at(getdiskinfo_tags + 28, 0);
            } else {
                m68k_mem_wr32be_at(getdiskinfo_tags + 16, TAG_DONE);
                m68k_mem_wr32be_at(getdiskinfo_tags + 20, 0);
            }
        }

        if (!call_xad_lvo(XAD_LVO_GET_DISK_INFO, 0, 0, ai, getdiskinfo_tags, 0,
                          &diskinfo_rc, NULL)) {
            out->error_code = 0xFFFFFFFFu;
            goto cleanup;
        }

        print_trace("[XAD][DEC][2b] xadGetDiskInfo rc=0x%08X\n", diskinfo_rc);
        if (diskinfo_rc != 0) {
            out->error_code = diskinfo_rc;
            goto cleanup;
        }

        ai_flags = m68k_mem_rd32be_at(ai + XADAI_OFF_FLAGS);
        file_info_ptr = m68k_mem_rd32be_at(ai + XADAI_OFF_FILEINFO);
        disk_info_ptr = m68k_mem_rd32be_at(ai + XADAI_OFF_DISKINFO);
        print_trace(
            "[XAD][DEC][2b] ai flags=0x%08X fileInfo=0x%08X diskInfo=0x%08X\n",
            ai_flags, file_info_ptr, disk_info_ptr);
    }

    if (ptr_in_ram_range(file_info_ptr, 8)) {
        if (!file_root_output || !file_root_output[0])
            file_root_output = "xad_out";
        out->output_ptr_68k = 0;
        out->output_len = 0;

        if (getinfo_rc == 0) {
            out->used_file_unarc = 1;
            if (!xad_extract_file_entries(ai, file_info_ptr, XAD_LVO_FILE_UNARC, 0,
                                          unarc_tags, unarc_out_addr, unarc_out_size,
                                          progress_hook_addr, file_root_output,
                                          selected_entry, selected_file, out)) {
                if (out->error_code == 7u) {
                    print_trace(
                        "[XAD][DEC][3f] retry file_unarc with output filename "
                        "mode (rc=7)\n");
                    if (!xad_extract_file_entries(
                            ai, file_info_ptr, XAD_LVO_FILE_UNARC, 1, unarc_tags,
                            unarc_out_addr, unarc_out_size, progress_hook_addr,
                            file_root_output, selected_entry, selected_file, out)) {
                        goto cleanup;
                    }
                } else {
                    goto cleanup;
                }
            }
        } else {
            out->used_disk_file_unarc = 1;
            if (!xad_extract_file_entries(
                    ai, file_info_ptr, XAD_LVO_DISK_FILE_UNARC, 1, unarc_tags,
                    unarc_out_addr, unarc_out_size, progress_hook_addr,
                    file_root_output, selected_entry, selected_file, out)) {
                goto cleanup;
            }
        }

        goto cleanup;
    }

    if (getinfo_rc != 0 && !ptr_in_ram_range(disk_info_ptr, 8)) {
        out->error_code = diskinfo_rc;
        goto cleanup;
    }

    /* Step 3: xadDiskUnArc — DO NOT call xadFreeInfo before this.
       For multi-entry disk archives use xdi_LowCyl/xdi_HighCyl to place
       chunks at proper offsets in final image. Missing ranges remain zeroed. */
    out->used_disk_unarc = 1;
    out->output_ptr_68k = unarc_out_addr;
    out->output_len = 0;

    if (ptr_in_ram_range(disk_info_ptr, 52)) {
        disk_sector_size = m68k_mem_rd32be_at(disk_info_ptr + XADDI_OFF_SECTORSIZE);
        disk_cyl_sectors = m68k_mem_rd32be_at(disk_info_ptr + XADDI_OFF_CYLSECTORS);
        disk_cylinders = m68k_mem_rd32be_at(disk_info_ptr + XADDI_OFF_CYLINDERS);
        if (disk_sector_size > 0 && disk_cyl_sectors > 0 && disk_cylinders > 0) {
            uint64_t full_size = (uint64_t)disk_sector_size *
                                 (uint64_t)disk_cyl_sectors *
                                 (uint64_t)disk_cylinders;
            if (full_size > 0 && full_size <= unarc_out_size) {
                final_target_size = (uint32_t)full_size;
                use_cyl_placement = 1;
            }
        }
    }

    if (use_cyl_placement && final_target_size > 0) {
        memset(&g_ram[unarc_out_addr], 0, final_target_size);
    }

    if (ptr_in_ram_range(disk_info_ptr, 8)) {
        uint32_t node = disk_info_ptr;
        while (ptr_in_ram_range(node, 8) && disk_entry_count < 1024u) {
            disk_entry_count++;
            node = m68k_mem_rd32be_at(node + XADDI_OFF_NEXT);
            if (node == 0)
                break;
        }
    }
    if (disk_entry_count == 0)
        disk_entry_count = 1;

    disk_iter = disk_info_ptr;
    for (entry_index = 0; entry_index < disk_entry_count; entry_index++) {
        if (entry_index == 0) {
            entry_num = 1;
            if (ptr_in_ram_range(disk_iter, 8)) {
                uint32_t en0 = m68k_mem_rd32be_at(disk_iter + XADDI_OFF_ENTRYNUMBER);
                if (en0 != 0)
                    entry_num = en0;
            }
        } else if (ptr_in_ram_range(disk_iter, 8)) {
            uint32_t en = m68k_mem_rd32be_at(disk_iter + XADDI_OFF_ENTRYNUMBER);
            if (en != 0)
                entry_num = en;
        } else {
            entry_num = entry_index + 1u;
        }

        if (selected_entry > 0 && entry_num != selected_entry) {
            if (ptr_in_ram_range(disk_iter, 8)) {
                uint32_t next_selected_skip =
                    m68k_mem_rd32be_at(disk_iter + XADDI_OFF_NEXT);
                disk_iter = next_selected_skip;
            }
            continue;
        }

        if (selected_file_norm[0] && ptr_in_ram_range(disk_iter, 12)) {
            uint32_t disk_name_ptr =
                m68k_mem_rd32be_at(disk_iter + XADDI_OFF_ENTRYINFO);
            char disk_name_raw[384];
            char disk_name_lookup[384];
            disk_name_raw[0] = 0;
            disk_name_lookup[0] = 0;
            if (ptr_in_ram_range(disk_name_ptr, 1)) {
                read_68k_cstr_safe(disk_name_ptr, disk_name_raw, sizeof(disk_name_raw));
            }
            normalize_archive_entry_lookup_path(disk_name_raw, disk_name_lookup,
                                                sizeof(disk_name_lookup));
            if (_stricmp(disk_name_lookup, selected_file_norm) != 0) {
                if (ptr_in_ram_range(disk_iter, 8)) {
                    uint32_t next_file_skip =
                        m68k_mem_rd32be_at(disk_iter + XADDI_OFF_NEXT);
                    disk_iter = next_file_skip;
                }
                continue;
            }
            selected_disk_entry_found = 1;
        }

        if (use_cyl_placement && ptr_in_ram_range(disk_iter, 52) &&
            disk_sector_size > 0 && disk_cyl_sectors > 0) {
            entry_low_cyl = m68k_mem_rd32be_at(disk_iter + XADDI_OFF_LOWCYL);
            entry_high_cyl = m68k_mem_rd32be_at(disk_iter + XADDI_OFF_HIGHCYL);
            if (entry_high_cyl >= entry_low_cyl) {
                uint64_t cyl_bytes =
                    (uint64_t)disk_sector_size * (uint64_t)disk_cyl_sectors;
                uint64_t off64 = cyl_bytes * (uint64_t)entry_low_cyl;
                uint64_t len64 =
                    cyl_bytes * ((uint64_t)(entry_high_cyl - entry_low_cyl) + 1u);
                if (off64 < (uint64_t)final_target_size) {
                    chunk_offset = (uint32_t)off64;
                    entry_range_bytes =
                        (len64 > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)len64;
                    unarc_write_addr = unarc_out_addr + chunk_offset;
                    unarc_write_size = final_target_size - chunk_offset;
                    if (entry_range_bytes < unarc_write_size)
                        unarc_write_size = entry_range_bytes;
                } else {
                    unarc_write_addr = 0;
                    unarc_write_size = 0;
                }
            } else {
                unarc_write_addr = 0;
                unarc_write_size = 0;
            }
        } else {
            if (assembled_out_size >= unarc_out_size) {
                out->error_code = 0xFFFFFFFFu;
                goto cleanup;
            }
            chunk_offset = assembled_out_size;
            unarc_write_addr = unarc_out_addr + assembled_out_size;
            unarc_write_size = unarc_out_size - assembled_out_size;
        }

        if (unarc_write_addr == 0 || unarc_write_size == 0) {
            print_trace(
                "[XAD][DEC][3] skip entry=%u due to empty/out-of-range cyl span\n",
                (unsigned)entry_num);
            if (ptr_in_ram_range(disk_iter, 8)) {
                uint32_t next_skip = m68k_mem_rd32be_at(disk_iter + XADDI_OFF_NEXT);
                disk_iter = next_skip;
            }
            continue;
        }

        if (selected_entry > 0 && entry_num == selected_entry) {
            selected_disk_entry_found = 1;
        }

        m68k_mem_wr32be_at(unarc_tags + 0, XAD_ENTRYNUMBER);
        m68k_mem_wr32be_at(unarc_tags + 4, entry_num);
        m68k_mem_wr32be_at(unarc_tags + 8, XAD_OUTMEMORY);
        m68k_mem_wr32be_at(unarc_tags + 12, unarc_write_addr);
        m68k_mem_wr32be_at(unarc_tags + 16, XAD_OUTSIZE);
        m68k_mem_wr32be_at(unarc_tags + 20, unarc_write_size);
        m68k_mem_wr32be_at(unarc_tags + 24, XAD_PROGRESSHOOK);
        m68k_mem_wr32be_at(unarc_tags + 28, progress_hook_addr);
        if (password_ptr) {
            m68k_mem_wr32be_at(unarc_tags + 32, XAD_PASSWORD);
            m68k_mem_wr32be_at(unarc_tags + 36, password_ptr);
            m68k_mem_wr32be_at(unarc_tags + 40, TAG_DONE);
            m68k_mem_wr32be_at(unarc_tags + 44, 0);
        } else {
            m68k_mem_wr32be_at(unarc_tags + 32, TAG_DONE);
            m68k_mem_wr32be_at(unarc_tags + 36, 0);
        }

        print_trace(
            "[XAD][DEC][3] xadDiskUnArc entry[%u/%u]=%u out=0x%08X size=%u\n",
            (unsigned)(entry_index + 1u), (unsigned)disk_entry_count,
            (unsigned)entry_num, (unsigned)unarc_write_addr,
            (unsigned)unarc_write_size);

        if (!call_xad_lvo(XAD_LVO_DISK_UNARC, 0, 0, ai, unarc_tags, 0, &unarc_rc,
                          NULL)) {
            print_trace(
                "[XAD][DEC][3] xadDiskUnArc call transport failed for entry=%u\n",
                (unsigned)entry_num);
            out->error_code = 0xFFFFFFFFu;
            out->output_len = assembled_out_size;
            goto cleanup;
        }

        out_size = m68k_mem_rd32be_at(ai + XADAI_OFF_OUTSIZE);
        if (out_size == 0)
            out_size = m68k_mem_rd32be_at(ai + XADAI_OFF_OUTPOS);
        if (out_size > unarc_write_size)
            out_size = unarc_write_size;

        print_trace("[XAD][DEC][3] xadDiskUnArc rc=0x%08X entry=%u chunk=%u\n",
                    (unsigned)unarc_rc, (unsigned)entry_num, (unsigned)out_size);

        if (unarc_rc != 0) {
            err_txt[0] = 0;
            if (xad_get_error_text(unarc_rc, err_txt, sizeof(err_txt)) &&
                err_txt[0]) {
                print_trace("[XAD][DEC][3] xadDiskUnArc errtxt='%s'\n", err_txt);
            }
            out->error_code = unarc_rc;
            out->output_len = assembled_out_size + out_size;
            goto cleanup;
        }

        if (use_cyl_placement) {
            uint32_t entry_end = chunk_offset + out_size;
            if (entry_end > assembled_out_size)
                assembled_out_size = entry_end;
        } else {
            assembled_out_size += out_size;
        }
        out->output_len = assembled_out_size;

        if (ptr_in_ram_range(disk_iter, 8)) {
            uint32_t next = m68k_mem_rd32be_at(disk_iter + XADDI_OFF_NEXT);
            disk_iter = next;
        }
    }

    if ((selected_entry > 0 || selected_file_norm[0]) &&
        !selected_disk_entry_found) {
        out->error_code = 0xFFFFFFFFu;
        out->output_entries = 0;
        goto cleanup;
    }

    out->success = 1;
    if (use_cyl_placement && final_target_size > 0) {
        out->output_len = final_target_size;
    } else {
        out->output_len = assembled_out_size;
    }
    out->error_code = 0;
    out->output_entries =
        (selected_entry > 0 || selected_file_norm[0]) ? 1u : disk_entry_count;

cleanup:
    /* Step 4: xadFreeInfo (must come AFTER UnArc, not before) */
    (void)call_xad_lvo(XAD_LVO_FREE_INFO, 0, 0, ai, 0, 0, NULL, NULL);
    /* Step 5: xadFreeObject */
    (void)call_xad_lvo(XAD_LVO_FREE_OBJECT, 0, 0, ai, 0, 0, NULL, NULL);

    return out->success ? 1 : 0;
}
