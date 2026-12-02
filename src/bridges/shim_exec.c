#include "host_platform.h"
#include "bridge_utils.h"
#include "flow_output_utils.h"
#include "flow_path_utils.h"
#include "m68k.h"
#include "shim_api.h"

#include <stdio.h>
#include <string.h>

extern uint32_t g_xvs_base;
extern uint32_t g_xfdmaster_base;
extern uint32_t g_xpkmaster_base;
extern uint32_t g_last_added_library_base;
int32_t         svc_allocmem(uint32_t size, uint32_t flags);
int32_t         svc_freemem(uint32_t addr);
int32_t         svc_openlibrary(uint32_t name_68k, uint32_t ver);
int32_t         svc_closelibrary(uint32_t lib_base);
int32_t         svc_expungelibrary(uint32_t lib_base);
int32_t         svc_extfunclibrary(uint32_t lib_base);

uint32_t g_openlibrary_calls = 0;
uint32_t g_openlibrary_success = 0;
uint32_t g_last_alloc_addr = 0;

static uint32_t heap_ptr = HEAP_BASE;
static uint32_t heap_high_top = 0;

typedef struct
{
    uint32_t addr;
    uint32_t size;
} heap_alloc_entry_t;

typedef struct
{
    uint32_t addr;
    uint32_t size;
} heap_free_block_t;

typedef struct
{
    uint32_t addr;
    uint32_t mem_flags;
    uint32_t puddle_size;
    uint32_t thresh_size;
} private_pool_entry_t;

typedef struct
{
    uint32_t pool_addr;
    uint32_t addr;
    uint32_t size;
} private_pool_alloc_entry_t;

enum
{
    SHIM_HEAP_MAX_ALLOCS = 4096,
    SHIM_HEAP_MAX_FREE_BLOCKS = 4096,
    SHIM_MAX_PRIVATE_POOLS = 128,
    SHIM_MAX_PRIVATE_POOL_ALLOCS = 4096,
    PRIVATE_POOL_HEADER_SIZE = 32
};

static heap_alloc_entry_t   g_heap_allocs[SHIM_HEAP_MAX_ALLOCS];
static heap_free_block_t    g_heap_free_blocks[SHIM_HEAP_MAX_FREE_BLOCKS];
static uint32_t             g_heap_alloc_count = 0;
static uint32_t             g_heap_free_count = 0;
static private_pool_entry_t g_private_pools[SHIM_MAX_PRIVATE_POOLS];
static private_pool_alloc_entry_t
                g_private_pool_allocs[SHIM_MAX_PRIVATE_POOL_ALLOCS];
static uint32_t g_private_pool_count = 0;
static uint32_t g_private_pool_alloc_count = 0;

typedef struct
{
    uint32_t addr;
    uint32_t size;
    char     owner[48];
} heap_guard_region_t;

enum
{
    SHIM_HEAP_MAX_GUARDS = 128
};

static heap_guard_region_t g_heap_guard_regions[SHIM_HEAP_MAX_GUARDS];
static uint32_t            g_heap_guard_count = 0;

typedef struct
{
    char     name[96];
    uint32_t base;
    int      compatibility_no_close;
} loaded_library_t;

static loaded_library_t g_loaded_libraries[64];
static uint32_t         g_loaded_libraries_count = 0;
static int              g_opening_xpkmaster = 0;
static int              g_openlibrary_failure_reporting_enabled = 1;

typedef struct
{
    uint32_t base;
    uint32_t open_count;
} tracked_open_library_t;

enum
{
    SHIM_MAX_TRACKED_LIBRARIES = 256
};

static tracked_open_library_t
                g_tracked_open_libraries[SHIM_MAX_TRACKED_LIBRARIES];
static uint32_t g_tracked_open_libraries_count = 0;

static int     shim_call_library_reserved_lvo(uint32_t lib_base, int32_t lvo,
                                              const char* label, uint32_t* out_d0,
                                              uint32_t* out_a0);
static int32_t shim_svc_allocmem_internal(uint32_t size, uint32_t flags,
                                          int         allow_free_list,
                                          const char* label);
static void    report_openlibrary_failure(const char* name);

static int shim_find_tracked_library_index(uint32_t base) {
    uint32_t i;
    for (i = 0; i < g_tracked_open_libraries_count; i++) {
        if (g_tracked_open_libraries[i].base == base)
            return (int)i;
    }
    return -1;
}

static void shim_track_library_open(uint32_t base) {
    int idx;
    if (base == 0)
        return;
    idx = shim_find_tracked_library_index(base);
    if (idx >= 0) {
        if (g_tracked_open_libraries[(uint32_t)idx].open_count < 0xFFFFFFFFu) {
            g_tracked_open_libraries[(uint32_t)idx].open_count++;
        }
        return;
    }
    if (g_tracked_open_libraries_count >= SHIM_MAX_TRACKED_LIBRARIES) {
        print_trace(
            "[Exec] OpenLibrary tracking table full, base=0x%08X not tracked\n",
            base);
        return;
    }
    g_tracked_open_libraries[g_tracked_open_libraries_count].base = base;
    g_tracked_open_libraries[g_tracked_open_libraries_count].open_count = 1u;
    g_tracked_open_libraries_count++;
}

static uint32_t shim_track_library_close(uint32_t base) {
    int idx;
    if (base == 0)
        return 0xFFFFFFFFu;
    idx = shim_find_tracked_library_index(base);
    if (idx < 0)
        return 0xFFFFFFFFu;

    if (g_tracked_open_libraries[(uint32_t)idx].open_count > 0u) {
        g_tracked_open_libraries[(uint32_t)idx].open_count--;
    }

    if (g_tracked_open_libraries[(uint32_t)idx].open_count == 0u) {
        if ((uint32_t)idx + 1u < g_tracked_open_libraries_count) {
            memmove(&g_tracked_open_libraries[(uint32_t)idx],
                    &g_tracked_open_libraries[(uint32_t)idx + 1u],
                    (size_t)(g_tracked_open_libraries_count - ((uint32_t)idx + 1u)) *
                        sizeof(g_tracked_open_libraries[0]));
        }
        g_tracked_open_libraries_count--;
        return 0u;
    }

    return g_tracked_open_libraries[(uint32_t)idx].open_count;
}

static uint32_t shim_heap_align8(uint32_t size) { return (size + 7u) & ~7u; }

static uint32_t shim_heap_align8_down(uint32_t value) { return value & ~7u; }

static int shim_heap_find_alloc_index(uint32_t addr) {
    uint32_t i;
    for (i = 0; i < g_heap_alloc_count; i++) {
        if (g_heap_allocs[i].addr == addr) {
            return (int)i;
        }
    }
    return -1;
}

static int shim_heap_record_alloc(uint32_t addr, uint32_t size) {
    if (g_heap_alloc_count >= SHIM_HEAP_MAX_ALLOCS)
        return 0;
    g_heap_allocs[g_heap_alloc_count].addr = addr;
    g_heap_allocs[g_heap_alloc_count].size = size;
    g_heap_alloc_count++;
    return 1;
}

static int shim_heap_take_alloc(uint32_t addr, uint32_t* out_size) {
    int idx = shim_heap_find_alloc_index(addr);
    if (idx < 0)
        return 0;
    if (out_size)
        *out_size = g_heap_allocs[idx].size;
    if ((uint32_t)idx + 1u < g_heap_alloc_count) {
        memmove(&g_heap_allocs[idx], &g_heap_allocs[(uint32_t)idx + 1u],
                (size_t)(g_heap_alloc_count - ((uint32_t)idx + 1u)) *
                    sizeof(g_heap_allocs[0]));
    }
    g_heap_alloc_count--;
    return 1;
}

