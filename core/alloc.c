#include "internal.h"

#include <stdlib.h>

/* Running out of memory is unrecoverable (ADR-006). */

void *istle_allocate(size_t size) { return istle_reallocate(NULL, size); }

void *istle_reallocate(void *memory, size_t size) {
    void *result = realloc(memory, size == 0 ? 1 : size); /* NULL only ever means failure */
    if (result == NULL) {
        abort();
    }
    return result;
}

void istle_free(void *memory) { free(memory); }
