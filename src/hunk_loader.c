#include "flow_path_utils.h"
#include "shim_api.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

extern uint8_t* g_ram;
int32_t         svc_allocmem(uint32_t size, uint32_t flags);
int32_t         svc_allocmem_linear(uint32_t size, uint32_t flags);
int32_t         svc_freemem(uint32_t addr);
uint32_t        g_hunk_load_start = 0;
uint32_t        g_hunk_load_end = 0;
uint32_t        g_xvs_seglist_bptr = 0;
uint32_t        g_xvs_resident_addr = 0;
uint32_t        g_xvs_rt_init_addr = 0;
uint8_t         g_xvs_resident_flags = 0;
static uint32_t g_hunk_load_cursor = 0;
static uint32_t g_hunk_last_load_status = HUNK_LOAD_STATUS_NONE;

enum { HUNK_LOW_SCRATCH_CURSOR = HEAP_LOW_BASE };

/* Upper bounds for the scratch-cursor placement regions. The cursor is a bare
   bump allocator, so without an explicit ceiling it silently walks into the
   next region: normal loads (from HEAP_BASE+HEAP_SIZE upward) would reach the
   flow input buffer, and low-memory loads (from HUNK_LOW_SCRATCH_CURSOR
   upward) would reach the bridge call stacks and then the heap. */
#define HUNK_SCRATCH_LIMIT EMU_FILE_INPUT_ADDR
#define HUNK_LOW_SCRATCH_LIMIT EXEC_CALL_SP_XVS
enum
{
    HUNK_LIBRARY_FILE_CACHE_MAX = 16
};

/* Sanity cap on the segment count from the file header. Matches the seglist
   snapshot cap below; real executables use a handful of segments. */
enum
{
    MAX_HUNK_SEGMENTS = 1024
};

typedef struct
{
    char     path[MAX_PATH * 2];
    uint8_t* buffer;
    size_t   length;
} hunk_library_file_cache_entry_t;

/* Cache library file bytes on the host side; emulated library state is still
 * recreated for each fresh runtime init. */
static hunk_library_file_cache_entry_t
                g_hunk_library_file_cache[HUNK_LIBRARY_FILE_CACHE_MAX];
static unsigned g_hunk_library_file_cache_next = 0u;

void hunk_loader_reset_cursor(void) { g_hunk_load_cursor = 0; }

uint32_t hunk_get_last_load_status(void) { return g_hunk_last_load_status; }