static void shim_heap_coalesce_free_blocks(void) {
    uint32_t i = 0;
    while (i + 1u < g_heap_free_count) {
        uint32_t a0 = g_heap_free_blocks[i].addr;
        uint32_t s0 = g_heap_free_blocks[i].size;
        uint32_t a1 = g_heap_free_blocks[i + 1u].addr;
        uint32_t s1 = g_heap_free_blocks[i + 1u].size;
        if (a0 + s0 == a1) {
            g_heap_free_blocks[i].size = s0 + s1;
            if (i + 2u < g_heap_free_count) {
                memmove(&g_heap_free_blocks[i + 1u], &g_heap_free_blocks[i + 2u],
                        (size_t)(g_heap_free_count - (i + 2u)) *
                            sizeof(g_heap_free_blocks[0]));
            }
            g_heap_free_count--;
            continue;
        }
        i++;
    }
}

static int shim_heap_add_free_block(uint32_t addr, uint32_t size) {
    uint32_t insert_at = 0;
    uint32_t i;
    if (size == 0)
        return 1;
    if (g_heap_free_count >= SHIM_HEAP_MAX_FREE_BLOCKS)
        return 0;

    while (insert_at < g_heap_free_count &&
           g_heap_free_blocks[insert_at].addr < addr) {
        insert_at++;
    }

    if (insert_at < g_heap_free_count) {
        memmove(&g_heap_free_blocks[insert_at + 1u], &g_heap_free_blocks[insert_at],
                (size_t)(g_heap_free_count - insert_at) *
                    sizeof(g_heap_free_blocks[0]));
    }

    g_heap_free_blocks[insert_at].addr = addr;
    g_heap_free_blocks[insert_at].size = size;
    g_heap_free_count++;

    for (i = 0; i < g_heap_free_count; i++) {
        if (g_heap_free_blocks[i].size == 0) {
            if (i + 1u < g_heap_free_count) {
                memmove(&g_heap_free_blocks[i], &g_heap_free_blocks[i + 1u],
                        (size_t)(g_heap_free_count - (i + 1u)) *
                            sizeof(g_heap_free_blocks[0]));
            }
            g_heap_free_count--;
            if (i > 0)
                i--;
        }
    }

    shim_heap_coalesce_free_blocks();
    return 1;
}

static int shim_heap_alloc_from_free(uint32_t size, uint32_t* out_addr) {
    uint32_t i;
    if (!out_addr || size == 0)
        return 0;
    for (i = 0; i < g_heap_free_count; i++) {
        if (g_heap_free_blocks[i].size >= size) {
            uint32_t addr = g_heap_free_blocks[i].addr;
            g_heap_free_blocks[i].addr += size;
            g_heap_free_blocks[i].size -= size;
            if (g_heap_free_blocks[i].size == 0) {
                if (i + 1u < g_heap_free_count) {
                    memmove(&g_heap_free_blocks[i], &g_heap_free_blocks[i + 1u],
                            (size_t)(g_heap_free_count - (i + 1u)) *
                                sizeof(g_heap_free_blocks[0]));
                }
                g_heap_free_count--;
            }
            *out_addr = addr;
            return 1;
        }
    }
    return 0;
}

static int shim_ranges_overlap(uint32_t a_addr, uint32_t a_size,
                               uint32_t b_addr, uint32_t b_size) {
    uint32_t a_end;
    uint32_t b_end;
    if (a_size == 0 || b_size == 0)
        return 0;
    a_end = a_addr + a_size;
    b_end = b_addr + b_size;
    if (a_end <= a_addr || b_end <= b_addr)
        return 0;
    return (a_addr < b_end) && (b_addr < a_end);
}

static int shim_heap_find_guard_overlap(uint32_t addr, uint32_t size,
                                        uint32_t* out_idx) {
    uint32_t i;
    for (i = 0; i < g_heap_guard_count; i++) {
        if (shim_ranges_overlap(addr, size, g_heap_guard_regions[i].addr,
                                g_heap_guard_regions[i].size)) {
            if (out_idx)
                *out_idx = i;
            return 1;
        }
    }
    return 0;
}

void exec_heap_guard_reset(void) { g_heap_guard_count = 0; }

void shim_heap_full_reset(void) {
    uint32_t usable_limit = m68k_get_usable_memory_limit();

    exec_reset_setfunction_state();
    heap_ptr = m68k_get_heap_base();
    if (usable_limit > RAM_SIZE_DEFAULT_BYTES) {
        heap_high_top = usable_limit;
    } else {
        heap_high_top = 0;
    }
    g_heap_alloc_count = 0;
    g_heap_free_count = 0;
    exec_private_pool_reset();
    exec_heap_guard_reset();
    g_loaded_libraries_count = 0;
    g_tracked_open_libraries_count = 0;
    g_opening_xpkmaster = 0;
    hunk_loader_reset_cursor();
}

typedef struct
{
    uint32_t free_bytes;
    uint32_t largest_bytes;
} shim_heap_stats_t;

static void shim_heap_stats_add_range(shim_heap_stats_t* stats,
                                      uint32_t start, uint32_t end) {
    uint32_t size;

    if (!stats || end <= start)
        return;

    size = end - start;
    stats->free_bytes += size;
    if (size > stats->largest_bytes)
        stats->largest_bytes = size;
}

static void shim_heap_stats_add_unguarded_range(shim_heap_stats_t* stats,
                                                uint32_t           start,
                                                uint32_t           end) {
    uint32_t cursor = start;

    while (cursor < end) {
        uint32_t next_guard_start = end;
        uint32_t next_guard_end = end;
        uint32_t i;
        int      guard_covers_cursor = 0;

        for (i = 0; i < g_heap_guard_count; i++) {
            uint32_t guard_start = g_heap_guard_regions[i].addr;
            uint32_t guard_end = guard_start + g_heap_guard_regions[i].size;

            if (guard_end <= guard_start || guard_end <= start || guard_start >= end)
                continue;
            if (guard_start < start)
                guard_start = start;
            if (guard_end > end)
                guard_end = end;

            if (guard_start <= cursor) {
                if (guard_end > cursor) {
                    cursor = guard_end;
                    guard_covers_cursor = 1;
                    break;
                }
                continue;
            }
            if (guard_start < next_guard_start) {
                next_guard_start = guard_start;
                next_guard_end = guard_end;
            }
        }

        if (cursor >= end)
            break;
        if (guard_covers_cursor)
            continue;

        shim_heap_stats_add_range(stats, cursor, next_guard_start);
        cursor = next_guard_end;
    }
}

uint32_t exec_get_avail_mem(uint32_t flags) {
    shim_heap_stats_t stats = {0u, 0u};
    uint32_t          i;

    if ((flags & AMIGA_MEMF_TOTAL) != 0u)
        return m68k_get_ram_size_bytes();

    for (i = 0; i < g_heap_free_count; i++) {
        shim_heap_stats_add_unguarded_range(
            &stats, g_heap_free_blocks[i].addr,
            g_heap_free_blocks[i].addr + g_heap_free_blocks[i].size);
    }

    shim_heap_stats_add_unguarded_range(&stats, heap_ptr,
                                        m68k_get_heap_end());
    if (heap_high_top > RAM_SIZE_DEFAULT_BYTES) {
        shim_heap_stats_add_unguarded_range(&stats, RAM_SIZE_DEFAULT_BYTES,
                                            heap_high_top);
    }

    if ((flags & AMIGA_MEMF_LARGEST) != 0u)
        return stats.largest_bytes;
    return stats.free_bytes;
}

