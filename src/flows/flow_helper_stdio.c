#include "shim_api.h"

#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <winnls.h>

#ifndef CP_ACP
#define CP_ACP 0u
#endif

#ifndef CP_UTF8
#define CP_UTF8 65001u
#endif

#ifndef MB_ERR_INVALID_CHARS
#define MB_ERR_INVALID_CHARS 0x00000008u
#endif

#ifndef _WINNLS_
int WINAPI MultiByteToWideChar(UINT code_page, DWORD flags,
                               const char* multi_byte, int multi_byte_count,
                               wchar_t* wide_char, int wide_char_count);
int WINAPI WideCharToMultiByte(UINT code_page, DWORD flags,
                               const wchar_t* wide_char, int wide_char_count,
                               char* multi_byte, int multi_byte_count,
                               const char* default_char,
                               BOOL*       used_default_char);
#endif

int run_xvs_flow(int argc, char** argv);

enum
{
    HELPER_VERSION = 1u,
    HELPER_OPCODE_UNPACK_DISK = 1u,
    HELPER_OPCODE_SHUTDOWN = 2u,
    HELPER_OPCODE_XVS_SCAN_PATH = 3u,
    HELPER_OPCODE_XVS_SCAN_OUTPUT = 4u,
    HELPER_OPCODE_XVS_REPAIR_PATH = 5u,
    HELPER_STATUS_OK = 0u,
    HELPER_STATUS_NOT_RECOGNIZED = 1u,
    HELPER_STATUS_EXTRACT_FAILED = 2u,
    HELPER_STATUS_PROTOCOL_ERROR = 3u,
    HELPER_STATUS_SCAN_FAILED = 4u,
    HELPER_INPUT_LIMIT = 0x00200000u,
    HELPER_OUTPUT_LIMIT = 0x00200000u,
    HELPER_XVS_OUTPUT_LIMIT = 0x00800000u,
    HELPER_XVS_LINE_LIMIT = 0x00004000u,
    HELPER_NAME_LIMIT = 4096u,
    HELPER_REQUEST_HEADER_SIZE = 24u,
    HELPER_RESPONSE_HEADER_SIZE = 28u
};

#define HELPER_XVS_FLAG_NO_DECRUNCH 0x00000001u
#define HELPER_XVS_FLAG_NO_DEARCHIVE 0x00000002u
#define HELPER_XVS_FLAG_NO_UNLINK 0x00000004u
#define HELPER_XVS_FLAG_NO_UNDISK 0x00000008u
#define HELPER_XVS_FLAG_DEEP 0x00000010u
#define HELPER_XVS_FLAG_TAG 0x00000020u

static int helper_write_response(HANDLE output, uint16_t opcode,
                                 uint32_t request_id, uint32_t status,
                                 uint32_t xad_error, const unsigned char* data,
                                 uint32_t data_length, uint32_t output_entries);

typedef struct
{
    HANDLE           output;
    uint32_t         request_id;
    CRITICAL_SECTION write_lock;
} helper_xvs_output_context;

typedef struct
{
    HANDLE                     input;
    helper_xvs_output_context* output_context;
    int                        stream_ok;
    int                        read_ok;
} helper_xvs_reader;

static char* helper_convert_text(UINT source_code_page, UINT target_code_page,
                                 const char* source, size_t source_length,
                                 size_t* out_length) {
    int      wide_length;
    int      target_length;
    wchar_t* wide_text;
    char*    target_text;

    if (!source || source_length > 0x7FFFFFFFu || !out_length)
        return NULL;
    *out_length = 0;
    wide_length = MultiByteToWideChar(
        source_code_page, source_code_page == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0,
        source, (int)source_length, NULL, 0);
    if (wide_length <= 0)
        return NULL;
    wide_text = (wchar_t*)malloc((size_t)wide_length * sizeof(*wide_text));
    if (!wide_text)
        return NULL;
    if (MultiByteToWideChar(
            source_code_page,
            source_code_page == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, source,
            (int)source_length, wide_text, wide_length) != wide_length) {
        free(wide_text);
        return NULL;
    }
    target_length = WideCharToMultiByte(target_code_page, 0, wide_text,
                                        wide_length, NULL, 0, NULL, NULL);
    if (target_length <= 0) {
        free(wide_text);
        return NULL;
    }
    target_text = (char*)malloc((size_t)target_length + 1u);
    if (!target_text) {
        free(wide_text);
        return NULL;
    }
    if (WideCharToMultiByte(target_code_page, 0, wide_text, wide_length,
                            target_text, target_length, NULL,
                            NULL) != target_length) {
        free(wide_text);
        free(target_text);
        return NULL;
    }
    free(wide_text);
    target_text[target_length] = '\0';
    *out_length = (size_t)target_length;
    return target_text;
}

