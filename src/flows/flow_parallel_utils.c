#include "flow_parallel_utils.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct
{
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    uint32_t reserved;
} flow_manifest_header_t;

typedef struct
{
    uint32_t offset;
    uint32_t length;
} flow_manifest_entry_t;

#define FLOW_MANIFEST_MAGIC 0x4D535658u
#define FLOW_MANIFEST_VERSION 1u

int flow_parse_jobs_value(const char* text, unsigned* out_jobs) {
    char*         endp = NULL;
    unsigned long parsed;

    if (out_jobs)
        *out_jobs = 0u;
    if (!text || !text[0] || !out_jobs)
        return 0;

    parsed = strtoul(text, &endp, 10);
    if (!endp || *endp != 0 || parsed == 0ul)
        return 0;

    *out_jobs = (unsigned)parsed;
    return 1;
}

unsigned flow_get_logical_processor_count(void) {
    SYSTEM_INFO sysinfo;
    unsigned    cpu_count;

    memset(&sysinfo, 0, sizeof(sysinfo));
    GetSystemInfo(&sysinfo);
    cpu_count = (unsigned)sysinfo.dwNumberOfProcessors;
    if (cpu_count == 0u)
        cpu_count = 1u;
    return cpu_count;
}

unsigned flow_choose_auto_jobs(size_t item_count) {
    unsigned chosen;

    if (item_count == 0u)
        return 1u;

    chosen = flow_get_logical_processor_count();
    if (chosen > MAXIMUM_WAIT_OBJECTS)
        chosen = MAXIMUM_WAIT_OBJECTS;
    if ((size_t)chosen > item_count)
        chosen = (unsigned)item_count;
    if (chosen == 0u)
        chosen = 1u;
    return chosen;
}