static int shim_heap_alloc_from_low(uint32_t size, uint32_t heap_end,
                                    uint32_t* out_addr) {
    uint32_t candidate = heap_ptr;

    if (!out_addr || size == 0u)
        return 0;

    while (candidate < heap_end) {
        uint32_t                   guard_idx;
        const heap_guard_region_t* guard;
        uint32_t                   guard_end;
        uint32_t                   next_candidate;

        if (size > (heap_end - candidate))
            return 0;
        if (!shim_heap_find_guard_overlap(candidate, size, &guard_idx)) {
            *out_addr = candidate;
            heap_ptr = candidate + size;
            return 1;
        }

        guard = &g_heap_guard_regions[guard_idx];
        guard_end = guard->addr + guard->size;
        next_candidate = shim_heap_align8(guard_end);
        if (next_candidate < guard_end || next_candidate <= candidate)
            return 0;
        print_trace(
            "[Exec][GUARD] low heap skipping owner='%s' "
            "guard=[0x%08X..0x%08X) next=0x%08X\n",
            guard->owner[0] ? guard->owner : "?", guard->addr, guard_end,
            next_candidate);
        candidate = next_candidate;
    }

    return 0;
}

static int shim_heap_alloc_from_high(uint32_t size, uint32_t* out_addr) {
    const uint32_t high_base = RAM_SIZE_DEFAULT_BYTES;
    uint32_t       candidate_end;

    if (!out_addr || size == 0u)
        return 0;
    if (heap_high_top <= high_base)
        return 0;

    candidate_end = heap_high_top;
    while (candidate_end > high_base) {
        uint32_t                   p;
        uint32_t                   guard_idx;
        const heap_guard_region_t* guard;

        if (size > (candidate_end - high_base))
            return 0;
        p = shim_heap_align8_down(candidate_end - size);
        if (p < high_base)
            return 0;

        if (!shim_heap_find_guard_overlap(p, size, &guard_idx)) {
            *out_addr = p;
            heap_high_top = p;
            return 1;
        }

        guard = &g_heap_guard_regions[guard_idx];
        if (guard->addr <= high_base)
            return 0;
        candidate_end = guard->addr;
    }

    return 0;
}

int exec_heap_guard_add(uint32_t addr, uint32_t size, const char* owner) {
    size_t owner_len;
    if (size == 0u) {
        print_trace("[Exec][GUARD] reject add zero size addr=0x%08X owner='%s'\n",
                    addr, owner ? owner : "?");
        return 0;
    }
    if (!ptr_in_ram_range(addr, size)) {
        print_trace(
            "[Exec][GUARD] reject add out-of-range addr=0x%08X size=%u "
            "owner='%s'\n",
            addr, size, owner ? owner : "?");
        return 0;
    }
    if (g_heap_guard_count >= SHIM_HEAP_MAX_GUARDS) {
        print_trace(
            "[Exec][GUARD] reject add, table full addr=0x%08X size=%u owner='%s'\n",
            addr, size, owner ? owner : "?");
        return 0;
    }
    g_heap_guard_regions[g_heap_guard_count].addr = addr;
    g_heap_guard_regions[g_heap_guard_count].size = size;
    g_heap_guard_regions[g_heap_guard_count].owner[0] = 0;
    if (owner && owner[0]) {
        owner_len = strlen(owner);
        if (owner_len >= sizeof(g_heap_guard_regions[g_heap_guard_count].owner)) {
            owner_len = sizeof(g_heap_guard_regions[g_heap_guard_count].owner) - 1u;
        }
        memcpy(g_heap_guard_regions[g_heap_guard_count].owner, owner, owner_len);
        g_heap_guard_regions[g_heap_guard_count].owner[owner_len] = 0;
    }
    g_heap_guard_count++;
    print_trace("[Exec][GUARD] add addr=0x%08X size=%u owner='%s'\n", addr, size,
                owner ? owner : "?");
    return 1;
}

int exec_heap_guard_get_overlap_end(uint32_t addr, uint32_t size,
                                    uint32_t* out_end) {
    uint32_t i;
    uint32_t overlap_end = 0;

    if (!out_end || size == 0u)
        return 0;

    for (i = 0; i < g_heap_guard_count; i++) {
        uint32_t guard_end;
        if (!shim_ranges_overlap(addr, size, g_heap_guard_regions[i].addr,
                                 g_heap_guard_regions[i].size)) {
            continue;
        }
        guard_end = g_heap_guard_regions[i].addr + g_heap_guard_regions[i].size;
        if (guard_end > overlap_end)
            overlap_end = guard_end;
    }

    if (overlap_end == 0u)
        return 0;
    *out_end = overlap_end;
    return 1;
}

void exec_heap_guard_remove(uint32_t addr, uint32_t size) {
    uint32_t i;
    for (i = 0; i < g_heap_guard_count; i++) {
        if (g_heap_guard_regions[i].addr == addr &&
            g_heap_guard_regions[i].size == size) {
            if (i + 1u < g_heap_guard_count) {
                memmove(&g_heap_guard_regions[i], &g_heap_guard_regions[i + 1u],
                        (size_t)(g_heap_guard_count - (i + 1u)) *
                            sizeof(g_heap_guard_regions[0]));
            }
            g_heap_guard_count--;
            print_trace("[Exec][GUARD] remove addr=0x%08X size=%u\n", addr, size);
            return;
        }
    }
}

static int shim_is_plausible_libbase(uint32_t base) {
    if (base == 0 || (base & 1u))
        return 0;
    if (base >= RAM_SIZE)
        return 0;
    if (base + 31u >= RAM_SIZE)
        return 0;
    return 1;
}

static int shim_is_init_base_candidate(uint32_t base) {
    if (!shim_is_plausible_libbase(base))
        return 0;
    return base != EXEC_FAKE_BASE && base != GRAPHICS_FAKE_BASE &&
           base != INTUITION_FAKE_BASE && base != DOS_FAKE_BASE &&
           base != UTILITY_FAKE_BASE && base != LOCALE_FAKE_BASE &&
           base != LOCALE_OBJECT_FAKE_BASE;
}

static int shim_call_abs_with_regs_ex(uint32_t target, uint32_t d0, uint32_t d1,
                                      uint32_t a0, uint32_t a1, uint32_t a6,
                                      uint32_t* out_d0, uint32_t* out_a0) {
    return bridge_call_abs_with_regs_ex(EXEC_TRAMPOLINE_ABS_CALL,
                                        EXEC_CALL_SP_OTHER, 200000u, 128u, target,
                                        d0, d1, a0, a1, a6, out_d0, out_a0);
}

static int shim_call_abs_with_stack3_ex(uint32_t target, uint32_t arg0,
                                        uint32_t arg1, uint32_t arg2,
                                        uint32_t d0, uint32_t a0, uint32_t a6,
                                        uint32_t* out_d0, uint32_t* out_a0) {
    uint32_t saved_a1 = m68k_get_reg(NULL, M68K_REG_A1);
    int      returned;

    m68k_set_reg(M68K_REG_A1, 0u);
    returned = bridge_call_abs_with_stack3_ex(
        EXEC_TRAMPOLINE_XPK_LVO, EXEC_CALL_SP_LIBRARY_INIT, 200000u, 128u,
        target, arg0, arg1, arg2, d0, a0, a6, out_d0, out_a0);
    m68k_set_reg(M68K_REG_A1, saved_a1);
    return returned;
}