static int helper_write_xvs_output(helper_xvs_output_context* context,
                                   const char* line, size_t line_length) {
    char*  utf8_line;
    size_t utf8_length;
    int    ok;

    if (line_length == 0)
        return 1;
    utf8_line =
        helper_convert_text(CP_ACP, CP_UTF8, line, line_length, &utf8_length);
    if (!utf8_line || utf8_length > HELPER_XVS_OUTPUT_LIMIT) {
        free(utf8_line);
        return 0;
    }
    EnterCriticalSection(&context->write_lock);
    ok = helper_write_response(context->output, HELPER_OPCODE_XVS_SCAN_OUTPUT,
                               context->request_id, HELPER_STATUS_OK, 0,
                               (const unsigned char*)utf8_line,
                               (uint32_t)utf8_length, 0);
    LeaveCriticalSection(&context->write_lock);
    free(utf8_line);
    return ok;
}

static int helper_get_parent_directory(const char* path, char* directory,
                                       size_t directory_size) {
    const char* separator;
    const char* slash;
    size_t      length;

    if (!path || !directory || directory_size == 0) {
        return 0;
    }
    separator = strrchr(path, '\\');
    slash = strrchr(path, '/');
    if (slash != NULL && (separator == NULL || slash > separator)) {
        separator = slash;
    }
    if (separator == NULL) {
        return 0;
    }
    length = (size_t)(separator - path);
    if (length == 0 || length >= directory_size) {
        return 0;
    }
    memcpy(directory, path, length);
    directory[length] = '\0';
    return 1;
}

static DWORD WINAPI helper_forward_xvs_output(LPVOID parameter) {
    helper_xvs_reader* reader = (helper_xvs_reader*)parameter;
    unsigned char      read_buffer[4096];
    unsigned char      line_buffer[HELPER_XVS_LINE_LIMIT];
    DWORD              read_count = 0;
    size_t             line_length = 0;

    reader->stream_ok = 1;
    reader->read_ok = 1;
    while (ReadFile(reader->input, read_buffer, sizeof(read_buffer), &read_count,
                    NULL) &&
           read_count > 0) {
        DWORD index;
        for (index = 0; index < read_count; ++index) {
            if (line_length < sizeof(line_buffer)) {
                line_buffer[line_length++] = read_buffer[index];
            }
            if (read_buffer[index] == '\n' || line_length == sizeof(line_buffer)) {
                if (!helper_write_xvs_output(reader->output_context,
                                             (const char*)line_buffer, line_length)) {
                    reader->stream_ok = 0;
                }
                line_length = 0;
            }
        }
    }
    if (read_count > 0 || GetLastError() != ERROR_BROKEN_PIPE) {
        reader->read_ok = 0;
    }
    if (line_length > 0 &&
        !helper_write_xvs_output(reader->output_context,
                                 (const char*)line_buffer, line_length)) {
        reader->stream_ok = 0;
    }
    return 0;
}

