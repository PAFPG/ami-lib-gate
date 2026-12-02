#include "bridge_utils.h"
#include "flow_path_utils.h"
#include "shim_api.h"

#include <stdint.h>
#include <string.h>

int32_t svc_openlibrary(uint32_t name_68k, uint32_t ver);
int32_t svc_allocmem(uint32_t size, uint32_t flags);
int32_t svc_freemem(uint32_t addr);

uint32_t        g_fileid_base = 0;
static uint32_t g_fileid_info_ptr = 0;

static int fileid_call_lvo(int32_t lvo, uint32_t d0, uint32_t d1,
                           uint32_t a0, uint32_t a1, uint32_t* out_d0,
                           uint32_t* out_a0) {
    uint32_t target;
    unsigned max_steps;

    if (out_d0)
        *out_d0 = 0;
    if (out_a0)
        *out_a0 = 0;
    if (!g_fileid_base)
        return 0;

    target = (uint32_t)((int32_t)g_fileid_base + lvo);
    if (!ptr_in_ram_range(target, 2u))
        return 0;

    max_steps = bridge_steps_from_override_or_steps(
        g_max_cycles_override, BRIDGE_MAX_STEPS_FILEID,
        BRIDGE_CYCLES_PER_STEP_DEFAULT);
    return bridge_call_abs_with_regs_ex(
        EXEC_TRAMPOLINE_ABS_CALL, EXEC_CALL_SP_OTHER, max_steps,
        BRIDGE_CYCLES_PER_STEP_DEFAULT, target, d0, d1, a0, a1, g_fileid_base,
        out_d0, out_a0);
}

int fileid_init_library(void) {
    uint32_t name_ptr;
    int32_t  base;
    uint16_t version = 0;
    uint16_t revision = 0;

    if (g_fileid_base)
        return 1;

    name_ptr = write_68k_cstr_limited(
        HOST_SCRATCH_AUX_LIB_NAME, HOST_SCRATCH_AUX_LIB_NAME_CAPACITY,
        "FileID.library");
    base = svc_openlibrary(name_ptr, 7u);
    if (base <= 0)
        return 0;

    g_fileid_base = (uint32_t)base;
    if (m68k_lib_get_version_from_base(g_fileid_base, &version, &revision) &&
        version < 7u) {
        print_trace("[FileID] library version %u.%u is too old\n",
                    (unsigned)version, (unsigned)revision);
        return 0;
    }
    print_trace("[FileID] FileID.library ready, base=0x%08X version=%u.%u\n",
                g_fileid_base, (unsigned)version, (unsigned)revision);
    return 1;
}

static int fileid_ensure_info(void) {
    if (g_fileid_info_ptr)
        return ptr_in_ram_range(g_fileid_info_ptr, FILEID_FILEINFO_SIZE);

    if (!fileid_call_lvo(FILEID_LVO_ALLOC_FILE_INFO, 0, 0, 0, 0,
                         &g_fileid_info_ptr, NULL)) {
        return 0;
    }
    if (!g_fileid_info_ptr ||
        !ptr_in_ram_range(g_fileid_info_ptr, FILEID_FILEINFO_SIZE)) {
        g_fileid_info_ptr = 0;
        return 0;
    }
    return 1;
}

void fileid_cleanup(void) {
    if (!g_fileid_info_ptr)
        return;

    if (!fileid_call_lvo(FILEID_LVO_FREE_FILE_INFO, 0, 0, 0,
                         g_fileid_info_ptr, NULL, NULL)) {
        print_trace("[FileID] FIFreeFileInfo call did not return\n");
    }
    g_fileid_info_ptr = 0;
}

static void fileid_copy_info_result(fileid_result_t* out,
                                    int32_t          result_code) {
    uint32_t description_ptr;

    if (!out || !g_fileid_info_ptr)
        return;

    out->result_code = result_code;
    out->id = m68k_mem_rd16be_at(g_fileid_info_ptr + FILEID_FILEINFO_ID_OFF);
    out->global_file_class =
        m68k_mem_rd16be_at(g_fileid_info_ptr + FILEID_FILEINFO_GLOBAL_CLASS_OFF);
    description_ptr =
        m68k_mem_rd32be_at(g_fileid_info_ptr + FILEID_FILEINFO_DESCRIPTION_OFF);
    read_68k_cstr_safe(description_ptr, out->description,
                       sizeof(out->description));
}

