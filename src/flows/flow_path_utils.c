#include "flow_path_utils.h"

#include "shim_api.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

#define FLOW_MAX_ASSIGNS 32u

typedef struct
{
    char name[32];
    char path[MAX_PATH * 2];
} flow_assign_t;

static flow_assign_t g_flow_assigns[FLOW_MAX_ASSIGNS];
static size_t        g_flow_assign_count = 0;
static int           g_flow_assigns_loaded = 0;

static int path_has_windows_drive(const char* path) {
    if (!path)
        return 0;
    if (path[0] == 0 || path[1] != ':')
        return 0;
    return (path[2] == '\\' || path[2] == '/') ? 1 : 0;
}

static void flow_get_exe_dir(char* out, size_t out_size) {
    char  module_path[MAX_PATH * 2];
    DWORD n;
    char* cut;

    if (!out || out_size == 0)
        return;
    out[0] = 0;

    n = GetModuleFileNameA(NULL, module_path, (DWORD)sizeof(module_path));
    if (n == 0 || n >= sizeof(module_path))
        return;

    module_path[sizeof(module_path) - 1] = 0;
    cut = strrchr(module_path, '\\');
    if (!cut)
        cut = strrchr(module_path, '/');
    if (!cut)
        return;

    *cut = 0;
    snprintf(out, out_size - 1, "%s", module_path);
    out[out_size - 1] = 0;
}

static char* flow_trim_ascii(char* text) {
    char* end;

    while (*text && isspace((unsigned char)*text))
        text++;
    end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1]))
        *--end = 0;
    return text;
}

static void flow_load_assigns(void) {
    char  exe_dir[MAX_PATH * 2];
    char  ini_path[MAX_PATH * 2];
    char  line[MAX_PATH * 4];
    FILE* file;
    int   in_assigns_section = 0;

    if (g_flow_assigns_loaded)
        return;
    g_flow_assigns_loaded = 1;

    flow_get_exe_dir(exe_dir, sizeof(exe_dir));
    if (!exe_dir[0])
        return;
    snprintf(ini_path, sizeof(ini_path) - 1, "%s" HOST_SEP_STR "assigns.ini", exe_dir);
    ini_path[sizeof(ini_path) - 1] = 0;

    file = fopen(ini_path, "rb");
    if (!file)
        return;

    while (fgets(line, sizeof(line), file)) {
        char*  entry = flow_trim_ascii(line);
        char*  separator;
        char*  name;
        char*  path;
        size_t name_len;

        if (!entry[0] || entry[0] == ';' || entry[0] == '#')
            continue;
        if (entry[0] == '[') {
            char* closing = strchr(entry, ']');
            if (closing)
                *closing = 0;
            in_assigns_section = closing && _stricmp(entry + 1, "assigns") == 0;
            continue;
        }
        if (!in_assigns_section || g_flow_assign_count >= FLOW_MAX_ASSIGNS)
            continue;

        separator = strchr(entry, '=');
        if (!separator)
            continue;
        *separator = 0;
        name = flow_trim_ascii(entry);
        path = flow_trim_ascii(separator + 1);
        name_len = strlen(name);
        if (name_len > 0u && name[name_len - 1u] == ':')
            name[--name_len] = 0;
        if (name_len == 0u || name_len >= sizeof(g_flow_assigns[0].name) ||
            !path[0] || strlen(path) >= sizeof(g_flow_assigns[0].path)) {
            continue;
        }

        snprintf(g_flow_assigns[g_flow_assign_count].name,
                 sizeof(g_flow_assigns[g_flow_assign_count].name), "%s", name);
        snprintf(g_flow_assigns[g_flow_assign_count].path,
                 sizeof(g_flow_assigns[g_flow_assign_count].path), "%s", path);
        g_flow_assign_count++;
    }

    fclose(file);
}

static const char* flow_find_assign_path(const char* name) {
    size_t i;

    flow_load_assigns();
    for (i = 0; i < g_flow_assign_count; i++) {
        if (_stricmp(g_flow_assigns[i].name, name) == 0)
            return g_flow_assigns[i].path;
    }
    return NULL;
}

int flow_has_wildcards(const char* path) {
    if (!path)
        return 0;
    return (strchr(path, '*') != NULL) || (strchr(path, '?') != NULL);
}

const char* flow_path_basename_ptr(const char* path) {
    const char* slash_a;
    const char* slash_b;
    const char* slash;

    if (!path || !path[0])
        return path;

    slash_a = strrchr(path, '\\');
    slash_b = strrchr(path, '/');
    slash = slash_a;
    if (slash_b && (!slash || slash_b > slash))
        slash = slash_b;

    return slash ? (slash + 1) : path;
}

void flow_path_dir_prefix(const char* path, char* out, size_t out_size) {
    const char* slash_a;
    const char* slash_b;
    const char* slash;

    if (!out || out_size == 0) {
        return;
    }

    if (!path) {
        out[0] = 0;
        return;
    }

    slash_a = strrchr(path, '\\');
    slash_b = strrchr(path, '/');
    slash = slash_a;
    if (slash_b && (!slash || slash_b > slash))
        slash = slash_b;

    if (!slash) {
        out[0] = 0;
        return;
    }

    {
        size_t n = (size_t)(slash - path + 1);
        if (n >= out_size)
            n = out_size - 1;
        memcpy(out, path, n);
        out[n] = 0;
    }
}

