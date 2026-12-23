#include "internal.h"

#include <string.h>

/*
 * Vectors are trees in which each node has up to 32 slots, filled from the left, so a position
 * written in base 32 is the path to its item. An update copies only the nodes on that path, and not
 * even those when nothing else refers to them (ADR-013).
 */

enum { BITS = 5, MASK = (1 << BITS) - 1 };

/* --- Nodes --- */

/* The room of a node follows from its count, so that filling a node rarely reallocates it. */
static size_t room_for(uint32_t count) {
    size_t room = 4;
    while (room < count) {
        room *= 2;
    }
    return room;
}

static size_t size_for(uint32_t count) {
    return sizeof(struct vector_node) + room_for(count) * sizeof(union vector_slot);
}

static struct vector_node *new_node(istle_context *context, bool leaf) {
    struct vector_node *node = core_allocate_object(context, size_for(0));
    *node = (struct vector_node){.object = core_object(OBJECT_VECTOR_NODE), .leaf = leaf};
    return node;
}

/* Takes over a node and returns one with the same slots that nothing else refers to. */
static struct vector_node *own_node(istle_context *context, struct vector_node *node) {
    if (node->object.references == 1) {
        return node;
    }
    struct vector_node *copy = core_allocate_object(context, size_for(node->count));
    memcpy(copy, node, sizeof *node + node->count * sizeof node->slots[0]);
    copy->object = core_object(OBJECT_VECTOR_NODE);
    for (uint32_t i = 0; i < copy->count; i++) {
        if (copy->leaf) {
            core_retain(copy->slots[i].item);
        } else {
            core_retain_object(copy->slots[i].child);
        }
    }
    core_release_object(context, node);
    return copy;
}

/* The node must be owned and have room in its path. */
static struct vector_node *add_slot(istle_context *context, struct vector_node *node) {
    if (room_for(node->count + 1) != room_for(node->count)) {
        node = core_resize_object(context, node, size_for(node->count), size_for(node->count + 1));
    }
    union vector_slot *slot = &node->slots[node->count++];
    if (node->leaf) {
        slot->item = core_nil();
    } else {
        slot->child = NULL;
    }
    return node;
}

/* Sets the item at a position that exists or is the next one. Takes over the node and the item. */
static struct vector_node *put(istle_context *context, struct vector_node *node, uint32_t shift,
                               size_t position, struct value item) {
    uint32_t index = (position >> shift) & MASK;
    node = node == NULL ? new_node(context, shift == 0) : own_node(context, node);
    if (index == node->count) {
        node = add_slot(context, node);
    }
    union vector_slot *slot = &node->slots[index];
    if (shift == 0) {
        struct value previous = slot->item;
        slot->item = item;
        core_release(context, previous);
    } else {
        slot->child = put(context, slot->child, shift - BITS, position, item);
    }
    return node;
}

/* The leaf that has the position. */
static const struct vector_node *find_leaf(const struct vector_node *node, uint32_t shift,
                                           size_t position) {
    for (; shift > 0; shift -= BITS) {
        node = node->slots[(position >> shift) & MASK].child;
    }
    return node;
}

/* --- Vectors --- */

struct vector *core_vector_new(istle_context *context) {
    struct vector *vector = core_allocate_object(context, sizeof *vector);
    *vector = (struct vector){.object = core_object(OBJECT_VECTOR)};
    return vector;
}

void core_vector_free_positions(istle_context *context, struct vector *vector) {
    if (vector->positions != NULL) {
        core_free(context, vector->positions, vector->length * sizeof *vector->positions);
        vector->positions = NULL;
    }
}

/* Like own_node. The result has no positions, since it is about to change. */
static struct vector *own_vector(istle_context *context, struct vector *vector) {
    if (vector->object.references > 1) {
        struct vector *copy = core_vector_new(context);
        copy->offset = vector->offset;
        copy->length = vector->length;
        copy->shift = vector->shift;
        copy->root = vector->root;
        core_retain_object(copy->root);
        core_release_object(context, vector);
        return copy;
    }
    core_vector_free_positions(context, vector);
    return vector;
}

static void put_item(istle_context *context, struct vector *vector, size_t position,
                     struct value item) {
    vector->root = put(context, vector->root, vector->shift, position, item);
}

