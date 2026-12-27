#include "internal.h"

#include <stdlib.h>
#include <string.h>

/*
 * Statistics of memory (ADR-088). How many objects of each type exist is counted as they are made
 * and freed. What cells keep is only found by walking through it, when something asks.
 */

/* The kinds that programs see. The nodes inside vectors and tables are left out. */
static const struct {
    enum object_kind kind;
    const char *name;
} shown[ISTLE_LIVING_COUNT] = {
    {OBJECT_STRING, "string"}, {OBJECT_NODE, "list"},         {OBJECT_VECTOR, "vector"},
    {OBJECT_TABLE, "table"},   {OBJECT_FUNCTION, "function"}, {OBJECT_RESOURCE, "resource"},
    {OBJECT_FIBER, "fiber"},   {OBJECT_CELL, "cell"},         {OBJECT_CHANNEL, "channel"},
    {OBJECT_FRAME, "frame"},   {OBJECT_CODE, "code"},
};

const char *istle_living_name(size_t index) { return shown[index].name; }

void istle_memory_read(const istle_context *context, istle_memory_statistics *statistics) {
    *statistics = (istle_memory_statistics){.in_use = (uint64_t)core_memory_in_use(context)};
    for (size_t i = 0; i < ISTLE_LIVING_COUNT; i++) {
        statistics->living[i] = context->living[shown[i].kind];
    }
    for (size_t i = 0; i < CORE_POOL_COUNT; i++) {
        uint64_t count = context->pools[i].count;
        statistics->pool_objects += count;
        statistics->pool_bytes += count * (i + 1) * CORE_POOL_STEP;
    }
}

/* --- What cells keep --- */

/*
 * A walk goes through each object once. One with a single reference can only be reached once, so
 * only the others are remembered, in a table with open addressing.
 */
struct walk {
    struct object **pending;
    size_t pending_count;
    size_t pending_capacity;
    const struct object **seen;
    size_t seen_count;
    size_t seen_capacity; /* zero or a power of two */
};

static const struct object **find_seen(const struct walk *walk, const struct object *object) {
    size_t mask = walk->seen_capacity - 1;
    size_t i = (size_t)((uint64_t)(uintptr_t)object * UINT64_C(0x9E3779B97F4A7C15) >> 32) & mask;
    while (walk->seen[i] != NULL && walk->seen[i] != object) {
        i = (i + 1) & mask;
    }
    return &walk->seen[i];
}

static void grow_seen(struct walk *walk) {
    struct walk larger = {.seen_capacity = walk->seen_capacity == 0 ? 64 : 2 * walk->seen_capacity};
    larger.seen = istle_allocate(larger.seen_capacity * sizeof(struct object *));
    memset((void *)larger.seen, 0, larger.seen_capacity * sizeof(struct object *));
    for (size_t i = 0; i < walk->seen_capacity; i++) {
        if (walk->seen[i] != NULL) {
            *find_seen(&larger, walk->seen[i]) = walk->seen[i];
        }
    }
    istle_free((void *)walk->seen);
    walk->seen = larger.seen;
    walk->seen_capacity = larger.seen_capacity;
}

static void forget_seen(struct walk *walk) {
    istle_free((void *)walk->seen);
    walk->seen = NULL;
    walk->seen_count = 0;
    walk->seen_capacity = 0;
}

/* Leaves the object for later, unless it was already seen. */
static void reach(void *pointer, void *data) {
    struct object *object = pointer;
    struct walk *walk = data;
    if (object == NULL) {
        return;
    }
    if (object->references > 1) {
        if (walk->seen_count >= walk->seen_capacity / 2) {
            grow_seen(walk);
        }
        const struct object **place = find_seen(walk, object);
        if (*place != NULL) {
            return;
        }
        *place = object;
        walk->seen_count++;
    }
    if (walk->pending_count == walk->pending_capacity) {
        walk->pending = core_make_room((void *)walk->pending, walk->pending_count,
                                       &walk->pending_capacity, sizeof(struct object *));
    }
    walk->pending[walk->pending_count++] = object;
}

/*
 * Gives the bytes of an object, and reaches those that it refers to. What a program shares or runs
 * by itself is not of the cell: other cells, channels, fibers and the code of functions.
 */
