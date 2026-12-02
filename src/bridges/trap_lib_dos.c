#include "flow_output_utils.h"
#include "flow_path_utils.h"
#include "bridge_utils.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

enum
{
    DOS_FIB_DISKKEY = 0,
    DOS_FIB_DIRENTRYTYPE = 4,
    DOS_FIB_FILENAME = 8,
    DOS_FIB_FILENAME_CAPACITY = 108,
    DOS_FIB_FILENAME_MAX_CHARS = 107,
    DOS_FIB_ENTRYTYPE = 120,
    DOS_FIB_FILESIZE = 124,
    DOS_FIB_NUMBLOCKS = 128,
    DOS_FIB_DATE = 132,
    DOS_FIB_SIZE = 260,
    DOS_MAX_LOCKS = 32,
    DOS_MAX_MATCHES = 32,
    DOS_INITIAL_MAX_FILES = 64,
    DOS_HARD_MAX_FILES = 4096
};

enum
{
    DOS_READARGS_REQUIRED = 1u << 0,
    DOS_READARGS_KEYWORD = 1u << 1,
    DOS_READARGS_SWITCH = 1u << 2,
    DOS_READARGS_NUMERIC = 1u << 3,
    DOS_READARGS_MULTI = 1u << 4
};

enum
{
    DOS_ANCHOR_OFF_STRLEN = 18u,
    DOS_ANCHOR_OFF_FOUND_BREAK = 12u,
    DOS_ANCHOR_OFF_INFO = 20u,
    DOS_ANCHOR_OFF_BUF = 280u
};

enum
{
    DOS_FH_OFF_LINK = 0u,
    DOS_FH_OFF_PORT = 4u,
    DOS_FH_OFF_TYPE = 8u,
    DOS_FH_OFF_BUF = 12u,
    DOS_FH_OFF_POS = 16u,
    DOS_FH_OFF_END = 20u,
    DOS_FH_OFF_FUNCS = 24u,
    DOS_FH_OFF_FUNC2 = 28u,
    DOS_FH_OFF_FUNC3 = 32u,
    DOS_FH_OFF_ARGS = 36u,
    DOS_FH_OFF_ARG2 = 40u,
    DOS_FH_SIZE = 44u
};

enum
{
    DOS_DATETIME_OFF_STRDAY = 14u,
    DOS_DATETIME_OFF_STRDATE = 18u,
    DOS_DATETIME_OFF_STRTIME = 22u,
    DOS_DATE_STRING_CAPACITY = 16u,
    DOS_TICKS_PER_SECOND = 50u
};

static const uint64_t DOS_AMIGA_EPOCH_SECONDS = 11896934400ULL;
static const uint64_t DOS_WINDOWS_TICKS_PER_SECOND = 10000000ULL;

typedef struct
{
    uint8_t          used;
    uint8_t          is_dir;
    uint32_t         lock_bptr;
    char             host_path[MAX_PATH];
    HANDLE           find_handle;
    WIN32_FIND_DATAA find_data;
    uint8_t          find_active;
} dos_lock_t;

typedef struct
{
    FILE*    file;
    uint32_t fh_addr;
} dos_file_t;

typedef struct
{
    uint8_t          used;
    uint32_t         anchor_addr;
    HANDLE           find_handle;
    WIN32_FIND_DATAA find_data;
    char             host_search_pattern[MAX_PATH];
    char             amiga_path_prefix[256];
    char             file_mask[256];
} dos_match_t;

static dos_lock_t  g_dos_locks[DOS_MAX_LOCKS];
static dos_match_t g_dos_matches[DOS_MAX_MATCHES];
static dos_file_t* g_dos_files = NULL;
static uint32_t    g_dos_files_capacity = 0;
static uint32_t    g_dos_ioerr = 0;
static uint32_t    g_dos_current_dir = 0;
static char        g_dos_cli_args[1024];
static uint32_t    g_dos_cli_args_ptr = 0;
static uint32_t    g_dos_cli_args_len = 0;
static uint32_t    g_dos_cli_read_pos = 0;
static uint32_t    g_dos_stdin_fh_addr = 0;
static uint32_t    g_dos_stdout_fh_addr = 0;
static uint32_t    g_dos_stdin_bptr = 0;
static uint32_t    g_dos_stdout_bptr = 0;
static uint32_t    g_dos_stdin_buf_addr = 0;
static uint32_t    g_dos_stdin_buf_cap = 0;
static int         g_dos_stdout_line_open = 0;
static int         g_dos_stdout_escape_state = 0;

static dos_lock_t*  dos_lock_from_bptr(uint32_t bptr);
static dos_match_t* dos_match_from_anchor(uint32_t anchor_addr);
static void         dos_match_release(dos_match_t* match);
static uint32_t     dos_get_cli_args_ptr(void);
static void         dos_ensure_standard_handles(void);

static void dos_track_stdout(const uint8_t* data, size_t len) {
    size_t i;

    for (i = 0; i < len; i++) {
        uint8_t c = data[i];
        if (g_dos_stdout_escape_state == 1) {
            g_dos_stdout_escape_state = c == '[' ? 2 : 0;
            continue;
        }
        if (g_dos_stdout_escape_state == 2) {
            if (c >= 0x40u && c <= 0x7Eu)
                g_dos_stdout_escape_state = 0;
            continue;
        }
        if (c == 0x1Bu) {
            g_dos_stdout_escape_state = 1;
        } else if (c == '\n') {
            g_dos_stdout_line_open = 0;
        } else if (c != '\r') {
            g_dos_stdout_line_open = 1;
        }
    }
}

static int dos_write_stdout_bytes(const uint8_t* data, size_t len) {
    size_t written;

    dos_ensure_standard_handles();
    written = fwrite(data, 1, len, stdout);
    dos_track_stdout(data, written);
    fflush(stdout);
    if (written < len) {
        if (ferror(stdout))
            clearerr(stdout);
        g_dos_ioerr = 212;
        return 0;
    }

    g_dos_ioerr = 0;
    if (written > 0u)
        bridge_note_activity();
    return written == len;
}

static uint32_t dos_vprintf_arg(uint32_t args, uint32_t index) {
    uint32_t offset;

    if (args == 0 || index > (RAM_SIZE - 4u) / 4u)
        return 0;
    offset = index * 4u;
    if (args > RAM_SIZE - 4u - offset ||
        !ptr_in_ram_range(args + offset, 4u))
        return 0;
    return m68k_mem_rd32be_at(args + offset);
}

static void dos_vprintf_append_char(char* out, size_t out_size,
                                    size_t* out_len, char value) {
    if (!out || !out_len || *out_len + 1u >= out_size)
        return;
    out[*out_len] = value;
    (*out_len)++;
    out[*out_len] = 0;
}

static void dos_vprintf_append_text(char* out, size_t out_size,
                                    size_t* out_len, const char* text,
                                    size_t text_len) {
    size_t text_index;

    if (!text)
        return;
    for (text_index = 0;
         text_index < text_len && *out_len + 1u < out_size; text_index++) {
        dos_vprintf_append_char(out, out_size, out_len, text[text_index]);
    }
}

static void dos_vprintf_append_field(char* out, size_t out_size,
                                     size_t* out_len, const char* text,
                                     size_t text_len, unsigned width,
                                     int left_justify, char pad) {
    size_t padding = width > text_len ? width - text_len : 0;
    size_t padding_index;

    if (!left_justify) {
        for (padding_index = 0; padding_index < padding; padding_index++) {
            dos_vprintf_append_char(out, out_size, out_len, pad);
        }
    }
    dos_vprintf_append_text(out, out_size, out_len, text, text_len);
    if (left_justify) {
        for (padding_index = 0; padding_index < padding; padding_index++) {
            dos_vprintf_append_char(out, out_size, out_len, ' ');
        }
    }
}

static size_t dos_vprintf_read_string(uint32_t ptr, char* out,
                                      size_t out_size) {
    if (!out || out_size == 0)
        return 0;
    out[0] = 0;
    if (ptr == 0 || !ptr_in_ram_range(ptr, 1u))
        return 0;
    read_68k_cstr_safe(ptr, out, out_size);
    return strlen(out);
}

static size_t dos_vprintf_format(uint32_t format_ptr, uint32_t args,
                                 char* out, size_t out_size) {
    char   format[BRIDGE_FORMAT_BUFFER_SIZE];
    size_t format_len;
    size_t format_index;
    size_t argument_index = 0;
    size_t out_len = 0;

    if (!out || out_size == 0 || format_ptr == 0 ||
        !ptr_in_ram_range(format_ptr, 1u))
        return 0;

    out[0] = 0;
    format[0] = 0;
    read_68k_cstr_safe(format_ptr, format, sizeof(format));
    format_len = strlen(format);

    for (format_index = 0;
         format_index < format_len && out_len + 1u < out_size;) {
        unsigned width = 0;
        int      precision = -1;
        int      left_justify = 0;
        int      zero_pad = 0;
        int      force_sign = 0;
        char     spec;
        char     value_text[BRIDGE_FORMAT_BUFFER_SIZE];
        size_t   value_len;
        uint32_t arg;

        if (format[format_index] != '%') {
            dos_vprintf_append_char(out, out_size, &out_len,
                                    format[format_index++]);
            continue;
        }

        format_index++;
        if (format_index >= format_len)
            break;
        if (format[format_index] == '%') {
            dos_vprintf_append_char(out, out_size, &out_len, '%');
            format_index++;
            continue;
        }

        while (format_index < format_len) {
            if (format[format_index] == '-')
                left_justify = 1;
            else if (format[format_index] == '0')
                zero_pad = 1;
            else if (format[format_index] == '+')
                force_sign = 1;
            else
                break;
            format_index++;
        }

        while (format_index < format_len && format[format_index] >= '0' &&
               format[format_index] <= '9') {
            width = width * 10u + (unsigned)(format[format_index] - '0');
            if (width > 255u)
                width = 255u;
            format_index++;
        }

        if (format_index < format_len && format[format_index] == '.') {
            precision = 0;
            format_index++;
            while (format_index < format_len && format[format_index] >= '0' &&
                   format[format_index] <= '9') {
                precision = precision * 10 + (format[format_index] - '0');
                if (precision > 255)
                    precision = 255;
                format_index++;
            }
        }

        while (format_index < format_len &&
               (format[format_index] == 'l' || format[format_index] == 'h')) {
            format_index++;
        }
        if (format_index >= format_len)
            break;

        spec = format[format_index++];
        arg = dos_vprintf_arg(args, (uint32_t)argument_index++);
        value_text[0] = 0;
        value_len = 0;

        if (spec == 's') {
            value_len = dos_vprintf_read_string(arg, value_text,
                                                sizeof(value_text));
            if (precision >= 0 && value_len > (size_t)precision)
                value_len = (size_t)precision;
            dos_vprintf_append_field(out, out_size, &out_len, value_text, value_len,
                                     width, left_justify, ' ');
        } else if (spec == 'c') {
            value_text[0] = (char)(arg & 0xFFu);
            value_text[1] = 0;
            value_len = 1;
            dos_vprintf_append_field(out, out_size, &out_len, value_text, value_len,
                                     width, left_justify, ' ');
        } else if (spec == 'd' || spec == 'i' || spec == 'u' || spec == 'x' ||
                   spec == 'X' || spec == 'p') {
            if (spec == 'd' || spec == 'i') {
                snprintf(value_text, sizeof(value_text), "%ld", (long)(int32_t)arg);
                if (force_sign && (int32_t)arg >= 0) {
                    memmove(value_text + 1, value_text, strlen(value_text) + 1u);
                    value_text[0] = '+';
                }
            } else if (spec == 'u') {
                snprintf(value_text, sizeof(value_text), "%lu", (unsigned long)arg);
            } else if (spec == 'X') {
                snprintf(value_text, sizeof(value_text), "%lX", (unsigned long)arg);
            } else if (spec == 'p') {
                snprintf(value_text, sizeof(value_text), "0x%lX", (unsigned long)arg);
            } else {
                snprintf(value_text, sizeof(value_text), "%lx", (unsigned long)arg);
            }
            value_len = strlen(value_text);
            if (precision >= 0 && value_len < (size_t)precision) {
                size_t zeros = (size_t)precision - value_len;
                if (zeros > sizeof(value_text) - value_len - 1u)
                    zeros = sizeof(value_text) - value_len - 1u;
                memmove(value_text + zeros, value_text, value_len + 1u);
                memset(value_text, '0', zeros);
                value_len += zeros;
            }
            dos_vprintf_append_field(out, out_size, &out_len, value_text, value_len,
                                     width, left_justify,
                                     zero_pad && !left_justify && precision < 0
                                         ? '0'
                                         : ' ');
        } else {
            dos_vprintf_append_char(out, out_size, &out_len, '%');
            dos_vprintf_append_char(out, out_size, &out_len, spec);
        }
    }

    return out_len;
}