static uint32_t shim_finalize_loaded_library_base(uint32_t    loaded_base,
                                                  const char* name) {
    uint32_t rt_d0 = 0;
    uint32_t rt_a0 = 0;

    if (loaded_base == 0)
        return 0;

    if (!(g_xvs_rt_init_addr && g_xvs_rt_init_addr < RAM_SIZE) ||
        g_xvs_seglist_bptr == 0) {
        return loaded_base;
    }

    if ((g_xvs_resident_flags & 0x80u) != 0u) {
        uint32_t init_addr = g_xvs_rt_init_addr;
        uint32_t data_size;
        uint32_t func_table;
        uint32_t data_tab;
        uint32_t init_func;
        uint32_t alloc_addr;
        uint32_t lib_base;
        uint32_t neg_reserve = LIB_NEG_RESERVE;
        int      installed_vectors = 0;

        if (init_addr + 15 >= RAM_SIZE) {
            return loaded_base;
        }

        data_size = m68k_mem_rd32be_at(init_addr + 0);
        func_table = m68k_mem_rd32be_at(init_addr + 4);
        data_tab = m68k_mem_rd32be_at(init_addr + 8);
        init_func = m68k_mem_rd32be_at(init_addr + 12);

        if (data_size < 256)
            data_size = 256;
        alloc_addr =
            (uint32_t)svc_allocmem(data_size + neg_reserve + 64u, 0x10001u);
        lib_base = alloc_addr ? (alloc_addr + neg_reserve) : loaded_base;

        bridge_apply_simple_data_init(lib_base, data_tab);
        installed_vectors =
            bridge_install_autoinit_vectors(lib_base, func_table, 1, 128, 0, 0);
        if ((lib_base + 19u) < RAM_SIZE) {
            uint16_t neg_size = (uint16_t)((installed_vectors + 1) * 6u);
            if (neg_size < 0x24u)
                neg_size = 0x24u;
            if (neg_size > neg_reserve)
                neg_size = (uint16_t)neg_reserve;
            m68k_mem_wr16be_at(lib_base + 16u, neg_size);
            m68k_mem_wr16be_at(lib_base + 18u, (uint16_t)data_size);
        }

        if (init_func && init_func < RAM_SIZE) {
            g_last_added_library_base = 0;
            if (!shim_call_abs_with_stack3_ex(
                    init_func, lib_base, g_xvs_seglist_bptr, EXEC_FAKE_BASE, lib_base,
                    g_xvs_seglist_bptr, EXEC_FAKE_BASE, &rt_d0, &rt_a0)) {
                (void)shim_call_abs_with_stack3_ex(
                    init_func, lib_base, (g_xvs_seglist_bptr << 2), EXEC_FAKE_BASE,
                    lib_base, (g_xvs_seglist_bptr << 2), EXEC_FAKE_BASE, &rt_d0,
                    &rt_a0);
            }
        }

        if (shim_is_init_base_candidate(g_last_added_library_base))
            return g_last_added_library_base;
        if (shim_is_init_base_candidate(rt_d0))
            return rt_d0;
        if (shim_is_init_base_candidate(rt_a0))
            return rt_a0;
        print_trace("[Exec] OpenLibrary('%s') AUTOINIT fallback to base=0x%08X\n",
                    name ? name : "<lib>", lib_base);
        return lib_base;
    }

    g_last_added_library_base = 0;
    if (shim_call_abs_with_regs_ex(g_xvs_rt_init_addr, 0, 0, g_xvs_seglist_bptr,
                                   0, EXEC_FAKE_BASE, &rt_d0, &rt_a0)) {
        if (shim_is_plausible_libbase(g_last_added_library_base))
            return g_last_added_library_base;
        if (shim_is_plausible_libbase(rt_d0))
            return rt_d0;
        if (shim_is_plausible_libbase(rt_a0))
            return rt_a0;
    }

    return loaded_base;
}

static uint32_t find_loaded_library(const char* name) {
    uint32_t i;
    if (!name || !name[0])
        return 0;
    for (i = 0; i < g_loaded_libraries_count; i++) {
        if (_stricmp(g_loaded_libraries[i].name, name) == 0) {
            return g_loaded_libraries[i].base;
        }
    }
    return 0;
}

static int is_loaded_compatibility_library_base(uint32_t base) {
    uint32_t i;
    if (base == 0)
        return 0;
    for (i = 0; i < g_loaded_libraries_count; i++) {
        if (g_loaded_libraries[i].base == base &&
            g_loaded_libraries[i].compatibility_no_close) {
            return 1;
        }
    }
    return 0;
}

static void forget_loaded_library_by_base(uint32_t base) {
    uint32_t i;
    if (base == 0)
        return;
    for (i = 0; i < g_loaded_libraries_count; i++) {
        if (g_loaded_libraries[i].base == base) {
            if (i + 1u < g_loaded_libraries_count) {
                memmove(&g_loaded_libraries[i], &g_loaded_libraries[i + 1u],
                        (size_t)(g_loaded_libraries_count - (i + 1u)) *
                            sizeof(g_loaded_libraries[0]));
            }
            g_loaded_libraries_count--;
            return;
        }
    }
}

static uint32_t shim_resolve_lvo_target(uint32_t lib_base, int32_t lvo) {
    uint32_t vec_pc;
    uint8_t  op0;
    uint8_t  op1;

    if (lib_base == 0)
        return 0;
    vec_pc = (uint32_t)((int32_t)lib_base + lvo);
    if (vec_pc >= RAM_SIZE)
        return 0;
    if (vec_pc + 1u >= RAM_SIZE)
        return 0;

    op0 = g_ram[vec_pc + 0u];
    op1 = g_ram[vec_pc + 1u];

    if (op0 == 0x4E && op1 == 0xF9) {
        uint32_t target;
        if (vec_pc + 5u >= RAM_SIZE)
            return 0;
        target = m68k_mem_rd32be_at(vec_pc + 2u);
        if (target < RAM_SIZE)
            return target;
        return 0;
    }

    if (op0 == 0x4E && op1 == 0xFA) {
        int16_t  disp;
        uint32_t target;
        if (vec_pc + 3u >= RAM_SIZE)
            return 0;
        disp = (int16_t)m68k_mem_rd16be_at(vec_pc + 2u);
        target = vec_pc + 2u + (uint32_t)disp;
        if (target < RAM_SIZE)
            return target;
        return 0;
    }

    if (op0 == 0x4E && op1 == 0x75) {
        return vec_pc;
    }

    return vec_pc;
}

static int shim_call_library_reserved_lvo(uint32_t lib_base, int32_t lvo,
                                          const char* label, uint32_t* out_d0,
                                          uint32_t* out_a0) {
    uint32_t target;
    uint32_t ret_d0 = 0;
    uint32_t ret_a0 = 0;
    int      returned = 0;

    if (out_d0)
        *out_d0 = 0;
    if (out_a0)
        *out_a0 = 0;
    if (lib_base == 0)
        return 0;

    target = shim_resolve_lvo_target(lib_base, lvo);
    if (target == 0) {
        print_trace("[Exec] %s(base=0x%08X) no LVO target\n",
                    label ? label : "ReservedLVO", lib_base);
        return 0;
    }

    returned = shim_call_abs_with_regs_ex(target, 0, 0, 0, 0, lib_base, &ret_d0,
                                          &ret_a0);
    print_trace(
        "[Exec] %s(base=0x%08X) lvo=%d target=0x%08X returned=%d "
        "D0=0x%08X A0=0x%08X\n",
        label ? label : "ReservedLVO", lib_base, lvo, target, returned,
        ret_d0, ret_a0);

    if (out_d0)
        *out_d0 = ret_d0;
    if (out_a0)
        *out_a0 = ret_a0;
    return returned;
}

