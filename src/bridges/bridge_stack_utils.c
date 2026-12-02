#include "bridge_utils.h"
#include "shim_api.h"

int bridge_resolve_call_sp(uint32_t requested_sp, uint32_t current_sp,
                           uint32_t outer_stop_pc, uint32_t* out_sp) {
    uint32_t candidate;
    uint32_t current_lower;
    uint32_t current_upper;
    uint32_t requested_lower;
    uint32_t requested_upper;

    if (!out_sp || requested_sp == 0u || (requested_sp & 1u) != 0u)
        return 0;

    if (outer_stop_pc == 0u) {
        *out_sp = requested_sp;
        return 1;
    }

    if (!bridge_stack_bounds_for_sp(requested_sp, &requested_lower,
                                    &requested_upper)) {
        return 0;
    }

    if (current_sp <= 0x0007FF00u) {
        *out_sp = BRIDGE_NESTED_STACK_FIRST_TOP;
        return 1;
    }

    if (!bridge_stack_bounds_for_sp(current_sp, &current_lower,
                                    &current_upper)) {
        *out_sp = requested_sp;
        return 1;
    }

    if (requested_upper <= current_lower) {
        *out_sp = requested_sp;
        return 1;
    }

    candidate = current_lower;
    if (candidate < BRIDGE_NESTED_STACK_LOWEST_TOP)
        return 0;

    *out_sp = candidate;
    return 1;
}

int bridge_stack_bounds_for_sp(uint32_t sp, uint32_t* out_lower,
                               uint32_t* out_upper) {
    uint32_t upper;

    if (!out_lower || !out_upper || sp == 0u || (sp & 1u) != 0u)
        return 0;

    if (sp <= EXEC_CALL_SP_XVS &&
        sp >= EXEC_CALL_SP_XVS - BRIDGE_NESTED_STACK_STRIDE) {
        upper = EXEC_CALL_SP_XVS;
    } else {
        if (sp > UINT32_MAX - (BRIDGE_NESTED_STACK_STRIDE - 1u))
            return 0;
        upper = (sp + BRIDGE_NESTED_STACK_STRIDE - 1u) &
                ~(BRIDGE_NESTED_STACK_STRIDE - 1u);
        if (upper < BRIDGE_NESTED_STACK_LOWEST_TOP ||
            upper > EXEC_CALL_SP_OTHER) {
            return 0;
        }
    }

    if (upper < BRIDGE_NESTED_STACK_STRIDE)
        return 0;
    *out_lower = upper - BRIDGE_NESTED_STACK_STRIDE;
    *out_upper = upper;
    return 1;
}
