#include "lvo_registry.h"
#include "lvo.h"

#include <ctype.h>
#include <string.h>

enum
{
    LVO_REG_MAX = 4096,
    LIB_NAME_MAX = 64,
    FUNC_NAME_MAX = 96,
    LVO_LOOKUP_TABLE_SIZE = 8192
};

typedef struct
{
    char    library[LIB_NAME_MAX];
    int32_t lvo;
    char    function[FUNC_NAME_MAX];
} lvo_entry_t;

static lvo_entry_t g_entries[LVO_REG_MAX];
static uint32_t    g_entry_count = 0;
static uint32_t    g_lookup_table[LVO_LOOKUP_TABLE_SIZE];
static int         g_loaded = 0;

static uint32_t lvo_lookup_hash(const char* library, int32_t lvo) {
    uint32_t hash = 2166136261u;
    size_t   i;
    if (!library)
        return 0;
    for (i = 0; library[i]; i++) {
        hash ^= (uint8_t)library[i];
        hash *= 16777619u;
    }
    hash ^= (uint32_t)lvo;
    hash *= 16777619u;
    return hash & (LVO_LOOKUP_TABLE_SIZE - 1u);
}

static void lvo_lookup_insert(const char* library, int32_t lvo,
                              uint32_t entry_index) {
    uint32_t slot;
    uint32_t probe;
    if (!library)
        return;
    slot = lvo_lookup_hash(library, lvo);
    for (probe = 0; probe < LVO_LOOKUP_TABLE_SIZE; probe++) {
        uint32_t pos = (slot + probe) & (LVO_LOOKUP_TABLE_SIZE - 1u);
        uint32_t stored = g_lookup_table[pos];
        if (stored == 0u) {
            g_lookup_table[pos] = entry_index + 1u;
            return;
        }
        {
            const lvo_entry_t* e = &g_entries[stored - 1u];
            if (e->lvo == lvo && strcmp(e->library, library) == 0) {
                return;
            }
        }
    }
}

static const lvo_entry_t* lvo_lookup_find(const char* library, int32_t lvo) {
    uint32_t slot;
    uint32_t probe;
    if (!library)
        return NULL;
    slot = lvo_lookup_hash(library, lvo);
    for (probe = 0; probe < LVO_LOOKUP_TABLE_SIZE; probe++) {
        uint32_t pos = (slot + probe) & (LVO_LOOKUP_TABLE_SIZE - 1u);
        uint32_t stored = g_lookup_table[pos];
        if (stored == 0u) {
            return NULL;
        }
        {
            const lvo_entry_t* e = &g_entries[stored - 1u];
            if (e->lvo == lvo && strcmp(e->library, library) == 0) {
                return e;
            }
        }
    }
    return NULL;
}

static void trim_ws(char* text) {
    size_t len;
    size_t start = 0;
    if (!text)
        return;
    len = strlen(text);
    while (start < len && isspace((unsigned char)text[start]))
        start++;
    if (start > 0) {
        memmove(text, text + start, len - start + 1);
        len = strlen(text);
    }
    while (len > 0 && isspace((unsigned char)text[len - 1])) {
        text[len - 1] = 0;
        len--;
    }
}

static void to_lower_inplace(char* text) {
    size_t i;
    for (i = 0; text && text[i]; i++) {
        text[i] = (char)tolower((unsigned char)text[i]);
    }
}

static void normalize_library_name(char* out, size_t out_size, const char* in) {
    size_t i = 0;
    if (!out || out_size == 0)
        return;
    out[0] = 0;
    if (!in)
        return;

    while (*in && i + 1 < out_size) {
        char c = *in++;
        if (c == '(') {
            break;
        }
        out[i++] = c;
    }
    out[i] = 0;
    trim_ws(out);
    to_lower_inplace(out);
}

void lvo_registry_init(void) {
    uint32_t i;

    if (g_loaded)
        return;
    g_loaded = 1;
    g_entry_count = 0;
    memset(g_lookup_table, 0, sizeof(g_lookup_table));

    for (i = 0; i < LVO_DEFINITION_COUNT && g_entry_count < LVO_REG_MAX;
         i++) {
        const lvo_definition_t* definition = &g_lvo_definitions[i];
        const char*             library;
        lvo_entry_t*            entry = &g_entries[g_entry_count++];

        if (definition->library_index >= LVO_LIBRARY_COUNT) {
            g_entry_count--;
            continue;
        }
        library = g_lvo_libraries[definition->library_index];
        strncpy(entry->library, library, sizeof(entry->library) - 1);
        entry->library[sizeof(entry->library) - 1] = 0;
        entry->lvo = definition->lvo;
        strncpy(entry->function, definition->function, sizeof(entry->function) - 1);
        entry->function[sizeof(entry->function) - 1] = 0;
        lvo_lookup_insert(entry->library, entry->lvo, g_entry_count - 1u);
    }
}

const char* lvo_registry_lookup(const char* library_name, int32_t lvo) {
    char               norm[LIB_NAME_MAX];
    const lvo_entry_t* e;

    if (!library_name)
        return NULL;
    lvo_registry_init();

    normalize_library_name(norm, sizeof(norm), library_name);
    if (norm[0] == 0)
        return NULL;

    e = lvo_lookup_find(norm, lvo);
    if (e)
        return e->function;

    return NULL;
}