static int helper_stream_xvs_scan(HANDLE output, uint32_t request_id,
                                  const char* source_path, uint32_t flags,
                                  int repair, int* out_scan_result) {
    SECURITY_ATTRIBUTES       security;
    STARTUPINFOA              startup;
    PROCESS_INFORMATION       process;
    HANDLE                    output_read = NULL;
    HANDLE                    output_write = NULL;
    HANDLE                    error_read = NULL;
    HANDLE                    error_write = NULL;
    HANDLE                    error_reader_thread = NULL;
    HANDLE                    null_input = INVALID_HANDLE_VALUE;
    helper_xvs_output_context output_context;
    helper_xvs_reader         error_reader;
    int                       stream_ok = 1;
    int                       read_ok = 1;
    DWORD                     module_length;
    DWORD                     child_exit_code = 1;
    char*                     ansi_source_path = NULL;
    size_t                    ansi_source_length = 0;
    char                      executable_path[MAX_PATH * 2];
    char                      input_directory[HELPER_NAME_LIMIT + 1u];
    char                      command_line[HELPER_NAME_LIMIT * 3 + 128];

    if (!source_path || !out_scan_result)
        return 0;
    *out_scan_result = 1;
    ansi_source_path = helper_convert_text(
        CP_UTF8, CP_ACP, source_path, strlen(source_path), &ansi_source_length);
    if (!ansi_source_path || ansi_source_length == 0)
        goto cleanup;
    module_length =
        GetModuleFileNameA(NULL, executable_path, sizeof(executable_path));
    if (module_length == 0 || module_length >= sizeof(executable_path))
        goto cleanup;
    input_directory[0] = '\0';
    if (repair && !helper_get_parent_directory(ansi_source_path, input_directory,
                                               sizeof(input_directory))) {
        goto cleanup;
    }
    if (snprintf(command_line, sizeof(command_line),
                 "\"%s\" xvs %s \"%s\" --progress 1%s%s%s%s%s%s --depth %u%s%s%s",
                 executable_path, repair ? "repair" : "scan", ansi_source_path,
                 flags & HELPER_XVS_FLAG_NO_DECRUNCH ? " --no-decrunch" : "",
                 flags & HELPER_XVS_FLAG_NO_DEARCHIVE ? " --no-unarchive" : "",
                 flags & HELPER_XVS_FLAG_NO_UNLINK ? " --no-unlink" : "",
                 flags & HELPER_XVS_FLAG_NO_UNDISK ? " --no-undisk" : "",
                 flags & HELPER_XVS_FLAG_DEEP ? " --deep" : "",
                 (!repair && (flags & HELPER_XVS_FLAG_TAG)) ? " --tag" : "",
                 (unsigned)((flags >> 8) & 0xffu),
                 repair ? " --output-dir \"" : "", repair ? input_directory : "",
                 repair ? "\"" : "") >= (int)sizeof(command_line))
        goto cleanup;
    ZeroMemory(&security, sizeof(security));
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    if (!CreatePipe(&output_read, &output_write, &security, 0) ||
        !CreatePipe(&error_read, &error_write, &security, 0) ||
        !SetHandleInformation(output_read, HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(error_read, HANDLE_FLAG_INHERIT, 0))
        goto cleanup;
    null_input = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ, &security,
                             OPEN_EXISTING, 0, NULL);
    if (null_input == INVALID_HANDLE_VALUE)
        goto cleanup;
    ZeroMemory(&startup, sizeof(startup));
    ZeroMemory(&process, sizeof(process));
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = null_input;
    startup.hStdOutput = output_write;
    startup.hStdError = error_write;
    if (!CreateProcessA(NULL, command_line, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                        NULL, NULL, &startup, &process))
        goto cleanup;
    CloseHandle(process.hThread);
    CloseHandle(output_write);
    output_write = NULL;
    CloseHandle(error_write);
    error_write = NULL;
    CloseHandle(null_input);
    null_input = INVALID_HANDLE_VALUE;

    output_context.output = output;
    output_context.request_id = request_id;
    InitializeCriticalSection(&output_context.write_lock);
    error_reader.input = error_read;
    error_reader.output_context = &output_context;
    error_reader.stream_ok = 1;
    error_reader.read_ok = 1;
    error_reader_thread =
        CreateThread(NULL, 0, helper_forward_xvs_output, &error_reader, 0, NULL);
    if (error_reader_thread == NULL) {
        stream_ok = 0;
        TerminateProcess(process.hProcess, 1);
    } else {
        helper_xvs_reader output_reader;
        output_reader.input = output_read;
        output_reader.output_context = &output_context;
        (void)helper_forward_xvs_output(&output_reader);
        stream_ok = output_reader.stream_ok && output_reader.read_ok;
        WaitForSingleObject(error_reader_thread, INFINITE);
        CloseHandle(error_reader_thread);
        error_reader_thread = NULL;
        stream_ok = stream_ok && error_reader.stream_ok && error_reader.read_ok;
    }
    DeleteCriticalSection(&output_context.write_lock);
    WaitForSingleObject(process.hProcess, INFINITE);
    if (!GetExitCodeProcess(process.hProcess, &child_exit_code))
        stream_ok = 0;
    CloseHandle(process.hProcess);
    process.hProcess = NULL;
    *out_scan_result = (int)child_exit_code;
    stream_ok = stream_ok && read_ok;

cleanup:
    if (process.hProcess != NULL) {
        TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hProcess);
    }
    if (null_input != INVALID_HANDLE_VALUE)
        CloseHandle(null_input);
    if (output_read != NULL)
        CloseHandle(output_read);
    if (output_write != NULL)
        CloseHandle(output_write);
    if (error_read != NULL)
        CloseHandle(error_read);
    if (error_write != NULL)
        CloseHandle(error_write);
    if (error_reader_thread != NULL)
        CloseHandle(error_reader_thread);
    free(ansi_source_path);
    return stream_ok;
}