static int flow_expand_pattern_in_directory(const char*              dir_prefix,
                                            const char*              file_mask,
                                            flow_wildcard_match_cb_t callback,
                                            void* user_ctx, int* matched) {
    WIN32_FIND_DATAA find_data;
    HANDLE           hfind;
    char             search_pattern[MAX_PATH * 2];

    if (!callback || !file_mask || !matched)
        return 1;

    if (dir_prefix && dir_prefix[0]) {
        snprintf(search_pattern, sizeof(search_pattern) - 1, "%s%s", dir_prefix,
                 file_mask);
    } else {
        snprintf(search_pattern, sizeof(search_pattern) - 1, "%s", file_mask);
    }
    search_pattern[sizeof(search_pattern) - 1] = 0;

    hfind = FindFirstFileA(search_pattern, &find_data);
    if (hfind == INVALID_HANDLE_VALUE) {
        return 0;
    }

    do {
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        {
            char full_path[MAX_PATH * 2];
            int  cb_rc;

            if (dir_prefix && dir_prefix[0]) {
                snprintf(full_path, sizeof(full_path) - 1, "%s%s", dir_prefix,
                         find_data.cFileName);
            } else {
                snprintf(full_path, sizeof(full_path) - 1, "%s", find_data.cFileName);
            }
            full_path[sizeof(full_path) - 1] = 0;

            cb_rc = callback(full_path, user_ctx);
            (*matched)++;
            if (cb_rc != 0) {
                FindClose(hfind);
                return cb_rc;
            }
        }
    } while (FindNextFileA(hfind, &find_data));

    FindClose(hfind);
    return 0;
}

static int flow_expand_recursive_from_directory(
    const char* dir_prefix, const char* file_mask,
    flow_wildcard_match_cb_t callback, void* user_ctx, int* matched) {
    WIN32_FIND_DATAA find_data;
    HANDLE           hfind;
    char             search_dirs[MAX_PATH * 2];

    if (!dir_prefix || !file_mask || !callback || !matched)
        return 1;

    {
        int rc = flow_expand_pattern_in_directory(dir_prefix, file_mask, callback,
                                                  user_ctx, matched);
        if (rc != 0)
            return rc;
    }

    snprintf(search_dirs, sizeof(search_dirs) - 1, "%s*", dir_prefix);
    search_dirs[sizeof(search_dirs) - 1] = 0;

    hfind = FindFirstFileA(search_dirs, &find_data);
    if (hfind == INVALID_HANDLE_VALUE) {
        return 0;
    }

    do {
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            continue;
        }
        if (strcmp(find_data.cFileName, ".") == 0 ||
            strcmp(find_data.cFileName, "..") == 0) {
            continue;
        }
        {
            char child_prefix[MAX_PATH * 2];
            int  rc;

            snprintf(child_prefix, sizeof(child_prefix) - 1, "%s%s" HOST_SEP_STR, dir_prefix,
                     find_data.cFileName);
            child_prefix[sizeof(child_prefix) - 1] = 0;

            rc = flow_expand_recursive_from_directory(child_prefix, file_mask,
                                                      callback, user_ctx, matched);
            if (rc != 0) {
                FindClose(hfind);
                return rc;
            }
        }
    } while (FindNextFileA(hfind, &find_data));

    FindClose(hfind);
    return 0;
}

static int flow_count_only_wildcard_cb(const char* full_path, void* user_ctx) {
    (void)full_path;
    (void)user_ctx;
    return 0;
}

int flow_expand_wildcard_matches(const char*              pattern,
                                 flow_wildcard_match_cb_t callback,
                                 void* user_ctx, int* out_match_count) {
    return flow_expand_wildcard_matches_ex(pattern, callback, user_ctx,
                                           out_match_count, 0);
}

int flow_count_wildcard_matches_ex(const char* pattern, int* out_match_count,
                                   int recursive) {
    return flow_expand_wildcard_matches_ex(pattern, flow_count_only_wildcard_cb,
                                           NULL, out_match_count, recursive);
}

int flow_expand_wildcard_matches_ex(const char*              pattern,
                                    flow_wildcard_match_cb_t callback,
                                    void* user_ctx, int* out_match_count,
                                    int recursive) {
    char        prefix[MAX_PATH * 2];
    const char* file_mask;
    int         matched = 0;
    int         rc;
    char        root_prefix[MAX_PATH * 2];

    if (!pattern || !callback) {
        if (out_match_count)
            *out_match_count = 0;
        return 1;
    }

    flow_path_dir_prefix(pattern, prefix, sizeof(prefix));
    file_mask = flow_path_basename_ptr(pattern);
    if (!file_mask || !file_mask[0])
        file_mask = "*.*";

    if (!recursive || flow_has_wildcards(prefix)) {
        rc = flow_expand_pattern_in_directory(prefix, file_mask, callback, user_ctx,
                                              &matched);
        if (out_match_count)
            *out_match_count = matched;
        if (rc != 0)
            return rc;
        return (matched > 0) ? 0 : 1;
    }

    if (prefix[0] == 0) {
        snprintf(root_prefix, sizeof(root_prefix) - 1, "." HOST_SEP_STR);
    } else {
        snprintf(root_prefix, sizeof(root_prefix) - 1, "%s", prefix);
    }
    root_prefix[sizeof(root_prefix) - 1] = 0;

    {
        size_t len = strlen(root_prefix);
        if (len > 0u && root_prefix[len - 1u] != '\\' &&
            root_prefix[len - 1u] != '/') {
            if (len + 1u < sizeof(root_prefix)) {
                root_prefix[len] = HOST_SEP;
                root_prefix[len + 1u] = 0;
            }
        }
    }

    rc = flow_expand_recursive_from_directory(root_prefix, file_mask, callback,
                                              user_ctx, &matched);
    if (out_match_count)
        *out_match_count = matched;
    if (rc != 0)
        return rc;
    return (matched > 0) ? 0 : 1;
}