static size_t visit(struct walk *walk, struct object *object) {
    switch ((enum object_kind)object->kind) {
    case OBJECT_STRING: {
        const struct string *string = (const struct string *)object;
        const struct buffer_storage *storage = string->storage;
        if (storage == NULL) {
            return core_object_room(sizeof *string + string->length + 1);
        }
        /* The buffers of a storage share its cost. */
        return core_object_room(sizeof *string) +
               (sizeof *storage + storage->capacity) / storage->references;
    }
    case OBJECT_NODE: {
        const struct node *node = (const struct node *)object;
        reach(core_counted_object(node->first), walk);
        reach(node->rest, walk);
        return core_object_room(sizeof *node);
    }
    case OBJECT_VECTOR: {
        const struct vector *vector = (const struct vector *)object;
        reach(vector->root, walk);
        return core_object_room(sizeof *vector) +
               (vector->positions == NULL ? 0 : vector->length * sizeof *vector->positions);
    }
    case OBJECT_VECTOR_NODE: {
        const struct vector_node *node = (const struct vector_node *)object;
        for (uint32_t i = 0; i < node->count; i++) {
            union vector_slot slot = node->slots[i];
            reach(node->leaf ? core_counted_object(slot.item) : (void *)slot.child, walk);
        }
        return core_object_room(core_vector_node_size(node));
    }
    case OBJECT_TABLE:
        reach(((const struct table *)object)->root, walk);
        return core_object_room(sizeof(struct table));
    case OBJECT_TABLE_NODE:
        core_table_node_visit(object, reach, walk);
        return core_object_room(core_table_node_size(object));
    case OBJECT_FRAME: {
        const struct frame *frame = (const struct frame *)object;
        for (size_t i = 0; i < frame->count; i++) {
            reach(core_counted_object(frame->slots[i]), walk);
        }
        reach(frame->parent, walk);
        return core_object_room(sizeof *frame + frame->count * sizeof frame->slots[0]);
    }
    case OBJECT_FUNCTION:
        reach(((const struct function *)object)->scope, walk);
        return core_object_room(sizeof(struct function));
    case OBJECT_RESOURCE:
        return sizeof(struct resource);
    case OBJECT_FIBER:
    case OBJECT_CELL:
    case OBJECT_CHANNEL:
    case OBJECT_CODE:
        break;
    }
    return 0;
}

static istle_status visit_all(istle_context *context, bool spends, struct walk *walk,
                              uint64_t *bytes) {
    while (walk->pending_count > 0) {
        if (spends && core_spend(context, 1, 0) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        *bytes += visit(walk, walk->pending[--walk->pending_count]);
    }
    return ISTLE_OK;
}

/* By the line that made them, and those without one last. */
static int compare_cells(const void *a, const void *b) {
    const struct position *first = &(*(const struct cell *const *)a)->made;
    const struct position *second = &(*(const struct cell *const *)b)->made;
    if (first->source != second->source) {
        if (first->source == NULL || second->source == NULL) {
            return first->source == NULL ? 1 : -1;
        }
        return strcmp(first->source->name, second->source->name);
    }
    return (first->line > second->line) - (first->line < second->line);
}

static int compare_places(const void *a, const void *b) {
    const istle_cell_place *first = a;
    const istle_cell_place *second = b;
    if (first->bytes != second->bytes) {
        return first->bytes < second->bytes ? 1 : -1;
    }
    if (first->source != second->source) {
        if (first->source == NULL || second->source == NULL) {
            return first->source == NULL ? 1 : -1;
        }
        return strcmp(first->source, second->source);
    }
    return (first->line > second->line) - (first->line < second->line);
}

istle_status istle_cells_measure(istle_context *context, bool spends, istle_cell_place **places,
                                 size_t *count) {
    struct cell **cells = NULL;
    size_t cell_count = 0;
    size_t capacity = 0;
    for (const struct state_link *link = context->states; link != NULL; link = link->next) {
        if (link->owner->kind == OBJECT_CELL) {
            if (cell_count == capacity) {
                cells = core_make_room((void *)cells, cell_count, &capacity, sizeof(struct cell *));
            }
            cells[cell_count++] = (struct cell *)link->owner;
        }
    }
    if (cell_count > 0) {
        qsort((void *)cells, cell_count, sizeof(struct cell *), compare_cells);
    }
    istle_cell_place *found = istle_allocate(cell_count * sizeof *found);
    size_t found_count = 0;
    struct walk walk = {0};
    istle_status status = ISTLE_OK;
    /* The cells of a place are walked through together, so that what they share counts once. */
    for (size_t i = 0; i < cell_count && status == ISTLE_OK; i++) {
        if (i == 0 || compare_cells(&cells[i - 1], &cells[i]) != 0) {
            const struct position *made = &cells[i]->made;
            forget_seen(&walk);
            found[found_count++] = (istle_cell_place){
                .source = made->source == NULL ? NULL : made->source->name, .line = made->line};
        }
        istle_cell_place *place = &found[found_count - 1];
        place->count++;
        place->bytes += sizeof(struct cell);
        reach(core_counted_object(cells[i]->value), &walk);
        status = spends ? core_spend(context, 1, 0) : ISTLE_OK;
        if (status == ISTLE_OK) {
            status = visit_all(context, spends, &walk, &place->bytes);
        }
    }
    istle_free((void *)walk.pending);
    forget_seen(&walk);
    istle_free((void *)cells);
    if (status != ISTLE_OK) {
        istle_free(found);
        return status;
    }
    if (found_count > 0) {
        qsort(found, found_count, sizeof *found, compare_places);
    }
    *places = found;
    *count = found_count;
    return ISTLE_OK;
}
