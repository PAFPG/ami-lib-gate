#include "m68k.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

#include <string.h>

int trap_handle_graphics_vector(int32_t lvo, uint32_t pc,
                                const trap_regs_t* regs) {
    if (lvo != -300)
        return 0;

    (void)regs;

    trap_emulate_vector_return(pc, 0);
    return 1;
}