int flow_prepare_input_pattern(const char* input_path, char* out_pattern,
                               size_t out_pattern_size, int* out_is_wildcard) {
    DWORD  attrs;
    size_t len;

    if (out_is_wildcard)
        *out_is_wildcard = 0;
    if (!input_path || !input_path[0] || !out_pattern || out_pattern_size == 0u)
        return 0;

    snprintf(out_pattern, out_pattern_size - 1u, "%s", input_path);
    out_pattern[out_pattern_size - 1u] = 0;

    {
        size_t i;
        for (i = 0; out_pattern[i]; i++) {
            if (out_pattern[i] == '/' || out_pattern[i] == '\\')
                out_pattern[i] = HOST_SEP;
        }
    }

    if (flow_has_wildcards(out_pattern)) {
        if (out_is_wildcard)
            *out_is_wildcard = 1;
        return 1;
    }

    attrs = GetFileAttributesA(out_pattern);
    if (attrs != INVALID_FILE_ATTRIBUTES &&
        (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        len = strlen(out_pattern);
        if (len + 4u >= out_pattern_size)
            return 0;
        if (len > 0u && out_pattern[len - 1u] != HOST_SEP) {
            out_pattern[len++] = HOST_SEP;
            out_pattern[len] = 0;
        }
        out_pattern[len++] = '*';
        out_pattern[len++] = '.';
        out_pattern[len++] = '*';
        out_pattern[len] = 0;
        if (out_is_wildcard)
            *out_is_wildcard = 1;
        return 1;
    }

    return 1;
}

int mkdir_if_needed_host(const char* path) {
    if (!path || !path[0])
        return 0;
    if (_mkdir(path) == 0)
        return 1;
    return errno == EEXIST;
}

int ensure_directory_recursive_host(const char* path) {
    char   tmp[1024];
    size_t i;
    size_t len;
    size_t start = 0;

    if (!path || !path[0])
        return 0;
    snprintf(tmp, sizeof(tmp) - 1, "%s", path);
    tmp[sizeof(tmp) - 1] = 0;

    len = strlen(tmp);
    if (len == 0)
        return 0;

    for (i = 0; i < len; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\')
            tmp[i] = HOST_SEP;
    }

    if (len >= 2 && tmp[1] == ':') {
        start = 2;
        if (len >= 3 && (tmp[2] == '\\' || tmp[2] == '/'))
            start = 3;
    } else if (tmp[0] == HOST_SEP) {
        start = 1;
    }

    for (i = start; i < len; i++) {
        if (tmp[i] == HOST_SEP) {
            char saved = tmp[i];
            tmp[i] = 0;
            if (tmp[0] && !mkdir_if_needed_host(tmp))
                return 0;
            tmp[i] = saved;
        }
    }

    return mkdir_if_needed_host(tmp);
}

int ensure_parent_directories_host(const char* file_path) {
    char  tmp[1024];
    char* last_slash;
    char* last_backslash;
    char* cut;

    if (!file_path || !file_path[0])
        return 0;
    snprintf(tmp, sizeof(tmp) - 1, "%s", file_path);
    tmp[sizeof(tmp) - 1] = 0;

    last_slash = strrchr(tmp, '/');
    last_backslash = strrchr(tmp, '\\');
    cut = last_slash;
    if (last_backslash && (!cut || last_backslash > cut))
        cut = last_backslash;
    if (!cut)
        return 1;

    *cut = 0;
    if (tmp[0] == 0)
        return 1;
    return ensure_directory_recursive_host(tmp);
}

void flow_resolve_exe_host_path(const char* input_path, char* out,
                                size_t out_size) {
    if (!out || out_size == 0) {
        return;
    }

    out[0] = 0;
    if (!input_path || !input_path[0]) {
        return;
    }

    if (path_has_windows_drive(input_path) || input_path[0] == '\\' ||
        input_path[0] == '/') {
        snprintf(out, out_size - 1, "%s", input_path);
        out[out_size - 1] = 0;
    } else if (strchr(input_path, ':') != NULL ||
               _strnicmp(input_path, "amiga/", 6) == 0 ||
               _strnicmp(input_path, "amiga\\", 6) == 0) {
        flow_amiga_to_host_path(input_path, out, out_size);
    } else {
        char amiga_path[MAX_PATH * 2];
        snprintf(amiga_path, sizeof(amiga_path) - 1, "amiga" HOST_SEP_STR "%s", input_path);
        amiga_path[sizeof(amiga_path) - 1] = 0;
        flow_amiga_to_host_path(amiga_path, out, out_size);
    }

    {
        size_t i;
        for (i = 0; out[i]; i++) {
            if (out[i] == '/' || out[i] == '\\')
                out[i] = HOST_SEP;
        }
    }
}

int flow_set_amiga_root_host(const char* path) {
    char   resolved[MAX_PATH * 2];
    DWORD  attributes;
    DWORD  length;
    size_t i;

    if (!path || !path[0])
        return 0;

    length = GetFullPathNameA(path, (DWORD)sizeof(resolved), resolved, NULL);
    if (length == 0 || length >= sizeof(resolved) || length >= sizeof(g_amiga_root_host))
        return 0;

    attributes = GetFileAttributesA(resolved);
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
        return 0;

    for (i = 0; resolved[i]; i++) {
        if (resolved[i] == '/' || resolved[i] == '\\')
            resolved[i] = HOST_SEP;
    }
    while (length > 3 && resolved[length - 1] == HOST_SEP)
        resolved[--length] = 0;

    snprintf(g_amiga_root_host, sizeof(g_amiga_root_host), "%s", resolved);
    g_amiga_root_host[sizeof(g_amiga_root_host) - 1] = 0;
    return g_amiga_root_host[0] != 0;
}

int flow_should_use_020_library_root(void) {
    const char* cpu_name = m68k_get_cpu_name();

    return cpu_name &&
           (_stricmp(cpu_name, "68020") == 0 || _stricmp(cpu_name, "68030") == 0 ||
            _stricmp(cpu_name, "68040") == 0);
}

int flow_build_020_library_path(const char* logical_path, char* out,
                                size_t out_size) {
    const char* relative_path;
    int         written;
    size_t      i;

    if (!logical_path || !logical_path[0] || !out || out_size == 0u)
        return 0;

    if (_strnicmp(logical_path, "LIBS:", 5) == 0) {
        relative_path = logical_path + 5;
    } else if (_strnicmp(logical_path, "amiga\\libs\\", 11) == 0) {
        relative_path = logical_path + 11;
    } else if (_strnicmp(logical_path, "amiga/libs/", 11) == 0) {
        relative_path = logical_path + 11;
    } else {
        return 0;
    }

    if (!relative_path[0])
        return 0;

    written = snprintf(out, out_size, "amiga_020" HOST_SEP_STR "libs" HOST_SEP_STR "%s", relative_path);
    if (written < 0 || (size_t)written >= out_size) {
        out[0] = 0;
        return 0;
    }
    for (i = 0; out[i]; i++) {
        if (out[i] == '/' || out[i] == '\\')
            out[i] = HOST_SEP;
    }
    return 1;
}

static void flow_get_amiga_root_host(char* out, size_t out_size) {
    char exe_dir[MAX_PATH * 2];

    if (!out || out_size == 0)
        return;

    out[0] = 0;
    if (g_amiga_root_host[0]) {
        snprintf(out, out_size - 1, "%s", g_amiga_root_host);
        out[out_size - 1] = 0;
        return;
    }

    flow_get_exe_dir(exe_dir, sizeof(exe_dir));
    if (exe_dir[0])
        snprintf(out, out_size - 1, "%s" HOST_SEP_STR "amiga", exe_dir);
    else
        snprintf(out, out_size - 1, "amiga");
    out[out_size - 1] = 0;
}

void flow_amiga_to_host_path(const char* amiga_path, char* out,
                             size_t out_size) {
    const char* colon;
    char        amiga_root[MAX_PATH * 2];

    if (!out || out_size == 0) {
        return;
    }

    flow_get_amiga_root_host(amiga_root, sizeof(amiga_root));

    if (!amiga_path || !amiga_path[0]) {
        snprintf(out, out_size - 1, "%s", amiga_root);
        out[out_size - 1] = 0;
        return;
    }

    colon = strchr(amiga_path, ':');
    if (colon) {
        char        device[32];
        char        assign_base[MAX_PATH * 2];
        const char* rest = colon + 1;
        const char* assign_path;
        size_t      dlen = (size_t)(colon - amiga_path);
        size_t      i;

        if (dlen >= sizeof(device))
            dlen = sizeof(device) - 1;
        memcpy(device, amiga_path, dlen);
        device[dlen] = 0;

        assign_path = flow_find_assign_path(device);
        if (assign_path) {
            if (path_has_windows_drive(assign_path) || assign_path[0] == '\\' ||
                assign_path[0] == '/') {
                snprintf(assign_base, sizeof(assign_base) - 1, "%s", assign_path);
            } else if (strcmp(assign_path, ".") == 0) {
                snprintf(assign_base, sizeof(assign_base) - 1, "%s", amiga_root);
            } else {
                snprintf(assign_base, sizeof(assign_base) - 1, "%s" HOST_SEP_STR "%s", amiga_root,
                         assign_path);
            }
            assign_base[sizeof(assign_base) - 1] = 0;
            snprintf(out, out_size - 1, "%s%s%s", assign_base, rest[0] ? HOST_SEP_STR : "",
                     rest);
        } else {
            snprintf(out, out_size - 1, "%s" HOST_SEP_STR "%s" HOST_SEP_STR "%s", amiga_root, device, rest);
        }

        out[out_size - 1] = 0;
        for (i = 0; out[i]; i++) {
            if (out[i] == '/' || out[i] == '\\')
                out[i] = HOST_SEP;
        }
        return;
    }

    if (path_has_windows_drive(amiga_path) || amiga_path[0] == '\\' ||
        amiga_path[0] == '/') {
        snprintf(out, out_size - 1, "%s", amiga_path);
        out[out_size - 1] = 0;
    } else if (_strnicmp(amiga_path, "amiga\\", 6) == 0 ||
               _strnicmp(amiga_path, "amiga/", 6) == 0) {
        snprintf(out, out_size - 1, "%s" HOST_SEP_STR "%s", amiga_root, amiga_path + 6);
        out[out_size - 1] = 0;
    } else if (_strnicmp(amiga_path, "amiga_020\\", 10) == 0 ||
               _strnicmp(amiga_path, "amiga_020/", 10) == 0) {
        snprintf(out, out_size - 1, "%s" HOST_SEP_STR ".." HOST_SEP_STR "amiga_020" HOST_SEP_STR "%s", amiga_root,
                 amiga_path + 10);
        out[out_size - 1] = 0;
    } else {
        snprintf(out, out_size - 1, "%s", amiga_path);
        out[out_size - 1] = 0;
    }

    {
        size_t i;
        for (i = 0; out[i]; i++) {
            if (out[i] == '/' || out[i] == '\\')
                out[i] = HOST_SEP;
        }
    }
}

static size_t flow_path_root_length(const char* path) {
#ifndef _WIN32
    return path && path[0] == '/' ? 1u : 0u;
#else
    const char* cursor;

    if (!path || !path[0])
        return 0;
    if (path[1] == ':')
        return path[2] == HOST_SEP ? 3u : 2u;
    if (path[0] != HOST_SEP || path[1] != HOST_SEP)
        return 1u;

    cursor = path + 2;
    while (*cursor && *cursor != HOST_SEP)
        cursor++;
    if (!*cursor)
        return strlen(path);
    cursor++;
    while (*cursor && *cursor != HOST_SEP)
        cursor++;
    return (size_t)(cursor - path);
#endif
}

static void flow_copy_display_path(const char* path, char* out,
                                   size_t out_size) {
    size_t index;

    if (!out || out_size == 0)
        return;
    snprintf(out, out_size - 1, "%s", path ? path : "");
    out[out_size - 1] = 0;
    for (index = 0; out[index]; index++) {
        if (out[index] == '/')
            out[index] = HOST_SEP;
    }
}

static size_t flow_split_path_components(char* path, size_t root_length,
                                         char** components,
                                         size_t component_capacity) {
    char*  cursor;
    size_t component_count = 0;

    if (!path || !components || component_capacity == 0)
        return 0;

    cursor = path + root_length;
    while (*cursor) {
        char* component_start;

        while (*cursor == HOST_SEP)
            cursor++;
        if (!*cursor)
            break;
        if (component_count >= component_capacity)
            return component_count;

        component_start = cursor;
        while (*cursor && *cursor != HOST_SEP)
            cursor++;
        if (*cursor)
            *cursor++ = 0;
        components[component_count++] = component_start;
    }
    return component_count;
}

static int flow_append_relative_component(char* out, size_t out_size,
                                          size_t*     out_length,
                                          const char* component) {
    size_t component_length;
    size_t separator_length;

    if (!out || !out_length || !component)
        return 0;
    component_length = strlen(component);
    separator_length = *out_length > 0 ? 1u : 0u;
    if (*out_length + separator_length + component_length >= out_size)
        return 0;

    if (separator_length)
        out[(*out_length)++] = HOST_SEP;
    memcpy(out + *out_length, component, component_length);
    *out_length += component_length;
    out[*out_length] = 0;
    return 1;
}

void flow_format_host_path_relative(const char* host_path, char* out,
                                    size_t out_size) {
    char   current_path[MAX_PATH * 2];
    char   target_path[MAX_PATH * 2];
    char   current_copy[MAX_PATH * 2];
    char   target_copy[MAX_PATH * 2];
    char*  current_components[MAX_PATH * 2];
    char*  target_components[MAX_PATH * 2];
    DWORD  current_length;
    DWORD  target_length;
    size_t current_root_length;
    size_t target_root_length;
    size_t current_component_count;
    size_t target_component_count;
    size_t common_component_count = 0;
    size_t output_length = 0;
    size_t component_index;

    if (!out || out_size == 0)
        return;
    out[0] = 0;
    if (!host_path || !host_path[0])
        return;

    current_length = GetCurrentDirectoryA((DWORD)sizeof(current_path),
                                          current_path);
    target_length = GetFullPathNameA(host_path, (DWORD)sizeof(target_path),
                                     target_path, NULL);
    if (current_length == 0 || current_length >= sizeof(current_path) ||
        target_length == 0 || target_length >= sizeof(target_path)) {
        flow_copy_display_path(host_path, out, out_size);
        return;
    }

    for (component_index = 0; current_path[component_index]; component_index++) {
        if (current_path[component_index] == '/')
            current_path[component_index] = HOST_SEP;
    }
    for (component_index = 0; target_path[component_index]; component_index++) {
        if (target_path[component_index] == '/')
            target_path[component_index] = HOST_SEP;
    }
    current_length = (DWORD)strlen(current_path);
    target_length = (DWORD)strlen(target_path);
    current_root_length = flow_path_root_length(current_path);
    target_root_length = flow_path_root_length(target_path);
    while (current_length > current_root_length &&
           current_path[current_length - 1] == HOST_SEP)
        current_path[--current_length] = 0;
    while (target_length > target_root_length &&
           target_path[target_length - 1] == HOST_SEP)
        target_path[--target_length] = 0;

    if (current_root_length == 0 ||
        current_root_length != target_root_length ||
        _strnicmp(current_path, target_path, current_root_length) != 0) {
        flow_copy_display_path(target_path, out, out_size);
        return;
    }

    snprintf(current_copy, sizeof(current_copy) - 1, "%s", current_path);
    current_copy[sizeof(current_copy) - 1] = 0;
    snprintf(target_copy, sizeof(target_copy) - 1, "%s", target_path);
    target_copy[sizeof(target_copy) - 1] = 0;
    current_component_count = flow_split_path_components(
        current_copy, current_root_length, current_components,
        sizeof(current_components) / sizeof(current_components[0]));
    target_component_count = flow_split_path_components(
        target_copy, target_root_length, target_components,
        sizeof(target_components) / sizeof(target_components[0]));

    while (common_component_count < current_component_count &&
           common_component_count < target_component_count &&
           host_component_compare(current_components[common_component_count],
                                  target_components[common_component_count]) == 0)
        common_component_count++;

    for (component_index = common_component_count;
         component_index < current_component_count; component_index++) {
        if (!flow_append_relative_component(out, out_size, &output_length, "..")) {
            flow_copy_display_path(target_path, out, out_size);
            return;
        }
    }
    for (component_index = common_component_count;
         component_index < target_component_count; component_index++) {
        if (!flow_append_relative_component(out, out_size, &output_length,
                                            target_components[component_index])) {
            flow_copy_display_path(target_path, out, out_size);
            return;
        }
    }
    if (output_length == 0)
        flow_append_relative_component(out, out_size, &output_length, ".");
}

int flow_read_host_file(const char* path, unsigned char** out_buf,
                        size_t* out_size) {
    FILE*          f;
    long           size_long;
    size_t         size;
    size_t         read_len;
    unsigned char* buf;

    if (!path || !path[0] || !out_buf || !out_size)
        return 0;
    *out_buf = NULL;
    *out_size = 0;

    f = fopen(path, "rb");
    if (!f)
        return 0;

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }

    size_long = ftell(f);
    if (size_long <= 0) {
        fclose(f);
        return 0;
    }

    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }

    size = (size_t)size_long;
    buf = (unsigned char*)malloc(size);
    if (!buf) {
        fclose(f);
        return 0;
    }

    read_len = fread(buf, 1, size, f);
    fclose(f);
    if (read_len != size) {
        free(buf);
        return 0;
    }

    *out_buf = buf;
    *out_size = size;
    return 1;
}

