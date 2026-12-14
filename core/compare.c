#include "internal.h"

#include <string.h>

/* Equality, the order of strings, and hashing. Equal values have equal hashes. */

/* --- Equality --- */

/* A growable stack of pairs of collections still to compare, so nesting needs no recursion. */
struct comparisons {
    struct value (*pairs)[2];
    size_t count;
    size_t capacity;
};

/* Leaves out the elements of collections. */
static bool equal_outside(struct value a, struct value b) {
    if (a.type != b.type) {
        return false;
    }
    switch (a.type) {
    case ISTLE_NIL:
        return true;
    case ISTLE_BOOLEAN:
        return a.as.boolean == b.as.boolean;
    case ISTLE_INTEGER:
        return a.as.integer == b.as.integer;
    case ISTLE_FLOAT:
        return a.as.floating == b.as.floating;
    case ISTLE_STRING:
    case ISTLE_BUFFER:
        return a.as.string->length == b.as.string->length &&
               memcmp(a.as.string->bytes, b.as.string->bytes, a.as.string->length) == 0;
    case ISTLE_SYMBOL:
    case ISTLE_KEYWORD:
        return a.as.symbol == b.as.symbol;
    case ISTLE_LIST:
    case ISTLE_ERROR:
        return true;
    case ISTLE_VECTOR:
        return a.as.vector->length == b.as.vector->length;
    case ISTLE_TABLE:
        return a.as.table->length == b.as.table->length;
    case ISTLE_FUNCTION:
        return a.as.function == b.as.function;
    case ISTLE_RESOURCE:
        return a.as.resource == b.as.resource;
    case ISTLE_FIBER:
        return a.as.fiber == b.as.fiber;
    }
    return false;
}

/* Compares two values, except for the elements of collections, which are left for later. */
static bool compare(struct comparisons *later, struct value a, struct value b) {
    if (!equal_outside(a, b)) {
        return false;
    }
    if (!core_has_elements(a)) {
        return true;
    }
    later->pairs =
        core_make_room(later->pairs, later->count, &later->capacity, sizeof later->pairs[0]);
    later->pairs[later->count][0] = a;
    later->pairs[later->count][1] = b;
    later->count++;
    return true;
}

static bool compare_lists(struct comparisons *later, const struct node *a, const struct node *b) {
    for (; a != b; a = a->rest, b = b->rest) { /* a shared tail is equal */
        if (a == NULL || b == NULL || !compare(later, a->first, b->first)) {
            return false;
        }
    }
    return true;
}

/* The lengths of vectors and tables are known to be equal here. */
static bool compare_vectors(struct comparisons *later, const struct vector *a,
                            const struct vector *b) {
    if (a->root == b->root && a->offset == b->offset) {
        return true;
    }
    struct vector_cursor left = core_vector_cursor(a);
    struct vector_cursor right = core_vector_cursor(b);
    const struct value *item;
    while ((item = core_vector_next(&left)) != NULL) {
        if (!compare(later, *item, *core_vector_next(&right))) {
            return false;
        }
    }
    return true;
}

/* Every key of one being in the other is enough, as there are as many keys in both. */
static bool compare_tables(struct comparisons *later, const struct table *a,
                           const struct table *b) {
    if (a->root == b->root) {
        return true;
    }
    struct table_cursor cursor = core_table_cursor(a);
    struct pair pair;
    struct pair other;
    while (core_table_next(&cursor, &pair)) {
        if (!core_table_candidate(b, *pair.key, &other) || !compare(later, *pair.key, *other.key) ||
            !compare(later, *pair.value, *other.value)) {
            return false;
        }
    }
    return true;
}

bool core_equal(struct value a, struct value b) {
    struct comparisons later = {0};
    bool equal = compare(&later, a, b);
    while (equal && later.count > 0) {
        later.count--;
        a = later.pairs[later.count][0];
        b = later.pairs[later.count][1];
        if (a.type == ISTLE_TABLE) {
            equal = compare_tables(&later, a.as.table, b.as.table);
        } else if (a.type == ISTLE_VECTOR) {
            equal = compare_vectors(&later, a.as.vector, b.as.vector);
        } else {
            equal = compare_lists(&later, a.as.list, b.as.list);
        }
    }
    istle_free(later.pairs);
    return equal;
}

/* --- Order --- */

