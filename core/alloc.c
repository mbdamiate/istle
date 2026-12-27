#include "internal.h"

#include <stdlib.h>
#include <string.h>

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define CORE_ADDRESS_SANITIZER 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#define CORE_ADDRESS_SANITIZER 1
#endif

#ifdef CORE_ADDRESS_SANITIZER
/*
 * An object in a pool is unusable but for its link, so that using it after it was freed is still
 * found. The link stays visible, because LeakSanitizer does not follow pointers in hidden memory,
 * and the pools are still in use when a program ends with exit.
 */
#include <sanitizer/asan_interface.h>
#define HIDE(memory, size)                                                                         \
    ASAN_POISON_MEMORY_REGION((struct pooled *)(memory) + 1, (size) - sizeof(struct pooled))
#define SHOW(memory, size)                                                                         \
    ASAN_UNPOISON_MEMORY_REGION((struct pooled *)(memory) + 1, (size) - sizeof(struct pooled))
#else
#define HIDE(memory, size) ((void)(memory), (void)(size))
#define SHOW(memory, size) ((void)(memory), (void)(size))
#endif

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

void *core_allocate(istle_context *context, size_t size) {
    core_count_memory(context, size);
    return istle_allocate(size);
}

void core_free(istle_context *context, void *memory, size_t size) {
    context->memory_left += (int64_t)size;
    istle_free(memory);
}

/*
 * The pools (ADR-034). Pool i holds memory of at least (i + 1) * CORE_POOL_STEP bytes. Memory for a
 * small object is always rounded up to the size of its pool, so that resizing it within that size
 * needs nothing, and it goes back to that pool. The context counts all of it but what is in the
 * pools (ADR-055).
 */

enum { LARGEST = CORE_POOL_COUNT * CORE_POOL_STEP };

static size_t rounded(size_t size) {
    return size > LARGEST ? size : (size + CORE_POOL_STEP - 1) / CORE_POOL_STEP * CORE_POOL_STEP;
}

size_t core_object_room(size_t size) { return rounded(size); }

void *core_allocate_object(istle_context *context, size_t size) {
    size_t room = rounded(size);
    core_count_memory(context, room);
    if (room - 1 >= LARGEST) { /* a size of zero has no pool either */
        return istle_allocate(room);
    }
    struct pool *pool = &context->pools[(room - 1) / CORE_POOL_STEP];
    struct pooled *pooled = pool->first;
    if (pooled == NULL) {
        return istle_allocate(room);
    }
    SHOW(pooled, room);
    pool->first = pooled->next;
    if (pool->count-- > CORE_POOL_LIMIT) {
        context->pool_extra -= room;
    }
    return pooled;
}

void *core_resize_object(istle_context *context, void *memory, size_t size, size_t new_size) {
    if (rounded(size) == rounded(new_size)) {
        return memory;
    }
    if (size > LARGEST && new_size > LARGEST) {
        context->memory_left += (int64_t)size;
        core_count_memory(context, new_size);
        return istle_reallocate(memory, rounded(new_size));
    }
    void *moved = core_allocate_object(context, new_size);
    memcpy(moved, memory, size < new_size ? size : new_size);
    core_free_object(context, memory, size);
    return moved;
}

void core_free_object(istle_context *context, void *memory, size_t size) {
    size_t room = rounded(size);
    context->memory_left += (int64_t)room;
    if (room - 1 >= LARGEST) { /* a size of zero has no pool either */
        istle_free(memory);
        return;
    }
    struct pool *pool = &context->pools[(room - 1) / CORE_POOL_STEP];
    if (pool->count >= CORE_POOL_LIMIT) {
        if (room > CORE_POOL_EXTRA - context->pool_extra) {
            istle_free(memory);
            return;
        }
        context->pool_extra += room;
    }
    struct pooled *pooled = memory;
    pooled->next = pool->first;
    pool->first = pooled;
    pool->count++;
    HIDE(pooled, room);
}

void core_pools_destroy(istle_context *context) {
    for (size_t i = 0; i < CORE_POOL_COUNT; i++) {
        struct pool *pool = &context->pools[i];
        while (pool->first != NULL) {
            struct pooled *pooled = pool->first;
            SHOW(pooled, (i + 1) * CORE_POOL_STEP);
            pool->first = pooled->next;
            istle_free(pooled);
        }
        pool->count = 0;
    }
    context->pool_extra = 0;
}