int32_t svc_extfunclibrary(uint32_t lib_base) {
    uint32_t ret_d0 = 0;
    if (lib_base == 0)
        return 0;
    (void)shim_call_library_reserved_lvo(lib_base, -24, "ExtFunc", &ret_d0, NULL);
    return (int32_t)ret_d0;
}

int32_t svc_expungelibrary(uint32_t lib_base) {
    uint32_t ret_d0 = 0;
    if (lib_base == 0)
        return 0;

    (void)shim_call_library_reserved_lvo(lib_base, -18, "Expunge", &ret_d0, NULL);

    if (lib_base == g_xfdmaster_base) {
        g_xfdmaster_base = 0;
    }
    if (lib_base == g_xpkmaster_base) {
        g_xpkmaster_base = 0;
    }
    if (lib_base == g_xvs_base) {
        g_xvs_base = 0;
    }
    if (lib_base == g_last_alloc_addr) {
        g_last_alloc_addr = 0;
    }

    forget_loaded_library_by_base(lib_base);
    return (int32_t)ret_d0;
}

int32_t svc_closelibrary(uint32_t lib_base) {
    uint32_t remaining;
    uint32_t ret_d0 = 0;

    if (lib_base == 0) {
        print_trace("[Exec] CloseLibrary(base=0) ignored\n");
        return 0;
    }

    remaining = shim_track_library_close(lib_base);

    if (lib_base == DOS_FAKE_BASE || lib_base == UTILITY_FAKE_BASE ||
        lib_base == INTUITION_FAKE_BASE || lib_base == GRAPHICS_FAKE_BASE ||
        lib_base == EXEC_FAKE_BASE || lib_base == LOCALE_FAKE_BASE) {
        print_trace(
            "[Exec] CloseLibrary(base=0x%08X) fake-lib no-op remaining=%u\n",
            lib_base, (remaining == 0xFFFFFFFFu) ? 0u : remaining);
        return 0;
    }

    if (is_loaded_compatibility_library_base(lib_base)) {
        print_trace(
            "[Exec] CloseLibrary(base=0x%08X) compatibility no-op "
            "remaining=%u\n",
            lib_base, (remaining == 0xFFFFFFFFu) ? 0u : remaining);
        return 0;
    }

    (void)shim_call_library_reserved_lvo(lib_base, -12, "CloseLibrary", &ret_d0,
                                         NULL);

    if (remaining == 0u) {
        print_trace(
            "[Exec] CloseLibrary(base=0x%08X) open-count reached zero (no "
            "auto Expunge)\n",
            lib_base);
    }

    return (int32_t)ret_d0;
}

void exec_close_all_tracked_libraries(void) {
    uint32_t guard = 0;

    while (g_tracked_open_libraries_count > 0u && guard < 8192u) {
        uint32_t base = g_tracked_open_libraries[0].base;
        uint32_t count = g_tracked_open_libraries[0].open_count;
        uint32_t i;

        if (base == 0u || count == 0u) {
            if (g_tracked_open_libraries_count > 1u) {
                memmove(&g_tracked_open_libraries[0], &g_tracked_open_libraries[1],
                        (size_t)(g_tracked_open_libraries_count - 1u) *
                            sizeof(g_tracked_open_libraries[0]));
            }
            g_tracked_open_libraries_count--;
            continue;
        }

        for (i = 0; i < count; i++) {
            (void)svc_closelibrary(base);
            guard++;
            if (guard >= 8192u)
                break;
        }
    }

    if (g_tracked_open_libraries_count > 0u) {
        print_trace(
            "[Exec][WARN] close-all guard reached, remaining tracked libs=%u\n",
            g_tracked_open_libraries_count);
    }
}

static void remember_loaded_library(const char* name, uint32_t base,
                                    int compatibility_no_close) {
    if (!name || !name[0] || !base)
        return;
    if (find_loaded_library(name) != 0)
        return;
    if (g_loaded_libraries_count >=
        (sizeof(g_loaded_libraries) / sizeof(g_loaded_libraries[0])))
        return;
    snprintf(g_loaded_libraries[g_loaded_libraries_count].name,
             sizeof(g_loaded_libraries[g_loaded_libraries_count].name) - 1,
             "%s", name);
    g_loaded_libraries[g_loaded_libraries_count]
        .name[sizeof(g_loaded_libraries[g_loaded_libraries_count].name) - 1] = 0;
    g_loaded_libraries[g_loaded_libraries_count].base = base;
    g_loaded_libraries[g_loaded_libraries_count].compatibility_no_close =
        compatibility_no_close;
    g_loaded_libraries_count++;
}

static int build_library_logical_path(const char* name, char* out,
                                      size_t out_size) {
    int written;

    if (!name || !name[0] || !out || out_size == 0u)
        return 0;

    if (strchr(name, ':'))
        written = snprintf(out, out_size, "%s", name);
    else
        written = snprintf(out, out_size, "LIBS:%s", name);

    if (written < 0 || (size_t)written >= out_size) {
        out[0] = 0;
        return 0;
    }
    return 1;
}

static int is_xpk_compatibility_path(const char* logical_path) {
    const char* relative_path = logical_path;

    if (!relative_path || !relative_path[0])
        return 0;
    if (_strnicmp(relative_path, "LIBS:", 5) == 0)
        relative_path += 5;
    return _strnicmp(relative_path, "compressors/xpk", 15) == 0 ||
           _strnicmp(relative_path, "compressors\\xpk", 15) == 0;
}

static uint32_t try_load_library_candidate(const char* logical_path,
                                           const char* requested_name) {
    char     host_path[512];
    uint32_t base;

    if (!logical_path || !logical_path[0])
        return 0;

    flow_amiga_to_host_path(logical_path, host_path, sizeof(host_path));
    if (!host_path[0])
        return 0;

    if (m68k_get_usable_memory_limit() <= (HEAP_BASE + HEAP_SIZE)) {
        base = load_hunk_library_into_68k_exec_alloc(host_path);
    } else {
        base = load_hunk_library_into_68k(host_path);
    }
    if (!base && hunk_get_last_load_status() != HUNK_LOAD_STATUS_NOT_FOUND) {
        print_trace(
            "[Exec] OpenLibrary('%s') load failed logical='%s' path='%s' "
            "status=%s\n",
            requested_name ? requested_name : "<lib>", logical_path,
            host_path, hunk_get_last_load_status_text());
    }
    return base;
}

