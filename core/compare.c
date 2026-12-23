#include "internal.h"

#include <string.h>

/* Equality, the order of strings, and hashing. Equal values have equal hashes. */

/* --- Equality --- */

/* A growable stack of pairs of collections still to compare, so nesting needs no recursion. */
struct comparisons {
    istle_context *context;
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
        return a.as.string == b.as.string ||
               (a.as.string->length == b.as.string->length &&
                memcmp(a.as.string->bytes, b.as.string->bytes, a.as.string->length) == 0);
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
    case ISTLE_CELL:
    case ISTLE_CHANNEL:
        return a.as.object == b.as.object;
    }
    return false;
}

/* Compares two values, except for the elements of collections, which are left for later. */
static bool compare(struct comparisons *later, struct value a, struct value b) {
    if (!equal_outside(a, b)) {
        return false;
    }
    if (!core_walk(later->context, 1, 0)) {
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
        if (!core_table_candidate(later->context, b, *pair.key, &other) ||
            !compare(later, *pair.key, *other.key) || !compare(later, *pair.value, *other.value)) {
            return false;
        }
    }
    return true;
}

bool core_equal(istle_context *context, struct value a, struct value b) {
    if (!core_has_elements(a)) {
        return equal_outside(a, b); /* the usual case, which takes no step */
    }
    struct comparisons later = {.context = context};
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

/*
 * SipHash-1-3, whose results nobody can predict without the seed (ADR-021). Everything that a
 * program can choose goes through it.
 */
struct sip {
    uint64_t a, b, c, d;
};

static uint64_t rotate(uint64_t bits, int count) { return bits << count | bits >> (64 - count); }

static void sip_round(struct sip *sip) {
    sip->a += sip->b;
    sip->b = rotate(sip->b, 13) ^ sip->a;
    sip->a = rotate(sip->a, 32);
    sip->c += sip->d;
    sip->d = rotate(sip->d, 16) ^ sip->c;
    sip->a += sip->d;
    sip->d = rotate(sip->d, 21) ^ sip->a;
    sip->c += sip->b;
    sip->b = rotate(sip->b, 17) ^ sip->c;
    sip->c = rotate(sip->c, 32);
}

static struct sip sip_start(const struct hash_seed *seed) {
    return (struct sip){.a = seed->first ^ 0x736F6D6570736575u,
                        .b = seed->second ^ 0x646F72616E646F6Du,
                        .c = seed->first ^ 0x6C7967656E657261u,
                        .d = seed->second ^ 0x7465646279746573u};
}

static void sip_add(struct sip *sip, uint64_t word) {
    sip->d ^= word;
    sip_round(sip);
    sip->a ^= word;
}

/* The last word holds the bytes left over and, at the top, the length of everything. */
static uint64_t sip_finish(struct sip *sip, uint64_t last) {
    sip_add(sip, last);
    sip->c ^= 0xFF;
    sip_round(sip);
    sip_round(sip);
    sip_round(sip);
    return sip->a ^ sip->b ^ sip->c ^ sip->d;
}

/* Four and eight bytes, the first one being the lowest. Compilers make each a single load. */
static uint64_t load_four(const unsigned char *bytes) {
    return (uint64_t)bytes[0] | (uint64_t)bytes[1] << 8 | (uint64_t)bytes[2] << 16 |
           (uint64_t)bytes[3] << 24;
}

static uint64_t load_eight(const unsigned char *bytes) {
    return load_four(bytes) | load_four(bytes + 4) << 32;
}

/* The same for fewer than eight bytes. Those read twice fall in the same place. */
static uint64_t load_few(const unsigned char *bytes, size_t count) {
    if (count >= 4) {
        return load_four(bytes) | load_four(bytes + count - 4) << (8 * (count - 4));
    }
    if (count == 0) {
        return 0;
    }
    size_t middle = count / 2;
    size_t last = count - 1;
    return (uint64_t)bytes[0] | (uint64_t)bytes[middle] << (8 * middle) |
           (uint64_t)bytes[last] << (8 * last);
}

struct hash_seed core_hash_seed(const unsigned char bytes[ISTLE_SEED_SIZE]) {
    return (struct hash_seed){.first = load_eight(bytes), .second = load_eight(bytes + 8)};
}

uint64_t core_hash_bytes(const struct hash_seed *seed, const char *bytes, size_t length) {
    const unsigned char *next = (const unsigned char *)bytes;
    struct sip sip = sip_start(seed);
    size_t left = length;
    for (; left >= 8; left -= 8, next += 8) {
        sip_add(&sip, load_eight(next));
    }
    return sip_finish(&sip, (uint64_t)length << 56 | load_few(next, left));
}

static uint32_t fold(uint64_t hash) { return (uint32_t)(hash ^ hash >> 32); }

static uint32_t hash_word(const struct hash_seed *seed, uint64_t word) {
    struct sip sip = sip_start(seed);
    sip_add(&sip, word);
    return fold(sip_finish(&sip, UINT64_C(8) << 56));
}

static uint32_t hash_both(const struct hash_seed *seed, uint32_t a, uint32_t b) {
    return hash_word(seed, (uint64_t)a << 32 | b);
}

/*
 * Spreads every bit over all the others, as the last step of MurmurHash3 does. Different numbers
 * stay different, so it needs no seed.
 */
static uint32_t mix(uint32_t hash) {
    hash = (hash ^ hash >> 16) * 0x85EBCA6Bu;
    hash = (hash ^ hash >> 13) * 0xC2B2AE35u;
    return hash ^ hash >> 16;
}

/* Values of different types are never equal, so the type starts the hash. */
static uint32_t start_hash(istle_type type) { return mix((uint32_t)type + 1); }

/* A string or a buffer never changes, so it keeps the hash of its bytes (ADR-070). */
static uint32_t hash_string(const struct hash_seed *seed, struct string *string) {
    if (!string->object.hashed) {
        string->object.as.hash = fold(core_hash_bytes(seed, string->bytes, string->length));
        string->object.hashed = true;
    }
    return string->object.as.hash;
}

static uint32_t hash_simple(const struct hash_seed *seed, struct value value) {
    uint32_t hash = 0;
    switch (value.type) {
    case ISTLE_BOOLEAN:
        hash = value.as.boolean ? 1 : 0;
        break;
    case ISTLE_INTEGER:
        hash = hash_word(seed, (uint64_t)value.as.integer);
        break;
    case ISTLE_FLOAT: {
        double number = value.as.floating == 0 ? 0 : value.as.floating; /* 0.0 equals -0.0 */
        uint64_t bits;
        memcpy(&bits, &number, sizeof bits);
        hash = hash_word(seed, bits);
        break;
    }
    case ISTLE_STRING:
    case ISTLE_BUFFER:
        hash = hash_string(seed, value.as.string);
        break;
    case ISTLE_SYMBOL:
    case ISTLE_KEYWORD:
        hash = value.as.symbol->hash;
        break;
    case ISTLE_FUNCTION:
    case ISTLE_RESOURCE:
    case ISTLE_FIBER:
    case ISTLE_CELL:
    case ISTLE_CHANNEL:
        hash = hash_word(seed, (uint64_t)(uintptr_t)value.as.object);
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

static void add_element(const struct hash_seed *seed, struct hashing *hashing, uint32_t element) {
    if (hashing->collection.type != ISTLE_TABLE) {
        hashing->hash = hash_both(seed, hashing->hash, element);
    } else if (!hashing->has_key) {
        hashing->key = element;
        hashing->has_key = true;
    } else { /* a sum, since equal tables can have their pairs in different orders */
        hashing->hash += hash_both(seed, hashing->key, element);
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

uint32_t core_hash(istle_context *context, struct value value) {
    const struct hash_seed *seed = &context->seed;
    if (!core_has_elements(value)) {
        return hash_simple(seed, value); /* the usual case */
    }
    struct hashing *nested = NULL; /* from the outermost collection inwards */
    size_t count = 0;
    size_t capacity = 0;
    uint32_t hash;
    for (;;) {
        if (value.type == ISTLE_TABLE && value.as.table->hashed) {
            hash = value.as.table->hash;
        } else if (core_has_elements(value)) {
            if (!core_walk(context, 1, 0)) {
                istle_free(nested);
                return 0;
            }
            nested = core_make_room(nested, count, &capacity, sizeof nested[0]);
            nested[count++] = (struct hashing){
                .collection = value, .cursor = core_cursor(value), .hash = start_hash(value.type)};
            if (core_cursor_next(&nested[count - 1].cursor, &value)) {
                continue;
            }
            hash = finish_hash(&nested[--count]);
        } else {
            hash = hash_simple(seed, value);
        }
        /* Hands the hash to the collection around it, which may complete that one too. */
        while (count > 0) {
            add_element(seed, &nested[count - 1], hash);
            core_count_steps(context, 1); /* the next collection looks */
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
