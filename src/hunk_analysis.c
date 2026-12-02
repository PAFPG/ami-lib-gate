#include "../include/flow_path_utils.h"
#include "../include/hunk_analysis.h"
#include "../third_party/musashi/m68k.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum
{
    HUNK_NAME = 0x3E8,
    HUNK_CODE = 0x3E9,
    HUNK_DATA = 0x3EA,
    HUNK_BSS = 0x3EB,
    HUNK_RELOC32 = 0x3EC,
    HUNK_SYMBOL = 0x3F0,
    HUNK_DEBUG = 0x3F1,
    HUNK_END = 0x3F2,
    HUNK_HEADER = 0x3F3
};

typedef struct
{
    const uint8_t* data;
    size_t         length;
    size_t         position;
} hunk_reader_t;

typedef struct
{
    unsigned count;
    unsigned shown;
} cpu_requirement_t;

static int read_u32be(hunk_reader_t* reader, uint32_t* out_value) {
    const uint8_t* data;
    if (!reader || reader->position + 4u > reader->length)
        return 0;
    data = &reader->data[reader->position];
    reader->position += 4u;
    if (out_value) {
        *out_value = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
                     ((uint32_t)data[2] << 8) | (uint32_t)data[3];
    }
    return 1;
}

static int skip_bytes(hunk_reader_t* reader, size_t byte_count) {
    if (!reader || byte_count > reader->length - reader->position)
        return 0;
    reader->position += byte_count;
    return 1;
}

static int skip_sized_block(hunk_reader_t* reader) {
    uint32_t words;
    return read_u32be(reader, &words) &&
           words <= (reader->length - reader->position) / 4u &&
           skip_bytes(reader, (size_t)words * 4u);
}

static int skip_reloc32_block(hunk_reader_t* reader) {
    uint32_t count;
    do {
        if (!read_u32be(reader, &count))
            return 0;
        if (count != 0u &&
            (!skip_bytes(reader, 4u) ||
             count > (reader->length - reader->position) / 4u ||
             !skip_bytes(reader, (size_t)count * 4u)))
            return 0;
    } while (count != 0u);
    return 1;
}

static int skip_symbol_block(hunk_reader_t* reader) {
    uint32_t name_words;
    for (;;) {
        if (!read_u32be(reader, &name_words))
            return 0;
        if (name_words == 0u)
            return 1;
        if (name_words > (reader->length - reader->position) / 4u ||
            !skip_bytes(reader, (size_t)name_words * 4u) ||
            !skip_bytes(reader, 4u))
            return 0;
    }
}

static unsigned minimum_cpu_for_opcode(uint16_t opcode) {
    if (m68k_is_valid_instruction(opcode, M68K_CPU_TYPE_68000))
        return 68000u;
    if (m68k_is_valid_instruction(opcode, M68K_CPU_TYPE_68010))
        return 68010u;
    if (m68k_is_valid_instruction(opcode, M68K_CPU_TYPE_68020))
        return 68020u;
    if (m68k_is_valid_instruction(opcode, M68K_CPU_TYPE_68030))
        return 68030u;
    if (m68k_is_valid_instruction(opcode, M68K_CPU_TYPE_68040))
        return 68040u;
    return 0u;
}

static uint16_t read_code_u16be(const uint8_t* code, size_t offset) {
    return (uint16_t)(((uint16_t)code[offset] << 8) |
                      (uint16_t)code[offset + 1u]);
}

static uint32_t read_code_u32be(const uint8_t* code, size_t offset) {
    return ((uint32_t)code[offset] << 24) |
           ((uint32_t)code[offset + 1u] << 16) |
           ((uint32_t)code[offset + 2u] << 8) |
           (uint32_t)code[offset + 3u];
}

static void enqueue_code_offset(size_t target, size_t length,
                                uint8_t* queued, size_t* queue,
                                size_t* queue_count) {
    if (target >= length || (target & 1u) != 0u || queued[target])
        return;
    queued[target] = 1u;
    queue[(*queue_count)++] = target;
}

static int resolve_branch_target(const uint8_t* code, size_t length,
                                 size_t offset, uint16_t opcode,
                                 size_t* out_target) {
    int32_t displacement;
    uint8_t short_displacement = (uint8_t)opcode;

    if (short_displacement == 0u) {
        if (offset + 4u > length)
            return 0;
        displacement = (int16_t)read_code_u16be(code, offset + 2u);
    } else if (short_displacement == 0xFFu) {
        if (offset + 6u > length)
            return 0;
        displacement = (int32_t)read_code_u32be(code, offset + 2u);
    } else {
        displacement = (int8_t)short_displacement;
    }

    if ((int64_t)offset + 2 + displacement < 0)
        return 0;
    *out_target = (size_t)((int64_t)offset + 2 + displacement);
    return *out_target < length;
}