static uint32_t try_open_library(const char* name) {
    uint32_t            base = 0;
    uint32_t            runtime_base;
    int                 compatibility_no_close;
    char                logical_path[260];
    char                path_020[260];
    hunk_loader_state_t outer_loader_state;
    int                 loader_state_saved = 0;
    if (!name || !name[0])
        return 0;
    if (_stricmp(name + (strlen(name) > 8 ? strlen(name) - 8 : 0), ".library") !=
        0)
        return 0;

    if (!build_library_logical_path(name, logical_path, sizeof(logical_path)))
        return 0;

    base = find_loaded_library(logical_path);
    if (base)
        return base;

    hunk_save_loader_state(&outer_loader_state);
    loader_state_saved = 1;

    if (flow_should_use_020_library_root() &&
        flow_build_020_library_path(logical_path, path_020, sizeof(path_020))) {
        base = try_load_library_candidate(path_020, name);
        if (base)
            compatibility_no_close = is_xpk_compatibility_path(logical_path);
    }
    if (!base) {
        base = try_load_library_candidate(logical_path, name);
        compatibility_no_close = 0;
    }

    if (base) {
        hunk_loader_state_t loaded_loader_state;
        runtime_base = shim_finalize_loaded_library_base(base, name);
        if (runtime_base == 0)
            runtime_base = base;
        if (!compatibility_no_close && (g_xvs_resident_flags & 0x80u) == 0u)
            compatibility_no_close = 1;
        remember_loaded_library(logical_path, runtime_base,
                                compatibility_no_close);
        print_trace(
            "[Exec] OpenLibrary('%s') logical='%s' dynamic base=0x%08X "
            "runtime=0x%08X\n",
            name, logical_path, base, runtime_base);
        if (loader_state_saved) {
            hunk_save_loader_state(&loaded_loader_state);
            outer_loader_state.load_cursor = loaded_loader_state.load_cursor;
            hunk_restore_loader_state(&outer_loader_state);
        }
        return runtime_base;
    }
    if (loader_state_saved) {
        hunk_restore_loader_state(&outer_loader_state);
    }
    return base;
}

static int is_kickstart_library(const char* name) {
    static const char* const kickstart_libraries[] = {
      "exec.library",
      "graphics.library",
      "layers.library",
      "intuition.library",
      "dos.library",
      "utility.library",
      "keymap.library",
      "mathffp.library",
      "mathtrans.library",
      "mathieeedoubbas.library",
      "mathieeedoubtrans.library",
      "mathieeesingbas.library",
      "mathieeesingtrans.library",
    };
    size_t i;

    if (!name || !name[0])
        return 0;
    for (i = 0; i < sizeof(kickstart_libraries) / sizeof(kickstart_libraries[0]);
         i++) {
        if (_stricmp(name, kickstart_libraries[i]) == 0)
            return 1;
    }
    return 0;
}

static void report_openlibrary_failure(const char* name) {
    const char* cpu_name = m68k_get_cpu_name();
    const char* status =
        is_kickstart_library(name) ? "NOT IMPLEMENTED" : "Library not found";

    if (!g_openlibrary_failure_reporting_enabled)
        return;

    if (name && cpu_name && _stricmp(name, "Idm.library") == 0 &&
        _stricmp(cpu_name, "68000") == 0)
        return;

    if (!g_trace_enabled && name && _stricmp(name, "aros.library") == 0)
        return;

    if (g_trace_enabled && !flow_is_color_enabled()) {
        print_trace("[Exec] OpenLibrary('%s') -> %s\n", name, status);
        return;
    }

    if (flow_is_color_enabled())
        fputs(flow_color_code(FLOW_CLR_BRIGHT_RED), stderr);
    fprintf(stderr, "[Exec] OpenLibrary('%s') -> %s\n", name, status);
    if (flow_is_color_enabled())
        fputs(flow_color_code(FLOW_CLR_RESET), stderr);
}

int exec_set_openlibrary_failure_reporting(int enabled) {
    int previous = g_openlibrary_failure_reporting_enabled;
    g_openlibrary_failure_reporting_enabled = enabled ? 1 : 0;
    return previous;
}

int32_t svc_allocmem(uint32_t size, uint32_t flags) {
    return shim_svc_allocmem_internal(size, flags, 1, "AllocMem");
}

int32_t svc_allocmem_linear(uint32_t size, uint32_t flags) {
    return shim_svc_allocmem_internal(size, flags, 0, "AllocMemLinear");
}

