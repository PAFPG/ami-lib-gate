#include "bridge_utils.h"
#include "flow_path_utils.h"
#include "shim_api.h"

#include <stdint.h>
#include <string.h>

int32_t svc_openlibrary(uint32_t name_68k, uint32_t ver);

uint32_t        g_idm_base = 0;
static uint32_t g_idm_info_ptr = 0;

static int idm_call_lvo(int32_t lvo, uint32_t d0, uint32_t d1,
                        uint32_t d6, uint32_t a0, uint32_t a1,
                        uint32_t* out_d0, uint32_t* out_a0) {
    uint32_t target;
    unsigned max_steps;

    if (out_d0)
        *out_d0 = 0;
    if (out_a0)
        *out_a0 = 0;
    if (!g_idm_base)
        return 0;

    target = (uint32_t)((int32_t)g_idm_base + lvo);
    if (!ptr_in_ram_range(target, 2u))
        return 0;

    max_steps = bridge_steps_from_override_or_steps(
        g_max_cycles_override, BRIDGE_MAX_STEPS_FILEID,
        BRIDGE_CYCLES_PER_STEP_DEFAULT);
    {
        return bridge_call_abs_with_regs_d6(
            EXEC_TRAMPOLINE_ABS_CALL, EXEC_CALL_SP_OTHER, max_steps,
            BRIDGE_CYCLES_PER_STEP_DEFAULT, target, d0, d1, d6, a0, a1,
            g_idm_base, out_d0, out_a0);
    }
}

int idm_init_library(void) {
    uint32_t name_ptr;
    int32_t  base;
    uint16_t version = 0;
    uint16_t revision = 0;

    if (g_idm_base)
        return 1;

    name_ptr = write_68k_cstr_limited(HOST_SCRATCH_AUX_LIB_NAME,
                                      HOST_SCRATCH_AUX_LIB_NAME_CAPACITY,
                                      "Idm.library");
    base = svc_openlibrary(name_ptr, 1u);
    if (base <= 0)
        return 0;

    g_idm_base = (uint32_t)base;
    if (m68k_lib_get_version_from_base(g_idm_base, &version, &revision) &&
        version < 1u) {
        print_trace("[Idm] library version %u.%u is too old\n",
                    (unsigned)version, (unsigned)revision);
        return 0;
    }
    print_trace("[Idm] Idm.library ready, base=0x%08X version=%u.%u\n",
                g_idm_base, (unsigned)version, (unsigned)revision);
    return 1;
}

static int idm_ensure_info(void) {
    if (g_idm_info_ptr)
        return ptr_in_ram_range(g_idm_info_ptr, IDM_INFO_SIZE);

    if (!idm_call_lvo(IDM_LVO_ALLOC_INFO, 0, 0, 0, 0, 0,
                      &g_idm_info_ptr, NULL)) {
        return 0;
    }
    if (!g_idm_info_ptr ||
        !ptr_in_ram_range(g_idm_info_ptr, IDM_INFO_SIZE)) {
        g_idm_info_ptr = 0;
        return 0;
    }
    return 1;
}

void idm_cleanup(void) {
    if (!g_idm_info_ptr)
        return;

    if (!idm_call_lvo(IDM_LVO_FREE_INFO, 0, 0, 0, g_idm_info_ptr, 0,
                      NULL, NULL)) {
        print_trace("[Idm] free info call did not return\n");
    }
    g_idm_info_ptr = 0;
}

static void idm_read_description(uint32_t info_ptr, char* out,
                                 size_t out_size) {
    uint32_t description_ptr;

    if (!out || out_size == 0u) {
        return;
    }
    out[0] = 0;
    if (!ptr_in_ram_range(info_ptr, IDM_INFO_SIZE))
        return;

    description_ptr =
        m68k_mem_rd32be_at(info_ptr + IDM_INFO_DESCRIPTION_OFF);
    if (ptr_in_ram_range(description_ptr, 1u))
        read_68k_cstr_safe(description_ptr, out, out_size);
    if (!out[0]) {
        read_68k_cstr_safe(info_ptr + IDM_INFO_INLINE_DESCRIPTION_OFF, out,
                           out_size);
    }
}