static const char* dos_fault_text(uint32_t code) {
    switch (code) {
        case 103:
            return "Not enough memory";
        case 114:
            return "Bad template";
        case 115:
            return "Bad number";
        case 116:
            return "Required argument missing";
        case 117:
            return "Keyword missing";
        case 118:
            return "Too many arguments";
        case 119:
            return "Line too long";
        case 205:
            return "Object not found";
        case 212:
            return "Object is not a file";
        case 219:
            return "Seek error";
        case 232:
            return "No more entries";
        default:
            return NULL;
    }
}

static int dos_print_fault(uint32_t code, uint32_t header_ptr) {
    const char* fault_text;
    char        unknown_text[64];
    char        header[BRIDGE_FORMAT_BUFFER_SIZE];
    char        output[BRIDGE_FORMAT_BUFFER_SIZE];
    size_t      header_len;
    int         output_len;

    if (code == 0) {
        g_dos_ioerr = 0;
        return 1;
    }

    fault_text = dos_fault_text(code);
    if (!fault_text) {
        snprintf(unknown_text, sizeof(unknown_text), "Unknown error %lu",
                 (unsigned long)code);
        fault_text = unknown_text;
    }

    header_len = dos_vprintf_read_string(header_ptr, header, sizeof(header));
    if (header_len > 0) {
        output_len = snprintf(output, sizeof(output), "%s: %s\n", header,
                              fault_text);
    } else {
        output_len = snprintf(output, sizeof(output), "%s\n", fault_text);
    }
    if (output_len < 0)
        return 0;
    if ((size_t)output_len >= sizeof(output))
        output_len = (int)sizeof(output) - 1;
    return dos_write_stdout_bytes((const uint8_t*)output, (size_t)output_len);
}

void dos_finish_stdout_line(void) {
    if (!g_dos_stdout_line_open)
        return;
    fputc('\n', stdout);
    fflush(stdout);
    g_dos_stdout_line_open = 0;
    g_dos_stdout_escape_state = 0;
}

static uint32_t dos_create_lock_for_host_path(const char* host_path,
                                              DWORD       attrs) {
    int i;

    for (i = 0; i < DOS_MAX_LOCKS; i++) {
        if (!g_dos_locks[i].used) {
            g_dos_locks[i].used = 1;
            g_dos_locks[i].is_dir = (attrs & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
            g_dos_locks[i].lock_bptr = (uint32_t)((i + 1) << 2);
            g_dos_locks[i].find_handle = INVALID_HANDLE_VALUE;
            g_dos_locks[i].find_active = 0;
            strncpy(g_dos_locks[i].host_path, host_path,
                    sizeof(g_dos_locks[i].host_path) - 1);
            g_dos_locks[i].host_path[sizeof(g_dos_locks[i].host_path) - 1] = 0;
            return g_dos_locks[i].lock_bptr;
        }
    }

    return 0;
}

int dos_set_current_dir_host_path(const char* host_path) {
    DWORD    attrs;
    uint32_t lock_bptr;

    if (!host_path || !host_path[0])
        return 0;

    attrs = GetFileAttributesA(host_path);
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return 0;
    }

    lock_bptr = dos_create_lock_for_host_path(host_path, attrs);
    if (lock_bptr == 0)
        return 0;

    g_dos_current_dir = lock_bptr;
    return 1;
}

uint32_t dos_get_current_dir_bptr_68k(void) { return g_dos_current_dir; }

void dos_cleanup_runtime(void) {
    uint32_t i;

    for (i = 0; i < DOS_MAX_MATCHES; i++) {
        if (g_dos_matches[i].used)
            dos_match_release(&g_dos_matches[i]);
    }

    for (i = 0; i < DOS_MAX_LOCKS; i++) {
        if (g_dos_locks[i].find_handle != INVALID_HANDLE_VALUE) {
            FindClose(g_dos_locks[i].find_handle);
            g_dos_locks[i].find_handle = INVALID_HANDLE_VALUE;
        }
        g_dos_locks[i].find_active = 0;
        g_dos_locks[i].used = 0;
        g_dos_locks[i].lock_bptr = 0;
        g_dos_locks[i].host_path[0] = 0;
    }

    if (g_dos_files && g_dos_files_capacity > 0u) {
        for (i = 0; i < g_dos_files_capacity; i++) {
            if (g_dos_files[i].file) {
                fclose(g_dos_files[i].file);
                g_dos_files[i].file = NULL;
            }
            if (g_dos_files[i].fh_addr) {
                (void)svc_freemem(g_dos_files[i].fh_addr);
                g_dos_files[i].fh_addr = 0;
            }
        }
        free(g_dos_files);
        g_dos_files = NULL;
    }
    g_dos_files_capacity = 0;
    g_dos_current_dir = 0;
    g_dos_stdout_line_open = 0;
    g_dos_stdout_escape_state = 0;
}

uint32_t dos_get_stdin_bptr_68k(void) {
    dos_ensure_standard_handles();
    return g_dos_stdin_bptr;
}

uint32_t dos_get_stdout_bptr_68k(void) {
    dos_ensure_standard_handles();
    return g_dos_stdout_bptr;
}

void dos_set_cli_args(const char* args) {
    const char* src = args ? args : "";
    size_t      len = strlen(src);

    if (len >= sizeof(g_dos_cli_args) - 2u) {
        len = sizeof(g_dos_cli_args) - 2u;
    }

    memcpy(g_dos_cli_args, src, len);
    if (len == 0 || g_dos_cli_args[len - 1u] != '\n') {
        g_dos_cli_args[len++] = '\n';
    }
    g_dos_cli_args[len] = 0;
    g_dos_cli_args_len = (uint32_t)len;
    g_dos_cli_read_pos = 0;

    if (g_dos_cli_args_ptr &&
        ptr_in_ram_range(g_dos_cli_args_ptr, (uint32_t)len + 1u)) {
        memcpy(&g_ram[g_dos_cli_args_ptr], g_dos_cli_args, len + 1u);
    }

    dos_ensure_standard_handles();
    if (g_dos_stdin_buf_cap < (uint32_t)len + 1u) {
        g_dos_stdin_buf_addr = (uint32_t)svc_allocmem((uint32_t)len + 1u, 0x10001u);
        if (g_dos_stdin_buf_addr &&
            ptr_in_ram_range(g_dos_stdin_buf_addr, (uint32_t)len + 1u)) {
            g_dos_stdin_buf_cap = (uint32_t)len + 1u;
        } else {
            g_dos_stdin_buf_addr = 0;
            g_dos_stdin_buf_cap = 0;
        }
    }
    if (g_dos_stdin_buf_addr &&
        ptr_in_ram_range(g_dos_stdin_buf_addr, (uint32_t)len + 1u)) {
        memcpy(&g_ram[g_dos_stdin_buf_addr], g_dos_cli_args, len + 1u);
    }
    if (g_dos_stdin_fh_addr &&
        ptr_in_ram_range(g_dos_stdin_fh_addr, DOS_FH_SIZE)) {
        m68k_mem_wr32be_at(g_dos_stdin_fh_addr + DOS_FH_OFF_BUF,
                           g_dos_stdin_buf_addr);
        m68k_mem_wr32be_at(g_dos_stdin_fh_addr + DOS_FH_OFF_POS, 0u);
        m68k_mem_wr32be_at(g_dos_stdin_fh_addr + DOS_FH_OFF_END,
                           g_dos_cli_args_len);
    }
}

uint32_t dos_get_cli_args_ptr_68k(uint32_t* out_len) {
    uint32_t ptr = dos_get_cli_args_ptr();
    if (out_len)
        *out_len = g_dos_cli_args_len;
    return ptr;
}

static uint32_t dos_get_cli_args_ptr(void) {
    size_t len;
    if (g_dos_cli_args_ptr && g_dos_cli_args_ptr < RAM_SIZE) {
        return g_dos_cli_args_ptr;
    }

    len = strlen(g_dos_cli_args);
    g_dos_cli_args_ptr = (uint32_t)svc_allocmem((uint32_t)len + 1u, 0x10001u);
    if (g_dos_cli_args_ptr == 0 ||
        !ptr_in_ram_range(g_dos_cli_args_ptr, (uint32_t)len + 1u)) {
        g_dos_cli_args_ptr = 0;
        return 0;
    }

    memcpy(&g_ram[g_dos_cli_args_ptr], g_dos_cli_args, len + 1u);
    return g_dos_cli_args_ptr;
}

static void dos_ensure_standard_handles(void) {
    if (g_dos_stdin_bptr && g_dos_stdout_bptr)
        return;

    if (g_dos_stdin_fh_addr == 0) {
        g_dos_stdin_fh_addr = (uint32_t)svc_allocmem(DOS_FH_SIZE + 4u, 0x10001u);
    }
    if (g_dos_stdout_fh_addr == 0) {
        g_dos_stdout_fh_addr = (uint32_t)svc_allocmem(DOS_FH_SIZE + 4u, 0x10001u);
    }

    if (g_dos_stdin_fh_addr &&
        ptr_in_ram_range(g_dos_stdin_fh_addr, DOS_FH_SIZE)) {
        memset(&g_ram[g_dos_stdin_fh_addr], 0, DOS_FH_SIZE);
        m68k_mem_wr32be_at(g_dos_stdin_fh_addr + DOS_FH_OFF_POS,
                           g_dos_cli_read_pos);
        m68k_mem_wr32be_at(g_dos_stdin_fh_addr + DOS_FH_OFF_END,
                           g_dos_cli_args_len);
        g_dos_stdin_bptr = (g_dos_stdin_fh_addr >> 2);
    }

    if (g_dos_stdout_fh_addr &&
        ptr_in_ram_range(g_dos_stdout_fh_addr, DOS_FH_SIZE)) {
        memset(&g_ram[g_dos_stdout_fh_addr], 0, DOS_FH_SIZE);
        m68k_mem_wr32be_at(g_dos_stdout_fh_addr + DOS_FH_OFF_POS, 0u);
        m68k_mem_wr32be_at(g_dos_stdout_fh_addr + DOS_FH_OFF_END, 0x7FFFFFFFu);
        g_dos_stdout_bptr = (g_dos_stdout_fh_addr >> 2);
    }
}

static void dos_cli_skip_spaces(uint32_t* io_pos) {
    uint32_t p = io_pos ? *io_pos : 0;
    while (p < g_dos_cli_args_len) {
        char c = g_dos_cli_args[p];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            p++;
            continue;
        }
        break;
    }
    if (io_pos)
        *io_pos = p;
}

static int dos_looks_like_utf16le_text(const uint8_t* data, uint32_t len) {
    uint32_t inspect;
    uint32_t zero_odd = 0;
    uint32_t odd_count = 0;
    uint32_t i;

    if (!data || len < 4u)
        return 0;
    if ((len & 1u) != 0u)
        return 0;

    if (len >= 2u && data[0] == 0xFFu && data[1] == 0xFEu) {
        return 1;
    }

    inspect = len;
    if (inspect > 128u)
        inspect = 128u;
    if ((inspect & 1u) != 0u)
        inspect--;

    for (i = 1u; i < inspect; i += 2u) {
        odd_count++;
        if (data[i] == 0u)
            zero_odd++;
    }

    if (odd_count == 0u)
        return 0;
    return (zero_odd * 100u / odd_count) >= 70u;
}