static int32_t shim_svc_allocmem_internal(uint32_t size, uint32_t flags,
                                          int         allow_free_list,
                                          const char* label) {
    extern uint8_t* g_ram;
    const uint32_t  heap_end = m68k_get_heap_end();
    uint32_t        aligned_size;
    uint32_t        p;
    uint32_t        guard_idx;
    int             used_high_arena = 0;
    if (size >= 0x01000000u) {
        uint32_t pc = m68k_get_reg(NULL, M68K_REG_PC);
        uint32_t a0 = m68k_get_reg(NULL, M68K_REG_A0);
        uint32_t a1 = m68k_get_reg(NULL, M68K_REG_A1);
        uint32_t a2 = m68k_get_reg(NULL, M68K_REG_A2);
        uint32_t a3 = m68k_get_reg(NULL, M68K_REG_A3);
        uint32_t a4 = m68k_get_reg(NULL, M68K_REG_A4);
        uint32_t a5 = m68k_get_reg(NULL, M68K_REG_A5);
        uint32_t a6 = m68k_get_reg(NULL, M68K_REG_A6);
        uint32_t a7 = m68k_get_reg(NULL, M68K_REG_A7);
        uint32_t d0 = m68k_get_reg(NULL, M68K_REG_D0);
        uint32_t d1 = m68k_get_reg(NULL, M68K_REG_D1);
        uint32_t d2 = m68k_get_reg(NULL, M68K_REG_D2);
        uint32_t d3 = m68k_get_reg(NULL, M68K_REG_D3);
        uint32_t around = (pc >= 8u) ? (pc - 8u) : 0u;
        unsigned j;
        unsigned stack_index;

        print_trace(
            "[Exec][WARN] Suspicious %s size=0x%08X PC=0x%08X A0=0x%08X "
            "A1=0x%08X A2=0x%08X A3=0x%08X A4=0x%08X "
            "A5=0x%08X A6=0x%08X A7=0x%08X D0=0x%08X D1=0x%08X D2=0x%08X "
            "D3=0x%08X\n",
            label ? label : "AllocMem", size, pc, a0, a1, a2, a3, a4, a5,
            a6, a7, d0, d1, d2, d3);
        print_trace("[Exec][WARN] Suspicious %s code @0x%08X:",
                    label ? label : "AllocMem", around);
        for (j = 0; j < 24u && (around + j) < RAM_SIZE; j++) {
            print_trace(" %02X", g_ram[around + j]);
        }
        print_trace("\n");
        if (ptr_in_ram_range(a7, 32u)) {
            print_trace("[Exec][WARN] Suspicious %s stack @0x%08X:",
                        label ? label : "AllocMem", a7);
            for (stack_index = 0; stack_index < 8u; stack_index++) {
                print_trace(" %08X",
                            m68k_mem_rd32be_ptr(&g_ram[a7 + (stack_index * 4u)]));
            }
            print_trace("\n");
        }
        if (ptr_in_ram_range(a1 >= 8u ? (a1 - 8u) : a1, 32u)) {
            uint32_t code_addr = (a1 >= 8u) ? (a1 - 8u) : a1;
            print_trace("[Exec][WARN] Suspicious %s bytes @A1-8 0x%08X:",
                        label ? label : "AllocMem", code_addr);
            for (j = 0; j < 32u && (code_addr + j) < RAM_SIZE; j++) {
                print_trace(" %02X", g_ram[code_addr + j]);
            }
            print_trace("\n");
        }
        if (ptr_in_ram_range(a3, 16u)) {
            print_trace(
                "[Exec][WARN] Suspicious %s longs @A3 0x%08X: %08X %08X %08X %08X\n",
                label ? label : "AllocMem", a3, m68k_mem_rd32be_ptr(&g_ram[a3]),
                m68k_mem_rd32be_ptr(&g_ram[a3 + 4u]),
                m68k_mem_rd32be_ptr(&g_ram[a3 + 8u]),
                m68k_mem_rd32be_ptr(&g_ram[a3 + 12u]));
        }
        if (ptr_in_ram_range(a5, 32u)) {
            print_trace(
                "[Exec][WARN] Suspicious %s longs @A5 0x%08X: %08X %08X %08X "
                "%08X %08X %08X %08X %08X\n",
                label ? label : "AllocMem", a5,
                m68k_mem_rd32be_ptr(&g_ram[a5]),
                m68k_mem_rd32be_ptr(&g_ram[a5 + 4u]),
                m68k_mem_rd32be_ptr(&g_ram[a5 + 8u]),
                m68k_mem_rd32be_ptr(&g_ram[a5 + 12u]),
                m68k_mem_rd32be_ptr(&g_ram[a5 + 16u]),
                m68k_mem_rd32be_ptr(&g_ram[a5 + 20u]),
                m68k_mem_rd32be_ptr(&g_ram[a5 + 24u]),
                m68k_mem_rd32be_ptr(&g_ram[a5 + 28u]));
        }
    }
    (void)flags;
    print_trace(
        "[Exec] %s request size=%u flags=0x%X heap_ptr=0x%08X "
        "heap_high_top=0x%08X\n",
        label ? label : "AllocMem", size, flags, heap_ptr, heap_high_top);
    if (size == 0u) {
        print_trace("[Exec] %s rejected zero size\n", label ? label : "AllocMem");
        return 0;
    }

    aligned_size = shim_heap_align8(size);
    if (aligned_size < size) {
        print_trace("[Exec] %s overflow in alignment (size=%u)\n",
                    label ? label : "AllocMem", size);
        return 0;
    }

    if (!(allow_free_list && shim_heap_alloc_from_free(aligned_size, &p))) {
        if (shim_heap_alloc_from_low(aligned_size, heap_end, &p)) {
            used_high_arena = 0;
        } else if (shim_heap_alloc_from_high(aligned_size, &p)) {
            used_high_arena = 1;
        } else {
            print_trace("[Exec] %s OOM (size=%u)\n", label ? label : "AllocMem",
                        size);
            return 0;
        }
    } else if (shim_heap_find_guard_overlap(p, aligned_size, &guard_idx)) {
        const heap_guard_region_t* guard = &g_heap_guard_regions[guard_idx];
        print_trace(
            "[Exec][ERROR] %s free-list guard collision addr=0x%08X "
            "size=%u owner='%s'\n",
            label ? label : "AllocMem", p, aligned_size,
            guard->owner[0] ? guard->owner : "?");
        fprintf(stderr,
                "[Exec][ERROR] %s refused (free-list): collision with protected "
                "region owner='%s' "
                "alloc=[0x%08X..0x%08X) guard=[0x%08X..0x%08X)\n",
                label ? label : "AllocMem", guard->owner[0] ? guard->owner : "?", p,
                p + aligned_size, guard->addr, guard->addr + guard->size);
        (void)shim_heap_add_free_block(p, aligned_size);
        return 0;
    }

    if (!shim_heap_record_alloc(p, aligned_size)) {
        (void)shim_heap_add_free_block(p, aligned_size);
        print_trace("[Exec] %s tracking table full\n", label ? label : "AllocMem");
        return 0;
    }

    print_trace(
        "[Exec] %s -> 0x%08X new_heap_ptr=0x%08X heap_high_top=0x%08X arena=%s\n",
        label ? label : "AllocMem", p, heap_ptr, heap_high_top,
        used_high_arena ? "high" : "low");
    if ((flags & AMIGA_MEMF_CLEAR) != 0) {
        memset(&g_ram[p], 0, aligned_size);
        print_trace("[Exec] %s MEMF_CLEAR applied for %u bytes\n",
                    label ? label : "AllocMem", aligned_size);
    }
    g_last_alloc_addr = p;
    return (int32_t)p;
}

int32_t svc_freemem(uint32_t addr) {
    uint32_t size = 0;
    if (addr == 0) {
        return 0;
    }
    if (!shim_heap_take_alloc(addr, &size)) {
        print_trace("[Exec] FreeMem addr=0x%08X ignored (unknown alloc)\n", addr);
        return 0;
    }
    if (!shim_heap_add_free_block(addr, size)) {
        print_trace(
            "[Exec] FreeMem addr=0x%08X failed to track free block size=%u\n", addr,
            size);
        return -1;
    }
    print_trace("[Exec] FreeMem addr=0x%08X size=%u\n", addr, size);
    return 0;
}

static int shim_find_private_pool_index(uint32_t pool_addr) {
    uint32_t i;
    for (i = 0; i < g_private_pool_count; i++) {
        if (g_private_pools[i].addr == pool_addr)
            return (int)i;
    }
    return -1;
}

static void shim_remove_private_pool_alloc(uint32_t index) {
    if (index + 1u < g_private_pool_alloc_count) {
        memmove(&g_private_pool_allocs[index],
                &g_private_pool_allocs[index + 1u],
                (size_t)(g_private_pool_alloc_count - (index + 1u)) *
                    sizeof(g_private_pool_allocs[0]));
    }
    g_private_pool_alloc_count--;
}

static int shim_find_private_pool_alloc_index(uint32_t pool_addr,
                                              uint32_t addr) {
    uint32_t i;
    for (i = 0; i < g_private_pool_alloc_count; i++) {
        if (g_private_pool_allocs[i].pool_addr == pool_addr &&
            g_private_pool_allocs[i].addr == addr) {
            return (int)i;
        }
    }
    return -1;
}

void exec_private_pool_reset(void) {
    memset(g_private_pools, 0, sizeof(g_private_pools));
    memset(g_private_pool_allocs, 0, sizeof(g_private_pool_allocs));
    g_private_pool_count = 0;
    g_private_pool_alloc_count = 0;
}

int32_t svc_create_private_pool(uint32_t mem_flags, uint32_t puddle_size,
                                uint32_t thresh_size) {
    uint32_t pool_addr;

    if (g_private_pool_count >= SHIM_MAX_PRIVATE_POOLS)
        return 0;

    pool_addr = (uint32_t)svc_allocmem(PRIVATE_POOL_HEADER_SIZE,
                                       mem_flags | 0x00010000u);
    if (!ptr_in_ram_range(pool_addr, PRIVATE_POOL_HEADER_SIZE))
        return 0;

    g_private_pools[g_private_pool_count].addr = pool_addr;
    g_private_pools[g_private_pool_count].mem_flags = mem_flags;
    g_private_pools[g_private_pool_count].puddle_size = puddle_size;
    g_private_pools[g_private_pool_count].thresh_size = thresh_size;
    g_private_pool_count++;
    print_trace(
        "[Exec] CreatePrivatePool(flags=0x%08X puddle=%u threshold=%u) "
        "-> 0x%08X\n",
        mem_flags, puddle_size, thresh_size, pool_addr);
    return (int32_t)pool_addr;
}