const char* hunk_get_last_load_status_text(void) {
    switch (g_hunk_last_load_status) {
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

void hunk_save_loader_state(hunk_loader_state_t* out_state) {
    if (!out_state)
        return;
    out_state->load_cursor = g_hunk_load_cursor;
    out_state->load_start = g_hunk_load_start;
    out_state->load_end = g_hunk_load_end;
    out_state->seglist_bptr = g_xvs_seglist_bptr;
    out_state->resident_addr = g_xvs_resident_addr;
    out_state->rt_init_addr = g_xvs_rt_init_addr;
    out_state->resident_flags = g_xvs_resident_flags;
    out_state->load_status = g_hunk_last_load_status;
}

void hunk_restore_loader_state(const hunk_loader_state_t* state) {
    if (!state)
        return;
    g_hunk_load_cursor = state->load_cursor;
    g_hunk_load_start = state->load_start;
    g_hunk_load_end = state->load_end;
    g_xvs_seglist_bptr = state->seglist_bptr;
    g_xvs_resident_addr = state->resident_addr;
    g_xvs_rt_init_addr = state->rt_init_addr;
    g_xvs_resident_flags = state->resident_flags;
    g_hunk_last_load_status = state->load_status;
}

/* Hunk constants */
enum
{
    HUNK_UNIT = 0x3E7,
    HUNK_NAME = 0x3E8,
    HUNK_CODE = 0x3E9,
    HUNK_DATA = 0x3EA,
    HUNK_BSS = 0x3EB,
    HUNK_RELOC32 = 0x3EC,
    HUNK_SYMBOL = 0x3F0,
    HUNK_DEBUG = 0x3F1,
    HUNK_DREL32 = 0x3F7,
    HUNK_RELOC32SHORT_PPC = 0x3FC,
    HUNK_END = 0x3F2,
    HUNK_HEADER = 0x3F3,
};

typedef struct
{
    const uint8_t* data;
    size_t         len;
    size_t         pos;
} hunk_reader_t;

static uint32_t load_hunk_buffer_into_68k_impl(const uint8_t* buffer,
                                               size_t         length,
                                               const char*    trace_name,
                                               int            use_exec_alloc);

static int try_rd32be(hunk_reader_t* reader, uint32_t* out) {
    const uint8_t* p;
    if (!reader || reader->pos + 4u > reader->len)
        return 0;
    p = &reader->data[reader->pos];
    reader->pos += 4u;
    if (out) {
        *out = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
               ((uint32_t)p[2] << 8) | (uint32_t)p[3];
    }
    return 1;
}

static uint32_t rd32be(hunk_reader_t* reader) {
    uint32_t value = 0;
    (void)try_rd32be(reader, &value);
    return value;
}

static int path_has_windows_drive(const char* path) {
    if (!path)
        return 0;
    if (path[0] == 0 || path[1] != ':')
        return 0;
    return (path[2] == '\\' || path[2] == '/') ? 1 : 0;
}

static void resolve_hunk_load_path(const char* path, char* out,
                                   size_t out_size) {
    if (!out || out_size == 0)
        return;
    out[0] = 0;
    if (!path || !path[0])
        return;

    if (path_has_windows_drive(path) || path[0] == '\\' || path[0] == '/') {
        snprintf(out, out_size - 1, "%s", path);
        out[out_size - 1] = 0;
        return;
    }

    if (_strnicmp(path, "amiga/", 6) != 0 && _strnicmp(path, "amiga\\", 6) != 0 &&
        _strnicmp(path, "amiga_020/", 10) != 0 &&
        _strnicmp(path, "amiga_020\\", 10) != 0) {
        snprintf(out, out_size - 1, "%s", path);
        out[out_size - 1] = 0;
        return;
    }

    flow_amiga_to_host_path(path, out, out_size);
}

static hunk_library_file_cache_entry_t*
find_hunk_library_file_cache_entry(const char* path) {
    unsigned i;

    if (!path || !path[0])
        return NULL;

    for (i = 0; i < HUNK_LIBRARY_FILE_CACHE_MAX; i++) {
        if (g_hunk_library_file_cache[i].path[0] == 0)
            continue;
        if (host_component_compare(g_hunk_library_file_cache[i].path, path) == 0)
            return &g_hunk_library_file_cache[i];
    }

    return NULL;
}

static hunk_library_file_cache_entry_t*
alloc_hunk_library_file_cache_entry(const char* path) {
    hunk_library_file_cache_entry_t* entry;
    unsigned                         i;

    if (!path || !path[0])
        return NULL;

    for (i = 0; i < HUNK_LIBRARY_FILE_CACHE_MAX; i++) {
        if (g_hunk_library_file_cache[i].path[0] != 0)
            continue;
        entry = &g_hunk_library_file_cache[i];
        snprintf(entry->path, sizeof(entry->path), "%s", path);
        entry->path[sizeof(entry->path) - 1] = 0;
        entry->buffer = NULL;
        entry->length = 0u;
        return entry;
    }

    entry = &g_hunk_library_file_cache[g_hunk_library_file_cache_next %
                                       HUNK_LIBRARY_FILE_CACHE_MAX];
    g_hunk_library_file_cache_next++;
    free(entry->buffer);
    entry->buffer = NULL;
    entry->length = 0u;
    snprintf(entry->path, sizeof(entry->path), "%s", path);
    entry->path[sizeof(entry->path) - 1] = 0;
    return entry;
}

static int load_hunk_library_file_cached(const char* path, char* resolved_path,
                                         size_t          resolved_path_size,
                                         const uint8_t** out_buffer,
                                         size_t*         out_length,
                                         const char**    out_trace_path) {
    const char*                      trace_path;
    hunk_library_file_cache_entry_t* entry;
    uint8_t*                         file_buf = NULL;
    FILE*                            f;
    long                             file_size_long;

    if (resolved_path && resolved_path_size > 0)
        resolve_hunk_load_path(path, resolved_path, resolved_path_size);

    trace_path = (resolved_path && resolved_path[0]) ? resolved_path : path;
    if (!trace_path || !trace_path[0]) {
        g_hunk_last_load_status = HUNK_LOAD_STATUS_NOT_FOUND;
        return 0;
    }

    entry = find_hunk_library_file_cache_entry(trace_path);
    if (entry) {
        if (out_buffer)
            *out_buffer = entry->buffer;
        if (out_length)
            *out_length = entry->length;
        if (out_trace_path)
            *out_trace_path = trace_path;
        print_trace("[HUNK] Library file cache hit: %s len=%u\n", trace_path,
                    (unsigned)entry->length);
        return 1;
    }

    f = fopen(trace_path, "rb");
    if (!f) {
        int open_err = errno;
        g_hunk_last_load_status = (open_err == ENOENT || open_err == ENOTDIR)
                                      ? HUNK_LOAD_STATUS_NOT_FOUND
                                      : HUNK_LOAD_STATUS_IO_ERROR;
        print_trace("[HUNK] open failed: path=%s errno=%d status=%s\n",
                    path ? path : "<null>", open_err,
                    hunk_get_last_load_status_text());
        return 0;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        g_hunk_last_load_status = HUNK_LOAD_STATUS_IO_ERROR;
        fclose(f);
        return 0;
    }
    file_size_long = ftell(f);
    if (file_size_long < 0) {
        g_hunk_last_load_status = HUNK_LOAD_STATUS_IO_ERROR;
        fclose(f);
        return 0;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        g_hunk_last_load_status = HUNK_LOAD_STATUS_IO_ERROR;
        fclose(f);
        return 0;
    }

    file_buf = (uint8_t*)malloc((size_t)file_size_long);
    if (file_size_long > 0 && !file_buf) {
        g_hunk_last_load_status = HUNK_LOAD_STATUS_LOAD_ERROR;
        fclose(f);
        return 0;
    }
    if (file_size_long > 0 &&
        fread(file_buf, 1, (size_t)file_size_long, f) != (size_t)file_size_long) {
        g_hunk_last_load_status = HUNK_LOAD_STATUS_IO_ERROR;
        free(file_buf);
        fclose(f);
        return 0;
    }
    fclose(f);

    entry = alloc_hunk_library_file_cache_entry(trace_path);
    if (!entry) {
        free(file_buf);
        g_hunk_last_load_status = HUNK_LOAD_STATUS_LOAD_ERROR;
        return 0;
    }

    entry->buffer = file_buf;
    entry->length = (size_t)file_size_long;

    if (out_buffer)
        *out_buffer = entry->buffer;
    if (out_length)
        *out_length = entry->length;
    if (out_trace_path)
        *out_trace_path = trace_path;

    print_trace("[HUNK] Library file cached: %s len=%u\n", trace_path,
                (unsigned)entry->length);
    return 1;
}

static uint32_t load_hunk_library_into_68k_common(const char* path,
                                                  int         use_lowmem_cursor,
                                                  int         use_exec_alloc) {
    char           resolved_path[MAX_PATH * 2];
    const uint8_t* file_buf = NULL;
    const char*    trace_path = path;
    size_t         file_size = 0u;

    if (use_lowmem_cursor) {
        print_trace(
            "[HUNK] Loading library file via low-memory scratch cursor: %s\n",
            path ? path : "<null>");
    } else if (use_exec_alloc) {
        print_trace("[HUNK] Loading library file via Exec AllocMem: %s\n",
                    path ? path : "<null>");
    } else {
        print_trace("[HUNK] Loading library file: %s\n", path ? path : "<null>");
    }

    resolved_path[0] = 0;
    if (!load_hunk_library_file_cached(path, resolved_path, sizeof(resolved_path),
                                       &file_buf, &file_size, &trace_path)) {
        return 0;
    }

    if (use_lowmem_cursor) {
        return load_hunk_buffer_into_68k_lowmem(file_buf, file_size, trace_path);
    }
    if (use_exec_alloc) {
        return load_hunk_buffer_into_68k_exec_alloc(file_buf, file_size,
                                                    trace_path);
    }
    return load_hunk_buffer_into_68k_impl(file_buf, file_size, trace_path, 0);
}

static int hunk_reader_skip(hunk_reader_t* reader, size_t bytes) {
    if (!reader || reader->pos + bytes > reader->len)
        return 0;
    reader->pos += bytes;
    return 1;
}

static uint16_t rd16be(hunk_reader_t* reader) {
    const uint8_t* p;
    if (!reader || reader->pos + 2u > reader->len)
        return 0;
    p = &reader->data[reader->pos];
    reader->pos += 2u;
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static int skip_hunk_name_or_debug(hunk_reader_t* reader, uint32_t hunk_type) {
    uint32_t words = rd32be(reader);
    print_trace("[HUNK] Skipping block 0x%X payload=%u longs (%u bytes)\n",
                hunk_type, words, words * 4u);
    return hunk_reader_skip(reader, (size_t)words * 4u);
}

static int skip_hunk_symbol(hunk_reader_t* reader) {
    print_trace("[HUNK] Skipping symbol block\n");
    for (;;) {
        uint32_t name_words = rd32be(reader);
        if (name_words == 0)
            break;
        if (!hunk_reader_skip(reader, (size_t)name_words * 4u))
            return 0;
        (void)rd32be(reader);
    }
    return 1;
}

static int is_hunk_segment_type(uint32_t hunk_type) {
    return hunk_type == HUNK_CODE || hunk_type == HUNK_DATA ||
           hunk_type == HUNK_BSS;
}

static int skip_nonload_hunk(hunk_reader_t* reader, uint32_t hunk_type) {
    if (hunk_type == HUNK_NAME || hunk_type == HUNK_DEBUG) {
        return skip_hunk_name_or_debug(reader, hunk_type);
    }
    if (hunk_type == HUNK_SYMBOL) {
        return skip_hunk_symbol(reader);
    }
    return 0;
}

static int skip_hunk_reloc32_block(hunk_reader_t* reader) {
    for (;;) {
        uint32_t count = rd32be(reader);
        if (count == 0u)
            return 1;
        (void)rd32be(reader);
        if (!hunk_reader_skip(reader, (size_t)count * 4u))
            return 0;
    }
}

static int skip_hunk_drel32_block(hunk_reader_t* reader) {
    for (;;) {
        uint32_t count = rd16be(reader);
        if (count == 0u) {
            size_t misalignment = reader->pos & 3u;
            if (misalignment &&
                !hunk_reader_skip(reader, 4u - misalignment))
                return 0;
            return 1;
        }
        (void)rd16be(reader);
        if (!hunk_reader_skip(reader, (size_t)count * 2u))
            return 0;
    }
}

static int hunk_adjust_segment_sizes_for_block_words(hunk_reader_t* reader,
                                                     uint32_t       nsegs,
                                                     uint32_t*      sizes) {
    hunk_reader_t scan;

    if (!reader || !sizes)
        return 0;

    scan = *reader;
    for (uint32_t i = 0; i < nsegs; i++) {
        uint32_t type;

        for (;;) {
            if (!try_rd32be(&scan, &type))
                return 0;
            if (!skip_nonload_hunk(&scan, type))
                break;
        }

        if (!is_hunk_segment_type(type))
            return 0;

        {
            uint32_t words = rd32be(&scan);
            if (words > sizes[i]) {
                print_trace(
                    "[HUNK] seg[%u] allocation raised from %u to %u longs "
                    "based on block type 0x%X\n",
                    i, sizes[i], words, type);
                sizes[i] = words;
            }

            if (type == HUNK_CODE || type == HUNK_DATA) {
                if (!hunk_reader_skip(&scan, (size_t)words * 4u))
                    return 0;
            }
        }

        for (;;) {
            size_t   pos = scan.pos;
            uint32_t t;

            if (!try_rd32be(&scan, &t)) {
                return (i + 1u == nsegs) ? 1 : 0;
            }
            if (t == HUNK_END)
                break;
            if (t == HUNK_RELOC32) {
                if (!skip_hunk_reloc32_block(&scan))
                    return 0;
                continue;
            }
            if (t == HUNK_DREL32 || t == HUNK_RELOC32SHORT_PPC) {
                if (!skip_hunk_drel32_block(&scan))
                    return 0;
                continue;
            }
            if (skip_nonload_hunk(&scan, t)) {
                continue;
            }
            if (i + 1u < nsegs && is_hunk_segment_type(t)) {
                scan.pos = pos;
                break;
            }
            return 0;
        }
    }

    return 1;
}

static void log_cstr_if_in_range(const char* tag, uint32_t addr, uint32_t start,
                                 uint32_t end) {
    if (addr < start || addr >= end) {
        print_trace("[HUNK] %s ptr=0x%08X (out of range)\n", tag, addr);
        return;
    }
    const uint8_t* s = &g_ram[addr];
    char           buf[96];
    size_t         i = 0;
    while (i + 1 < sizeof(buf) && (addr + (uint32_t)i) < end) {
        buf[i] = (char)s[i];
        if (buf[i] == '\0')
            break;
        i++;
    }
    buf[sizeof(buf) - 1] = '\0';
    print_trace("[HUNK] %s ptr=0x%08X text='%s'\n", tag, addr, buf);
}

static void debug_scan_resident(uint32_t start, uint32_t end) {
    uint32_t scan_end = start + 1024;
    if (scan_end > end)
        scan_end = end;

    for (uint32_t p = start; p + 32 < scan_end; p += 2) {
        if (m68k_mem_rd16be_ptr(&g_ram[p]) != 0x4AFC)
            continue;

        uint32_t matchtag = m68k_mem_rd32be_ptr(&g_ram[p + 2]);
        uint32_t endskip = m68k_mem_rd32be_ptr(&g_ram[p + 6]);
        uint8_t  flags = g_ram[p + 10];
        uint8_t  version = g_ram[p + 11];
        uint8_t  type = g_ram[p + 12];
        int8_t   pri = (int8_t)g_ram[p + 13];
        uint32_t name = m68k_mem_rd32be_ptr(&g_ram[p + 14]);
        uint32_t idstr = m68k_mem_rd32be_ptr(&g_ram[p + 18]);
        uint32_t init = m68k_mem_rd32be_ptr(&g_ram[p + 22]);

        print_trace("[HUNK] Resident found @0x%08X\n", p);
        g_xvs_resident_addr = p;
        print_trace(
            "[HUNK]   matchtag=0x%08X endskip=0x%08X flags=0x%02X ver=%u "
            "type=0x%02X pri=%d\n",
            matchtag, endskip, flags, version, type, pri);
        {
            int autoinit = (flags & 0x80) ? 1 : 0; /* RTF_AUTOINIT */
            print_trace("[HUNK]   flags decode: AUTOINIT=%s\n",
                        autoinit ? "yes" : "no");
        }
        log_cstr_if_in_range("name", name, start, end);
        log_cstr_if_in_range("id", idstr, start, end);
        print_trace("[HUNK]   init=0x%08X\n", init);
        g_xvs_rt_init_addr = init;
        g_xvs_resident_flags = flags;

        if ((flags & 0x80) && init >= start && init + 16 <= end) {
            uint32_t dataSize = m68k_mem_rd32be_ptr(&g_ram[init + 0]);
            uint32_t funcTab = m68k_mem_rd32be_ptr(&g_ram[init + 4]);
            uint32_t dataTab = m68k_mem_rd32be_ptr(&g_ram[init + 8]);
            uint32_t initFunc = m68k_mem_rd32be_ptr(&g_ram[init + 12]);
            print_trace(
                "[HUNK]   AutoInit? dataSize=0x%08X funcTab=0x%08X "
                "dataTab=0x%08X initFunc=0x%08X\n",
                dataSize, funcTab, dataTab, initFunc);
        } else {
            print_trace(
                "[HUNK]   Non-AUTOINIT resident: requires Exec "
                "InitResident/OpenLibrary path\n");
        }
        return;
    }

    print_trace("[HUNK] Resident not found in first %u bytes\n",
                (unsigned)(scan_end - start));
}

typedef struct
{
    uint32_t head_addr;
    uint32_t data_addr;
    uint32_t len;
} seg_t;

static uint32_t load_hunk_buffer_into_68k_impl(const uint8_t* buffer,
                                               size_t         length,
                                               const char*    trace_name,
                                               int            use_exec_alloc) {
    hunk_reader_t reader;
    uint32_t      id;
    uint32_t      table_size;
    uint32_t      first;
    uint32_t      last;
    uint32_t      nsegs;
    seg_t*        segs;
    uint32_t*     sizes;
    uint32_t      cursor;
    uint32_t      scratch_limit;
    uint32_t      base;

    g_hunk_last_load_status = HUNK_LOAD_STATUS_LOAD_ERROR;
    g_xvs_seglist_bptr = 0;
    g_xvs_resident_addr = 0;
    g_xvs_rt_init_addr = 0;
    g_xvs_resident_flags = 0;

    if (!buffer || length < 4u) {
        g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
        print_trace("[HUNK] Buffer too small for hunk header: %s len=%u\n",
                    trace_name ? trace_name : "<buffer>", (unsigned)length);
        return 0;
    }

    reader.data = buffer;
    reader.len = length;
    reader.pos = 0u;

    id = rd32be(&reader);
    if (id != HUNK_HEADER) {
        g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
        print_trace("[HUNK] Not a HEADER (0x%X) in %s\n", id,
                    trace_name ? trace_name : "<buffer>");
        return 0;
    }
    print_trace("[HUNK] HEADER found\n");

    while (1) {
        uint32_t name_longs = rd32be(&reader);
        if (name_longs == 0)
            break;
        if (!hunk_reader_skip(&reader, (size_t)name_longs * 4u)) {
            print_trace("[HUNK] Truncated resident name table\n");
            g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
            return 0;
        }
    }

    table_size = rd32be(&reader);
    first = rd32be(&reader);
    last = rd32be(&reader);
    if (last < first) {
        print_trace("[HUNK] Invalid segment range: first=%u last=%u\n", first,
                    last);
        g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
        return 0;
    }
    nsegs = last - first + 1u;
    /* last-first+1 wraps to 0 for last=0xFFFFFFFF, and calloc(0, ...) returns a
       non-NULL zero-size block that the code below then indexes. Reject absurd
       counts up front; a real executable has a handful of segments. */
    if (nsegs == 0u || nsegs > MAX_HUNK_SEGMENTS) {
        print_trace("[HUNK] Invalid segment count: first=%u last=%u count=%u\n",
                    first, last, nsegs);
        g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
        return 0;
    }
    print_trace("[HUNK] Header table_size=%u first=%u last=%u count=%u\n",
                table_size, first, last, nsegs);
    if (table_size != nsegs) {
        print_trace("[HUNK] Warning: table_size(%u) != computed_count(%u)\n",
                    table_size, nsegs);
    }

    segs = (seg_t*)calloc(nsegs, sizeof(seg_t));
    if (!segs)
        return 0;
    sizes = (uint32_t*)calloc(nsegs, sizeof(uint32_t));
    if (!sizes) {
        free(segs);
        return 0;
    }

    for (uint32_t i = 0; i < nsegs; i++) {
        sizes[i] = rd32be(&reader);
        print_trace("[HUNK] Declared seg[%u] size=%u longs (%u bytes)\n", i,
                    sizes[i], sizes[i] * 4u);
    }

    if (!hunk_adjust_segment_sizes_for_block_words(&reader, nsegs, sizes)) {
        print_trace("[HUNK] Failed to pre-scan segment block sizes\n");
        free(segs);
        free(sizes);
        g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
        return 0;
    }

    if (!use_exec_alloc && g_hunk_load_cursor == 0) {
        g_hunk_load_cursor = (HEAP_BASE + HEAP_SIZE + 0xFFFu) & ~0xFFFu;
    }
    cursor = use_exec_alloc ? 0u : ((g_hunk_load_cursor + 0xFFFu) & ~0xFFFu);
    /* Low-memory loads live below the heap, normal loads above it; each region
       has its own ceiling. */
    scratch_limit =
        (cursor < HEAP_BASE) ? HUNK_LOW_SCRATCH_LIMIT : HUNK_SCRATCH_LIMIT;
    base = 0u;
    print_trace("[HUNK] Placing segments via %s allocation\n",
                use_exec_alloc ? "Exec AllocMem" : "scratch cursor");
    for (uint32_t i = 0; i < nsegs; i++) {
        uint32_t bytes;
        uint32_t alloc_addr;
        /* sizes[i] is an attacker-controlled longword from the file. Reject it
           before "* 4u" so the multiplication cannot wrap and decouple the
           allocation size from the payload size. */
        if (sizes[i] > (RAM_SIZE / 4u)) {
            print_trace("[HUNK] seg[%u] declared size out of range: %u longs\n", i,
                        sizes[i]);
            for (uint32_t free_idx = 0; free_idx < i; free_idx++) {
                (void)svc_freemem(segs[free_idx].head_addr);
            }
            free(segs);
            free(sizes);
            g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
            return 0;
        }
        bytes = sizes[i] * 4u;
        if (use_exec_alloc) {
            alloc_addr = (uint32_t)svc_allocmem_linear(bytes + 8u, 0x00010001u);
            if (alloc_addr == 0u || !ptr_in_ram_range(alloc_addr, bytes + 8u)) {
                print_trace("[HUNK] AllocMem failed for seg[%u] size=%u\n", i,
                            bytes + 8u);
                for (uint32_t free_idx = 0; free_idx < i; free_idx++) {
                    (void)svc_freemem(segs[free_idx].head_addr);
                }
                free(segs);
                free(sizes);
                g_hunk_last_load_status = HUNK_LOAD_STATUS_LOAD_ERROR;
                return 0;
            }
        } else {
            alloc_addr = cursor;
            for (;;) {
                uint32_t guarded_end;
                uint32_t next_cursor;
                if (!exec_heap_guard_get_overlap_end(alloc_addr, bytes + 8u,
                                                     &guarded_end)) {
                    break;
                }
                next_cursor = (guarded_end + 0xFFFu) & ~0xFFFu;
                if (next_cursor <= alloc_addr) {
                    print_trace(
                        "[HUNK] scratch allocation blocked by guarded range "
                        "for seg[%u]\n",
                        i);
                    for (uint32_t free_idx = 0; free_idx < i; free_idx++) {
                        (void)svc_freemem(segs[free_idx].head_addr);
                    }
                    free(segs);
                    free(sizes);
                    g_hunk_last_load_status = HUNK_LOAD_STATUS_LOAD_ERROR;
                    return 0;
                }
                alloc_addr = next_cursor;
            }
            /* The scratch cursor is a bare bump allocator with no upper bound of its
               own: without these checks a large declared segment walks past the end
               of g_ram (host heap overflow) or silently overwrites the next region.
               ptr_in_ram_range mirrors the use_exec_alloc branch; scratch_limit
               additionally keeps the load inside its own region. */
            if (!ptr_in_ram_range(alloc_addr, bytes + 8u) ||
                alloc_addr >= scratch_limit ||
                (bytes + 8u) > (scratch_limit - alloc_addr)) {
                print_trace(
                    "[HUNK] scratch allocation out of range for seg[%u]: "
                    "addr=0x%08X size=%u limit=0x%08X\n",
                    i, alloc_addr, bytes + 8u, scratch_limit);
                for (uint32_t free_idx = 0; free_idx < i; free_idx++) {
                    (void)svc_freemem(segs[free_idx].head_addr);
                }
                free(segs);
                free(sizes);
                g_hunk_last_load_status = HUNK_LOAD_STATUS_LOAD_ERROR;
                return 0;
            }
            cursor = alloc_addr + bytes + 8u;
        }

        segs[i].head_addr = alloc_addr;
        segs[i].data_addr = alloc_addr + 8u;
        segs[i].len = bytes;
        m68k_mem_wr32be_ptr(&g_ram[segs[i].head_addr], bytes + 8u);
        m68k_mem_wr32be_ptr(&g_ram[segs[i].head_addr + 4u], 0);
        if (base == 0u)
            base = segs[i].head_addr;
        print_trace(
            "[HUNK] seg[%u] head=0x%08X data=0x%08X len=%u headValue=0x%08X\n", i,
            segs[i].head_addr, segs[i].data_addr, segs[i].len,
            m68k_mem_rd32be_ptr(&g_ram[segs[i].head_addr]));
    }

    for (uint32_t i = 0; i < nsegs; i++) {
        uint32_t next_bptr =
            (i + 1u < nsegs) ? ((segs[i + 1u].head_addr + 4u) >> 2) : 0u;
        m68k_mem_wr32be_ptr(&g_ram[segs[i].head_addr + 4u], next_bptr);
    }

    g_xvs_seglist_bptr = ((segs[0].head_addr + 4u) >> 2);
    g_hunk_load_start = segs[0].data_addr;
    g_hunk_load_end = segs[0].data_addr + segs[0].len;
    for (uint32_t i = 1; i < nsegs; i++) {
        uint32_t seg_end = segs[i].data_addr + segs[i].len;
        if (segs[i].data_addr < g_hunk_load_start)
            g_hunk_load_start = segs[i].data_addr;
        if (seg_end > g_hunk_load_end)
            g_hunk_load_end = seg_end;
    }
    print_trace("[HUNK] Loaded address range: [0x%08X..0x%08X)\n",
                g_hunk_load_start, g_hunk_load_end);
    print_trace("[HUNK] SegList BPTR: 0x%08X\n", g_xvs_seglist_bptr);

    for (uint32_t i = 0; i < nsegs; i++) {
        uint32_t type;
        for (;;) {
            if (!try_rd32be(&reader, &type)) {
                print_trace("[HUNK] Unexpected EOF before segment %u\n", i);
                free(segs);
                free(sizes);
                return 0;
            }
            if (!skip_nonload_hunk(&reader, type))
                break;
        }
        if (!is_hunk_segment_type(type)) {
            print_trace("[HUNK] Unexpected segment type 0x%X\n", type);
            g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
            free(segs);
            free(sizes);
            return 0;
        }
        print_trace("[HUNK] Reading seg[%u] type=0x%X\n", i, type);
        {
            uint32_t words = rd32be(&reader);
            uint32_t bytes = words * 4u;
            print_trace("[HUNK] seg[%u] payload=%u longs (%u bytes)\n", i, words,
                        bytes);

            if (type == HUNK_CODE || type == HUNK_DATA) {
                if (reader.pos + bytes > reader.len) {
                    print_trace("[HUNK] Read segment %u failed\n", i);
                    free(segs);
                    free(sizes);
                    return 0;
                }
                memmove(&g_ram[segs[i].data_addr], &reader.data[reader.pos], bytes);
                reader.pos += bytes;
            } else {
                memset(&g_ram[segs[i].data_addr], 0, bytes);
            }
        }

        for (;;) {
            size_t   pos = reader.pos;
            uint32_t t;
            if (!try_rd32be(&reader, &t)) {
                if (i + 1u == nsegs) {
                    print_trace("[HUNK] EOF after seg[%u] without HUNK_END\n", i);
                    break;
                }
                print_trace("[HUNK] Unexpected EOF after seg[%u]\n", i);
                free(segs);
                free(sizes);
                return 0;
            }
            if (t == HUNK_END)
                break;

            if (t == HUNK_RELOC32) {
                print_trace("[HUNK] seg[%u] RELOC32 block at buffer pos %u\n", i,
                            (unsigned)pos);
                for (;;) {
                    uint32_t count = rd32be(&reader);
                    if (count == 0)
                        break;
                    uint32_t tgt = rd32be(&reader);
                    /* tgt indexes the host segs[] array and off addresses emulated RAM;
                       both come straight from the file. Validate before use, as the
                       HUNK_DREL32 handler below already does. */
                    if (tgt >= nsegs) {
                        print_trace("[HUNK]   RELOC32 target out of range: %u\n", tgt);
                        free(segs);
                        free(sizes);
                        g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
                        return 0;
                    }
                    print_trace(
                        "[HUNK]   reloc entries=%u targetSeg=%u targetAddr=0x%08X\n",
                        count, tgt, segs[tgt].data_addr);
                    for (uint32_t k = 0; k < count; k++) {
                        uint32_t off = rd32be(&reader);
                        uint8_t* p;
                        uint32_t be;
                        if (segs[i].len < 4u || off > (segs[i].len - 4u)) {
                            print_trace(
                                "[HUNK]   RELOC32 offset out of range: off=0x%X len=%u\n",
                                off, segs[i].len);
                            free(segs);
                            free(sizes);
                            g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
                            return 0;
                        }
                        p = &g_ram[segs[i].data_addr + off];
                        be = m68k_mem_rd32be_ptr(p);
                        be += segs[tgt].data_addr;
                        m68k_mem_wr32be_ptr(p, be);
                        if (k < 3u) {
                            print_trace("[HUNK]     reloc[%u] off=0x%X -> 0x%08X\n", k, off,
                                        be);
                        }
                    }
                }
            } else if (t == HUNK_DREL32 || t == HUNK_RELOC32SHORT_PPC) {
                print_trace("[HUNK] seg[%u] DREL32 block at buffer pos %u\n", i,
                            (unsigned)pos);
                for (;;) {
                    uint32_t count = rd16be(&reader);
                    if (count == 0u) {
                        size_t misalignment = reader.pos & 3u;
                        if (misalignment &&
                            !hunk_reader_skip(&reader, 4u - misalignment)) {
                            free(segs);
                            free(sizes);
                            return 0;
                        }
                        break;
                    }
                    {
                        uint32_t tgt = rd16be(&reader);
                        if (tgt >= nsegs) {
                            print_trace("[HUNK]   DREL32 target out of range: %u\n", tgt);
                            free(segs);
                            free(sizes);
                            return 0;
                        }
                        print_trace(
                            "[HUNK]   drel entries=%u targetSeg=%u targetAddr=0x%08X\n",
                            count, tgt, segs[tgt].data_addr);
                        for (uint32_t k = 0; k < count; k++) {
                            uint32_t off = (uint32_t)rd16be(&reader);
                            uint8_t* p;
                            uint32_t be;
                            if (off + 3u >= segs[i].len) {
                                print_trace(
                                    "[HUNK]   DREL32 offset out of range: off=0x%X len=%u\n",
                                    off, segs[i].len);
                                free(segs);
                                free(sizes);
                                return 0;
                            }
                            p = &g_ram[segs[i].data_addr + off];
                            be = m68k_mem_rd32be_ptr(p);
                            be += segs[tgt].data_addr;
                            m68k_mem_wr32be_ptr(p, be);
                            if (k < 3u) {
                                print_trace("[HUNK]     drel[%u] off=0x%X -> 0x%08X\n", k, off,
                                            be);
                            }
                        }
                    }
                }
            } else if (skip_nonload_hunk(&reader, t)) {
                continue;
            } else if (i + 1u < nsegs && is_hunk_segment_type(t)) {
                print_trace(
                    "[HUNK] seg[%u] next segment begins without HUNK_END (type=0x%X)\n",
                    i, t);
                reader.pos = pos;
                break;
            } else {
                g_hunk_last_load_status = HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED;
                print_trace("[HUNK] Skipping unsupported block 0x%X\n", t);
                free(segs);
                free(sizes);
                return 0;
            }
        }
    }

    free(segs);
    free(sizes);
    g_hunk_load_cursor = (cursor + 0xFFFu) & ~0xFFFu;
    g_hunk_last_load_status = HUNK_LOAD_STATUS_OK;
    print_trace("[HUNK] Library loaded successfully, base=0x%08X\n", base);
    debug_scan_resident(g_hunk_load_start, g_hunk_load_end);
    return base;
}

uint32_t load_hunk_buffer_into_68k(const uint8_t* buffer, size_t length,
                                   const char* trace_name) {
    print_trace("[HUNK] Loading library buffer: %s len=%u\n",
                trace_name ? trace_name : "<buffer>", (unsigned)length);
    return load_hunk_buffer_into_68k_impl(buffer, length, trace_name, 0);
}

uint32_t load_hunk_buffer_into_68k_lowmem(const uint8_t* buffer, size_t length,
                                          const char* trace_name) {
    uint32_t saved_cursor = g_hunk_load_cursor;
    uint32_t loaded_base;

    g_hunk_load_cursor = HUNK_LOW_SCRATCH_CURSOR;
    print_trace(
        "[HUNK] Loading library buffer via low-memory scratch cursor: %s "
        "len=%u\n",
        trace_name ? trace_name : "<buffer>", (unsigned)length);
    loaded_base = load_hunk_buffer_into_68k_impl(buffer, length, trace_name, 0);
    g_hunk_load_cursor = saved_cursor;
    return loaded_base;
}

uint32_t load_hunk_buffer_into_68k_exec_alloc(const uint8_t* buffer,
                                              size_t         length,
                                              const char*    trace_name) {
    print_trace("[HUNK] Loading library buffer via Exec AllocMem: %s len=%u\n",
                trace_name ? trace_name : "<buffer>", (unsigned)length);
    return load_hunk_buffer_into_68k_impl(buffer, length, trace_name, 1);
}

uint32_t load_hunk_library_into_68k(const char* path) {
    /* Return library "base" address.
      Note: real library base is a pointer to the Library structure, but many LVO
      jumps use offsets relative to A6. For MVP we set A6=base of the first
      segment. */
    return load_hunk_library_into_68k_common(path, 0, 0);
}

uint32_t load_hunk_library_into_68k_lowmem(const char* path) {
    return load_hunk_library_into_68k_common(path, 1, 0);
}

uint32_t load_hunk_library_into_68k_exec_alloc(const char* path) {
    return load_hunk_library_into_68k_common(path, 0, 1);
}

uint32_t load_xvs_library_into_68k(const char* path) {
    return load_hunk_library_into_68k(path);
}

typedef struct
{
    uint32_t seg_node_addr;
    uint32_t data_addr;
    uint32_t data_len;
} hunk_seg_snapshot_t;

static void host_wr32be(uint8_t* dst, uint32_t value) {
    dst[0] = (uint8_t)((value >> 24) & 0xFFu);
    dst[1] = (uint8_t)((value >> 16) & 0xFFu);
    dst[2] = (uint8_t)((value >> 8) & 0xFFu);
    dst[3] = (uint8_t)(value & 0xFFu);
}

int hunk_build_loadseg_file_from_seglist(uint32_t  seglist_bptr,
                                         uint8_t** out_buffer,
                                         size_t*   out_length) {
    enum
    {
        MAX_SEGLIST_SNAPSHOT_SEGMENTS = 1024
    };
    hunk_seg_snapshot_t* segments = NULL;
    size_t               capacity = 0u;
    size_t               count = 0u;
    uint32_t             current_bptr = seglist_bptr;
    uint8_t*             buffer = NULL;
    size_t               total_size;
    size_t               pos;
    size_t               i;

    if (!out_buffer || !out_length || seglist_bptr == 0u)
        return 0;

    *out_buffer = NULL;
    *out_length = 0u;

    while (current_bptr != 0u) {
        uint32_t             seg_node_addr;
        uint32_t             alloc_len;
        uint32_t             next_bptr;
        hunk_seg_snapshot_t* grown;

        if (count >= MAX_SEGLIST_SNAPSHOT_SEGMENTS) {
            print_trace("[HUNK] seglist snapshot aborted: too many segments\n");
            free(segments);
            return 0;
        }

        seg_node_addr = current_bptr << 2;
        if (seg_node_addr < 4u || !ptr_in_ram_range(seg_node_addr - 4u, 8u)) {
            print_trace(
                "[HUNK] seglist snapshot invalid node: BPTR=0x%08X node=0x%08X\n",
                current_bptr, seg_node_addr);
            free(segments);
            return 0;
        }

        alloc_len = m68k_mem_rd32be_at(seg_node_addr - 4u);
        if (alloc_len < 8u) {
            print_trace(
                "[HUNK] seglist snapshot invalid alloc length: node=0x%08X len=%u\n",
                seg_node_addr, alloc_len);
            free(segments);
            return 0;
        }

        if (count == capacity) {
            size_t new_capacity = capacity == 0u ? 8u : (capacity * 2u);
            grown = (hunk_seg_snapshot_t*)realloc(segments,
                                                  new_capacity * sizeof(*grown));
            if (!grown) {
                free(segments);
                return 0;
            }
            segments = grown;
            capacity = new_capacity;
        }

        segments[count].seg_node_addr = seg_node_addr;
        segments[count].data_addr = seg_node_addr + 4u;
        segments[count].data_len = alloc_len - 8u;
        if (!ptr_in_ram_range(segments[count].data_addr,
                              segments[count].data_len)) {
            print_trace(
                "[HUNK] seglist snapshot data out of range: addr=0x%08X len=%u\n",
                segments[count].data_addr, segments[count].data_len);
            free(segments);
            return 0;
        }

        next_bptr = m68k_mem_rd32be_at(seg_node_addr);
        if (next_bptr == current_bptr) {
            print_trace(
                "[HUNK] seglist snapshot detected self-cycle at BPTR=0x%08X\n",
                current_bptr);
            free(segments);
            return 0;
        }

        count++;
        current_bptr = next_bptr;
    }

    if (count == 0u) {
        free(segments);
        return 0;
    }

    total_size = (5u + count) * 4u;
    for (i = 0; i < count; i++) {
        size_t padded_len = (size_t)((segments[i].data_len + 3u) & ~3u);
        total_size += 12u + padded_len;
    }

    buffer = (uint8_t*)calloc(total_size, 1u);
    if (!buffer) {
        free(segments);
        return 0;
    }

    pos = 0u;
    host_wr32be(buffer + pos, HUNK_HEADER);
    pos += 4u;
    host_wr32be(buffer + pos, 0u);
    pos += 4u;
    host_wr32be(buffer + pos, (uint32_t)count);
    pos += 4u;
    host_wr32be(buffer + pos, 0u);
    pos += 4u;
    host_wr32be(buffer + pos, (uint32_t)(count - 1u));
    pos += 4u;

    for (i = 0; i < count; i++) {
        host_wr32be(buffer + pos, (segments[i].data_len + 3u) / 4u);
        pos += 4u;
    }

    for (i = 0; i < count; i++) {
        size_t padded_len = (size_t)((segments[i].data_len + 3u) & ~3u);
        /* The decrunched seglist no longer carries original HUNK metadata, so emit
           a minimal LoadSeg-compatible snapshot with padded CODE hunks. */
        host_wr32be(buffer + pos, HUNK_CODE);
        pos += 4u;
        host_wr32be(buffer + pos, (segments[i].data_len + 3u) / 4u);
        pos += 4u;
        memcpy(buffer + pos, &g_ram[segments[i].data_addr], segments[i].data_len);
        pos += padded_len;
        host_wr32be(buffer + pos, HUNK_END);
        pos += 4u;
    }

    free(segments);
    *out_buffer = buffer;
    *out_length = pos;
    return 1;
}
