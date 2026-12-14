#include "internal.h"

#include <stdlib.h>

/* Running out of memory is unrecoverable (ADR-006). */

void *core_allocate(size_t size) { return core_reallocate(NULL, size); }

void *core_reallocate(void *memory, size_t size) {
    void *result = realloc(memory, size);
    if (result == NULL) {
        abort();
    }
    return result;
}

void core_free(void *memory) { free(memory); }
