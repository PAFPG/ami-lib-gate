#include "shim_api.h"
#include "../src/bridges/trap_dispatch_shared.h"
#include "../third_party/musashi/m68k.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

int32_t svc_allocmem(uint32_t size, uint32_t flags);
char    g_active_flow_name[16] = "";

static int failures = 0;

static void expect_true(const char* name, int condition) {
    if (!condition) {
        fprintf(stderr, "%s: expectation failed\n", name);
        failures++;
    }
}

static uint32_t query_avail_mem(uint32_t flags) {
    trap_regs_t regs = {0};

    regs.d1 = flags;
    expect_true("availmem-handler", trap_handle_exec_vector(
                                        -216, TRAP15_HANDLER, &regs));
    return (uint32_t)m68k_get_reg(NULL, M68K_REG_D0);
}

static void test_availmem_uses_configured_ram_and_allocator(void) {
    const uint32_t allocation_size = 1024u;
    const uint32_t expected_total = 12u * 1024u * 1024u;
    uint32_t       initial_free;
    uint32_t       initial_largest;
    uint32_t       after_alloc_free;
    uint32_t       after_alloc_largest;
    uint32_t       address;

    shim_heap_full_reset();
    expect_true("availmem-total-follows-configuration",
                query_avail_mem(AMIGA_MEMF_TOTAL) == expected_total);

    initial_free = query_avail_mem(0u);
    initial_largest = query_avail_mem(AMIGA_MEMF_LARGEST);
    expect_true("availmem-initial-free-is-positive", initial_free > 0u);
    expect_true("availmem-largest-matches-contiguous-free",
                initial_largest == initial_free);

    address = (uint32_t)svc_allocmem(allocation_size, 0u);
    expect_true("availmem-test-allocation-succeeds", address != 0u);
    after_alloc_free = query_avail_mem(0u);
    after_alloc_largest = query_avail_mem(AMIGA_MEMF_LARGEST);
    expect_true("availmem-free-shrinks-after-allocation",
                initial_free - after_alloc_free == allocation_size);
    expect_true("availmem-largest-shrinks-after-allocation",
                initial_largest - after_alloc_largest == allocation_size);

    svc_freemem(address);
    expect_true("availmem-free-restored-after-free",
                query_avail_mem(0u) == initial_free);
}

static void test_memf_clear_covers_alignment_padding(void) {
    uint32_t address;
    unsigned index;

    shim_heap_full_reset();
    memset(&g_ram[HEAP_BASE], 0xA5, 8u);

    address = (uint32_t)svc_allocmem(1u, 0x00010000u);

    expect_true("memf-clear-address", address == HEAP_BASE);
    for (index = 0u; index < 8u; index++) {
        if (g_ram[address + index] != 0u) {
            fprintf(stderr, "memf-clear-padding: byte %u is 0x%02X\n", index,
                    g_ram[address + index]);
            failures++;
        }
    }
}

static void test_low_heap_skips_guards(void) {
    uint32_t first;
    uint32_t second;

    shim_heap_full_reset();
    expect_true("zero-sized-guard-rejected",
                !exec_heap_guard_add(HEAP_BASE, 0u, "unit.zero"));
    expect_true("guard-added",
                exec_heap_guard_add(HEAP_BASE + 8u, 8u, "unit.gap"));

    first = (uint32_t)svc_allocmem(8u, 0u);
    second = (uint32_t)svc_allocmem(8u, 0u);

    expect_true("allocation-before-guard", first == HEAP_BASE);
    expect_true("allocation-after-guard", second == HEAP_BASE + 16u);
}

static void test_full_reset_removes_guards(void) {
    uint32_t address;

    shim_heap_full_reset();
    expect_true("reset-guard-added",
                exec_heap_guard_add(HEAP_BASE, 8u, "unit.reset"));
    shim_heap_full_reset();

    address = (uint32_t)svc_allocmem(8u, 0u);

    expect_true("reset-clears-guard", address == HEAP_BASE);
}

static void test_private_pool_owns_and_releases_allocations(void) {
    uint32_t pool;
    uint32_t first;
    uint32_t second;
    uint32_t address;

    shim_heap_full_reset();
    pool = (uint32_t)svc_create_private_pool(0x00010000u, 0x1000u, 0x100u);
    first = (uint32_t)svc_alloc_pooled(pool, 3u);
    second = (uint32_t)svc_alloc_pooled(pool, 9u);

    expect_true("private-pool-created", pool == HEAP_BASE);
    expect_true("first-pooled-allocation", first == HEAP_BASE + 32u);
    expect_true("second-pooled-allocation", second == HEAP_BASE + 40u);
    expect_true("pooled-free", svc_free_pooled(pool, first, 3u) == 0);
    expect_true("private-pool-deleted", svc_delete_private_pool(pool) == 0);

    address = (uint32_t)svc_allocmem(8u, 0u);
    expect_true("private-pool-releases-all-memory", address == HEAP_BASE);
}

