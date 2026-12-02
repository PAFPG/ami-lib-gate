#include "m68k.h"
#include "shim_api.h"

#include <stdint.h>

extern uint8_t* g_ram;

static uint32_t g_mem_oob_warn_count = 0;

static void m68k_mem_trace_oob(const char* op, uint32_t address, uint32_t size,
                               uint32_t value) {
    uint32_t pc = m68k_get_reg(NULL, M68K_REG_PC);
    uint32_t a7 = m68k_get_reg(NULL, M68K_REG_A7);
    if (g_mem_oob_warn_count < 32u) {
        print_trace(
            "[M68K][WARN] %s OOB addr=0x%08X size=%u value=0x%08X "
            "pc=0x%08X a7=0x%08X ram=%u\n",
            op, address, size, value, pc, a7, g_m68k_ram_size_bytes);
    }
    g_mem_oob_warn_count++;
}

unsigned int m68k_read_memory_8(unsigned int address) {
    uint32_t ram_size = g_m68k_ram_size_bytes;
    if (address >= ram_size) {
        m68k_mem_trace_oob("read8", address, 1u, 0u);
        return 0u;
    }
    return g_ram[address];
}

unsigned int m68k_read_memory_16(unsigned int address) {
    uint32_t ram_size = g_m68k_ram_size_bytes;
    if (address >= ram_size || 2u > (ram_size - address)) {
        m68k_mem_trace_oob("read16", address, 2u, 0u);
        return 0u;
    }
    return m68k_mem_rd16be_ptr(&g_ram[address]);
}

unsigned int m68k_read_memory_32(unsigned int address) {
    uint32_t ram_size = g_m68k_ram_size_bytes;
    if (address >= ram_size || 4u > (ram_size - address)) {
        m68k_mem_trace_oob("read32", address, 4u, 0u);
        return 0u;
    }
    return m68k_mem_rd32be_ptr(&g_ram[address]);
}

void m68k_write_memory_8(unsigned int address, unsigned int value) {
    uint32_t ram_size = g_m68k_ram_size_bytes;
    if (address >= ram_size) {
        m68k_mem_trace_oob("write8", address, 1u, value);
        return;
    }
    g_ram[address] = (uint8_t)value;
}

void m68k_write_memory_16(unsigned int address, unsigned int value) {
    uint32_t ram_size = g_m68k_ram_size_bytes;
    if (address >= ram_size || 2u > (ram_size - address)) {
        m68k_mem_trace_oob("write16", address, 2u, value);
        return;
    }
    m68k_mem_wr16be_ptr(&g_ram[address], (uint16_t)value);
}

void m68k_write_memory_32(unsigned int address, unsigned int value) {
    uint32_t ram_size = g_m68k_ram_size_bytes;
    if (address >= ram_size || 4u > (ram_size - address)) {
        m68k_mem_trace_oob("write32", address, 4u, value);
        return;
    }
    m68k_mem_wr32be_ptr(&g_ram[address], (uint32_t)value);
}