int flow_read_host_file_prefix(const char* path, unsigned char* out_buf,
                               size_t out_capacity, size_t* out_size) {
    FILE*  f;
    int    read_error;
    size_t read_len;

    if (!path || !path[0] || !out_buf || out_capacity == 0u || !out_size)
        return 0;
    *out_size = 0;
    memset(out_buf, 0, out_capacity);

    f = fopen(path, "rb");
    if (!f)
        return 0;

    read_len = fread(out_buf, 1, out_capacity, f);
    read_error = ferror(f);
    fclose(f);
    if (read_error)
        return 0;

    *out_size = read_len;
    return 1;
}

int flow_path_ends_with_decrunched(const char* path) {
    const char* suffix = ".decrunched";
    size_t      path_len;
    size_t      suffix_len;
    if (!path)
        return 0;
    path_len = strlen(path);
    suffix_len = strlen(suffix);
    if (path_len < suffix_len)
        return 0;
    return _stricmp(path + (path_len - suffix_len), suffix) == 0;
}

int flow_resolve_default_output_path(const char* default_name, char* out,
                                     size_t out_size) {
    const char* name_only;

    if (!out || out_size == 0)
        return 0;
    out[0] = 0;
    if (!default_name || !default_name[0])
        return 0;

    name_only = flow_path_basename_ptr(default_name);
    if (!name_only || !name_only[0])
        name_only = default_name;

    if (g_output_dir_host[0]) {
        size_t len = strlen(g_output_dir_host);
        char   sep = HOST_SEP;
        if (len > 0 && (g_output_dir_host[len - 1] == '\\' ||
                        g_output_dir_host[len - 1] == '/')) {
            sep = 0;
        }
        if (sep) {
            snprintf(out, out_size - 1, "%s%c%s", g_output_dir_host, sep, name_only);
        } else {
            snprintf(out, out_size - 1, "%s%s", g_output_dir_host, name_only);
        }
    } else {
        snprintf(out, out_size - 1, "%s", default_name);
    }
    out[out_size - 1] = 0;

    return ensure_parent_directories_host(out);
}

