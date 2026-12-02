#include "host_platform.h"

#include <fcntl.h>
#include <fnmatch.h>
#include <stdio.h>

struct host_search
{
    DIR*  dir;
    char* mask;
};

/* DOS metadata is consumed as 100 ns ticks since 1601 by the shared bridge. */
#define EPOCH_OFFSET 11644473600LL
#define TICKS_PER_SEC 10000000LL
static void filetime_from_timespec(const struct timespec* ts, FILETIME* out) {
    uint64_t ticks = ((uint64_t)ts->tv_sec + EPOCH_OFFSET) * TICKS_PER_SEC + ts->tv_nsec / 100;
    out->dwLowDateTime = (DWORD)ticks;
    out->dwHighDateTime = (DWORD)(ticks >> 32);
}

static int convert_filetime(const FILETIME* in, SYSTEMTIME* out, int local) {
    uint64_t  ticks = ((uint64_t)in->dwHighDateTime << 32) | in->dwLowDateTime;
    time_t    when = (int64_t)(ticks / TICKS_PER_SEC) - EPOCH_OFFSET;
    struct tm tm;
    if (!(local ? localtime_r(&when, &tm) : gmtime_r(&when, &tm))) return 0;
    *out = (SYSTEMTIME){tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_wday,
                        tm.tm_hour, tm.tm_min, tm.tm_sec};
    return 1;
}
int  FileTimeToSystemTime(const FILETIME* in, SYSTEMTIME* out) { return convert_filetime(in, out, 0); }
int  host_filetime_local(const FILETIME* in, SYSTEMTIME* out) { return convert_filetime(in, out, 1); }
void GetSystemTimeAsFileTime(FILETIME* out) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    filetime_from_timespec(&ts, out);
}

static void metadata(const struct stat* st, WIN32_FILE_ATTRIBUTE_DATA* out) {
    out->dwFileAttributes = S_ISDIR(st->st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0;
    out->nFileSizeLow = (DWORD)st->st_size;
    filetime_from_timespec(&st->st_mtim, &out->ftLastWriteTime);
}
int GetFileAttributesExA(const char* path, int level, WIN32_FILE_ATTRIBUTE_DATA* out) {
    struct stat st;
    (void)level;
    if (stat(path, &st) < 0) return 0;
    metadata(&st, out);
    return 1;
}
DWORD GetFileAttributesA(const char* path) {
    WIN32_FILE_ATTRIBUTE_DATA info;
    return GetFileAttributesExA(path, GetFileExInfoStandard, &info) ? info.dwFileAttributes : INVALID_FILE_ATTRIBUTES;
}

int FindNextFileA(HANDLE search, WIN32_FIND_DATAA* out) {
    struct dirent* entry;
    struct stat    st;
    while ((entry = readdir(search->dir)) != NULL) {
        if (fnmatch(search->mask, entry->d_name, FNM_CASEFOLD) != 0 ||
            strlen(entry->d_name) >= sizeof(out->cFileName) ||
            fstatat(dirfd(search->dir), entry->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))) continue;
        metadata(&st, out);
        strcpy(out->cFileName, entry->d_name);
        return 1;
    }
    return 0;
}
void FindClose(HANDLE search) {
    if (search->dir) closedir(search->dir);
    free(search->mask);
    free(search);
}
HANDLE FindFirstFileA(const char* pattern, WIN32_FIND_DATAA* out) {
    const char* slash = strrchr(pattern, '/');
    const char* mask = slash ? slash + 1 : pattern;
    char*       dir = slash ? strndup(pattern, slash == pattern ? 1u : (size_t)(slash - pattern)) : strdup(".");
    HANDLE      search = calloc(1, sizeof(*search));
    if (search && dir) {
        search->dir = opendir(dir);
        search->mask = strdup(strcmp(mask, "*.*") == 0 ? "*" : mask);
    }
    free(dir);
    if (search && search->dir && search->mask && FindNextFileA(search, out)) return search;
    if (search) FindClose(search);
    return NULL;
}
DWORD GetModuleFileNameA(void* module, char* out, DWORD capacity) {
    ssize_t n;
    (void)module;
    n = readlink("/proc/self/exe", out, capacity);
    if (n < 0 || (size_t)n >= capacity) return 0;
    out[n] = '\0';
    return (DWORD)n;
}
DWORD GetCurrentDirectoryA(DWORD capacity, char* out) {
    return getcwd(out, capacity) ? (DWORD)strlen(out) : 0;
}
DWORD GetFullPathNameA(const char* path, DWORD capacity, char* out, char** unused) {
    char cwd[MAX_PATH];
    int  n;
    (void)unused;
    if (path[0] == '/')
        n = snprintf(out, capacity, "%s", path);
    else if (getcwd(cwd, sizeof(cwd)))
        n = snprintf(out, capacity, "%s/%s", cwd, path);
    else
        return 0;
    return n >= 0 && (DWORD)n < capacity ? (DWORD)n : 0;
}
int MoveFileA(const char* from, const char* to) {
    return renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE) == 0;
}
