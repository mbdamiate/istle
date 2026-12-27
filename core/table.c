#include "internal.h"

#include <string.h>

/*
 * Tables are trees that follow the hash of a key, five bits at a time. A node has an entry for each
 * group of bits in use: a pair, or a child when several keys share the group. Once the 32 bits are
 * used up, at the last level, a node is a plain list of the pairs whose keys have the same hash.
 * Updates copy as little as in vectors (ADR-013).
 */

enum { BITS = 5, HASH_BITS = 32 };

struct entry {
    struct table_node *child; /* NULL for a pair */
    struct value key;
    struct value value;
};

struct table_node {
    struct object object;
    uint32_t groups; /* a bit for each group in use; meaningless at the last level */
    uint32_t count;
    struct entry entries[];
};

/* --- Nodes --- */

static uint32_t group_bit(uint32_t hash, uint32_t shift) { return 1u << (hash >> shift & 31); }

/* Where the entry of the group is, or would be. */
static uint32_t entry_index(const struct table_node *node, uint32_t bit) {
    return (uint32_t)__builtin_popcount(node->groups & (bit - 1));
}

static size_t size_for(uint32_t count) {
    return sizeof(struct table_node) + count * sizeof(struct entry);
}

static struct table_node *new_node(istle_context *context) {
    struct table_node *node = core_allocate_object(context, size_for(0));
    *node = (struct table_node){.object = core_object(context, OBJECT_TABLE_NODE)};
    return node;
}

/* Takes over a node and returns one with the same entries that nothing else refers to. */
static struct table_node *own_node(istle_context *context, struct table_node *node) {
    if (node->object.references == 1) {
        return node;
    }
    struct table_node *copy = core_allocate_object(context, size_for(node->count));
    memcpy(copy, node, size_for(node->count));
    copy->object = core_object(context, OBJECT_TABLE_NODE);
    for (uint32_t i = 0; i < copy->count; i++) {
        core_retain_object(copy->entries[i].child);
        core_retain(copy->entries[i].key);
        core_retain(copy->entries[i].value);
    }
    core_release_object(context, node);
    return copy;
}

/* Both take over an owned node. */
static struct table_node *insert_entry(istle_context *context, struct table_node *node,
                                       uint32_t index, struct entry entry) {
    node = core_resize_object(context, node, size_for(node->count), size_for(node->count + 1));
    memmove(&node->entries[index + 1], &node->entries[index], (node->count - index) * sizeof entry);
    node->entries[index] = entry;
    node->count++;
    return node;
}

static struct table_node *delete_entry(istle_context *context, struct table_node *node,
                                       uint32_t index) {
    node->count--;
    memmove(&node->entries[index], &node->entries[index + 1],
            (node->count - index) * sizeof node->entries[0]);
    return core_resize_object(context, node, size_for(node->count + 1), size_for(node->count));
}

size_t core_table_node_size(const struct object *node) {
    return size_for(((const struct table_node *)node)->count);
}

void core_table_node_visit(struct object *object, void (*visit)(void *object, void *data),
                           void *data) {
    struct table_node *node = (struct table_node *)object;
    for (uint32_t i = 0; i < node->count; i++) {
        visit(node->entries[i].child, data);
        visit(core_counted_object(node->entries[i].key), data);
        visit(core_counted_object(node->entries[i].value), data);
    }
}

/* --- Updates --- */

static void replace_value(istle_context *context, struct entry *entry, struct value key,
                          struct value value) {
    struct value previous = entry->value;
    entry->value = value;
    core_release(context, previous);
    core_release(context, key);
}

/* Takes over the node, which may be NULL, the key and the value. */
static struct table_node *put(istle_context *context, struct table_node *node, uint32_t shift,
                              uint32_t hash, struct value key, struct value value, bool *added) {
    struct entry pair = {.key = key, .value = value};
    node = node == NULL ? new_node(context) : own_node(context, node);
    if (shift >= HASH_BITS) {
        for (uint32_t i = 0; i < node->count; i++) {
            if (core_equal(context, node->entries[i].key, key)) {
                replace_value(context, &node->entries[i], key, value);
                return node;
            }
        }
        *added = true;
        return insert_entry(context, node, node->count, pair);
    }
    uint32_t bit = group_bit(hash, shift);
    uint32_t index = entry_index(node, bit);
    if ((node->groups & bit) == 0) {
        *added = true;
        node->groups |= bit;
        return insert_entry(context, node, index, pair);
    }
    struct entry *entry = &node->entries[index];
    if (entry->child == NULL) {
        uint32_t other = core_hash(context, entry->key);
        if (other == hash && core_equal(context, entry->key, key)) {
            replace_value(context, entry, key, value);
            return node;
        }
        /* Two keys share the group, so the pair moves down to a child. */
        bool ignored;
        struct table_node *child =
            put(context, NULL, shift + BITS, other, entry->key, entry->value, &ignored);
        *entry = (struct entry){.child = child};
    }
    entry->child = put(context, entry->child, shift + BITS, hash, key, value, added);
    return node;
}

/* Takes over the node, which has the key. */
static struct table_node *delete(istle_context *context, struct table_node *node, uint32_t shift,
                                 uint32_t hash, struct value key) {
    node = own_node(context, node);
    uint32_t index = 0;
    if (shift >= HASH_BITS) {
        /* The last one is the key, unless a limit was reached, and then nobody sees the table. */
        while (index + 1 < node->count && !core_equal(context, node->entries[index].key, key)) {
            index++;
        }
    } else {
        index = entry_index(node, group_bit(hash, shift));
    }
    struct entry *entry = &node->entries[index];
    if (entry->child != NULL) {
        struct table_node *child = delete(context, entry->child, shift + BITS, hash, key);
        entry->child = child;
        if (child->count == 1 && child->entries[0].child == NULL) { /* a pair alone moves up */
            *entry = child->entries[0];
            context->living[OBJECT_TABLE_NODE]--;
            core_free_object(context, child, size_for(1)); /* the pair has moved out of it */
        }
        return node;
    }
    struct entry deleted = *entry;
    if (shift < HASH_BITS) {
        node->groups &= ~group_bit(hash, shift);
    }
    node = delete_entry(context, node, index);
    core_release(context, deleted.key);
    core_release(context, deleted.value);
    return node;
}