static int resolve_control_target(const uint8_t* code, size_t length,
                                  size_t offset, uint16_t opcode,
                                  size_t* out_target) {
    unsigned ea = opcode & 0x3Fu;
    int64_t  target;

    if (ea == 0x38u) {
        if (offset + 4u > length)
            return 0;
        target = (int16_t)read_code_u16be(code, offset + 2u);
    } else if (ea == 0x39u) {
        if (offset + 6u > length)
            return 0;
        target = (int32_t)read_code_u32be(code, offset + 2u);
    } else if (ea == 0x3Au) {
        if (offset + 4u > length)
            return 0;
        target = (int64_t)offset + 2 +
                 (int16_t)read_code_u16be(code, offset + 2u);
    } else {
        return 0;
    }

    if (target < 0 || (uint64_t)target >= length)
        return 0;
    *out_target = (size_t)target;
    return 1;
}

static int inspect_code(const uint8_t* code, size_t length,
                        size_t file_offset, unsigned* highest_cpu,
                        cpu_requirement_t* cpu_020,
                        cpu_requirement_t* cpu_030,
                        cpu_requirement_t* cpu_040) {
    uint8_t* visited = NULL;
    uint8_t* queued = NULL;
    size_t*  queue = NULL;
    size_t   queue_count = 0u;
    size_t   queue_position = 0u;

    if (length < 2u)
        return 1;
    visited = (uint8_t*)calloc(length, 1u);
    queued = (uint8_t*)calloc(length, 1u);
    queue = (size_t*)malloc(((length / 2u) + 1u) * sizeof(*queue));
    if (!visited || !queued || !queue) {
        free(visited);
        free(queued);
        free(queue);
        return 0;
    }
    enqueue_code_offset(0u, length, queued, queue, &queue_count);

    while (queue_position < queue_count) {
        size_t offset = queue[queue_position++];
        while (offset + 2u <= length && !visited[offset]) {
            size_t             next_offset;
            size_t             target;
            uint16_t           opcode = (uint16_t)(((uint16_t)code[offset] << 8) |
                                         (uint16_t)code[offset + 1u]);
            unsigned           instruction_cpu = minimum_cpu_for_opcode(opcode);
            unsigned           instruction_length;
            char               disassembly[256];
            cpu_requirement_t* requirement = NULL;

            visited[offset] = 1u;
            disassembly[0] = 0;
            instruction_length = m68k_disassemble_raw(
                                     disassembly, (unsigned)offset, &code[offset], &code[offset],
                                     M68K_CPU_TYPE_68040) &
                                 0xFFFFu;
            if (instruction_length < 2u || (instruction_length & 1u) != 0u ||
                instruction_length > length - offset)
                instruction_length = 2u;

            if (instruction_cpu >= 68040u)
                requirement = cpu_040;
            else if (instruction_cpu >= 68030u)
                requirement = cpu_030;
            else if (instruction_cpu >= 68020u)
                requirement = cpu_020;
            if (requirement) {
                requirement->count++;
                if (requirement->shown < 8u) {
                    printf("  - %u at file+0x%08X: %s\n", instruction_cpu,
                           (unsigned)(file_offset + offset),
                           disassembly[0] ? disassembly : "<undecoded>");
                    requirement->shown++;
                }
                if (instruction_cpu > *highest_cpu)
                    *highest_cpu = instruction_cpu;
            }
            next_offset = offset + instruction_length;

            if ((opcode & 0xF000u) == 0x6000u) {
                unsigned condition = (opcode >> 8) & 0xFu;
                if (resolve_branch_target(code, length, offset, opcode, &target))
                    enqueue_code_offset(target, length, queued, queue, &queue_count);
                if (condition == 0u) /* BRA */
                    break;
            } else if ((opcode & 0xF0F8u) == 0x50C8u) { /* DBcc */
                if (offset + 4u <= length) {
                    int32_t displacement =
                        (int16_t)read_code_u16be(code, offset + 2u);
                    int64_t branch_target = (int64_t)offset + 2 + displacement;
                    if (branch_target >= 0)
                        enqueue_code_offset((size_t)branch_target, length, queued, queue,
                                            &queue_count);
                }
            } else if ((opcode & 0xFFC0u) == 0x4E80u) { /* JSR */
                if (resolve_control_target(code, length, offset, opcode, &target))
                    enqueue_code_offset(target, length, queued, queue, &queue_count);
            } else if ((opcode & 0xFFC0u) == 0x4EC0u) { /* JMP */
                if (resolve_control_target(code, length, offset, opcode, &target))
                    enqueue_code_offset(target, length, queued, queue, &queue_count);
                break;
            } else if (opcode == 0x4E72u || opcode == 0x4E73u ||
                       opcode == 0x4E74u || opcode == 0x4E75u ||
                       opcode == 0x4E77u || opcode == 0x4AFCu) {
                break;
            }

            offset = next_offset;
        }
    }

    free(visited);
    free(queued);
    free(queue);
    return 1;
}