/* Takes over the vector and returns one without the items that rest left behind. */
static struct vector *compact(istle_context *context, struct vector *vector) {
    struct vector *compacted = core_vector_new(context);
    struct cursor cursor = core_cursor(core_vector(vector));
    struct value item;
    while (core_cursor_next(&cursor, &item)) {
        compacted = core_vector_append(context, compacted, core_retain(item));
    }
    core_release_object(context, vector);
    return compacted;
}

struct vector *core_vector_append(istle_context *context, struct vector *vector,
                                  struct value item) {
    /* Without this, a queue would keep every item that ever went through it. */
    if (vector->offset > MASK && vector->offset >= vector->length) {
        vector = compact(context, vector);
    }
    vector = own_vector(context, vector);
    size_t position = vector->offset + vector->length;
    if (position >> vector->shift > MASK) { /* the tree is full, so it grows a level */
        struct vector_node *root = add_slot(context, new_node(context, false));
        root->slots[0].child = vector->root;
        vector->root = root;
        vector->shift += BITS;
    }
    put_item(context, vector, position, item);
    vector->length++;
    return vector;
}

struct vector *core_vector_from(istle_context *context, size_t count, const istle_value *elements) {
    struct vector *vector = core_vector_new(context);
    if (count == 0 || count > MASK + 1) {
        for (size_t i = 0; i < count; i++) {
            vector = core_vector_append(context, vector, core_retain(elements[i]->value));
        }
        return vector;
    }
    /* A single leaf, made at once with the size that it would grow to. */
    struct vector_node *leaf = core_allocate_object(context, size_for((uint32_t)count));
    *leaf = (struct vector_node){
        .object = core_object(OBJECT_VECTOR_NODE), .leaf = true, .count = (uint32_t)count};
    for (size_t i = 0; i < count; i++) {
        leaf->slots[i].item = core_retain(elements[i]->value);
    }
    vector->root = leaf;
    vector->length = count;
    return vector;
}

struct vector *core_vector_put(istle_context *context, struct vector *vector, size_t index,
                               struct value item) {
    vector = own_vector(context, vector);
    put_item(context, vector, vector->offset + index, item);
    return vector;
}

struct value core_vector_get(const struct vector *vector, size_t index) {
    size_t position = vector->offset + index;
    return find_leaf(vector->root, vector->shift, position)->slots[position & MASK].item;
}

struct vector *core_vector_rest(istle_context *context, const struct vector *vector) {
    struct vector *rest = core_vector_new(context);
    if (vector->length > 1) {
        rest->offset = vector->offset + 1;
        rest->length = vector->length - 1;
        rest->shift = vector->shift;
        rest->root = vector->root;
        core_retain_object(rest->root);
    }
    return rest;
}

struct vector *core_vector_from_list(istle_context *context, const struct node *list) {
    struct vector *vector = core_vector_new(context);
    for (const struct node *node = list; node != NULL; node = node->rest) {
        vector = core_vector_append(context, vector, core_retain(node->first));
    }
    vector->positions = core_allocate(context, vector->length * sizeof *vector->positions);
    size_t index = 0;
    for (const struct node *node = list; node != NULL; node = node->rest) {
        vector->positions[index++] = node->position;
    }
    return vector;
}

struct node *core_vector_to_list(istle_context *context, const struct vector *vector) {
    struct node *first = NULL;
    struct node **tail = &first;
    struct vector_cursor cursor = core_vector_cursor(vector);
    const struct value *item;
    for (size_t i = 0; (item = core_vector_next(&cursor)) != NULL; i++) {
        *tail = core_node_new(context, core_retain(*item), NULL);
        if (vector->positions != NULL) {
            (*tail)->position = vector->positions[i];
        }
        tail = &(*tail)->rest;
    }
    return first;
}

size_t core_vector_node_size(const struct vector_node *node) { return size_for(node->count); }

/* --- Walking --- */

struct vector_cursor core_vector_cursor(const struct vector *vector) {
    return (struct vector_cursor){.root = vector->root,
                                  .shift = vector->shift,
                                  .position = vector->offset,
                                  .remaining = vector->length};
}

const struct value *core_vector_next(struct vector_cursor *cursor) {
    if (cursor->remaining == 0) {
        return NULL;
    }
    if (cursor->leaf == NULL || (cursor->position & MASK) == 0) {
        cursor->leaf = find_leaf(cursor->root, cursor->shift, cursor->position);
    }
    cursor->remaining--;
    return &cursor->leaf->slots[cursor->position++ & MASK].item;
}