static void test_private_pool_reset_discards_state(void) {
    uint32_t pool;
    uint32_t address;

    shim_heap_full_reset();
    pool = (uint32_t)svc_create_private_pool(0u, 0x1000u, 0x100u);
    expect_true("reset-pool-created", pool == HEAP_BASE);
    expect_true("reset-pooled-allocation",
                (uint32_t)svc_alloc_pooled(pool, 16u) == HEAP_BASE + 32u);

    shim_heap_full_reset();
    address = (uint32_t)svc_allocmem(8u, 0u);
    expect_true("reset-clears-private-pool", address == HEAP_BASE);
}

static void test_copy_mem_quick_uses_byte_count(void) {
    const uint32_t source = HOST_SCRATCH_BASE + 0x200u;
    const uint32_t destination = HOST_SCRATCH_BASE + 0x300u;
    const uint32_t length = 11u;
    trap_regs_t    regs;
    uint32_t       index;

    memset(&g_ram[source], 0x10, length);
    memset(&g_ram[destination], 0xA5, 32u);
    for (index = 0u; index < length; index++)
        g_ram[source + index] = (uint8_t)(index + 1u);

    memset(&regs, 0, sizeof(regs));
    regs.a0 = source;
    regs.a1 = destination;
    regs.d0 = length;
    trap_handle_exec_vector(-630, TRAP15_HANDLER, &regs);

    expect_true("copy-mem-quick-copies-requested-bytes",
                memcmp(&g_ram[source], &g_ram[destination], length) == 0);
    for (index = length; index < 32u; index++) {
        if (g_ram[destination + index] != 0xA5u) {
            fprintf(stderr, "copy-mem-quick-overrun: byte %u changed\n", index);
            failures++;
        }
    }
}

static void test_fake_library_vectors_do_not_overlap_headers(void) {
    expect_true("intuition-header-field-preserved",
                m68k_mem_rd32be_at(INTUITION_FAKE_BASE + 0x34u) == 0u);
    expect_true("intuition-version-preserved",
                m68k_mem_rd16be_at(INTUITION_FAKE_BASE + 0x14u) == 39u);
    expect_true("dos-vector-installed",
                m68k_mem_rd32be_at(DOS_FAKE_BASE - 4044u) == 0x4AFC4E75u);
}

static void test_one_megabyte_allocations_preserve_reserved_regions(void) {
  const uint32_t hunk_words[] = {
      0x000003F3u, 0u, 1u, 0u, 0u, 1u,
      0x000003E9u, 1u, 0x4E750000u, 0x000003F2u};
  uint8_t hunk_buffer[sizeof(hunk_words)];
  uint32_t timer_vector = m68k_mem_rd32be_at(TIMER_FAKE_BASE - 402u);
  uint32_t address;
  uint32_t loaded_base;
  unsigned index;

  shim_heap_full_reset();
  expect_true("low-heap-excludes-timer-base",
              !m68k_is_heap_address(TIMER_FAKE_BASE));
  expect_true("low-heap-excludes-locale-object",
              !m68k_is_heap_address(LOCALE_OBJECT_FAKE_BASE));

  address = (uint32_t)svc_allocmem(0x4000u, AMIGA_MEMF_CLEAR);

  expect_true("low-memory-allocation-after-reserved-regions",
              address > TIMER_FAKE_BASE);
  expect_true("low-memory-allocation-preserves-timer-vector",
              m68k_mem_rd32be_at(TIMER_FAKE_BASE - 402u) == timer_vector);

  for (index = 0u; index < sizeof(hunk_words) / sizeof(hunk_words[0]); index++)
    m68k_mem_wr32be_ptr(hunk_buffer + index * 4u, hunk_words[index]);

  loaded_base = load_hunk_buffer_into_68k_lowmem(
      hunk_buffer, sizeof(hunk_buffer), "unit.low-memory");

  expect_true("low-memory-hunk-after-reserved-regions",
              loaded_base > TIMER_FAKE_BASE);
}

int main(void) {
    if (!m68k_set_ram_size_megabytes(12u)) {
        fprintf(stderr, "failed to configure unit-test RAM\n");
        return 1;
    }
    if (!m68k_embed_init()) {
        fprintf(stderr, "runtime initialization failed\n");
        return 1;
    }

    test_memf_clear_covers_alignment_padding();
    test_low_heap_skips_guards();
    test_full_reset_removes_guards();
    test_private_pool_owns_and_releases_allocations();
    test_private_pool_reset_discards_state();
    test_availmem_uses_configured_ram_and_allocator();
    test_copy_mem_quick_uses_byte_count();
    test_fake_library_vectors_do_not_overlap_headers();
    m68k_embed_shutdown();

  if (!m68k_set_ram_size_megabytes(1u) || !m68k_embed_init()) {
    fprintf(stderr, "failed to initialize low-memory unit-test runtime\n");
    return 1;
  }
  test_one_megabyte_allocations_preserve_reserved_regions();
  m68k_embed_shutdown();

  if (failures != 0) {
    fprintf(stderr, "%d runtime memory test(s) failed\n", failures);
    return 1;
  }

    puts("runtime memory tests passed");
    return 0;
}