int fileid_identify_from_name(const char* name, fileid_result_t* out) {
    uint32_t name_ptr = 0;
    uint32_t ret_d0 = 0;
    size_t   name_len;
    int      completed = 0;

    if (!out)
        return 0;
    memset(out, 0, sizeof(*out));
    out->result_code = FILEID_BRIDGE_ERROR;

    if (!name || !name[0] || !fileid_init_library())
        return 0;

    if (!fileid_ensure_info()) {
        out->result_code = -4;
        return 0;
    }
    if (!g_fileid_info_ptr ||
        !ptr_in_ram_range(g_fileid_info_ptr, FILEID_FILEINFO_SIZE)) {
        out->result_code = FILEID_BRIDGE_ERROR;
        return 0;
    }

    name_len = strlen(name);
    if (name_len >= (size_t)0xFFFFFFFFu) {
        out->result_code = FILEID_BRIDGE_ERROR;
        goto cleanup;
    }
    name_ptr = (uint32_t)svc_allocmem((uint32_t)name_len + 1u, 0x10001u);
    if (!name_ptr || !ptr_in_ram_range(name_ptr, (uint32_t)name_len + 1u)) {
        out->result_code = -4;
        goto cleanup;
    }
    memcpy(&g_ram[name_ptr], name, name_len + 1u);

    if (!fileid_call_lvo(FILEID_LVO_IDENTIFY_FROM_NAME, 0, name_ptr, 0,
                         g_fileid_info_ptr, &ret_d0, NULL)) {
        out->result_code = FILEID_BRIDGE_ERROR;
        goto cleanup;
    }

    out->result_code = (int32_t)ret_d0;
    fileid_copy_info_result(out, out->result_code);
    completed = 1;

cleanup:
    if (name_ptr)
        (void)svc_freemem(name_ptr);
    return completed;
}

int fileid_identify_from_buffer(const char* path, fileid_result_t* out) {
    size_t        bytes_read;
    unsigned char input_buffer[FILEID_IDENTIFY_BUFFER_SIZE];

    if (!out)
        return 0;
    memset(out, 0, sizeof(*out));
    out->result_code = FILEID_BRIDGE_ERROR;

    if (!path || !path[0] || !fileid_init_library())
        return 0;
    if (!fileid_ensure_info() ||
        !ptr_in_ram_range(EMU_FILE_INPUT_ADDR, FILEID_IDENTIFY_BUFFER_SIZE) ||
        (EMU_FILE_INPUT_ADDR & 1u) != 0u) {
        out->result_code = -4;
        return 0;
    }

    if (!flow_read_host_file_prefix(path, input_buffer,
                                    sizeof(input_buffer), &bytes_read)) {
        out->result_code = -3;
        strcpy(out->description, "can't open file");
        return 1;
    }

    memcpy(&g_ram[EMU_FILE_INPUT_ADDR], input_buffer, bytes_read);
    if (!fileid_call_lvo(FILEID_LVO_IDENTIFY, 0, 0, EMU_FILE_INPUT_ADDR,
                         g_fileid_info_ptr, NULL, NULL)) {
        out->result_code = FILEID_BRIDGE_ERROR;
        return 0;
    }

    fileid_copy_info_result(out, 0);
    return 1;
}

int fileid_get_high_id(int32_t* out_high_id) {
    uint32_t result = 0;

    if (!out_high_id || !fileid_init_library())
        return 0;
    if (!fileid_call_lvo(FILEID_LVO_GET_HIGH_ID, 0, 0, 0, 0, &result, NULL))
        return 0;

    *out_high_id = (int32_t)result;
    return 1;
}

int fileid_get_id_string(int32_t id, char* out, size_t out_size) {
    uint32_t description_ptr = 0;

    if (!out || out_size == 0u || !fileid_init_library())
        return 0;
    out[0] = 0;

    if (!fileid_call_lvo(FILEID_LVO_GET_ID_STRING, (uint32_t)id, 0, 0, 0,
                         &description_ptr, NULL)) {
        return 0;
    }
    if (description_ptr)
        read_68k_cstr_safe(description_ptr, out, out_size);
    return 1;
}