int flow_resolve_default_output_path_from_input(const char* input_path,
                                                const char* suffix,
                                                int         insert_before_extension,
                                                char* out, size_t out_size) {
    const char* input_name;
    const char* dot = NULL;
    char        default_name[1024];

    if (!out || out_size == 0)
        return 0;
    out[0] = 0;
    if (!input_path || !input_path[0] || !suffix)
        return 0;

    input_name = flow_path_basename_ptr(input_path);
    if (!input_name || !input_name[0])
        input_name = input_path;

    if (insert_before_extension) {
        dot = strrchr(input_name, '.');
        if (dot == input_name)
            dot = NULL;
    }

    if (dot) {
        size_t base_len = (size_t)(dot - input_name);
        size_t suffix_len = strlen(suffix);
        size_t dot_len = strlen(dot);
        if (base_len + suffix_len + dot_len + 1u >= sizeof(default_name))
            return 0;
        memcpy(default_name, input_name, base_len);
        default_name[base_len] = 0;
        strcat(default_name, suffix);
        strcat(default_name, dot);
    } else {
        snprintf(default_name, sizeof(default_name) - 1, "%s%s", input_name,
                 suffix);
        default_name[sizeof(default_name) - 1] = 0;
    }

    return flow_resolve_default_output_path(default_name, out, out_size);
}