static uint32_t dos_cli_read_token(uint32_t* io_pos, char* out,
                                   uint32_t out_size) {
    uint32_t p = io_pos ? *io_pos : 0;
    uint32_t n = 0;
    int      quoted = 0;

    if (!out || out_size == 0)
        return 0;
    out[0] = 0;

    dos_cli_skip_spaces(&p);
    if (p >= g_dos_cli_args_len || g_dos_cli_args[p] == 0) {
        if (io_pos)
            *io_pos = p;
        return 0;
    }

    if (g_dos_cli_args[p] == '"') {
        quoted = 1;
        p++;
    }

    while (p < g_dos_cli_args_len) {
        char c = g_dos_cli_args[p];
        if (c == 0 || c == '\r' || c == '\n')
            break;
        if (quoted) {
            if (c == '"') {
                p++;
                break;
            }
        } else if (c == ' ' || c == '\t') {
            break;
        }

        if ((n + 1u) < out_size) {
            out[n++] = c;
        }
        p++;
    }

    out[n] = 0;
    dos_cli_skip_spaces(&p);
    if (io_pos)
        *io_pos = p;
    return n;
}

static void read_dos_path_arg(uint32_t ptr, char* out, size_t out_size) {
    uint8_t len;
    size_t  i;
    int     bstr_plausible = 1;

    if (!out || out_size == 0) {
        return;
    }

    out[0] = 0;
    if (ptr == 0 || ptr >= RAM_SIZE) {
        return;
    }

    len = g_ram[ptr];
    if (len == 0 || len > 127 || (ptr + 1u + (uint32_t)len) >= RAM_SIZE) {
        bstr_plausible = 0;
    } else {
        for (i = 0; i < len; i++) {
            uint8_t c = g_ram[ptr + 1u + (uint32_t)i];
            if (c < 32 || c > 126) {
                bstr_plausible = 0;
                break;
            }
        }
    }

    if (bstr_plausible) {
        size_t copy_len = (size_t)len;
        if (copy_len >= out_size)
            copy_len = out_size - 1;
        memcpy(out, &g_ram[ptr + 1u], copy_len);
        out[copy_len] = 0;
        return;
    }

    read_68k_cstr_safe(ptr, out, out_size);
}

static void resolve_dos_path(const char* amiga_path, char* out,
                             size_t out_size) {
    size_t i;

    if (amiga_path && amiga_path[0] && amiga_path[1] == ':' &&
        (amiga_path[2] == '\\' || amiga_path[2] == '/')) {
        snprintf(out, out_size - 1, "%s", amiga_path);
        out[out_size - 1] = 0;
        return;
    }

    if (!amiga_path || !*amiga_path) {
        dos_lock_t* lock = dos_lock_from_bptr(g_dos_current_dir);
        if (lock && lock->host_path[0]) {
            snprintf(out, out_size - 1, "%s", lock->host_path);
        } else {
            snprintf(out, out_size - 1, "amiga");
        }
        out[out_size - 1] = 0;
        return;
    }

    if (strchr(amiga_path, ':') != NULL) {
        flow_amiga_to_host_path(amiga_path, out, out_size);
        return;
    }

    if (g_dos_current_dir) {
        dos_lock_t* lock = dos_lock_from_bptr(g_dos_current_dir);
        if (lock && lock->host_path[0]) {
            char        base[MAX_PATH];
            const char* relative = amiga_path;

            snprintf(base, sizeof(base) - 1, "%s", lock->host_path);
            base[sizeof(base) - 1] = 0;
            i = strlen(base);
            while (i > 3u && (base[i - 1u] == '\\' || base[i - 1u] == '/')) {
                base[--i] = 0;
            }
            while (*relative == '/') {
                char* slash = strrchr(base, '\\');
                if (!slash)
                    slash = strrchr(base, '/');
                if (slash)
                    *slash = 0;
                relative++;
            }

            snprintf(out, out_size - 1, "%s" HOST_SEP_STR "%s", base, relative);
            out[out_size - 1] = 0;
            for (i = 0; out[i]; i++) {
                if (out[i] == '/')
                    out[i] = HOST_SEP;
            }
            return;
        }
    }

    flow_amiga_to_host_path(amiga_path, out, out_size);
}

static int dos_match_pattern(const char* pattern, const char* text) {
    while (*pattern) {
        if (pattern[0] == '#' && pattern[1] == '?') {
            pattern += 2;
            while (*text) {
                if (dos_match_pattern(pattern, text))
                    return 1;
                text++;
            }
            return dos_match_pattern(pattern, text);
        }

        if (*pattern == '*') {
            pattern++;
            while (*text) {
                if (dos_match_pattern(pattern, text))
                    return 1;
                text++;
            }
            return dos_match_pattern(pattern, text);
        }

        if (*pattern == '?') {
            if (!*text)
                return 0;
            pattern++;
            text++;
            continue;
        }

        if (tolower((unsigned char)*pattern) != tolower((unsigned char)*text))
            return 0;
        pattern++;
        if (*text)
            text++;
        else
            return 0;
    }

    return *text == 0;
}

static int dos_compile_pattern(const char* pattern, uint8_t* compiled,
                               size_t compiled_capacity, int no_case,
                               size_t* compiled_length) {
    size_t source_index = 0;
    size_t output_length = 0;
    int    is_wild = 0;

    if (!pattern || !compiled || !compiled_length)
        return -1;

    while (pattern[source_index]) {
        uint8_t output;
        char    source = pattern[source_index++];

        if (source == '#' && pattern[source_index] == '?') {
            source_index++;
            output = 0x80u;
            is_wild = 1;
        } else if (source == '*') {
            output = 0x80u;
            is_wild = 1;
        } else if (source == '?') {
            output = 0x81u;
            is_wild = 1;
        } else {
            if (source == '\'' && pattern[source_index])
                source = pattern[source_index++];
            output = no_case ? (uint8_t)toupper((unsigned char)source)
                             : (uint8_t)source;
        }

        if (output_length + 1u >= compiled_capacity)
            return -1;
        compiled[output_length++] = output;
    }

    if (output_length >= compiled_capacity)
        return -1;
    compiled[output_length++] = 0;
    *compiled_length = output_length;
    return is_wild;
}

static int dos_match_compiled_pattern(const uint8_t* pattern,
                                      const char* text, int no_case) {
    const uint8_t* pattern_pos = pattern;
    const char*    text_pos = text;

    while (1) {
        uint8_t pattern_byte = *pattern_pos++;

        if (pattern_byte == 0)
            return *text_pos == 0;
        if (pattern_byte == 0x80u) {
            const char* candidate = text_pos;
            do {
                if (dos_match_compiled_pattern(pattern_pos, candidate, no_case))
                    return 1;
            } while (*candidate++ != 0);
            return 0;
        }
        if (pattern_byte == 0x81u) {
            if (*text_pos == 0)
                return 0;
            text_pos++;
            continue;
        }
        if (*text_pos == 0)
            return 0;
        if (no_case) {
            if (toupper(pattern_byte) !=
                toupper((unsigned char)*text_pos))
                return 0;
        } else if (pattern_byte != (uint8_t)*text_pos) {
            return 0;
        }
        text_pos++;
    }
}

static size_t dos_read_compiled_pattern(uint32_t addr, uint8_t* out,
                                        size_t out_capacity) {
    size_t i = 0;

    if (!out || out_capacity == 0 || addr >= RAM_SIZE)
        return 0;
    while (i + 1u < out_capacity && addr + (uint32_t)i < RAM_SIZE) {
        uint8_t value = g_ram[addr + (uint32_t)i];
        out[i++] = value;
        if (value == 0)
            return i;
    }
    out[out_capacity - 1u] = 0;
    return 0;
}

static int dos_ensure_file_table_capacity(uint32_t min_capacity) {
    dos_file_t* resized;
    uint32_t    old_capacity;
    uint32_t    new_capacity;

    if (min_capacity == 0)
        min_capacity = DOS_INITIAL_MAX_FILES;
    if (min_capacity > DOS_HARD_MAX_FILES)
        return 0;

    if (g_dos_files && g_dos_files_capacity >= min_capacity) {
        return 1;
    }

    old_capacity = g_dos_files_capacity;
    new_capacity = old_capacity ? old_capacity : DOS_INITIAL_MAX_FILES;
    if (new_capacity > DOS_HARD_MAX_FILES)
        new_capacity = DOS_HARD_MAX_FILES;

    while (new_capacity < min_capacity && new_capacity < DOS_HARD_MAX_FILES) {
        uint32_t doubled = new_capacity * 2u;
        if (doubled <= new_capacity)
            break;
        if (doubled > DOS_HARD_MAX_FILES)
            doubled = DOS_HARD_MAX_FILES;
        new_capacity = doubled;
    }

    if (new_capacity < min_capacity)
        return 0;

    resized = (dos_file_t*)realloc(g_dos_files,
                                   (size_t)new_capacity * sizeof(dos_file_t));
    if (!resized)
        return 0;

    if (new_capacity > old_capacity) {
        memset(resized + old_capacity, 0,
               (size_t)(new_capacity - old_capacity) * sizeof(dos_file_t));
    }

    g_dos_files = resized;
    g_dos_files_capacity = new_capacity;
    return 1;
}

static uint32_t dos_file_alloc_handle(FILE* f, int allocate_file_handle) {
    uint32_t i;
    uint32_t fh_addr;

    if (!f)
        return 0;
    if (!dos_ensure_file_table_capacity(DOS_INITIAL_MAX_FILES))
        return 0;

    for (;;) {
        for (i = 0; i < g_dos_files_capacity; i++) {
            if (g_dos_files[i].file == NULL) {
                fh_addr = 0;
                if (allocate_file_handle) {
                    fh_addr = (uint32_t)svc_allocmem(DOS_FH_SIZE, 0x10001u);
                    if (!ptr_in_ram_range(fh_addr, DOS_FH_SIZE)) {
                        return 0;
                    }
                    memset(&g_ram[fh_addr], 0, DOS_FH_SIZE);
                }
                g_dos_files[i].file = f;
                g_dos_files[i].fh_addr = fh_addr;
                return fh_addr ? (fh_addr >> 2) : (uint32_t)((i + 1u) << 2);
            }
        }

        if (g_dos_files_capacity >= DOS_HARD_MAX_FILES) {
            return 0;
        }

        if (!dos_ensure_file_table_capacity(g_dos_files_capacity + 1u)) {
            return 0;
        }
    }
}

static FILE* dos_file_from_bptr(uint32_t bptr) {
    uint32_t i;
    if (bptr == 0)
        return NULL;
    if (!g_dos_files)
        return NULL;
    for (i = 0; i < g_dos_files_capacity; i++) {
        uint32_t file_bptr = g_dos_files[i].fh_addr
                                 ? (g_dos_files[i].fh_addr >> 2)
                                 : (uint32_t)((i + 1u) << 2);
        if (g_dos_files[i].file && file_bptr == bptr) {
            return g_dos_files[i].file;
        }
    }
    return NULL;
}

static int dos_is_stdout_handle(uint32_t bptr) {
    dos_ensure_standard_handles();
    return bptr != 0 && bptr == g_dos_stdout_bptr;
}

static int dos_is_stdin_handle(uint32_t bptr) {
    dos_ensure_standard_handles();
    return bptr != 0 && bptr == g_dos_stdin_bptr;
}

static int dos_is_default_output_handle(uint32_t bptr) {
    return bptr == 0 || dos_is_stdout_handle(bptr);
}

static int dos_is_default_input_handle(uint32_t bptr) {
    return bptr == 0 || dos_is_stdin_handle(bptr);
}

static void dos_file_free_handle(uint32_t bptr) {
    uint32_t i;
    if (bptr == 0)
        return;
    if (!g_dos_files)
        return;
    for (i = 0; i < g_dos_files_capacity; i++) {
        uint32_t file_bptr = g_dos_files[i].fh_addr
                                 ? (g_dos_files[i].fh_addr >> 2)
                                 : (uint32_t)((i + 1u) << 2);
        if (g_dos_files[i].file && file_bptr == bptr) {
            if (g_dos_files[i].fh_addr)
                (void)svc_freemem(g_dos_files[i].fh_addr);
            g_dos_files[i].file = NULL;
            g_dos_files[i].fh_addr = 0;
            return;
        }
    }
}