static int idm_copy_result(idm_result_t* out) {
    if (!out || !g_idm_info_ptr ||
        !ptr_in_ram_range(g_idm_info_ptr, IDM_INFO_SIZE) ||
        m68k_mem_rd32be_at(g_idm_info_ptr) != IDM_INFO_MARKER) {
        return 0;
    }

    out->result_code =
        (int32_t)m68k_mem_rd16be_at(g_idm_info_ptr + IDM_INFO_STATUS_OFF);
    idm_read_description(g_idm_info_ptr, out->description,
                         sizeof(out->description));
    return 1;
}

int idm_identify_from_buffer(const char* path, idm_result_t* out) {
    unsigned char input_buffer[IDM_IDENTIFY_BUFFER_SIZE];
    size_t        bytes_read;

    if (!out)
        return 0;
    memset(out, 0, sizeof(*out));
    out->result_code = IDM_BRIDGE_ERROR;

    if (!path || !path[0] || !idm_init_library())
        return 0;
    if (!idm_ensure_info() ||
        !ptr_in_ram_range(EMU_FILE_INPUT_ADDR, IDM_IDENTIFY_BUFFER_SIZE) ||
        (EMU_FILE_INPUT_ADDR & 1u) != 0u) {
        out->result_code = -4;
        return 0;
    }

    if (!flow_read_host_file_prefix(path, input_buffer, sizeof(input_buffer),
                                    &bytes_read)) {
        out->result_code = -3;
        strcpy(out->description, "can't open file");
        return 1;
    }

    memcpy(&g_ram[EMU_FILE_INPUT_ADDR], input_buffer, bytes_read);
    if (!idm_call_lvo(IDM_LVO_IDENTIFY, (uint32_t)bytes_read, 0, 0,
                      g_idm_info_ptr, EMU_FILE_INPUT_ADDR, NULL, NULL)) {
        out->result_code = IDM_BRIDGE_ERROR;
        return 0;
    }

    if (!idm_copy_result(out)) {
        out->result_code = IDM_BRIDGE_ERROR;
        return 0;
    }
    return 1;
}

int idm_get_type_list(idm_type_info_t* out, size_t capacity,
                      size_t* out_count) {
    uint32_t list_object = 0;
    uint32_t list_ptr;
    uint32_t node_ptr;
    uint32_t type_count;
    size_t   index;
    int      returned;

    if (out_count)
        *out_count = 0;
    if (!idm_init_library())
        return 0;

    returned = idm_call_lvo(IDM_LVO_GET_TYPE_LIST, 0, 0, 0, 0, 0,
                            &list_object, NULL);
    if (!returned || !list_object || !ptr_in_ram_range(list_object, 0x10u))
        return 0;

    type_count = m68k_mem_rd32be_at(list_object + 8u);
    if (type_count > IDM_MAX_TYPES ||
        (out && capacity < (size_t)type_count)) {
        (void)idm_call_lvo(IDM_LVO_FREE_TYPE_LIST, 0, 0, 0, list_object, 0,
                           NULL, NULL);
        return 0;
    }
    if (!out) {
        if (out_count)
            *out_count = (size_t)type_count;
        (void)idm_call_lvo(IDM_LVO_FREE_TYPE_LIST, 0, 0, 0, list_object, 0,
                           NULL, NULL);
        return 1;
    }

    list_ptr = m68k_mem_rd32be_at(list_object + 0x0Cu);
    if (!ptr_in_ram_range(list_ptr, 4u)) {
        (void)idm_call_lvo(IDM_LVO_FREE_TYPE_LIST, 0, 0, 0, list_object, 0,
                           NULL, NULL);
        return 0;
    }
    node_ptr = m68k_mem_rd32be_at(list_ptr);

    for (index = 0; index < (size_t)type_count; index++) {
        uint32_t description_ptr;

        if (!ptr_in_ram_range(node_ptr, 0x0Eu)) {
            (void)idm_call_lvo(IDM_LVO_FREE_TYPE_LIST, 0, 0, 0, list_object, 0,
                               NULL, NULL);
            return 0;
        }
        out[index].index = (unsigned)index + 1u;
        description_ptr = m68k_mem_rd32be_at(node_ptr + 0x0Au);
        if (ptr_in_ram_range(description_ptr, 1u))
            read_68k_cstr_safe(description_ptr, out[index].description,
                               sizeof(out[index].description));
        else
            out[index].description[0] = 0;
        node_ptr = m68k_mem_rd32be_at(node_ptr);
    }

    if (out_count)
        *out_count = (size_t)type_count;
    (void)idm_call_lvo(IDM_LVO_FREE_TYPE_LIST, 0, 0, 0, list_object, 0,
                       NULL, NULL);
    return 1;
}