int hunk_report_cpu_requirements(const char* path) {
    uint8_t*          data = NULL;
    size_t            length = 0u;
    hunk_reader_t     reader;
    uint32_t          type;
    uint32_t          table_size;
    uint32_t          first;
    uint32_t          last;
    uint32_t          segment_count;
    uint32_t          segment_index = 0u;
    unsigned          highest_cpu = 68000u;
    cpu_requirement_t cpu_020 = {0u, 0u};
    cpu_requirement_t cpu_030 = {0u, 0u};
    cpu_requirement_t cpu_040 = {0u, 0u};
    int               result = 1;

    if (!flow_read_host_file(path, &data, &length)) {
        fprintf(stderr, "[xfd] cannot read CPU-check input: %s\n", path);
        return 1;
    }
    reader.data = data;
    reader.length = length;
    reader.position = 0u;
    if (!read_u32be(&reader, &type) || type != HUNK_HEADER) {
        fprintf(stderr, "[xfd] CPU check requires a HUNK_HEADER executable: %s\n",
                path);
        goto cleanup;
    }
    do {
        if (!read_u32be(&reader, &type) ||
            (type != 0u &&
             (type > (reader.length - reader.position) / 4u ||
              !skip_bytes(&reader, (size_t)type * 4u))))
            goto malformed;
    } while (type != 0u);
    if (!read_u32be(&reader, &table_size) || !read_u32be(&reader, &first) ||
        !read_u32be(&reader, &last) || last < first)
        goto malformed;
    segment_count = last - first + 1u;
    if (table_size < segment_count ||
        table_size > (reader.length - reader.position) / 4u ||
        !skip_bytes(&reader, (size_t)table_size * 4u))
        goto malformed;

    printf("[xfd] CPU opcode check: %s\n", path);
    while (reader.position < reader.length && segment_index < segment_count) {
        if (!read_u32be(&reader, &type))
            break;
        if (type == HUNK_NAME || type == HUNK_DEBUG) {
            if (!skip_sized_block(&reader))
                goto malformed;
            continue;
        }
        if (type == HUNK_CODE || type == HUNK_DATA || type == HUNK_BSS) {
            uint32_t words;
            size_t   payload_offset;
            size_t   payload_length;
            if (!read_u32be(&reader, &words) ||
                words > (reader.length - reader.position) / 4u)
                goto malformed;
            payload_offset = reader.position;
            payload_length = (size_t)words * 4u;
            if (type != HUNK_BSS) {
                if (!skip_bytes(&reader, payload_length))
                    goto malformed;
                if (type == HUNK_CODE &&
                    !inspect_code(&data[payload_offset], payload_length,
                                  payload_offset, &highest_cpu, &cpu_020, &cpu_030,
                                  &cpu_040)) {
                    fprintf(stderr, "[xfd] CPU check ran out of memory\n");
                    goto cleanup;
                }
            }
            continue;
        }
        if (type == HUNK_RELOC32) {
            if (!skip_reloc32_block(&reader))
                goto malformed;
            continue;
        }
        if (type == HUNK_SYMBOL) {
            if (!skip_symbol_block(&reader))
                goto malformed;
            continue;
        }
        if (type == HUNK_END) {
            segment_index++;
            continue;
        }
        fprintf(stderr, "[xfd] CPU check does not support hunk block 0x%X\n",
                (unsigned)type);
        goto cleanup;
    }
    if (segment_index != segment_count)
        goto malformed;

    printf("[xfd] highest reachable CPU opcode class: %u\n", highest_cpu);
    printf("[xfd] reachable opcode counts: 68020=%u, 68030=%u, 68040=%u\n",
           cpu_020.count, cpu_030.count, cpu_040.count);
    printf(
        "[xfd] note: control-flow analysis filters inline data but may miss "
        "indirect call or jump targets\n");
    result = 0;
    goto cleanup;

malformed:
    fprintf(stderr, "[xfd] malformed or truncated executable: %s\n", path);
cleanup:
    free(data);
    return result;
}