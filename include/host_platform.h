#ifndef HOST_PLATFORM_H
#define HOST_PLATFORM_H

#ifdef _WIN32
#include <windows.h>
#include <winnls.h>
#include <direct.h>
#define HOST_SEP '\\'
#define HOST_SEP_STR "\\"
#define HOST_PLATFORM_NAME "Windows"
#define host_component_compare _stricmp
#else
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define HOST_SEP '/'
#define HOST_SEP_STR "/"
#define HOST_PLATFORM_NAME "Linux"
#define host_component_compare strcmp
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _strtoui64 strtoull
#define _mkdir(path) mkdir((path), 0777)

/* The CLI and DOS bridge share these host metadata operations. Linux uses
   native directory streams and timestamps, not a Windows runtime. */
#define MAX_PATH 4096
#define INVALID_FILE_ATTRIBUTES UINT32_MAX
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define INVALID_HANDLE_VALUE NULL
#define ERROR_FILE_NOT_FOUND ENOENT
#define GetLastError() errno
#define DeleteFileA(path) (unlink(path) == 0)

typedef uint32_t            DWORD;
typedef struct host_search* HANDLE;
typedef struct
{
    int64_t QuadPart;
} LARGE_INTEGER;
typedef union
{
    uint64_t QuadPart;
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    struct
    {
        DWORD LowPart, HighPart;
    };
#else
    struct
    {
        DWORD HighPart, LowPart;
    };
#endif
} ULARGE_INTEGER;
typedef struct _FILETIME
{
    DWORD dwLowDateTime, dwHighDateTime;
} FILETIME;
typedef struct
{
    unsigned wYear, wMonth, wDay, wDayOfWeek, wHour, wMinute, wSecond;
} SYSTEMTIME;
typedef struct
{
    DWORD    dwFileAttributes, nFileSizeLow;
    FILETIME ftLastWriteTime;
    char     cFileName[256];
} WIN32_FIND_DATAA;
typedef WIN32_FIND_DATAA WIN32_FILE_ATTRIBUTE_DATA;
enum
{
    GetFileExInfoStandard
};

DWORD  GetFileAttributesA(const char* path);
int    GetFileAttributesExA(const char* path, int level, WIN32_FILE_ATTRIBUTE_DATA* out);
HANDLE FindFirstFileA(const char* pattern, WIN32_FIND_DATAA* out);
int    FindNextFileA(HANDLE search, WIN32_FIND_DATAA* out);
void   FindClose(HANDLE search);
DWORD  GetModuleFileNameA(void* module, char* out, DWORD capacity);
DWORD  GetFullPathNameA(const char* path, DWORD capacity, char* out, char** unused);
DWORD  GetCurrentDirectoryA(DWORD capacity, char* out);
int    MoveFileA(const char* from, const char* to);
void   GetSystemTimeAsFileTime(FILETIME* out);
int    FileTimeToSystemTime(const FILETIME* in, SYSTEMTIME* out);
int    host_filetime_local(const FILETIME* in, SYSTEMTIME* out);

static inline void QueryPerformanceCounter(LARGE_INTEGER* counter) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    counter->QuadPart = (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}
static inline void  QueryPerformanceFrequency(LARGE_INTEGER* freq) { freq->QuadPart = 1000000000; }
static inline DWORD GetTickCount(void) {
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return (DWORD)(counter.QuadPart / 1000000);
}
#endif
#endif