static int flow_is_filename_space_char(char c) {
    return isspace((unsigned char)c) ? 1 : 0;
}

static int flow_is_invalid_filename_tag_char(char c) {
    switch (c) {
        case '<':
        case '>':
        case ':':
        case '"':
        case '/':
        case '\\':
        case '|':
        case '?':
        case '*':
        case '[':
        case ']':
            return 1;
        default:
            return ((unsigned char)c < 0x20u) ? 1 : 0;
    }
}

static size_t flow_trim_trailing_spaces_len(const char* text, size_t len) {
    while (len > 0u && flow_is_filename_space_char(text[len - 1u]))
        len--;
    return len;
}

static int flow_should_insert_tag_space(const char* text);

static int flow_parse_generic_scan_tag_suffix(const char* text, size_t len,
                                              size_t* out_start,
                                              char*   out_tag_kind) {
    size_t start;
    size_t i;
    char   tag_kind;

    if (!text || len < 5u || text[len - 1u] != ']')
        return 0;

    start = len - 1u;
    while (start > 0u && text[start] != '[')
        start--;
    if (text[start] != '[')
        return 0;
    if ((start + 4u) >= len)
        return 0;
    tag_kind = text[start + 1u];
    if (flow_is_filename_space_char(tag_kind) || text[start + 2u] != ' ')
        return 0;

    for (i = start + 3u; i + 1u < len; i++) {
        if (!flow_is_filename_space_char(text[i])) {
            if (out_start)
                *out_start = start;
            if (out_tag_kind)
                *out_tag_kind = tag_kind;
            return 1;
        }
    }

    return 0;
}