/* In UTF-8, the order of the bytes is that of the code points. */
bool core_string_less(const struct string *a, const struct string *b) {
    int order = memcmp(a->bytes, b->bytes, a->length < b->length ? a->length : b->length);
    return order != 0 ? order < 0 : a->length < b->length;
}

/* --- Hashing --- */

uint32_t core_hash_bytes(const char *bytes, size_t length) { /* FNV-1a */
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; i++) {
        hash = (hash ^ (unsigned char)bytes[i]) * 16777619u;
    }
    return hash;
}

/* Spreads every bit over all the others, as the last step of MurmurHash3 does. */
static uint32_t mix(uint32_t hash) {
    hash = (hash ^ hash >> 16) * 0x85EBCA6Bu;
    hash = (hash ^ hash >> 13) * 0xC2B2AE35u;
    return hash ^ hash >> 16;
}

static uint32_t mix_wide(uint64_t bits) {
    return mix(mix((uint32_t)(bits >> 32)) ^ (uint32_t)bits);
}

/* Values of different types are never equal, so the type starts the hash. */
static uint32_t start_hash(istle_type type) { return mix((uint32_t)type + 1); }

static uint32_t hash_simple(struct value value) {
    uint32_t hash = 0;
    switch (value.type) {
    case ISTLE_BOOLEAN:
        hash = value.as.boolean ? 1 : 0;
        break;
    case ISTLE_INTEGER:
        hash = mix_wide((uint64_t)value.as.integer);
        break;
    case ISTLE_FLOAT: {
        double number = value.as.floating == 0 ? 0 : value.as.floating; /* 0.0 equals -0.0 */
        uint64_t bits;
        memcpy(&bits, &number, sizeof bits);
        hash = mix_wide(bits);
        break;
    }
    case ISTLE_STRING:
    case ISTLE_BUFFER:
        hash = core_hash_bytes(value.as.string->bytes, value.as.string->length);
        break;
    case ISTLE_SYMBOL:
    case ISTLE_KEYWORD:
        hash = value.as.symbol->hash;
        break;
    case ISTLE_FUNCTION:
    case ISTLE_RESOURCE:
    case ISTLE_FIBER:
        hash = mix_wide((uint64_t)(uintptr_t)value.as.object);
        break;
    default:
        break;
    }
    return mix(start_hash(value.type) ^ hash);
}

/* A collection whose hash is being computed. */
struct hashing {
    struct value collection;
    struct cursor cursor;
    uint32_t hash;
    uint32_t key; /* in a table, the hash of the key whose value comes next */
    bool has_key;
};

static void add_element(struct hashing *hashing, uint32_t element) {
    if (hashing->collection.type != ISTLE_TABLE) {
        hashing->hash = mix(hashing->hash ^ element) + 1;
    } else if (!hashing->has_key) {
        hashing->key = element;
        hashing->has_key = true;
    } else { /* a sum, since equal tables can have their pairs in different orders */
        hashing->hash += mix(hashing->key ^ mix(element + 1));
        hashing->has_key = false;
    }
}

/* A table keeps its hash, or tables nested as keys would be hashed again at every level. */
static uint32_t finish_hash(const struct hashing *hashing) {
    uint32_t hash = mix(hashing->hash);
    if (hashing->collection.type == ISTLE_TABLE) {
        hashing->collection.as.table->hash = hash;
        hashing->collection.as.table->hashed = true;
    }
    return hash;
}

uint32_t core_hash(struct value value) {
    struct hashing *nested = NULL; /* from the outermost collection inwards */
    size_t count = 0;
    size_t capacity = 0;
    uint32_t hash;
    for (;;) {
        if (value.type == ISTLE_TABLE && value.as.table->hashed) {
            hash = value.as.table->hash;
        } else if (core_has_elements(value)) {
            nested = core_make_room(nested, count, &capacity, sizeof nested[0]);
            nested[count++] = (struct hashing){
                .collection = value, .cursor = core_cursor(value), .hash = start_hash(value.type)};
            if (core_cursor_next(&nested[count - 1].cursor, &value)) {
                continue;
            }
            hash = finish_hash(&nested[--count]);
        } else {
            hash = hash_simple(value);
        }
        /* Hands the hash to the collection around it, which may complete that one too. */
        while (count > 0) {
            add_element(&nested[count - 1], hash);
            if (core_cursor_next(&nested[count - 1].cursor, &value)) {
                break;
            }
            hash = finish_hash(&nested[--count]);
        }
        if (count == 0) {
            istle_free(nested);
            return hash;
        }
    }
}