int32_t svc_delete_private_pool(uint32_t pool_addr) {
    int      pool_index = shim_find_private_pool_index(pool_addr);
    uint32_t i = 0;

    if (pool_index < 0) {
        print_trace("[Exec] DeletePrivatePool(pool=0x%08X) ignored\n", pool_addr);
        return 0;
    }

    while (i < g_private_pool_alloc_count) {
        if (g_private_pool_allocs[i].pool_addr == pool_addr) {
            (void)svc_freemem(g_private_pool_allocs[i].addr);
            shim_remove_private_pool_alloc(i);
            continue;
        }
        i++;
    }

    (void)svc_freemem(pool_addr);
    if ((uint32_t)pool_index + 1u < g_private_pool_count) {
        memmove(&g_private_pools[(uint32_t)pool_index],
                &g_private_pools[(uint32_t)pool_index + 1u],
                (size_t)(g_private_pool_count - ((uint32_t)pool_index + 1u)) *
                    sizeof(g_private_pools[0]));
    }
    g_private_pool_count--;
    print_trace("[Exec] DeletePrivatePool(pool=0x%08X)\n", pool_addr);
    return 0;
}

int32_t svc_alloc_pooled(uint32_t pool_addr, uint32_t size) {
    int      pool_index = shim_find_private_pool_index(pool_addr);
    uint32_t addr;

    if (pool_index < 0 || size == 0u ||
        g_private_pool_alloc_count >= SHIM_MAX_PRIVATE_POOL_ALLOCS) {
        return 0;
    }

    addr = (uint32_t)svc_allocmem(size,
                                  g_private_pools[(uint32_t)pool_index].mem_flags);
    if (!ptr_in_ram_range(addr, size))
        return 0;

    g_private_pool_allocs[g_private_pool_alloc_count].pool_addr = pool_addr;
    g_private_pool_allocs[g_private_pool_alloc_count].addr = addr;
    g_private_pool_allocs[g_private_pool_alloc_count].size = size;
    g_private_pool_alloc_count++;
    print_trace("[Exec] AllocPooled(pool=0x%08X size=%u) -> 0x%08X\n", pool_addr,
                size, addr);
    return (int32_t)addr;
}

int32_t svc_free_pooled(uint32_t pool_addr, uint32_t addr, uint32_t size) {
    int alloc_index = shim_find_private_pool_alloc_index(pool_addr, addr);

    if (shim_find_private_pool_index(pool_addr) < 0 || alloc_index < 0) {
        print_trace("[Exec] FreePooled(pool=0x%08X addr=0x%08X size=%u) ignored\n",
                    pool_addr, addr, size);
        return 0;
    }

    if (size != g_private_pool_allocs[(uint32_t)alloc_index].size) {
        print_trace(
            "[Exec] FreePooled size mismatch pool=0x%08X addr=0x%08X "
            "requested=%u tracked=%u\n",
            pool_addr, addr, size,
            g_private_pool_allocs[(uint32_t)alloc_index].size);
    }
    (void)svc_freemem(addr);
    shim_remove_private_pool_alloc((uint32_t)alloc_index);
    print_trace("[Exec] FreePooled(pool=0x%08X addr=0x%08X size=%u)\n", pool_addr,
                addr, size);
    return 0;
}

int32_t svc_openlibrary(uint32_t name_68k, uint32_t ver) {
    g_openlibrary_calls++;
    char name[128];
    read_68k_cstr_safe(name_68k, name, sizeof(name));
    print_trace("[Exec] OpenLibrary request namePtr=0x%08X name='%s' ver=%u\n",
                name_68k, name, ver);

    if (strcmp(name, "xvs.library") == 0) {
        if (!g_xvs_base) {
            g_xvs_base = try_open_library(name);
            if (!g_xvs_base) {
                report_openlibrary_failure(name);
                return 0;
            }
        }
        g_openlibrary_success++;
        shim_track_library_open(g_xvs_base);
        print_trace("[Exec] OpenLibrary('%s') -> base=0x%08X\n", name, g_xvs_base);
        return (int32_t)g_xvs_base;
    }

    if (strcmp(name, "intuition.library") == 0) {
        g_openlibrary_success++;
        shim_track_library_open(INTUITION_FAKE_BASE);
        print_trace("[Exec] OpenLibrary('%s') -> fake base=0x%08X\n", name,
                    INTUITION_FAKE_BASE);
        return (int32_t)INTUITION_FAKE_BASE;
    }

    if (strcmp(name, "graphics.library") == 0) {
        g_openlibrary_success++;
        shim_track_library_open(GRAPHICS_FAKE_BASE);
        print_trace("[Exec] OpenLibrary('%s') -> fake base=0x%08X\n", name,
                    GRAPHICS_FAKE_BASE);
        return (int32_t)GRAPHICS_FAKE_BASE;
    }

    if (strcmp(name, "dos.library") == 0) {
        g_openlibrary_success++;
        shim_track_library_open(DOS_FAKE_BASE);
        print_trace("[Exec] OpenLibrary('%s') -> fake base=0x%08X\n", name,
                    DOS_FAKE_BASE);
        return (int32_t)DOS_FAKE_BASE;
    }

    if (strcmp(name, "utility.library") == 0) {
        g_openlibrary_success++;
        shim_track_library_open(UTILITY_FAKE_BASE);
        print_trace("[Exec] OpenLibrary('%s') -> fake base=0x%08X\n", name,
                    UTILITY_FAKE_BASE);
        return (int32_t)UTILITY_FAKE_BASE;
    }

    if (strcmp(name, "locale.library") == 0) {
        g_openlibrary_success++;
        shim_track_library_open(LOCALE_FAKE_BASE);
        print_trace("[Exec] OpenLibrary('%s') -> fake base=0x%08X\n", name,
                    LOCALE_FAKE_BASE);
        return (int32_t)LOCALE_FAKE_BASE;
    }

    if (strcmp(name, "gadtools.library") == 0) {
        g_openlibrary_success++;
        shim_track_library_open(INTUITION_FAKE_BASE);
        print_trace("[Exec] OpenLibrary('%s') -> fake base=0x%08X (MVP stub)\n",
                    name, INTUITION_FAKE_BASE);
        return (int32_t)INTUITION_FAKE_BASE;
    }

    if (strcmp(name, "xpkmaster.library") == 0) {
        if (g_xpkmaster_base) {
            g_openlibrary_success++;
            shim_track_library_open(g_xpkmaster_base);
            print_trace("[Exec] OpenLibrary('%s') -> base=0x%08X\n", name,
                        g_xpkmaster_base);
            return (int32_t)g_xpkmaster_base;
        }
        if (g_opening_xpkmaster) {
            print_trace("[Exec] OpenLibrary('%s') recursion guard hit\n", name);
            return 0;
        }
        g_opening_xpkmaster = 1;
        if (xpk_init_library() && g_xpkmaster_base) {
            g_opening_xpkmaster = 0;
            g_openlibrary_success++;
            shim_track_library_open(g_xpkmaster_base);
            print_trace(
                "[Exec] OpenLibrary('%s') initialized via XPK bridge base=0x%08X\n",
                name, g_xpkmaster_base);
            return (int32_t)g_xpkmaster_base;
        }
        g_opening_xpkmaster = 0;
        report_openlibrary_failure(name);
        return 0;
    }

    {
        uint32_t library_base = try_open_library(name);
        if (library_base) {
            g_openlibrary_success++;
            shim_track_library_open(library_base);
            return (int32_t)library_base;
        }
    }

    /* Na MVP inne biblioteki zwracamy jako „stub 0” (niezaładowane) */
    report_openlibrary_failure(name);
    return 0;
}
