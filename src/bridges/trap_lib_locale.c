#include "m68k.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

#include <ctype.h>

static uint32_t locale_case_convert(uint32_t value, int upper) {
    unsigned char c = (unsigned char)(value & 0xFFu);
    c = (unsigned char)(upper ? toupper(c) : tolower(c));
    return (value & 0xFFFFFF00u) | (uint32_t)c;
}

int trap_handle_locale_vector(int32_t lvo, uint32_t pc,
                              const trap_regs_t* regs) {
    uint32_t result = 0;

    if (!regs)
        return 0;

    switch (lvo) {
        case -36: /* CloseCatalog */
        case -42: /* CloseLocale */
            result = 0;
            break;
        case -48: /* ConvToLower */
            result = locale_case_convert(regs->d0, 0);
            break;
        case -54: /* ConvToUpper */
            result = locale_case_convert(regs->d0, 1);
            break;
        case -72: /* GetCatalogStr */
            result = regs->a1;
            break;
        case -78: /* GetLocaleStr */
            result = 0;
            break;
        case -84: /* IsAlNum */
            result = isalnum((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -90: /* IsAlpha */
            result = isalpha((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -96: /* IsCntrl */
            result = iscntrl((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -102: /* IsDigit */
            result = isdigit((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -108: /* IsGraph */
            result = isgraph((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -114: /* IsLower */
            result = islower((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -120: /* IsPrint */
            result = isprint((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -126: /* IsPunct */
            result = ispunct((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -132: /* IsSpace */
            result = isspace((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -138: /* IsUpper */
            result = isupper((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -144: /* IsXDigit */
            result = isxdigit((unsigned char)(regs->d0 & 0xFFu)) ? 1u : 0u;
            break;
        case -150: /* OpenCatalogA */
        case -156: /* OpenLocale */
            result = LOCALE_OBJECT_FAKE_BASE;
            break;
        default:
            return 0;
    }

    trap_emulate_vector_return(pc, result);
    return 1;
}