uint32_t dos_open_host_output(const char* host_path) {
    FILE*    file;
    uint32_t handle;

    if (!host_path || !host_path[0])
        return 0;

    file = fopen(host_path, "wb+");
    if (!file)
        return 0;

    handle = dos_file_alloc_handle(file, 1);
    if (handle == 0) {
        fclose(file);
        return 0;
    }
    return handle;
}

int dos_close_host_file(uint32_t bptr) {
    FILE* file;

    if (bptr == 0)
        return 0;
    file = dos_file_from_bptr(bptr);
    if (!file)
        return 0;
    fclose(file);
    dos_file_free_handle(bptr);
    return 1;
}

static void fib_set_string(uint32_t fib_addr, const char* text) {
    size_t i;
    if (!ptr_in_ram_range(fib_addr, DOS_FIB_SIZE))
        return;
    for (i = 0; i < DOS_FIB_FILENAME_CAPACITY; i++) {
        g_ram[fib_addr + DOS_FIB_FILENAME + i] = 0;
    }
    for (i = 0; text[i] && i < DOS_FIB_FILENAME_MAX_CHARS; i++) {
        g_ram[fib_addr + DOS_FIB_FILENAME + i] = (uint8_t)text[i];
    }
}

static void fib_set_date(uint32_t fib_addr, const FILETIME* file_time) {
    ULARGE_INTEGER windows_ticks;
    uint64_t       seconds;
    uint64_t       amiga_seconds;

    if (!file_time)
        return;
    windows_ticks.LowPart = file_time->dwLowDateTime;
    windows_ticks.HighPart = file_time->dwHighDateTime;
    seconds = windows_ticks.QuadPart / DOS_WINDOWS_TICKS_PER_SECOND;
    if (seconds < DOS_AMIGA_EPOCH_SECONDS)
        return;

    amiga_seconds = seconds - DOS_AMIGA_EPOCH_SECONDS;
    m68k_mem_wr32be_at(fib_addr + DOS_FIB_DATE,
                       (uint32_t)(amiga_seconds / 86400ULL));
    m68k_mem_wr32be_at(fib_addr + DOS_FIB_DATE + 4u,
                       (uint32_t)((amiga_seconds % 86400ULL) / 60ULL));
    m68k_mem_wr32be_at(
        fib_addr + DOS_FIB_DATE + 8u,
        (uint32_t)((amiga_seconds % 60ULL) * DOS_TICKS_PER_SECOND));
}

static int dos_datestamp_to_systemtime(uint32_t    datestamp_addr,
                                       SYSTEMTIME* system_time) {
    ULARGE_INTEGER windows_ticks;
    uint64_t       amiga_seconds;
    FILETIME       file_time;

    if (!system_time || !ptr_in_ram_range(datestamp_addr, 12u))
        return 0;

    amiga_seconds =
        (uint64_t)m68k_mem_rd32be_at(datestamp_addr) * 86400ULL +
        (uint64_t)m68k_mem_rd32be_at(datestamp_addr + 4u) * 60ULL +
        (uint64_t)m68k_mem_rd32be_at(datestamp_addr + 8u) /
            DOS_TICKS_PER_SECOND;
    windows_ticks.QuadPart =
        (amiga_seconds + DOS_AMIGA_EPOCH_SECONDS) *
        DOS_WINDOWS_TICKS_PER_SECOND;
    file_time.dwLowDateTime = windows_ticks.LowPart;
    file_time.dwHighDateTime = windows_ticks.HighPart;
    return FileTimeToSystemTime(&file_time, system_time) ? 1 : 0;
}

static int dos_write_current_datestamp(uint32_t datestamp_addr) {
    FILETIME       file_time;
    ULARGE_INTEGER windows_ticks;
    uint64_t       seconds;
    uint64_t       amiga_seconds;

    if (!ptr_in_ram_range(datestamp_addr, 12u))
        return 0;

    GetSystemTimeAsFileTime(&file_time);
    windows_ticks.LowPart = file_time.dwLowDateTime;
    windows_ticks.HighPart = file_time.dwHighDateTime;
    seconds = windows_ticks.QuadPart / DOS_WINDOWS_TICKS_PER_SECOND;
    if (seconds < DOS_AMIGA_EPOCH_SECONDS)
        return 0;

    amiga_seconds = seconds - DOS_AMIGA_EPOCH_SECONDS;
    m68k_mem_wr32be_at(datestamp_addr, (uint32_t)(amiga_seconds / 86400ULL));
    m68k_mem_wr32be_at(datestamp_addr + 4u,
                       (uint32_t)((amiga_seconds % 86400ULL) / 60ULL));
    m68k_mem_wr32be_at(
        datestamp_addr + 8u,
        (uint32_t)(((amiga_seconds % 60ULL) * DOS_TICKS_PER_SECOND) +
                   ((windows_ticks.QuadPart % DOS_WINDOWS_TICKS_PER_SECOND) *
                    DOS_TICKS_PER_SECOND) /
                       DOS_WINDOWS_TICKS_PER_SECOND));
    return 1;
}

static int next_visible_file(HANDLE* handle, WIN32_FIND_DATAA* data) {
    for (;;) {
        if (strcmp(data->cFileName, ".") != 0 &&
            strcmp(data->cFileName, "..") != 0) {
            return 1;
        }
        if (!FindNextFileA(*handle, data)) {
            return 0;
        }
    }
}

static dos_match_t* dos_match_from_anchor(uint32_t anchor_addr) {
    uint32_t i;

    for (i = 0; i < DOS_MAX_MATCHES; i++) {
        if (g_dos_matches[i].used &&
            g_dos_matches[i].anchor_addr == anchor_addr) {
            return &g_dos_matches[i];
        }
    }
    return NULL;
}

static void dos_match_release(dos_match_t* match) {
    if (!match)
        return;
    if (match->find_handle != INVALID_HANDLE_VALUE)
        FindClose(match->find_handle);
    memset(match, 0, sizeof(*match));
    match->find_handle = INVALID_HANDLE_VALUE;
}

static dos_match_t* dos_match_allocate(uint32_t anchor_addr) {
    uint32_t i;

    for (i = 0; i < DOS_MAX_MATCHES; i++) {
        if (!g_dos_matches[i].used) {
            memset(&g_dos_matches[i], 0, sizeof(g_dos_matches[i]));
            g_dos_matches[i].used = 1;
            g_dos_matches[i].anchor_addr = anchor_addr;
            g_dos_matches[i].find_handle = INVALID_HANDLE_VALUE;
            return &g_dos_matches[i];
        }
    }
    return NULL;
}

static int dos_match_prepare(dos_match_t* match, const char* pattern) {
    char        host_pattern[MAX_PATH];
    char        path_prefix[256];
    const char* colon;
    const char* slash;
    size_t      directory_length;
    size_t      prefix_length;

    if (!match || !pattern || !pattern[0])
        return 0;

    resolve_dos_path(pattern, host_pattern, sizeof(host_pattern));
    slash = strrchr(host_pattern, '\\');
    if (!slash)
        slash = strrchr(host_pattern, '/');
    if (slash) {
        directory_length = (size_t)(slash - host_pattern);
        if (directory_length >= sizeof(match->host_search_pattern))
            directory_length = sizeof(match->host_search_pattern) - 1u;
        memcpy(match->host_search_pattern, host_pattern, directory_length);
        match->host_search_pattern[directory_length] = 0;
    } else {
        snprintf(match->host_search_pattern,
                 sizeof(match->host_search_pattern) - 1, ".");
        match->host_search_pattern[sizeof(match->host_search_pattern) - 1] = 0;
    }

    snprintf(match->file_mask, sizeof(match->file_mask) - 1, "%s",
             flow_path_basename_ptr(host_pattern));
    match->file_mask[sizeof(match->file_mask) - 1] = 0;

    flow_path_dir_prefix(pattern, path_prefix, sizeof(path_prefix));
    if (path_prefix[0]) {
        snprintf(match->amiga_path_prefix, sizeof(match->amiga_path_prefix) - 1,
                 "%s", path_prefix);
    } else {
        colon = strchr(pattern, ':');
        if (colon) {
            prefix_length = (size_t)(colon - pattern) + 1u;
            if (prefix_length >= sizeof(match->amiga_path_prefix))
                prefix_length = sizeof(match->amiga_path_prefix) - 1u;
            memcpy(match->amiga_path_prefix, pattern, prefix_length);
            match->amiga_path_prefix[prefix_length] = 0;
        } else {
            snprintf(match->amiga_path_prefix,
                     sizeof(match->amiga_path_prefix) - 1, "C:");
        }
    }
    match->amiga_path_prefix[sizeof(match->amiga_path_prefix) - 1] = 0;
    return match->file_mask[0] != 0;
}

static int dos_match_next_file(dos_match_t* match) {
    char search_pattern[MAX_PATH];

    if (!match || !match->used)
        return 0;

    if (match->find_handle == INVALID_HANDLE_VALUE) {
        snprintf(search_pattern, sizeof(search_pattern) - 1, "%s" HOST_SEP_STR "*",
                 match->host_search_pattern);
        search_pattern[sizeof(search_pattern) - 1] = 0;
        match->find_handle = FindFirstFileA(search_pattern, &match->find_data);
        if (match->find_handle == INVALID_HANDLE_VALUE)
            return 0;
    } else if (!FindNextFileA(match->find_handle, &match->find_data)) {
        return 0;
    }

    do {
        if (strcmp(match->find_data.cFileName, ".") != 0 &&
            strcmp(match->find_data.cFileName, "..") != 0 &&
            dos_match_pattern(match->file_mask, match->find_data.cFileName)) {
            return 1;
        }
    } while (FindNextFileA(match->find_handle, &match->find_data));

    return 0;
}

