#pragma once

#include <stdint.h>

void        lvo_registry_init(void);
const char* lvo_registry_lookup(const char* library_name, int32_t lvo);
