#include "bridge_utils.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

static void expect_resolved(const char* name, uint32_t requested_sp,
                            uint32_t current_sp, uint32_t outer_stop_pc,
                            uint32_t expected_sp) {
    uint32_t actual_sp = 0u;

    if (!bridge_resolve_call_sp(requested_sp, current_sp, outer_stop_pc,
                                &actual_sp) ||
        actual_sp != expected_sp) {
        fprintf(stderr, "%s: expected 0x%08X, got 0x%08X\n", name, expected_sp,
                actual_sp);
        failures++;
    }
}

static void expect_rejected(const char* name, uint32_t requested_sp,
                            uint32_t current_sp, uint32_t outer_stop_pc) {
    uint32_t actual_sp = 0u;

    if (bridge_resolve_call_sp(requested_sp, current_sp, outer_stop_pc,
                               &actual_sp)) {
        fprintf(stderr, "%s: unexpectedly resolved to 0x%08X\n", name,
                actual_sp);
        failures++;
    }
}

static void expect_missing_output_rejected(void) {
    if (bridge_resolve_call_sp(0x000F0000u, 0x00080000u, 0u, NULL)) {
        fprintf(stderr, "missing-output: unexpectedly accepted NULL output\n");
        failures++;
    }
}

static void expect_stack_bounds(const char* name, uint32_t sp,
                                uint32_t expected_lower,
                                uint32_t expected_upper) {
    uint32_t actual_lower = 0u;
    uint32_t actual_upper = 0u;

    if (!bridge_stack_bounds_for_sp(sp, &actual_lower, &actual_upper) ||
        actual_lower != expected_lower || actual_upper != expected_upper) {
        fprintf(stderr,
                "%s: expected [0x%08X, 0x%08X], got [0x%08X, 0x%08X]\n",
                name, expected_lower, expected_upper, actual_lower, actual_upper);
        failures++;
    }
}

static void expect_stack_bounds_rejected(const char* name, uint32_t sp) {
    uint32_t lower = 0u;
    uint32_t upper = 0u;

    if (bridge_stack_bounds_for_sp(sp, &lower, &upper)) {
        fprintf(stderr, "%s: unexpectedly resolved [0x%08X, 0x%08X]\n", name,
                lower, upper);
        failures++;
    }
}

static void expect_nested_frame_preserves_outer_sentinels(void) {
    enum
    {
        TEST_RAM_BASE = BRIDGE_NESTED_STACK_LOWEST_TOP -
                        BRIDGE_NESTED_STACK_STRIDE,
        TEST_RAM_END = 0x000F0000u,
        OUTER_SENTINEL_LOW = 0x000CFFF0u,
        OUTER_SENTINEL_HIGH = 0x000CFFFCu
    };
    static unsigned char test_ram[TEST_RAM_END - TEST_RAM_BASE];
    const unsigned char  sentinel_low[] = {0x11u, 0x22u, 0x33u, 0x44u};
    const unsigned char  sentinel_high[] = {0x55u, 0x66u, 0x77u, 0x88u};
    uint32_t             inner_sp = 0u;

    memset(test_ram, 0, sizeof(test_ram));
    memcpy(&test_ram[OUTER_SENTINEL_LOW - TEST_RAM_BASE], sentinel_low,
           sizeof(sentinel_low));
    memcpy(&test_ram[OUTER_SENTINEL_HIGH - TEST_RAM_BASE], sentinel_high,
           sizeof(sentinel_high));

    if (!bridge_resolve_call_sp(0x000D0000u, OUTER_SENTINEL_HIGH,
                                0x00000546u, &inner_sp)) {
        fprintf(stderr, "nested-sentinel: failed to resolve inner stack\n");
        failures++;
        return;
    }

    memset(&test_ram[inner_sp - BRIDGE_NESTED_STACK_STRIDE - TEST_RAM_BASE],
           0xA5, BRIDGE_NESTED_STACK_STRIDE);

    if (memcmp(&test_ram[OUTER_SENTINEL_LOW - TEST_RAM_BASE], sentinel_low,
               sizeof(sentinel_low)) != 0 ||
        memcmp(&test_ram[OUTER_SENTINEL_HIGH - TEST_RAM_BASE], sentinel_high,
               sizeof(sentinel_high)) != 0) {
        fprintf(stderr, "nested-sentinel: inner stack overwrote outer frame\n");
        failures++;
    }
}

int main(void) {
    expect_resolved("top-level", 0x000F0000u, 0x00080000u, 0u, 0x000F0000u);
    expect_resolved("nested-other", 0x000F0000u, 0x000EFFFCu, 0x00000586u,
                    0x000E0000u);
    expect_resolved("nested-library-init", 0x000E0000u, 0x000EFF40u,
                    0x00000564u, 0x000E0000u);
    expect_resolved("nested-utility", 0x000D0000u, 0x000CFFFCu, 0x00000546u,
                    0x000C0000u);
    expect_resolved("nested-xvs", 0x0007FF00u, 0x0007FEFCu, 0x000004A6u,
                    0x000C0000u);
    expect_resolved("nested-exact-boundary", 0x000F0000u, 0x000C0000u,
                    0x00000586u, 0x000B0000u);
    expect_resolved("nested-deeper", 0x000F0000u, 0x000AFFF0u, 0x00000586u,
                    0x000A0000u);
    expect_rejected("nested-exhausted", 0x000F0000u, 0x00090000u,
                    0x00000586u);
    expect_rejected("odd-request", 0x000F0001u, 0x00080000u, 0u);
    expect_missing_output_rejected();
    expect_stack_bounds("xvs-bounds", 0x0007FEFCu, 0x0006FF00u,
                        0x0007FF00u);
    expect_stack_bounds("nested-bounds", 0x000BFFF0u, 0x000B0000u,
                        0x000C0000u);
    expect_stack_bounds("top-boundary", 0x000F0000u, 0x000E0000u,
                        0x000F0000u);
    expect_stack_bounds_rejected("below-reserved-stacks", 0x00080000u);
    expect_stack_bounds_rejected("above-reserved-stacks", 0x00100000u);
    expect_nested_frame_preserves_outer_sentinels();

    if (failures != 0) {
        fprintf(stderr, "%d bridge stack test(s) failed\n", failures);
        return 1;
    }

    puts("bridge stack tests passed");
    return 0;
}