void flow_path_list_free(flow_path_list_t* list) {
    size_t i;

    if (!list)
        return;

    for (i = 0; i < list->count; i++) {
        free(list->items[i]);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0u;
    list->capacity = 0u;
}

int flow_collect_input_path_cb(const char* full_path, void* user_ctx) {
    flow_path_list_t* list = (flow_path_list_t*)user_ctx;
    char**            new_items;
    size_t            next_capacity;
    size_t            path_len;
    char*             copy;

    if (!list || !full_path || !full_path[0])
        return 1;

    if (list->count == list->capacity) {
        next_capacity = (list->capacity == 0u) ? 64u : (list->capacity * 2u);
        new_items =
            (char**)realloc(list->items, next_capacity * sizeof(*new_items));
        if (!new_items)
            return 1;
        list->items = new_items;
        list->capacity = next_capacity;
    }

    path_len = strlen(full_path);
    copy = (char*)malloc(path_len + 1u);
    if (!copy)
        return 1;

    memcpy(copy, full_path, path_len + 1u);
    list->items[list->count++] = copy;
    return 0;
}

int flow_get_current_executable_path(char* out, size_t out_size) {
    DWORD copied;

    if (!out || out_size == 0u)
        return 0;
    out[0] = 0;

    copied = GetModuleFileNameA(NULL, out, (DWORD)out_size);
    if (copied == 0u || copied >= (DWORD)out_size) {
        out[0] = 0;
        return 0;
    }

    out[out_size - 1u] = 0;
    return 1;
}

int flow_get_temp_root(char* out, size_t out_size) {
    DWORD dir_len;

    if (!out || out_size == 0u)
        return 0;
    out[0] = 0;

    if (GetDriveTypeA("R:\\") != DRIVE_NO_ROOT_DIR) {
        snprintf(out, out_size - 1u, "%s", "R:\\");
        out[out_size - 1u] = 0;
        return 1;
    }

    dir_len = GetTempPathA((DWORD)out_size, out);
    if (dir_len == 0u || dir_len >= (DWORD)out_size) {
        out[0] = 0;
        return 0;
    }
    out[out_size - 1u] = 0;
    return 1;
}

static int flow_append_command_char(char** cursor, size_t* remaining,
                                    char value) {
    if (!cursor || !remaining || !*cursor || *remaining <= 1u)
        return 0;
    **cursor = value;
    (*cursor)++;
    **cursor = 0;
    (*remaining)--;
    return 1;
}

static int flow_append_command_arg(char** cursor, size_t* remaining,
                                   const char* arg, int add_separator) {
    const char* src;
    int         need_quotes;
    unsigned    backslashes;

    if (!cursor || !remaining || !*cursor || !arg)
        return 0;

    if (add_separator) {
        if (!flow_append_command_char(cursor, remaining, ' '))
            return 0;
    }

    need_quotes = (arg[0] == 0 || strchr(arg, ' ') != NULL ||
                   strchr(arg, '\t') != NULL || strchr(arg, '"') != NULL)
                      ? 1
                      : 0;
    if (!need_quotes) {
        for (src = arg; *src; src++) {
            if (!flow_append_command_char(cursor, remaining, *src))
                return 0;
        }
        return 1;
    }

    if (!flow_append_command_char(cursor, remaining, '"'))
        return 0;

    src = arg;
    backslashes = 0u;
    while (*src) {
        if (*src == '\\') {
            backslashes++;
            src++;
            continue;
        }

        if (*src == '"') {
            while (backslashes-- > 0u) {
                if (!flow_append_command_char(cursor, remaining, '\\') ||
                    !flow_append_command_char(cursor, remaining, '\\'))
                    return 0;
            }
            backslashes = 0u;
            if (!flow_append_command_char(cursor, remaining, '\\') ||
                !flow_append_command_char(cursor, remaining, '"'))
                return 0;
            src++;
            continue;
        }

        while (backslashes-- > 0u) {
            if (!flow_append_command_char(cursor, remaining, '\\'))
                return 0;
        }
        backslashes = 0u;
        if (!flow_append_command_char(cursor, remaining, *src))
            return 0;
        src++;
    }

    while (backslashes-- > 0u) {
        if (!flow_append_command_char(cursor, remaining, '\\') ||
            !flow_append_command_char(cursor, remaining, '\\'))
            return 0;
    }

    return flow_append_command_char(cursor, remaining, '"');
}

int flow_build_worker_command_line(
    char* out, size_t out_size, const char* exe_path, int argc, char** argv,
    int input_arg_index, const char* skip_option_name,
    const char* manifest_option_name, const char* start_option_name,
    const char* count_option_name, const char* manifest_path,
    uint32_t worker_start, uint32_t worker_count, int force_color) {
    char*  cursor = out;
    size_t remaining = out_size;
    char   start_text[32];
    char   count_text[32];
    int    has_color_option = 0;
    int    i;
    int    appended_any = 0;

    if (!out || out_size == 0u || !exe_path || !exe_path[0] || !argv ||
        argc <= 0 || !manifest_option_name || !manifest_option_name[0] ||
        !start_option_name || !start_option_name[0] || !count_option_name ||
        !count_option_name[0] || !manifest_path || !manifest_path[0] ||
        worker_count == 0u)
        return 0;
    out[0] = 0;

    snprintf(start_text, sizeof(start_text), "%lu", (unsigned long)worker_start);
    start_text[sizeof(start_text) - 1u] = 0;
    snprintf(count_text, sizeof(count_text), "%lu", (unsigned long)worker_count);
    count_text[sizeof(count_text) - 1u] = 0;

    if (!flow_append_command_arg(&cursor, &remaining, exe_path, 0))
        return 0;
    appended_any = 1;

    for (i = 0; i < argc; i++) {
        if (i == input_arg_index)
            continue;
        if (skip_option_name && skip_option_name[0] &&
            strcmp(argv[i], skip_option_name) == 0) {
            if ((i + 1) < argc)
                i++;
            continue;
        }
        if (strcmp(argv[i], "--color") == 0 || strcmp(argv[i], "--no-color") == 0)
            has_color_option = 1;
        if (!flow_append_command_arg(&cursor, &remaining, argv[i], appended_any))
            return 0;
        appended_any = 1;
    }

    if (force_color && !has_color_option) {
        if (!flow_append_command_arg(&cursor, &remaining, "--color", 1))
            return 0;
    }

    if (!flow_append_command_arg(&cursor, &remaining, manifest_option_name,
                                 appended_any))
        return 0;
    if (!flow_append_command_arg(&cursor, &remaining, manifest_path, 1))
        return 0;
    if (!flow_append_command_arg(&cursor, &remaining, start_option_name, 1))
        return 0;
    if (!flow_append_command_arg(&cursor, &remaining, start_text, 1))
        return 0;
    if (!flow_append_command_arg(&cursor, &remaining, count_option_name, 1))
        return 0;
    if (!flow_append_command_arg(&cursor, &remaining, count_text, 1))
        return 0;
    return 1;
}

int flow_make_temp_file_path(const char* prefix, char* out, size_t out_size) {
    char temp_dir[MAX_PATH * 2];
    char temp_file[MAX_PATH * 2];

    if (!out || out_size == 0u)
        return 0;
    out[0] = 0;

    if (!flow_get_temp_root(temp_dir, sizeof(temp_dir)))
        return 0;
    if (GetTempFileNameA(temp_dir, prefix ? prefix : "r68", 0u, temp_file) == 0u)
        return 0;

    snprintf(out, out_size - 1u, "%s", temp_file);
    out[out_size - 1u] = 0;
    return 1;
}

int flow_make_temp_output_path(char* out, size_t out_size) {
    return flow_make_temp_file_path("r68", out, out_size);
}

int flow_write_path_manifest(const flow_path_list_t* path_list, char* out_path,
                             size_t out_path_size) {
    flow_manifest_header_t header;
    flow_manifest_entry_t* entries = NULL;
    FILE*                  f = NULL;
    uint32_t               next_offset = 0u;
    size_t                 i;
    int                    ok = 0;

    if (out_path && out_path_size > 0u)
        out_path[0] = 0;
    if (!path_list || path_list->count == 0u || !out_path || out_path_size == 0u)
        return 0;
    if (path_list->count > 0xFFFFFFFFu)
        return 0;

    if (!flow_make_temp_file_path("xvm", out_path, out_path_size))
        return 0;

    entries = (flow_manifest_entry_t*)calloc(path_list->count, sizeof(*entries));
    if (!entries)
        goto cleanup;

    for (i = 0; i < path_list->count; i++) {
        size_t path_len = strlen(path_list->items[i]);
        if (path_len > 0xFFFFFFFFu ||
            next_offset > (0xFFFFFFFFu - (uint32_t)path_len))
            goto cleanup;
        entries[i].offset = next_offset;
        entries[i].length = (uint32_t)path_len;
        next_offset += (uint32_t)path_len;
    }

    memset(&header, 0, sizeof(header));
    header.magic = FLOW_MANIFEST_MAGIC;
    header.version = FLOW_MANIFEST_VERSION;
    header.count = (uint32_t)path_list->count;

    f = fopen(out_path, "wb");
    if (!f)
        goto cleanup;

    if (fwrite(&header, sizeof(header), 1u, f) != 1u)
        goto cleanup;
    if (fwrite(entries, sizeof(entries[0]), path_list->count, f) !=
        path_list->count)
        goto cleanup;
    for (i = 0; i < path_list->count; i++) {
        size_t path_len = (size_t)entries[i].length;
        if (path_len > 0u &&
            fwrite(path_list->items[i], 1u, path_len, f) != path_len)
            goto cleanup;
    }

    ok = 1;

cleanup:
    if (f)
        fclose(f);
    if (!ok && out_path[0]) {
        DeleteFileA(out_path);
        out_path[0] = 0;
    }
    free(entries);
    return ok;
}

int flow_for_each_manifest_path(const char* manifest_path,
                                uint32_t worker_start, uint32_t worker_count,
                                flow_manifest_path_cb_t callback,
                                void* user_ctx, int* out_matched) {
    flow_manifest_header_t header;
    flow_manifest_entry_t* entries = NULL;
    FILE*                  f = NULL;
    uint32_t               blob_base;
    uint32_t               available;
    uint32_t               effective_count;
    uint32_t               i;
    int                    matched = 0;
    int                    ok = 0;

    if (out_matched)
        *out_matched = 0;
    if (!manifest_path || !manifest_path[0] || worker_count == 0u || !callback)
        return 0;

    f = fopen(manifest_path, "rb");
    if (!f)
        return 0;

    if (fread(&header, sizeof(header), 1u, f) != 1u)
        goto cleanup;
    if (header.magic != FLOW_MANIFEST_MAGIC ||
        header.version != FLOW_MANIFEST_VERSION)
        goto cleanup;
    if (worker_start >= header.count) {
        ok = 1;
        goto cleanup;
    }

    available = header.count - worker_start;
    effective_count = (worker_count < available) ? worker_count : available;
    blob_base = (uint32_t)(sizeof(header) +
                           (header.count * sizeof(flow_manifest_entry_t)));

    entries = (flow_manifest_entry_t*)calloc(effective_count, sizeof(*entries));
    if (!entries)
        goto cleanup;

    if (fseek(f,
              (long)(sizeof(header) +
                     (worker_start * sizeof(flow_manifest_entry_t))),
              SEEK_SET) != 0)
        goto cleanup;
    if (fread(entries, sizeof(entries[0]), effective_count, f) != effective_count)
        goto cleanup;

    for (i = 0u; i < effective_count; i++) {
        char* path_buf;

        path_buf = (char*)malloc((size_t)entries[i].length + 1u);
        if (!path_buf)
            goto cleanup;

        if (fseek(f, (long)(blob_base + entries[i].offset), SEEK_SET) != 0) {
            free(path_buf);
            goto cleanup;
        }
        if (entries[i].length > 0u && fread(path_buf, 1u, (size_t)entries[i].length,
                                            f) != (size_t)entries[i].length) {
            free(path_buf);
            goto cleanup;
        }
        path_buf[entries[i].length] = 0;

        callback(path_buf, user_ctx);
        matched++;
        free(path_buf);
    }

    ok = 1;

cleanup:
    if (f)
        fclose(f);
    free(entries);
    if (out_matched)
        *out_matched = matched;
    return ok;
}

int flow_start_worker_process(flow_worker_process_t* worker,
                              const char*            input_path,
                              const char*            command_line) {
    SECURITY_ATTRIBUTES sa;
    STARTUPINFOA        si;
    PROCESS_INFORMATION pi;
    HANDLE              output_handle;
    char                mutable_command[16384];

    if (!worker || !input_path || !input_path[0] || !command_line ||
        !command_line[0])
        return 0;

    memset(worker, 0, sizeof(*worker));
    if (!flow_make_temp_output_path(worker->output_path,
                                    sizeof(worker->output_path)))
        return 0;

    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    output_handle =
        CreateFileA(worker->output_path, GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (output_handle == INVALID_HANDLE_VALUE) {
        worker->output_path[0] = 0;
        return 0;
    }

    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = output_handle;
    si.hStdError = output_handle;

    snprintf(mutable_command, sizeof(mutable_command) - 1u, "%s", command_line);
    mutable_command[sizeof(mutable_command) - 1u] = 0;

    if (!CreateProcessA(NULL, mutable_command, NULL, NULL, TRUE, 0, NULL, NULL,
                        &si, &pi)) {
        CloseHandle(output_handle);
        DeleteFileA(worker->output_path);
        worker->output_path[0] = 0;
        return 0;
    }

    CloseHandle(output_handle);
    CloseHandle(pi.hThread);

    worker->process_handle = pi.hProcess;
    worker->process_id = pi.dwProcessId;
    snprintf(worker->input_path, sizeof(worker->input_path) - 1u, "%s",
             input_path);
    worker->input_path[sizeof(worker->input_path) - 1u] = 0;
    return 1;
}

void flow_replay_worker_output(const char* output_path) {
    FILE*         f;
    unsigned char buffer[4096];
    size_t        read_count;

    if (!output_path || !output_path[0])
        return;

    f = fopen(output_path, "rb");
    if (!f)
        return;

    while ((read_count = fread(buffer, 1u, sizeof(buffer), f)) > 0u) {
        fwrite(buffer, 1u, read_count, stdout);
    }
    fclose(f);
    fflush(stdout);
}

void flow_cleanup_worker_process(flow_worker_process_t* worker) {
    if (!worker)
        return;
    if (worker->process_handle) {
        CloseHandle(worker->process_handle);
        worker->process_handle = NULL;
    }
    if (worker->output_path[0]) {
        DeleteFileA(worker->output_path);
        worker->output_path[0] = 0;
    }
}