/* --- Tables --- */

struct table *core_table_new(istle_context *context) {
    struct table *table = core_allocate_object(context, sizeof *table);
    *table = (struct table){.object = core_object(context, OBJECT_TABLE)};
    return table;
}

/* Like own_node. The result forgets its hash, since it is about to change. */
static struct table *own_table(istle_context *context, struct table *table) {
    if (table->object.references > 1) {
        struct table *copy = core_table_new(context);
        copy->length = table->length;
        copy->root = table->root;
        core_retain_object(copy->root);
        core_release_object(context, table);
        return copy;
    }
    table->hashed = false;
    return table;
}

struct table *core_table_put(istle_context *context, struct table *table, struct value key,
                             struct value value) {
    uint32_t hash = core_hash(context, key);
    bool added = false;
    table = own_table(context, table);
    table->root = put(context, table->root, 0, hash, key, value, &added);
    table->length += added ? 1 : 0;
    return table;
}

struct table *core_table_of(istle_context *context, size_t count, const struct value *pairs) {
    enum { FEW = 32 };
    struct table *table = core_table_new(context);
    if (count == 0 || count > FEW) {
        for (size_t i = 0; i < count; i++) {
            table = core_table_put(context, table, pairs[2 * i], pairs[2 * i + 1]);
        }
        return table;
    }
    /* The hashes tell the size of the root, which then never moves to a larger pool. */
    uint32_t hashes[FEW];
    uint32_t groups = 0;
    for (size_t i = 0; i < count; i++) {
        hashes[i] = core_hash(context, pairs[2 * i]);
        groups |= group_bit(hashes[i], 0);
    }
    uint32_t entries = (uint32_t)__builtin_popcount(groups);
    struct table_node *root = core_allocate_object(context, size_for(entries));
    *root = (struct table_node){
        .object = core_object(context, OBJECT_TABLE_NODE), .groups = groups, .count = entries};
    table->root = root;
    uint32_t filled = 0; /* the groups whose entry is there */
    for (size_t i = 0; i < count; i++) {
        struct value key = pairs[2 * i];
        struct value value = pairs[2 * i + 1];
        uint32_t bit = group_bit(hashes[i], 0);
        bool added = true;
        if ((filled & bit) == 0) {
            filled |= bit;
            root->entries[entry_index(root, bit)] = (struct entry){.key = key, .value = value};
        } else { /* the root has the group, so it stays where it is */
            added = false;
            put(context, root, 0, hashes[i], key, value, &added);
        }
        table->length += added ? 1 : 0;
    }
    return table;
}

struct table *core_table_remove(istle_context *context, struct table *table, struct value key) {
    if (core_table_get(context, table, key) == NULL) {
        return table;
    }
    uint32_t hash = core_hash(context, key);
    if (context->pending_limit != CORE_NO_LIMIT) { /* the hash may be wrong, so the key is lost */
        return table;
    }
    table = own_table(context, table);
    table->root = delete(context, table->root, 0, hash, key);
    table->length--;
    return table;
}

bool core_table_candidate(istle_context *context, const struct table *table, struct value key,
                          struct pair *pair) {
    uint32_t hash = core_hash(context, key);
    const struct table_node *node = table->root;
    for (uint32_t shift = 0; node != NULL; shift += BITS) {
        uint32_t index = 0;
        if (shift >= HASH_BITS) {
            while (index < node->count && !core_equal(context, node->entries[index].key, key)) {
                index++;
            }
            if (index == node->count) {
                return false;
            }
        } else {
            uint32_t bit = group_bit(hash, shift);
            if ((node->groups & bit) == 0) {
                return false;
            }
            index = entry_index(node, bit);
        }
        const struct entry *entry = &node->entries[index];
        if (entry->child == NULL) {
            *pair = (struct pair){.key = &entry->key, .value = &entry->value};
            return true;
        }
        node = entry->child;
    }
    return false;
}

const struct value *core_table_get(istle_context *context, const struct table *table,
                                   struct value key) {
    struct pair pair;
    bool found =
        core_table_candidate(context, table, key, &pair) && core_equal(context, *pair.key, key);
    return found ? pair.value : NULL;
}

/* --- Walking --- */

size_t core_table_length(const struct table *table) { return table->length; }

struct table_cursor core_table_cursor(const struct table *table) {
    return (struct table_cursor){.root = table->root};
}

bool core_table_next(struct table_cursor *cursor, struct pair *pair) {
    const struct table_node *node = cursor->root;
    uint32_t level = 0;
    while (node != NULL) {
        if (cursor->indexes[level] == node->count) {
            if (level == 0) {
                return false;
            }
            /* This node is done: starts again from the root, past it. */
            cursor->indexes[level] = 0;
            cursor->indexes[level - 1]++;
            level = 0;
            node = cursor->root;
            continue;
        }
        const struct entry *entry = &node->entries[cursor->indexes[level]];
        if (entry->child == NULL) {
            cursor->indexes[level]++;
            *pair = (struct pair){.key = &entry->key, .value = &entry->value};
            return true;
        }
        node = entry->child;
        level++;
    }
    return false;
}