static int helper_read_full(HANDLE handle, void* buffer, DWORD length) {
    DWORD total = 0;
    while (total < length) {
        DWORD read = 0;
        if (!ReadFile(handle, (unsigned char*)buffer + total, length - total,
                      &read, NULL) ||
            read == 0) {
            return 0;
        }
        total += read;
    }
    return 1;
}

static int helper_write_full(HANDLE handle, const void* buffer, DWORD length) {
    DWORD total = 0;
    while (total < length) {
        DWORD written = 0;
        if (!WriteFile(handle, (const unsigned char*)buffer + total,
                       length - total, &written, NULL) ||
            written == 0) {
            return 0;
        }
        total += written;
    }
    return 1;
}

static uint16_t helper_rd16le(const unsigned char* buffer) {
    return (uint16_t)buffer[0] | ((uint16_t)buffer[1] << 8);
}

static uint32_t helper_rd32le(const unsigned char* buffer) {
    return (uint32_t)buffer[0] | ((uint32_t)buffer[1] << 8) |
           ((uint32_t)buffer[2] << 16) | ((uint32_t)buffer[3] << 24);
}

static void helper_wr16le(unsigned char* buffer, uint16_t value) {
    buffer[0] = (unsigned char)value;
    buffer[1] = (unsigned char)(value >> 8);
}

static void helper_wr32le(unsigned char* buffer, uint32_t value) {
    buffer[0] = (unsigned char)value;
    buffer[1] = (unsigned char)(value >> 8);
    buffer[2] = (unsigned char)(value >> 16);
    buffer[3] = (unsigned char)(value >> 24);
}

static int helper_write_response(HANDLE output, uint16_t opcode,
                                 uint32_t request_id, uint32_t status,
                                 uint32_t xad_error, const unsigned char* data,
                                 uint32_t data_length,
                                 uint32_t output_entries) {
    unsigned char header[HELPER_RESPONSE_HEADER_SIZE];
    memcpy(header, "AMIG", 4);
    helper_wr16le(header + 4, HELPER_VERSION);
    helper_wr16le(header + 6, opcode);
    helper_wr32le(header + 8, request_id);
    helper_wr32le(header + 12, status);
    helper_wr32le(header + 16, xad_error);
    helper_wr32le(header + 20, data_length);
    helper_wr32le(header + 24, output_entries);
    if (!helper_write_full(output, header, sizeof(header)))
        return 0;
    return data_length == 0 || helper_write_full(output, data, data_length);
}