static int flow_append_filename_piece(char* out, size_t out_size,
                                      const char* text, size_t text_len) {
    size_t used;

    if (!out || out_size == 0u)
        return 0;

    used = strlen(out);
    if (text_len >= (out_size - used))
        return 0;

    memcpy(out + used, text, text_len);
    out[used + text_len] = 0;
    return 1;
}

static int flow_rebuild_filtered_scan_tag_suffix(const char* text, size_t len,
                                                 char tag_kind, char* out,
                                                 size_t  out_size,
                                                 size_t* out_len) {
    typedef struct
    {
        size_t start;
        size_t end;
        char   kind;
    } flow_tag_span_t;

    flow_tag_span_t tags[64];
    size_t          tag_count = 0u;
    size_t          trimmed_len = flow_trim_trailing_spaces_len(text, len);
    size_t          prefix_len;
    size_t          i;

    if (out && out_size > 0u)
        out[0] = 0;
    if (out_len)
        *out_len = 0u;
    if (!text || !out || out_size == 0u)
        return 0;

    while (trimmed_len > 0u) {
        size_t tag_start = 0u;
        char   parsed_kind = 0;

        if (!flow_parse_generic_scan_tag_suffix(text, trimmed_len, &tag_start,
                                                &parsed_kind))
            break;

        if (tag_count < (sizeof(tags) / sizeof(tags[0]))) {
            tags[tag_count].start = tag_start;
            tags[tag_count].end = trimmed_len;
            tags[tag_count].kind = parsed_kind;
            tag_count++;
        }
        trimmed_len = flow_trim_trailing_spaces_len(text, tag_start);
    }

    prefix_len = trimmed_len;
    if (!flow_append_filename_piece(out, out_size, text, prefix_len))
        return 0;

    for (i = tag_count; i > 0u; i--) {
        const flow_tag_span_t* tag = &tags[i - 1u];
        const char*            joiner;

        if (tag->kind == tag_kind)
            continue;

        joiner = flow_should_insert_tag_space(out) ? " " : "";
        if (joiner[0] && !flow_append_filename_piece(out, out_size, joiner, 1u))
            return 0;
        if (!flow_append_filename_piece(out, out_size, text + tag->start,
                                        tag->end - tag->start))
            return 0;
    }

    if (out_len)
        *out_len = strlen(out);
    return 1;
}

static int flow_is_extension_char(char c) {
    return isalnum((unsigned char)c) || c == '_' || c == '-' || c == '+';
}

static const char* flow_find_filename_extension(const char* basename) {
    size_t len;
    size_t i;

    if (!basename || !basename[0])
        return NULL;

    len = strlen(basename);
    for (i = len; i > 1u; i--) {
        size_t dot_idx = i - 1u;
        size_t j;

        if (basename[dot_idx] != '.')
            continue;
        if (dot_idx == 0u)
            continue;

        for (j = dot_idx + 1u; j < len; j++) {
            if (!flow_is_extension_char(basename[j]))
                break;
        }
        if (j == len)
            return basename + dot_idx;
    }

    return NULL;
}

static int flow_should_insert_tag_space(const char* text) {
    size_t len;
    char   last_char;

    if (!text || !text[0])
        return 0;

    len = strlen(text);
    while (len > 0u && flow_is_filename_space_char(text[len - 1u]))
        len--;
    if (len == 0u)
        return 0;

    last_char = text[len - 1u];
    if (last_char == ')' || last_char == ']')
        return 0;
    return 1;
}

static void flow_sanitize_filename_tag(const char* input, char* out,
                                       size_t out_size) {
    size_t r = 0u;
    size_t w = 0u;
    int    pending_space = 0;

    if (!out || out_size == 0u)
        return;
    out[0] = 0;
    if (!input)
        return;

    while (input[r] && flow_is_filename_space_char(input[r]))
        r++;

    while (input[r] && w + 1u < out_size) {
        char c = input[r++];

        if (flow_is_invalid_filename_tag_char(c))
            c = '_';

        if (flow_is_filename_space_char(c)) {
            pending_space = (w > 0u) ? 1 : 0;
            continue;
        }

        if (pending_space && w + 1u < out_size) {
            out[w++] = ' ';
            pending_space = 0;
        }

        out[w++] = c;
    }

    out[w] = 0;
    w = flow_trim_trailing_spaces_len(out, w);
    out[w] = 0;
}

