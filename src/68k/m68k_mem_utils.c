#include "shim_api.h"

static uint32_t m68k_low_usable_end(void) {
    uint32_t ram_size = m68k_get_ram_size_bytes();
    return (ram_size < AMIGA_CHIP_RAM_END) ? ram_size : AMIGA_CHIP_RAM_END;
}

uint32_t m68k_get_usable_memory_limit(void) {
    return m68k_get_ram_size_bytes();
}

uint32_t m68k_get_heap_base(void) {
    uint32_t ram_size = m68k_get_ram_size_bytes();

    if (ram_size <= AMIGA_CHIP_RAM_END)
        return HEAP_LOW_BASE;
    if (ram_size <= AMIGA_PRIMARY_AUTOCONFIG_BASE)
        return AMIGA_CHIP_RAM_END;
    return HEAP_BASE;
}

uint32_t m68k_get_heap_end(void) {
    uint32_t ram_size = m68k_get_ram_size_bytes();
    uint32_t heap_end = HEAP_BASE + HEAP_SIZE;

    if (ram_size <= AMIGA_CHIP_RAM_END)
        return ram_size < EXEC_CALL_SP_XVS ? ram_size : EXEC_CALL_SP_XVS;
    if (ram_size <= AMIGA_PRIMARY_AUTOCONFIG_BASE)
        return ram_size;
    return ram_size < heap_end ? ram_size : heap_end;
}

int m68k_is_heap_address(uint32_t addr) {
    return addr >= m68k_get_heap_base() && addr < m68k_get_heap_end();
}

uint16_t m68k_mem_rd16be_at(uint32_t addr) {
    return (uint16_t)(((uint16_t)g_ram[addr] << 8) | (uint16_t)g_ram[addr + 1]);
}

uint32_t m68k_mem_rd32be_at(uint32_t addr) {
    return ((uint32_t)g_ram[addr] << 24) | ((uint32_t)g_ram[addr + 1] << 16) |
           ((uint32_t)g_ram[addr + 2] << 8) | (uint32_t)g_ram[addr + 3];
}

void m68k_mem_wr16be_at(uint32_t addr, uint16_t value) {
    g_ram[addr + 0] = (uint8_t)(value >> 8);
    g_ram[addr + 1] = (uint8_t)value;
}

void m68k_mem_wr32be_at(uint32_t addr, uint32_t value) {
    g_ram[addr + 0] = (uint8_t)(value >> 24);
    g_ram[addr + 1] = (uint8_t)(value >> 16);
    g_ram[addr + 2] = (uint8_t)(value >> 8);
    g_ram[addr + 3] = (uint8_t)value;
}

uint16_t m68k_mem_rd16be_ptr(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

uint32_t m68k_mem_rd32be_ptr(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

void m68k_mem_wr16be_ptr(uint8_t* p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

void m68k_mem_wr32be_ptr(uint8_t* p, uint32_t value) {
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

uint32_t write_68k_cstr_limited(uint32_t addr, uint32_t capacity,
                                const char* text) {
    size_t i = 0;

    if (!text || capacity == 0u)
        return 0;
    while (i < capacity && text[i])
        i++;
    if (i >= capacity || !ptr_in_ram_range(addr, (uint32_t)i + 1u))
        return 0;

    for (i = 0; text[i]; i++) {
        g_ram[addr + (uint32_t)i] = (uint8_t)text[i];
    }
    g_ram[addr + (uint32_t)i] = 0;
    return addr;
}

int ptr_in_ram_range(uint32_t ptr, uint32_t size) {
    return m68k_is_legal_memory_range(ptr, size);
}

int m68k_is_legal_memory_range(uint32_t ptr, uint32_t size) {
    uint32_t low_end;
    uint32_t high_end;

    if (ptr == 0 || ptr >= RAM_SIZE)
        return 0;
    if (size > (RAM_SIZE - ptr))
        return 0;

    if (RAM_SIZE <= AMIGA_PRIMARY_AUTOCONFIG_BASE)
        return 1;

    low_end = m68k_low_usable_end();
    if (ptr < low_end)
        return size <= (low_end - ptr);

    high_end = m68k_get_usable_memory_limit();
    if (ptr < AMIGA_PRIMARY_AUTOCONFIG_BASE || ptr >= high_end)
        return 0;

    return size <= (high_end - ptr);
}

int m68k_lib_get_version_from_base(uint32_t base, uint16_t* out_ver,
                                   uint16_t* out_rev) {
    const uint32_t LIB_VERSION_OFF = 20;
    const uint32_t LIB_REVISION_OFF = 22;
    if (!ptr_in_ram_range(base + LIB_VERSION_OFF, 2) ||
        !ptr_in_ram_range(base + LIB_REVISION_OFF, 2)) {
        return 0;
    }
    if (out_ver)
        *out_ver = m68k_mem_rd16be_at(base + LIB_VERSION_OFF);
    if (out_rev)
        *out_rev = m68k_mem_rd16be_at(base + LIB_REVISION_OFF);
    return 1;
}

int m68k_lib_get_id_string_from_base(uint32_t base, char* out,
                                     size_t out_size) {
    const uint32_t LIB_IDSTRING_OFF = 24;
    uint32_t       id_ptr;

    if (!out || out_size == 0)
        return 0;
    out[0] = 0;

    if (!ptr_in_ram_range(base + LIB_IDSTRING_OFF, 4)) {
        return 0;
    }

    id_ptr = m68k_mem_rd32be_at(base + LIB_IDSTRING_OFF);
    if (!ptr_in_ram_range(id_ptr, 1)) {
        return 0;
    }

    read_68k_cstr_safe(id_ptr, out, out_size);
    return out[0] ? 1 : 0;
}

void read_68k_cstr_safe(uint32_t addr, char* out, size_t out_size) {
    size_t i = 0;
    if (out_size == 0)
        return;
    out[0] = 0;
    if (addr == 0 || addr >= RAM_SIZE)
        return;
    while (i + 1 < out_size && (addr + (uint32_t)i) < RAM_SIZE) {
        uint8_t c = g_ram[addr + (uint32_t)i];
        if (c == 0)
            break;
        out[i++] = (char)c;
    }
    out[i] = 0;
}

unsigned int m68k_read_disassembler_8(unsigned int address) {
    if (address >= RAM_SIZE)
        return 0;
    return g_ram[address];
}

unsigned int m68k_read_disassembler_16(unsigned int address) {
    if (address + 1 >= RAM_SIZE)
        return 0;
    return m68k_mem_rd16be_at(address);
}

unsigned int m68k_read_disassembler_32(unsigned int address) {
    if (address + 3 >= RAM_SIZE)
        return 0;
    return m68k_mem_rd32be_at(address);
}