static int dos_match_write_result(const dos_match_t* match) {
    char     amiga_path[256];
    uint32_t fib_addr;
    uint16_t path_capacity;

    if (!match)
        return 0;
    fib_addr = match->anchor_addr + DOS_ANCHOR_OFF_INFO;
    if (!ptr_in_ram_range(match->anchor_addr, DOS_ANCHOR_OFF_BUF) ||
        !ptr_in_ram_range(fib_addr, DOS_FIB_SIZE)) {
        return 0;
    }

    memset(&g_ram[fib_addr], 0, DOS_FIB_SIZE);
    fib_set_string(fib_addr, match->find_data.cFileName);
    m68k_mem_wr32be_at(fib_addr + DOS_FIB_DISKKEY, 1u);
    m68k_mem_wr32be_at(
        fib_addr + DOS_FIB_DIRENTRYTYPE,
        (match->find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            ? 2u
            : (uint32_t)(-3));
    m68k_mem_wr32be_at(
        fib_addr + DOS_FIB_ENTRYTYPE,
        (match->find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            ? 2u
            : (uint32_t)(-3));
    m68k_mem_wr32be_at(fib_addr + DOS_FIB_FILESIZE,
                       match->find_data.nFileSizeLow);
    m68k_mem_wr32be_at(fib_addr + DOS_FIB_NUMBLOCKS,
                       (match->find_data.nFileSizeLow + 511u) / 512u);
    fib_set_date(fib_addr, &match->find_data.ftLastWriteTime);
    snprintf(amiga_path, sizeof(amiga_path) - 1, "%s%s",
             match->amiga_path_prefix, match->find_data.cFileName);
    amiga_path[sizeof(amiga_path) - 1] = 0;
    path_capacity = m68k_mem_rd16be_at(match->anchor_addr +
                                       DOS_ANCHOR_OFF_STRLEN);
    if (path_capacity > 0u &&
        !write_68k_cstr_limited(match->anchor_addr + DOS_ANCHOR_OFF_BUF,
                                path_capacity, amiga_path)) {
        return 0;
    }
    m68k_mem_wr32be_at(match->anchor_addr + DOS_ANCHOR_OFF_FOUND_BREAK, 0u);
    return 1;
}

static dos_lock_t* dos_lock_from_bptr(uint32_t bptr) {
    int i;
    for (i = 0; i < DOS_MAX_LOCKS; i++) {
        if (g_dos_locks[i].used && g_dos_locks[i].lock_bptr == bptr) {
            return &g_dos_locks[i];
        }
    }
    return NULL;
}

int trap_handle_dos_vector(int32_t lvo, uint32_t pc, const trap_regs_t* regs) {
    switch (lvo) {
        case -30: /* Open */
        {
            char        amiga_path[256];
            char        host_path[MAX_PATH];
            const char* mode_str = "rb";
            const char* mode_str_fallback = NULL;
            uint32_t    path_ptr = regs->d1 ? regs->d1 : (regs->a0 ? regs->a0 : regs->a1);
            uint32_t    mode = regs->d2 ? regs->d2 : regs->d0;
            FILE*       f;
            uint32_t    handle;

            read_68k_cstr_safe(path_ptr, amiga_path, sizeof(amiga_path));

            if (_strnicmp(amiga_path, "con:", 4) == 0) {
                dos_ensure_standard_handles();
                g_dos_ioerr = 0;
                bridge_note_activity();
                trap_emulate_vector_return(pc, g_dos_stdout_bptr);
                return 1;
            }

            resolve_dos_path(amiga_path, host_path, sizeof(host_path));

            if (mode == 1004) {
                mode_str = "rb+";
                mode_str_fallback = "wb+";
            } else if (mode == 1005) {
                mode_str = "rb+";
                mode_str_fallback = "rb";
            } else if (mode == 1006) {
                mode_str = "wb+";
            } else if (mode == 1007) {
                mode_str = "ab+";
            }

            f = fopen(host_path, mode_str);
            if (!f && mode_str_fallback) {
                f = fopen(host_path, mode_str_fallback);
            }
            if (!f) {
                g_dos_ioerr = 205;
                print_trace("[EXECVEC:dos] Open('%s' -> '%s', mode=%u) -> 0\n",
                            amiga_path, host_path, mode);
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            handle = dos_file_alloc_handle(f, g_exe_command_name[0] != 0);
            if (handle == 0) {
                fclose(f);
                g_dos_ioerr = 103;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            g_dos_ioerr = 0;
            print_trace("[EXECVEC:dos] Open('%s' -> '%s', mode=%u) -> 0x%08X\n",
                        amiga_path, host_path, mode, handle);
            bridge_note_activity();
            trap_emulate_vector_return(pc, handle);
            return 1;
        }

        case -36: /* Close */
        {
            uint32_t fh = regs->d1 ? regs->d1 : regs->d0;
            if (dos_is_default_output_handle(fh) || dos_is_default_input_handle(fh)) {
                g_dos_ioerr = 0;
                bridge_note_activity();
                trap_emulate_vector_return(pc, 1);
                return 1;
            }
            FILE* f = dos_file_from_bptr(fh);
            if (!f) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            fclose(f);
            dos_file_free_handle(fh);
            g_dos_ioerr = 0;
            bridge_note_activity();
            trap_emulate_vector_return(pc, 1);
            return 1;
        }

        case -42: /* Read */
        {
            uint32_t fh = regs->d1;
            uint32_t buf = regs->d2;
            uint32_t len = regs->d3;
            FILE*    f = dos_file_from_bptr(fh);
            size_t   n;
            if (dos_is_default_input_handle(fh)) {
                if (!ptr_in_ram_range(buf, len)) {
                    g_dos_ioerr = 114;
                    trap_emulate_vector_return(pc, (uint32_t)-1);
                    return 1;
                }
                if (g_dos_cli_read_pos < g_dos_cli_args_len) {
                    uint32_t avail = g_dos_cli_args_len - g_dos_cli_read_pos;
                    uint32_t take = (len < avail) ? len : avail;
                    memcpy(&g_ram[buf], &g_dos_cli_args[g_dos_cli_read_pos], take);
                    g_dos_cli_read_pos += take;
                    if (g_dos_stdin_fh_addr &&
                        ptr_in_ram_range(g_dos_stdin_fh_addr, DOS_FH_SIZE)) {
                        m68k_mem_wr32be_at(g_dos_stdin_fh_addr + DOS_FH_OFF_POS,
                                           g_dos_cli_read_pos);
                    }
                    g_dos_ioerr = 0;
                    if (take > 0u)
                        bridge_note_activity();
                    trap_emulate_vector_return(pc, take);
                    return 1;
                }
                g_dos_ioerr = 0;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            if (!f || !ptr_in_ram_range(buf, len)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }
            n = fread(&g_ram[buf], 1, len, f);
            if (n == 0 && ferror(f)) {
                g_dos_ioerr = 212;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }
            g_dos_ioerr = 0;
            if (n > 0u)
                bridge_note_activity();
            trap_emulate_vector_return(pc, (uint32_t)n);
            return 1;
        }

        case -336: /* FGets */
        {
            uint32_t fh = regs->d1 ? regs->d1 : regs->d0;
            uint32_t buf = regs->d2 ? regs->d2 : regs->a0;
            uint32_t len = regs->d3 ? regs->d3 : regs->d0;
            FILE*    f = dos_file_from_bptr(fh);
            uint32_t count = 0;
            int      ch;

            if (buf == 0 || len < 2u || !ptr_in_ram_range(buf, len)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            while (count + 1u < len) {
                if (dos_is_default_input_handle(fh)) {
                    if (g_dos_cli_read_pos >= g_dos_cli_args_len)
                        break;
                    ch = (unsigned char)g_dos_cli_args[g_dos_cli_read_pos++];
                    if (g_dos_stdin_fh_addr &&
                        ptr_in_ram_range(g_dos_stdin_fh_addr, DOS_FH_SIZE)) {
                        m68k_mem_wr32be_at(g_dos_stdin_fh_addr + DOS_FH_OFF_POS,
                                           g_dos_cli_read_pos);
                    }
                } else {
                    if (!f) {
                        g_dos_ioerr = 114;
                        trap_emulate_vector_return(pc, 0);
                        return 1;
                    }
                    ch = fgetc(f);
                    if (ch == EOF)
                        break;
                }

                g_ram[buf + count] = (uint8_t)ch;
                count++;
                if (ch == '\n')
                    break;
            }

            g_ram[buf + count] = 0;
            if (count == 0u) {
                g_dos_ioerr = f && ferror(f) ? 212u : 0u;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            g_dos_ioerr = 0;
            bridge_note_activity();
            trap_emulate_vector_return(pc, buf);
            return 1;
        }

        case -48: /* Write */
        {
            uint32_t fh = regs->d1;
            uint32_t buf = regs->d2;
            uint32_t len = regs->d3;
            FILE*    f = dos_file_from_bptr(fh);
            size_t   n;
            if (dos_is_default_output_handle(fh)) {
                int color_enabled = flow_is_color_enabled();
                if (!ptr_in_ram_range(buf, len)) {
                    g_dos_ioerr = 114;
                    trap_emulate_vector_return(pc, (uint32_t)-1);
                    return 1;
                }
                if (dos_looks_like_utf16le_text(&g_ram[buf], len)) {
                    const uint8_t* src = &g_ram[buf];
                    uint32_t       src_len = len;
                    size_t         i;
                    size_t         out_len;
                    uint8_t*       text_buf;

                    if (src_len >= 2u && src[0] == 0xFFu && src[1] == 0xFEu) {
                        src += 2;
                        src_len -= 2u;
                    }

                    out_len = (size_t)(src_len / 2u);
                    text_buf = (uint8_t*)malloc(out_len + 1u);
                    if (text_buf) {
                        for (i = 0; i < out_len; i++) {
                            text_buf[i] = src[i * 2u];
                        }
                        text_buf[out_len] = 0;

                        if (!color_enabled) {
                            uint8_t* plain_buf = (uint8_t*)malloc(out_len + 1u);
                            if (plain_buf) {
                                size_t plain_len = flow_strip_ansi_bytes(
                                    text_buf, out_len, (char*)plain_buf, out_len + 1u,
                                    FLOW_ANSI_STRIP_EXPAND_CUF);
                                n = fwrite(plain_buf, 1, plain_len, stdout);
                                dos_track_stdout(plain_buf, n);
                                free(plain_buf);
                            } else {
                                n = fwrite(text_buf, 1, out_len, stdout);
                                dos_track_stdout(text_buf, n);
                            }
                        } else {
                            n = fwrite(text_buf, 1, out_len, stdout);
                            dos_track_stdout(text_buf, n);
                        }

                        free(text_buf);
                        fflush(stdout);
                        g_dos_ioerr = 0;
                        if (n > 0u)
                            bridge_note_activity();
                        trap_emulate_vector_return(pc, len);
                        return 1;
                    }
                }
                if (!color_enabled) {
                    uint8_t* plain_buf = (uint8_t*)malloc((size_t)len + 1u);
                    if (plain_buf) {
                        size_t plain_len = flow_strip_ansi_bytes(
                            &g_ram[buf], (size_t)len, (char*)plain_buf, (size_t)len + 1u,
                            FLOW_ANSI_STRIP_EXPAND_CUF);
                        n = fwrite(plain_buf, 1, plain_len, stdout);
                        dos_track_stdout(plain_buf, n);
                        free(plain_buf);
                    } else {
                        n = fwrite(&g_ram[buf], 1, len, stdout);
                        dos_track_stdout(&g_ram[buf], n);
                    }
                } else {
                    n = fwrite(&g_ram[buf], 1, len, stdout);
                    dos_track_stdout(&g_ram[buf], n);
                }
                fflush(stdout);
                if (n < len && ferror(stdout)) {
                    clearerr(stdout);
                    g_dos_ioerr = 212;
                    trap_emulate_vector_return(pc, (uint32_t)-1);
                    return 1;
                }
                g_dos_ioerr = 0;
                if (n > 0u)
                    bridge_note_activity();
                trap_emulate_vector_return(pc, (uint32_t)n);
                return 1;
            }
            if (!f || !ptr_in_ram_range(buf, len)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }
            n = fwrite(&g_ram[buf], 1, len, f);
            if (n < len && ferror(f)) {
                g_dos_ioerr = 212;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }
            g_dos_ioerr = 0;
            if (n > 0u)
                bridge_note_activity();
            trap_emulate_vector_return(pc, (uint32_t)n);
            return 1;
        }

        case -474: /* PrintFault */
        {
            uint32_t code = regs->d1;
            uint32_t header_ptr = regs->d2 ? regs->d2 : regs->a0;
            int      success = dos_print_fault(code, header_ptr);

            trap_emulate_vector_return(pc, success ? 1u : 0u);
            return 1;
        }

        case -948: /* PutStr */
        {
            uint32_t text_ptr = regs->d1 ? regs->d1 : regs->a0;
            char     text[BRIDGE_FORMAT_BUFFER_SIZE];
            size_t   text_len;

            if (text_ptr == 0 || !ptr_in_ram_range(text_ptr, 1u)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }

            text_len = dos_vprintf_read_string(text_ptr, text, sizeof(text));
            if (!dos_write_stdout_bytes((const uint8_t*)text, text_len)) {
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }
            trap_emulate_vector_return(pc, (uint32_t)text_len);
            return 1;
        }

        case -954: /* VPrintf */
        {
            uint32_t format_ptr = regs->d1 ? regs->d1 : regs->a0;
            uint32_t args = regs->d2 ? regs->d2 : regs->a1;
            char     text[BRIDGE_FORMAT_BUFFER_SIZE];
            size_t   text_len;

            if (format_ptr == 0 || !ptr_in_ram_range(format_ptr, 1u)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }

            text_len = dos_vprintf_format(format_ptr, args, text, sizeof(text));
            if (!dos_write_stdout_bytes((const uint8_t*)text, text_len)) {
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }
            trap_emulate_vector_return(pc, (uint32_t)text_len);
            return 1;
        }

        case -54: /* Input */
            dos_ensure_standard_handles();
            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, g_dos_stdin_bptr);
            return 1;

        case -60: /* Output */
            dos_ensure_standard_handles();
            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, g_dos_stdout_bptr);
            return 1;

        case -66: /* Seek */
        {
            uint32_t fh = regs->d1;
            int32_t  pos = (int32_t)regs->d2;
            int32_t  mode = (int32_t)regs->d3;
            FILE*    f = dos_file_from_bptr(fh);
            int      whence = SEEK_SET;
            long     prev;
            if (dos_is_default_output_handle(fh) || dos_is_default_input_handle(fh)) {
                g_dos_ioerr = 219;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }
            if (!f) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }
            if (mode == 0)
                whence = SEEK_CUR;
            else if (mode == 1)
                whence = SEEK_END;
            else if (mode == -1)
                whence = SEEK_SET;

            prev = ftell(f);
            if (fseek(f, pos, whence) != 0) {
                g_dos_ioerr = 219;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }
            g_dos_ioerr = 0;
            bridge_note_activity();
            trap_emulate_vector_return(pc, (uint32_t)prev);
            return 1;
        }

        case -72: /* DeleteFile */
        {
            char     amiga_path[256];
            char     host_path[MAX_PATH];
            uint32_t path_ptr = regs->d1 ? regs->d1 : (regs->a0 ? regs->a0 : regs->a1);

            read_68k_cstr_safe(path_ptr, amiga_path, sizeof(amiga_path));
            resolve_dos_path(amiga_path, host_path, sizeof(host_path));
            if (!DeleteFileA(host_path)) {
                g_dos_ioerr = GetLastError() == ERROR_FILE_NOT_FOUND ? 205u : 214u;
                print_trace("[EXECVEC:dos] DeleteFile('%s' -> '%s') -> 0\n",
                            amiga_path, host_path);
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            g_dos_ioerr = 0;
            print_trace("[EXECVEC:dos] DeleteFile('%s' -> '%s') -> 1\n", amiga_path,
                        host_path);
            bridge_note_activity();
            trap_emulate_vector_return(pc, 1);
            return 1;
        }

        case -84: /* Lock */
        {
            char     amiga_path[256];
            char     host_path[MAX_PATH];
            uint32_t path_ptr = regs->d1 ? regs->d1 : (regs->a0 ? regs->a0 : regs->a1);
            DWORD    attrs;

            read_68k_cstr_safe(path_ptr, amiga_path, sizeof(amiga_path));
            resolve_dos_path(amiga_path, host_path, sizeof(host_path));
            attrs = GetFileAttributesA(host_path);
            if (attrs == INVALID_FILE_ATTRIBUTES) {
                g_dos_ioerr = 205;
                print_trace("[EXECVEC:dos] Lock('%s' -> '%s') -> 0\n", amiga_path,
                            host_path);
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            {
                uint32_t lock_bptr = dos_create_lock_for_host_path(host_path, attrs);
                if (lock_bptr != 0) {
                    g_dos_ioerr = 0;
                    print_trace("[EXECVEC:dos] Lock('%s' -> '%s') -> 0x%08X\n", amiga_path,
                                host_path, lock_bptr);
                    bridge_note_activity();
                    trap_emulate_vector_return(pc, lock_bptr);
                    return 1;
                }
            }

            g_dos_ioerr = 103;
            trap_emulate_vector_return(pc, 0);
            return 1;
        }

        case -90: /* UnLock */
        {
            dos_lock_t* lock = dos_lock_from_bptr(regs->d1 ? regs->d1 : regs->d0);
            if (!lock) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            if (lock->find_handle != INVALID_HANDLE_VALUE) {
                FindClose(lock->find_handle);
                lock->find_handle = INVALID_HANDLE_VALUE;
            }
            memset(lock, 0, sizeof(*lock));
            g_dos_ioerr = 0;
            bridge_note_activity();
            trap_emulate_vector_return(pc, 1);
            return 1;
        }

        case -102: /* Examine */
        {
            dos_lock_t* lock = dos_lock_from_bptr(regs->d1 ? regs->d1 : regs->d0);
            uint32_t    fib_addr =
                regs->d2 ? regs->d2
                            : (regs->d0 ? regs->d0 : (regs->a0 ? regs->a0 : regs->a1));
            if (!lock || !ptr_in_ram_range(fib_addr, DOS_FIB_SIZE)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            if (lock->find_handle != INVALID_HANDLE_VALUE) {
                FindClose(lock->find_handle);
                lock->find_handle = INVALID_HANDLE_VALUE;
            }
            lock->find_active = 0;

            memset(&g_ram[fib_addr], 0, DOS_FIB_SIZE);
            if (lock->is_dir) {
                const char* name = strrchr(lock->host_path, HOST_SEP);
                fib_set_string(fib_addr, name ? (name + 1) : lock->host_path);
                m68k_mem_wr32be_at(fib_addr + DOS_FIB_DISKKEY, 1);
                m68k_mem_wr32be_at(fib_addr + DOS_FIB_DIRENTRYTYPE, 2u);
                m68k_mem_wr32be_at(fib_addr + DOS_FIB_ENTRYTYPE, 2u);
                m68k_mem_wr32be_at(fib_addr + DOS_FIB_FILESIZE, 0);
                m68k_mem_wr32be_at(fib_addr + DOS_FIB_NUMBLOCKS, 0);
            } else {
                const char*               name = strrchr(lock->host_path, HOST_SEP);
                WIN32_FILE_ATTRIBUTE_DATA file_data;
                fib_set_string(fib_addr, name ? (name + 1) : lock->host_path);
                m68k_mem_wr32be_at(fib_addr + DOS_FIB_DISKKEY, 1);
                m68k_mem_wr32be_at(fib_addr + DOS_FIB_DIRENTRYTYPE, (uint32_t)(-3));
                m68k_mem_wr32be_at(fib_addr + DOS_FIB_ENTRYTYPE, (uint32_t)(-3));
                if (GetFileAttributesExA(lock->host_path, GetFileExInfoStandard,
                                         &file_data)) {
                    m68k_mem_wr32be_at(fib_addr + DOS_FIB_FILESIZE,
                                       file_data.nFileSizeLow);
                    m68k_mem_wr32be_at(fib_addr + DOS_FIB_NUMBLOCKS,
                                       (file_data.nFileSizeLow + 511u) / 512u);
                    fib_set_date(fib_addr, &file_data.ftLastWriteTime);
                }
            }

            g_dos_ioerr = 0;
            bridge_note_activity();
            trap_emulate_vector_return(pc, 1);
            return 1;
        }

        case -108: /* ExNext */
        {
            dos_lock_t* lock = dos_lock_from_bptr(regs->d1 ? regs->d1 : regs->d0);
            uint32_t    fib_addr =
                regs->d2 ? regs->d2
                            : (regs->d0 ? regs->d0 : (regs->a0 ? regs->a0 : regs->a1));
            if (!lock || !lock->is_dir || !ptr_in_ram_range(fib_addr, DOS_FIB_SIZE)) {
                g_dos_ioerr = 232;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            if (lock->find_handle == INVALID_HANDLE_VALUE) {
                char pattern[MAX_PATH];
                snprintf(pattern, sizeof(pattern) - 1, "%s" HOST_SEP_STR "*", lock->host_path);
                pattern[sizeof(pattern) - 1] = 0;
                lock->find_handle = FindFirstFileA(pattern, &lock->find_data);
                if (lock->find_handle == INVALID_HANDLE_VALUE ||
                    !next_visible_file(&lock->find_handle, &lock->find_data)) {
                    if (lock->find_handle != INVALID_HANDLE_VALUE) {
                        FindClose(lock->find_handle);
                        lock->find_handle = INVALID_HANDLE_VALUE;
                    }
                    g_dos_ioerr = 232;
                    trap_emulate_vector_return(pc, 0);
                    return 1;
                }
                lock->find_active = 1;
            } else {
                if (!FindNextFileA(lock->find_handle, &lock->find_data) ||
                    !next_visible_file(&lock->find_handle, &lock->find_data)) {
                    g_dos_ioerr = 232;
                    trap_emulate_vector_return(pc, 0);
                    return 1;
                }
            }

            memset(&g_ram[fib_addr], 0, DOS_FIB_SIZE);
            fib_set_string(fib_addr, lock->find_data.cFileName);
            m68k_mem_wr32be_at(fib_addr + DOS_FIB_DISKKEY, 1);
            m68k_mem_wr32be_at(
                fib_addr + DOS_FIB_DIRENTRYTYPE,
                (lock->find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                    ? 2u
                    : (uint32_t)(-3));
            m68k_mem_wr32be_at(
                fib_addr + DOS_FIB_ENTRYTYPE,
                (lock->find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                    ? 2u
                    : (uint32_t)(-3));
            m68k_mem_wr32be_at(fib_addr + DOS_FIB_FILESIZE,
                               lock->find_data.nFileSizeLow);
            m68k_mem_wr32be_at(fib_addr + DOS_FIB_NUMBLOCKS,
                               (lock->find_data.nFileSizeLow + 511u) / 512u);
            fib_set_date(fib_addr, &lock->find_data.ftLastWriteTime);
            g_dos_ioerr = 0;
            bridge_note_activity();
            trap_emulate_vector_return(pc, 1);
            return 1;
        }

        case -822: {
            char         pattern[256];
            uint32_t     pattern_ptr = regs->d1 ? regs->d1 : regs->a0;
            uint32_t     anchor_addr = regs->d2 ? regs->d2 : regs->a1;
            dos_match_t* match;

            if (!ptr_in_ram_range(anchor_addr, DOS_ANCHOR_OFF_INFO + DOS_FIB_SIZE)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 114u);
                return 1;
            }

            match = dos_match_from_anchor(anchor_addr);
            if (match)
                dos_match_release(match);
            match = dos_match_allocate(anchor_addr);
            if (!match) {
                g_dos_ioerr = 103;
                trap_emulate_vector_return(pc, 103u);
                return 1;
            }
            read_68k_cstr_safe(pattern_ptr, pattern, sizeof(pattern));
            if (!dos_match_prepare(match, pattern) || !dos_match_next_file(match) ||
                !dos_match_write_result(match)) {
                dos_match_release(match);
                g_dos_ioerr = 232;
                trap_emulate_vector_return(pc, 232u);
                return 1;
            }

            g_dos_ioerr = 0;
            bridge_note_activity();
            trap_emulate_vector_return(pc, 0u);
            return 1;
        }

        case -828: {
            uint32_t     anchor_addr = regs->d1 ? regs->d1 : regs->a0;
            dos_match_t* match = dos_match_from_anchor(anchor_addr);

            if (!match || !dos_match_next_file(match) ||
                !dos_match_write_result(match)) {
                if (match)
                    dos_match_release(match);
                g_dos_ioerr = 232;
                trap_emulate_vector_return(pc, 232u);
                return 1;
            }

            g_dos_ioerr = 0;
            bridge_note_activity();
            trap_emulate_vector_return(pc, 0u);
            return 1;
        }

        case -834: {
            uint32_t     anchor_addr = regs->d1 ? regs->d1 : regs->a0;
            dos_match_t* match = dos_match_from_anchor(anchor_addr);

            if (match)
                dos_match_release(match);
            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, 0u);
            return 1;
        }

        case -132: /* IoErr */
            trap_emulate_vector_return(pc, g_dos_ioerr);
            return 1;

        case -192: /* DateStamp */
        {
            uint32_t datestamp_addr =
                regs->a0 ? regs->a0 : (regs->d1 ? regs->d1 : regs->a1);

            if (!dos_write_current_datestamp(datestamp_addr)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            g_dos_ioerr = 0;
            bridge_note_activity();
            trap_emulate_vector_return(pc, 0);
            return 1;
        }

        case -216: /* IsInteractive */
        {
            uint32_t fh = regs->d1;
            int      interactive = dos_is_default_input_handle(fh) ||
                              dos_is_default_output_handle(fh);

            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, interactive ? 1u : 0u);
            return 1;
        }

        case -744: /* DateToStr */
        {
            static const char* const day_names[] = {"Sunday", "Monday", "Tuesday",
                                                    "Wednesday", "Thursday", "Friday",
                                                    "Saturday"};
            static const char* const month_names[] = {
              "Jan", "Feb", "Mar", "Apr", "May", "Jun",
              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
            uint32_t   datetime_addr = regs->d1 ? regs->d1 : regs->a0;
            uint32_t   day_ptr;
            uint32_t   date_ptr;
            uint32_t   time_ptr;
            uint8_t    date_format;
            SYSTEMTIME system_time;
            char       date_text[DOS_DATE_STRING_CAPACITY];
            char       time_text[DOS_DATE_STRING_CAPACITY];

            if (!ptr_in_ram_range(datetime_addr, 26u)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            if (!dos_datestamp_to_systemtime(datetime_addr, &system_time)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            day_ptr = m68k_mem_rd32be_at(datetime_addr + DOS_DATETIME_OFF_STRDAY);
            date_ptr = m68k_mem_rd32be_at(datetime_addr + DOS_DATETIME_OFF_STRDATE);
            time_ptr = m68k_mem_rd32be_at(datetime_addr + DOS_DATETIME_OFF_STRTIME);
            date_format = g_ram[datetime_addr + 12u];
            if (date_format == 1u) {
                snprintf(date_text, sizeof(date_text), "%02u-%02u-%02u",
                         system_time.wYear % 100u, system_time.wMonth, system_time.wDay);
            } else if (date_format == 2u) {
                snprintf(date_text, sizeof(date_text), "%02u-%02u-%02u",
                         system_time.wMonth, system_time.wDay,
                         system_time.wYear % 100u);
            } else if (date_format == 3u) {
                snprintf(date_text, sizeof(date_text), "%02u-%02u-%02u",
                         system_time.wDay, system_time.wMonth,
                         system_time.wYear % 100u);
            } else {
                snprintf(date_text, sizeof(date_text), "%02u-%s-%02u", system_time.wDay,
                         month_names[system_time.wMonth - 1u],
                         system_time.wYear % 100u);
            }
            snprintf(time_text, sizeof(time_text), "%02u:%02u:%02u", system_time.wHour,
                     system_time.wMinute, system_time.wSecond);
            if ((day_ptr && !write_68k_cstr_limited(
                                day_ptr, DOS_DATE_STRING_CAPACITY,
                                day_names[system_time.wDayOfWeek])) ||
                (date_ptr && !write_68k_cstr_limited(
                                 date_ptr, DOS_DATE_STRING_CAPACITY, date_text)) ||
                (time_ptr && !write_68k_cstr_limited(
                                 time_ptr, DOS_DATE_STRING_CAPACITY, time_text))) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, 1);
            return 1;
        }

        case -228: /* AllocDosObject */
        {
            uint32_t obj_type = regs->d1 ? regs->d1 : regs->d0;
            uint32_t alloc_size = 256;
            if (obj_type == 2) {
                alloc_size = DOS_FIB_SIZE;
            }
            trap_emulate_vector_return(pc, (uint32_t)svc_allocmem(alloc_size, 0x10001));
            return 1;
        }

        case -234: /* FreeDosObject */
        {
            uint32_t obj_ptr = regs->d2 ? regs->d2 : (regs->a1 ? regs->a1 : regs->a0);
            trap_emulate_vector_return(pc, (uint32_t)svc_freemem(obj_ptr));
            return 1;
        }

        case -150: /* LoadSeg */
        {
            char     amiga_path[256];
            char     host_path[MAX_PATH];
            uint32_t path_ptr = regs->d1 ? regs->d1 : (regs->a0 ? regs->a0 : regs->a1);
            uint32_t base;
            uint32_t seglist_bptr;

            read_68k_cstr_safe(path_ptr, amiga_path, sizeof(amiga_path));
            resolve_dos_path(amiga_path, host_path, sizeof(host_path));

            base = load_hunk_library_into_68k(host_path);
            seglist_bptr = g_xvs_seglist_bptr;
            if (base == 0 || seglist_bptr == 0) {
                g_dos_ioerr = 205;
                print_trace("[EXECVEC:dos] LoadSeg('%s' -> '%s') -> 0\n", amiga_path,
                            host_path);
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            g_dos_ioerr = 0;
            print_trace(
                "[EXECVEC:dos] LoadSeg('%s' -> '%s') -> seglist=0x%08X base=0x%08X\n",
                amiga_path, host_path, seglist_bptr, base);
            trap_emulate_vector_return(pc, seglist_bptr);
            return 1;
        }

        case -156: /* UnLoadSeg */
        {
            uint32_t seglist = regs->d1 ? regs->d1 : regs->d0;
            (void)seglist;
            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, 1);
            return 1;
        }

        case -126: /* CurrentDir */
        {
            uint32_t old_lock = g_dos_current_dir;
            g_dos_current_dir = regs->d1;
            trap_emulate_vector_return(pc, old_lock);
            return 1;
        }

        case -378: /* OpenFromLock */
        {
            uint32_t    lock_bptr = regs->d1 ? regs->d1 : regs->d0;
            dos_lock_t* lock = dos_lock_from_bptr(lock_bptr);
            FILE*       file;
            uint32_t    handle;

            if (!lock || lock->is_dir) {
                g_dos_ioerr = 212;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            file = fopen(lock->host_path, "rb");
            if (!file) {
                g_dos_ioerr = 205;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            handle = dos_file_alloc_handle(file, g_exe_command_name[0] != 0);
            if (!handle) {
                fclose(file);
                g_dos_ioerr = 103;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            memset(lock, 0, sizeof(*lock));
            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, handle);
            return 1;
        }

        case -876: /* PathPart */
        {
            uint32_t path_ptr =
                regs->d1 ? regs->d1
                         : (regs->a0 ? regs->a0 : (regs->d0 ? regs->d0 : regs->a1));
            uint32_t path_part = path_ptr;
            uint32_t p;

            if (path_ptr == 0 || path_ptr >= RAM_SIZE) {
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            for (p = path_ptr; p < RAM_SIZE; p++) {
                uint8_t c = g_ram[p];
                if (c == 0)
                    break;
                if (c == '/' || c == '\\' || c == ':')
                    path_part = p;
            }

            trap_emulate_vector_return(pc, path_part);
            return 1;
        }

        case -870: /* FilePart */
        {
            uint32_t path_ptr =
                regs->d1 ? regs->d1
                         : (regs->d0 ? regs->d0 : (regs->a0 ? regs->a0 : regs->a1));
            uint32_t p;
            uint32_t last = path_ptr;
            if (path_ptr == 0 || path_ptr >= RAM_SIZE) {
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            for (p = path_ptr; p < RAM_SIZE; p++) {
                uint8_t c = g_ram[p];
                if (c == 0)
                    break;
                if (c == '/' || c == '\\' || c == ':') {
                    last = p + 1u;
                }
            }
            trap_emulate_vector_return(pc, last);
            return 1;
        }

        case -462: /* SetIoErr */
        {
            uint32_t prev = g_dos_ioerr;
            g_dos_ioerr = regs->d1 ? regs->d1 : regs->d0;
            trap_emulate_vector_return(pc, prev);
            return 1;
        }

        case -882: /* AddPart */
        {
            uint32_t dir_ptr = regs->d1 ? regs->d1 : regs->a0;
            uint32_t part_ptr = regs->d2 ? regs->d2 : regs->a1;
            uint32_t size = regs->d3 ? regs->d3 : regs->d0;
            char     dir[256];
            char     part[256];
            char     joined[512];
            size_t   dir_len;

            read_68k_cstr_safe(dir_ptr, dir, sizeof(dir));
            read_68k_cstr_safe(part_ptr, part, sizeof(part));

            if (dir_ptr == 0 || size == 0) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            if (part[0] == 0) {
                trap_emulate_vector_return(pc, 1);
                return 1;
            }

            if (strchr(part, ':') != NULL) {
                snprintf(joined, sizeof(joined) - 1, "%s", part);
            } else if (dir[0] == 0) {
                snprintf(joined, sizeof(joined) - 1, "%s", part);
            } else {
                dir_len = strlen(dir);
                if (dir_len > 0 && (dir[dir_len - 1] == ':' || dir[dir_len - 1] == '/' ||
                                    dir[dir_len - 1] == '\\')) {
                    snprintf(joined, sizeof(joined) - 1, "%s%s", dir, part);
                } else {
                    snprintf(joined, sizeof(joined) - 1, "%s/%s", dir, part);
                }
            }
            joined[sizeof(joined) - 1] = 0;

            if (!write_68k_cstr_limited(dir_ptr, size, joined)) {
                g_dos_ioerr = 122;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, 1);
            return 1;
        }

        case -906: /* GetVar */
        {
            uint32_t    name_ptr = regs->d1 ? regs->d1 : regs->a0;
            uint32_t    buf_ptr = regs->d2 ? regs->d2 : regs->a1;
            uint32_t    size = regs->d3 ? regs->d3 : regs->d0;
            char        var_name[128];
            const char* value = NULL;
            size_t      len;

            read_dos_path_arg(name_ptr, var_name, sizeof(var_name));

            if (_stricmp(var_name, "XADPATH") == 0 ||
                _stricmp(var_name, "XADCLIENTPATH") == 0 ||
                _stricmp(var_name, "XADCLIENTS") == 0) {
                value = "LIBS:xad";
            }

            if (!value || buf_ptr == 0 || size == 0) {
                g_dos_ioerr = 205;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }

            len = strlen(value);
            if (!write_68k_cstr_limited(buf_ptr, size, value)) {
                g_dos_ioerr = 122;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }

            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, (uint32_t)len);
            return 1;
        }

        case -534: /* GetArgStr */
        {
            uint32_t arg_ptr = dos_get_cli_args_ptr();
            if (arg_ptr == 0) {
                g_dos_ioerr = 103;
            } else {
                g_dos_ioerr = 0;
            }
            trap_emulate_vector_return(pc, arg_ptr);
            return 1;
        }

        case -810: /* ReadItem */
        {
            uint32_t buf_ptr = regs->d1;
            uint32_t max_chars = regs->d2;
            uint32_t csrc_ptr = regs->d3;
            char     token[512];
            uint32_t n;
            (void)csrc_ptr;

            if (buf_ptr == 0 || max_chars == 0 || !ptr_in_ram_range(buf_ptr, 1u)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            n = dos_cli_read_token(&g_dos_cli_read_pos, token, sizeof(token));
            if (n == 0) {
                g_ram[buf_ptr] = 0;
                g_dos_ioerr = 0;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            if (!write_68k_cstr_limited(buf_ptr, max_chars, token)) {
                g_dos_ioerr = 122;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, 1);
            return 1;
        }

        case -792: /* CheckSignal */
            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, 0);
            return 1;

        case -798: /* ReadArgs */
        {
            uint32_t template_ptr = regs->d1;
            uint32_t array_ptr = regs->d2;
            uint32_t rdargs_ptr = regs->d3;
            char     template_buf[512];
            char     field_names[64][64];
            char     field_aliases[64][64];
            uint8_t  field_flags[64];
            uint8_t  field_assigned[64];
            uint32_t multi_ptrs[64];
            uint32_t multi_count = 0;
            int      multi_field = -1;
            uint32_t pos = 0;
            uint32_t arg_index = 0;
            uint32_t field_count = 0;
            uint32_t i;

            /* array_ptr comes from the guest (D2) and is used as the base for up to 64
               longword writes below. Validate the whole span, not just non-NULL:
               m68k_mem_wr32be_at() indexes g_ram without any bounds check of its own. */
            if (template_ptr == 0 || array_ptr == 0 ||
                !ptr_in_ram_range(array_ptr, 64u * 4u)) {
                g_dos_ioerr = 114;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            read_68k_cstr_safe(template_ptr, template_buf, sizeof(template_buf));
            for (i = 0; template_buf[i]; i++) {
                if (template_buf[i] == ',')
                    field_count++;
            }
            if (template_buf[0])
                field_count++;

            if (field_count == 0) {
                field_count = 1;
            }

            memset(field_names, 0, sizeof(field_names));
            memset(field_aliases, 0, sizeof(field_aliases));
            memset(field_flags, 0, sizeof(field_flags));
            memset(field_assigned, 0, sizeof(field_assigned));
            {
                const char* spec = template_buf;
                uint32_t    parsed_count = 0;
                while (*spec && parsed_count < field_count && parsed_count < 64u) {
                    const char* end = strchr(spec, ',');
                    const char* eq = strchr(spec, '=');
                    const char* slash = strchr(spec, '/');
                    const char* modifier;
                    size_t      spec_len = end ? (size_t)(end - spec) : strlen(spec);
                    size_t      name_len = spec_len;
                    size_t      alias_len = 0;

                    if (eq && (size_t)(eq - spec) < name_len)
                        name_len = (size_t)(eq - spec);
                    if (slash && (size_t)(slash - spec) < name_len)
                        name_len = (size_t)(slash - spec);
                    if (name_len >= sizeof(field_names[0]))
                        name_len = sizeof(field_names[0]) - 1u;
                    memcpy(field_names[parsed_count], spec, name_len);
                    field_names[parsed_count][name_len] = 0;

                    if (eq && (size_t)(eq - spec) < spec_len) {
                        const char* alias_end = slash && slash > eq ? slash : spec + spec_len;
                        alias_len = (size_t)(alias_end - (eq + 1));
                        if (alias_len >= sizeof(field_aliases[0]))
                            alias_len = sizeof(field_aliases[0]) - 1u;
                        memcpy(field_aliases[parsed_count], eq + 1, alias_len);
                        field_aliases[parsed_count][alias_len] = 0;
                    }
                    modifier = slash;
                    while (modifier && (size_t)(modifier - spec) + 1u < spec_len) {
                        switch (toupper((unsigned char)modifier[1])) {
                            case 'A':
                                field_flags[parsed_count] |= DOS_READARGS_REQUIRED;
                                break;
                            case 'K':
                                field_flags[parsed_count] |= DOS_READARGS_KEYWORD;
                                break;
                            case 'S':
                                field_flags[parsed_count] |= DOS_READARGS_SWITCH;
                                break;
                            case 'N':
                                field_flags[parsed_count] |= DOS_READARGS_NUMERIC;
                                break;
                            case 'M':
                                field_flags[parsed_count] |= DOS_READARGS_MULTI;
                                break;
                            default:
                                break;
                        }
                        modifier = strchr(modifier + 1, '/');
                    }

                    parsed_count++;
                    spec = end ? end + 1 : spec + spec_len;
                }
            }

            for (i = 0; i < field_count && i < 64u; i++) {
                if (field_flags[i] & DOS_READARGS_MULTI) {
                    multi_field = (int)i;
                    break;
                }
            }

            dos_cli_skip_spaces(&pos);
            {
                char     help_token[512];
                uint32_t help_pos = pos;
                uint32_t help_len =
                    dos_cli_read_token(&help_pos, help_token, sizeof(help_token));
                if (help_len == 1u && help_token[0] == '?') {
                    int write_ok = dos_write_stdout_bytes(
                        (const uint8_t*)template_buf, strlen(template_buf));
                    if (write_ok)
                        write_ok = dos_write_stdout_bytes((const uint8_t*)"\n", 1u);
                    if (!write_ok) {
                        trap_emulate_vector_return(pc, 0);
                        return 1;
                    }
                    trap_emulate_vector_return(pc, 0);
                    return 1;
                }
            }

            for (;;) {
                char        token[512];
                char        value_buf[512];
                char*       equals;
                const char* value;
                uint32_t    token_len = dos_cli_read_token(&pos, token, sizeof(token));
                uint32_t    key_len;
                int         matched = -1;
                int         positional = -1;
                uint32_t    token_ptr = 0;

                if (token_len == 0)
                    break;

                equals = strchr(token, '=');
                if (equals) {
                    *equals = 0;
                    key_len = (uint32_t)(equals - token);
                    value = equals + 1;
                } else {
                    key_len = token_len;
                    value = NULL;
                }

                for (i = 0; i < field_count && i < 64u; i++) {
                    size_t name_len = strlen(field_names[i]);
                    size_t alias_len = strlen(field_aliases[i]);
                    if ((name_len == key_len &&
                         _strnicmp(token, field_names[i], key_len) == 0) ||
                        (alias_len == key_len && alias_len > 0u &&
                         _strnicmp(token, field_aliases[i], key_len) == 0)) {
                        matched = (int)i;
                        break;
                    }
                }

                if (matched < 0 && multi_field >= 0 &&
                    multi_count < sizeof(multi_ptrs) / sizeof(multi_ptrs[0])) {
                    token_ptr = (uint32_t)svc_allocmem(token_len + 1u, 0x10001u);
                    if (token_ptr != 0 && ptr_in_ram_range(token_ptr, token_len + 1u)) {
                        memcpy(&g_ram[token_ptr], token, token_len + 1u);
                        multi_ptrs[multi_count++] = token_ptr;
                        field_assigned[multi_field] = 1;
                    }
                    continue;
                }

                if (matched < 0) {
                    for (i = 0; i < field_count && i < 64u; i++) {
                        if (field_assigned[i] ||
                            (field_flags[i] & (DOS_READARGS_KEYWORD |
                                               DOS_READARGS_SWITCH | DOS_READARGS_MULTI))) {
                            continue;
                        }
                        positional = (int)i;
                        break;
                    }
                    if (positional >= 0) {
                        matched = positional;
                        value = token;
                    }
                }

                if (matched < 0) {
                    continue;
                }

                if (field_flags[matched] & DOS_READARGS_SWITCH) {
                    m68k_mem_wr32be_at(array_ptr + ((uint32_t)matched * 4u), 0xFFFFFFFFu);
                    field_assigned[matched] = 1;
                } else if (field_flags[matched] &
                           (DOS_READARGS_KEYWORD | DOS_READARGS_NUMERIC)) {
                    if (!value) {
                        uint32_t value_len =
                            dos_cli_read_token(&pos, value_buf, sizeof(value_buf));
                        if (value_len == 0)
                            continue;
                        value = value_buf;
                    }
                    if (field_flags[matched] & DOS_READARGS_NUMERIC) {
                        uint32_t number = (uint32_t)strtoul(value, NULL, 10);
                        token_ptr = (uint32_t)svc_allocmem(4u, 0x10001u);
                        if (token_ptr != 0 && ptr_in_ram_range(token_ptr, 4u)) {
                            m68k_mem_wr32be_at(token_ptr, number);
                        } else {
                            token_ptr = 0;
                        }
                    } else {
                        uint32_t value_len = (uint32_t)strlen(value);
                        token_ptr = (uint32_t)svc_allocmem(value_len + 1u, 0x10001u);
                        if (token_ptr != 0 && ptr_in_ram_range(token_ptr, value_len + 1u)) {
                            memcpy(&g_ram[token_ptr], value, value_len + 1u);
                        } else {
                            token_ptr = 0;
                        }
                    }
                    m68k_mem_wr32be_at(array_ptr + ((uint32_t)matched * 4u), token_ptr);
                    if (token_ptr != 0)
                        field_assigned[matched] = 1;
                } else if (field_flags[matched] & DOS_READARGS_MULTI) {
                    if (value && multi_count < sizeof(multi_ptrs) / sizeof(multi_ptrs[0])) {
                        uint32_t value_len = (uint32_t)strlen(value);
                        token_ptr = (uint32_t)svc_allocmem(value_len + 1u, 0x10001u);
                        if (token_ptr != 0 && ptr_in_ram_range(token_ptr, value_len + 1u)) {
                            memcpy(&g_ram[token_ptr], value, value_len + 1u);
                            multi_ptrs[multi_count++] = token_ptr;
                            field_assigned[matched] = 1;
                        }
                    }
                } else if (value) {
                    uint32_t value_len = (uint32_t)strlen(value);
                    token_ptr = (uint32_t)svc_allocmem(value_len + 1u, 0x10001u);
                    if (token_ptr != 0 && ptr_in_ram_range(token_ptr, value_len + 1u)) {
                        memcpy(&g_ram[token_ptr], value, value_len + 1u);
                    } else {
                        token_ptr = 0;
                    }
                    m68k_mem_wr32be_at(array_ptr + ((uint32_t)matched * 4u), token_ptr);
                    if (token_ptr != 0)
                        field_assigned[matched] = 1;
                }
            }

            if (multi_field >= 0 && multi_count > 0u) {
                uint32_t list_ptr = (uint32_t)svc_allocmem((multi_count + 1u) * 4u,
                                                           0x10001u);
                if (list_ptr != 0 && ptr_in_ram_range(list_ptr, (multi_count + 1u) * 4u)) {
                    for (i = 0; i < multi_count; i++) {
                        m68k_mem_wr32be_at(list_ptr + (i * 4u), multi_ptrs[i]);
                    }
                    m68k_mem_wr32be_at(list_ptr + (multi_count * 4u), 0u);
                    m68k_mem_wr32be_at(array_ptr + ((uint32_t)multi_field * 4u), list_ptr);
                }
            }

            for (i = 0; i < field_count && i < 64u; i++) {
                if ((field_flags[i] & DOS_READARGS_REQUIRED) &&
                    !field_assigned[i] && !(i == (uint32_t)multi_field && multi_count > 0u)) {
                    g_dos_ioerr = 114;
                    trap_emulate_vector_return(pc, 0);
                    return 1;
                }
            }

            if (rdargs_ptr == 0) {
                rdargs_ptr = (uint32_t)svc_allocmem(24u, 0x10001u);
                if (rdargs_ptr != 0 && ptr_in_ram_range(rdargs_ptr, 24u)) {
                    memset(&g_ram[rdargs_ptr], 0, 24u);
                }
            }

            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, rdargs_ptr);
            return 1;
        }

        case -840: /* ParsePattern */
        case -966: /* ParsePatternNoCase */
        {
            char     pattern[256];
            uint8_t  compiled[512];
            uint32_t source_ptr = regs->d1 ? regs->d1 : regs->a1;
            uint32_t dest_ptr = regs->d2 ? regs->d2 : regs->a0;
            uint32_t dest_length = regs->d3 ? regs->d3 : regs->d0;
            size_t   compiled_length = 0;
            int      parse_result;

            read_68k_cstr_safe(source_ptr, pattern, sizeof(pattern));
            parse_result = dos_compile_pattern(pattern, compiled, sizeof(compiled),
                                               lvo == -966, &compiled_length);
            if (parse_result < 0 || dest_ptr == 0 || dest_length < compiled_length ||
                !ptr_in_ram_range(dest_ptr, (uint32_t)compiled_length)) {
                g_dos_ioerr = 103;
                trap_emulate_vector_return(pc, (uint32_t)-1);
                return 1;
            }

            g_dos_ioerr = 0;
            memcpy(&g_ram[dest_ptr], compiled, compiled_length);
            trap_emulate_vector_return(pc, (uint32_t)parse_result);
            return 1;
        }

        case -846: /* MatchPattern */
        {
            uint8_t  pattern[512];
            char     text[256];
            uint32_t pattern_ptr = regs->d1 ? regs->d1 : regs->a0;
            uint32_t text_ptr = regs->d2 ? regs->d2 : regs->a1;

            if (dos_read_compiled_pattern(pattern_ptr, pattern, sizeof(pattern)) == 0) {
                g_dos_ioerr = 103;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            read_68k_cstr_safe(text_ptr, text, sizeof(text));
            g_dos_ioerr = 0;
            trap_emulate_vector_return(
                pc, dos_match_compiled_pattern(pattern, text, 0) ? (uint32_t)-1 : 0u);
            return 1;
        }

        case -972: /* MatchPatternNoCase */
        {
            uint8_t  pattern[512];
            char     text[256];
            uint32_t pattern_ptr = regs->d1 ? regs->d1 : regs->a0;
            uint32_t text_ptr = regs->d2 ? regs->d2 : regs->a1;
            int      matched;

            if (dos_read_compiled_pattern(pattern_ptr, pattern, sizeof(pattern)) == 0) {
                g_dos_ioerr = 103;
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            read_68k_cstr_safe(text_ptr, text, sizeof(text));
            g_dos_ioerr = 0;
            matched = dos_match_compiled_pattern(pattern, text, 1);
            trap_emulate_vector_return(pc, matched ? (uint32_t)-1 : 0u);
            return 1;
        }

        case -426: /* SetMode */
            g_dos_ioerr = 0;
            trap_emulate_vector_return(pc, 0);
            return 1;

        default:
            return 0;
    }
}