int flow_build_retagged_path(const char* input_path, char tag_kind,
                             const char* const* tags, size_t tag_count,
                             char* out_path, size_t out_path_size,
                             char* out_err, size_t out_err_size) {
    const char* basename;
    const char* dot;
    const char* tag_joiner;
    size_t      dir_len;
    size_t      stem_len;
    size_t      clean_stem_len;
    char        clean_stem[MAX_PATH * 2];
    char        sanitized_tag[256];
    size_t      i;

    if (out_path && out_path_size > 0u)
        out_path[0] = 0;
    if (out_err && out_err_size > 0u)
        out_err[0] = 0;

    if (!input_path || !input_path[0] || (tag_kind != 'v' && tag_kind != 'p')) {
        if (out_err && out_err_size > 0u) {
            snprintf(out_err, out_err_size, "invalid retag request");
            out_err[out_err_size - 1u] = 0;
        }
        return 0;
    }

    basename = flow_path_basename_ptr(input_path);
    if (!basename) {
        if (out_err && out_err_size > 0u) {
            snprintf(out_err, out_err_size, "invalid input path");
            out_err[out_err_size - 1u] = 0;
        }
        return 0;
    }

    dir_len = (size_t)(basename - input_path);
    dot = flow_find_filename_extension(basename);
    if (!dot || dot == basename)
        dot = NULL;
    stem_len = dot ? (size_t)(dot - basename) : strlen(basename);
    if (!flow_rebuild_filtered_scan_tag_suffix(basename, stem_len, tag_kind,
                                               clean_stem, sizeof(clean_stem),
                                               &clean_stem_len)) {
        if (out_err && out_err_size > 0u) {
            snprintf(out_err, out_err_size, "retag path too long");
            out_err[out_err_size - 1u] = 0;
        }
        return 0;
    }

    if (!out_path || out_path_size == 0u) {
        if (out_err && out_err_size > 0u) {
            snprintf(out_err, out_err_size, "output buffer is required");
            out_err[out_err_size - 1u] = 0;
        }
        return 0;
    }

    if (dir_len >= out_path_size || clean_stem_len >= out_path_size) {
        if (out_err && out_err_size > 0u) {
            snprintf(out_err, out_err_size, "retag path too long");
            out_err[out_err_size - 1u] = 0;
        }
        return 0;
    }

    memcpy(out_path, input_path, dir_len);
    memcpy(out_path + dir_len, clean_stem, clean_stem_len);
    out_path[dir_len + clean_stem_len] = 0;

    for (i = 0u; i < tag_count; i++) {
        size_t used;
        int    written;

        flow_sanitize_filename_tag((tags && tags[i]) ? tags[i] : "", sanitized_tag,
                                   sizeof(sanitized_tag));
        if (!sanitized_tag[0])
            continue;

        used = strlen(out_path);
        tag_joiner = flow_should_insert_tag_space(out_path) ? " " : "";
        written = snprintf(out_path + used, out_path_size - used, "%s[%c %s]",
                           tag_joiner, tag_kind, sanitized_tag);
        if (written < 0 || (size_t)written >= (out_path_size - used)) {
            if (out_err && out_err_size > 0u) {
                snprintf(out_err, out_err_size, "retag path too long");
                out_err[out_err_size - 1u] = 0;
            }
            return 0;
        }
    }

    if (dot) {
        size_t used = strlen(out_path);
        int    written = snprintf(out_path + used, out_path_size - used, "%s", dot);
        if (written < 0 || (size_t)written >= (out_path_size - used)) {
            if (out_err && out_err_size > 0u) {
                snprintf(out_err, out_err_size, "retag path too long");
                out_err[out_err_size - 1u] = 0;
            }
            return 0;
        }
    }

    return 1;
}

int flow_retag_scanned_file(const char* input_path, char tag_kind,
                            const char* const* tags, size_t tag_count,
                            char* out_path, size_t out_path_size, char* out_err,
                            size_t out_err_size) {
    char new_path[MAX_PATH * 2];

    if (!flow_build_retagged_path(input_path, tag_kind, tags, tag_count, new_path,
                                  sizeof(new_path), out_err, out_err_size)) {
        if (out_path && out_path_size > 0u)
            out_path[0] = 0;
        return 0;
    }

    if (host_component_compare(input_path, new_path) == 0) {
        if (out_path && out_path_size > 0u) {
            snprintf(out_path, out_path_size, "%s", input_path);
            out_path[out_path_size - 1u] = 0;
        }
        return 1;
    }

    if (GetFileAttributesA(new_path) != INVALID_FILE_ATTRIBUTES) {
        if (out_err && out_err_size > 0u) {
            snprintf(out_err, out_err_size, "tag target already exists");
            out_err[out_err_size - 1u] = 0;
        }
        return 0;
    }

    if (!MoveFileA(input_path, new_path)) {
        if (out_err && out_err_size > 0u) {
            DWORD last_error = GetLastError();
            snprintf(out_err, out_err_size, "rename failed (host error %lu)",
                     (unsigned long)last_error);
            out_err[out_err_size - 1u] = 0;
        }
        return 0;
    }

    if (out_path && out_path_size > 0u) {
        snprintf(out_path, out_path_size, "%s", new_path);
        out_path[out_path_size - 1u] = 0;
    }
    return 1;
}

static void normalize_archive_entry_path_internal(const char* input, char* out,
                                                  size_t out_size,
                                                  int    for_host_output) {
    size_t w = 0;
    size_t r = 0;

    if (!out || out_size == 0)
        return;
    out[0] = 0;
    if (!input || !input[0])
        return;

    while (input[r] == '/' || input[r] == '\\')
        r++;

    while (input[r] && w + 1 < out_size) {
        char c = input[r++];
        if (c == '/' || c == '\\')
            c = for_host_output ? HOST_SEP : '/';
        if (for_host_output && (c == ':' || c == '|' || c == '"' || c == '<' ||
                                c == '>' || c == '?' || c == '*'))
            c = '_';
        if (c == '.' && input[r] == '.') {
            out[w++] = '_';
            if (w + 1 >= out_size)
                break;
            out[w++] = '_';
            r++;
            continue;
        }
        out[w++] = c;
    }
    out[w] = 0;
}

void sanitize_relative_archive_path(const char* input, char* out,
                                    size_t out_size) {
    normalize_archive_entry_path_internal(input, out, out_size, 1);
}

void normalize_archive_entry_lookup_path(const char* input, char* out,
                                         size_t out_size) {
    normalize_archive_entry_path_internal(input, out, out_size, 0);
}