int run_helper_stdio_flow(void) {
    HANDLE        input = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE        output = GetStdHandle(STD_OUTPUT_HANDLE);
    unsigned char request[HELPER_REQUEST_HEADER_SIZE];

    if (input == INVALID_HANDLE_VALUE || output == INVALID_HANDLE_VALUE ||
        !m68k_embed_init()) {
        return 1;
    }

    for (;;) {
        uint16_t version;
        uint16_t opcode;
        uint32_t request_id;
        uint32_t flags;
        uint32_t input_length;
        uint16_t name_length;
        char     source_name[HELPER_NAME_LIMIT + 1u];

        if (!helper_read_full(input, request, sizeof(request)))
            break;

        version = helper_rd16le(request + 4);
        opcode = helper_rd16le(request + 6);
        request_id = helper_rd32le(request + 8);
        flags = helper_rd32le(request + 12);
        input_length = helper_rd32le(request + 16);
        name_length = helper_rd16le(request + 20);

        if (memcmp(request, "AMIG", 4) != 0 || version != HELPER_VERSION ||
            name_length > HELPER_NAME_LIMIT || input_length > HELPER_INPUT_LIMIT ||
            helper_rd16le(request + 22) != 0) {
            (void)helper_write_response(output, opcode, request_id,
                                        HELPER_STATUS_PROTOCOL_ERROR, 0, NULL, 0, 0);
            break;
        }
        if (!helper_read_full(input, source_name, name_length))
            break;
        source_name[name_length] = '\0';

        if (opcode == HELPER_OPCODE_SHUTDOWN) {
            if (input_length != 0 ||
                !helper_write_response(output, opcode, request_id, HELPER_STATUS_OK,
                                       0, NULL, 0, 0)) {
                break;
            }
            break;
        }
        if (opcode == HELPER_OPCODE_XVS_SCAN_PATH ||
            opcode == HELPER_OPCODE_XVS_REPAIR_PATH) {
            int      scan_result;
            uint32_t status;
            if (input_length != 0) {
                if (!helper_write_response(output, opcode, request_id,
                                           HELPER_STATUS_PROTOCOL_ERROR, 0, NULL, 0, 0))
                    break;
                continue;
            }
            if (!helper_stream_xvs_scan(output, request_id, source_name, flags,
                                        opcode == HELPER_OPCODE_XVS_REPAIR_PATH,
                                        &scan_result)) {
                scan_result = 1;
            }
            status = scan_result == 0 || scan_result == 3 ? HELPER_STATUS_OK
                                                          : HELPER_STATUS_SCAN_FAILED;
            if (!helper_write_response(output, opcode, request_id, status,
                                       (uint32_t)scan_result, NULL, 0, 0)) {
                break;
            }
            continue;
        }
        if (opcode != HELPER_OPCODE_UNPACK_DISK) {
            if (!helper_write_response(output, opcode, request_id,
                                       HELPER_STATUS_PROTOCOL_ERROR, 0, NULL, 0, 0))
                break;
            break;
        }
        if (input_length == 0 ||
            EMU_FILE_INPUT_ADDR >= m68k_get_usable_memory_limit() ||
            input_length > m68k_get_usable_memory_limit() - EMU_FILE_INPUT_ADDR ||
            !helper_read_full(input, &g_ram[EMU_FILE_INPUT_ADDR], input_length)) {
            if (!helper_write_response(output, opcode, request_id,
                                       HELPER_STATUS_PROTOCOL_ERROR, 0, NULL, 0, 0))
                break;
            continue;
        }

        {
            xad_decrunch_result_t result;
            uint32_t              status = HELPER_STATUS_NOT_RECOGNIZED;
            const unsigned char*  data = NULL;
            uint32_t              data_length = 0;
            if (xad_decrunch_buffer(EMU_FILE_INPUT_ADDR, input_length, source_name,
                                    NULL, 1u, NULL, &result) &&
                result.success && result.used_disk_unarc &&
                result.output_len <= HELPER_OUTPUT_LIMIT &&
                ptr_in_ram_range(result.output_ptr_68k, result.output_len)) {
                status = HELPER_STATUS_OK;
                data = &g_ram[result.output_ptr_68k];
                data_length = result.output_len;
            } else if (result.used_disk_unarc) {
                status = HELPER_STATUS_EXTRACT_FAILED;
            }
            if (!helper_write_response(
                    output, opcode, request_id, status, result.error_code, data,
                    data_length,
                    status == HELPER_STATUS_OK ? result.output_entries : 0)) {
                break;
            }
        }
    }

    exec_close_all_tracked_libraries();
    dos_cleanup_runtime();
    m68k_embed_shutdown();
    return 0;
}