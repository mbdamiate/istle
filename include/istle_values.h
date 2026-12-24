#ifndef ISTLE_VALUES_H
#define ISTLE_VALUES_H

/*
 * The values themselves, for the libraries that work on them directly instead of through the
 * handles of istle.h (ADR-083). Only text and json do, as measures justified it: the others include
 * istle.h alone. The names start with core_, as these are the functions that the core itself uses.
 *
 * A handle ends with its scope, but here every reference is counted by hand: whoever holds a value
 * owns one reference to its object, and gives it to someone else or releases it, also on the way to
 * a fault or an error. Destroying the context aborts the process if one was not given back.
 *
 * These functions trust the types that they are given, so check the type of a value before anything
 * else. A value never changes once a program can see it.
 */

#include "istle.h"

/* --- Representation --- */

/* Starts every reference-counted heap object. */
struct object {
    union {
        struct object *next_dead; /* used only while releasing */
        uint32_t hash;            /* of the bytes of a string or a buffer, when hashed */
    } as;
    uint32_t references;
    uint8_t kind;
    bool hashed;
};

/*
 * Whoever holds a value owns one reference to its object. Symbols are the exception: they belong to
 * the context and are not counted, and neither are keywords, which share the structure of the
 * symbol of the same name. The empty list has no object.
 *
 * In resolved code only (ADR-032), a symbol that names a local is found by its place in the frames
 * of its scope: depth and slot, which programs and libraries never see.
 */
struct value {
    istle_type type;
    uint16_t depth; /* of a local name: how many frames out from the innermost, plus one; else 0 */
    uint16_t slot;  /* of a local name: which slot of that frame */
    union {
        bool boolean;
        int64_t integer;
        double floating; /* always finite */
        struct object *object;
        struct string *string; /* of a buffer too */
        struct symbol *symbol; /* of a keyword too */
        struct node *list;     /* of an error too */
        struct vector *vector;
        struct table *table;
        struct function *function;
        struct resource *resource;
        struct fiber *fiber;
        struct cell *cell;
        struct channel *channel;
    } as;
};

/* The bytes are valid UTF-8 in a string, and can be any in a buffer. */
struct string {
    struct object object;
    size_t length;
    struct buffer_storage *storage; /* where the bytes of a buffer are, or NULL */
    char *bytes; /* followed by a null byte, except in a storage, which is only for buffers */
    char own_bytes[];
};

/* --- Functions on values --- */

/*
 * A function that works on values directly, without the handles and scopes of istle.h. The caller
 * owns the arguments, which the function may take, leaving nil, as an update reuses a value that
 * nothing else refers to. The function owns the result it gives, which starts as nil. It can pause
 * the fiber as a function of a library does, but cannot run code.
 */
typedef istle_status core_native(istle_context *context, size_t count, struct value *arguments,
                                 struct value *result);

/* The same as istle_definition, for these functions. */
struct core_definition {
    const char *name;
    core_native *function;
    istle_arguments arguments;
    const char *documentation;
};

/*
 * The same as istle_functions_register. The compiler turns the calls that name one of these into
 * direct calls, as it does with the functions of the core (ADR-034).
 */
istle_status core_functions_register(istle_context *context, size_t count,
                                     const struct core_definition *definitions);

/* --- References --- */

/*
 * Frees the object, whose last reference this was, and releases what it refers to. Releasing takes
 * the context of the value, so that what it frees goes back to the pools and is no longer counted.
 */
void core_release_last(istle_context *context, void *object);

/* Both ignore NULL. Inline, as the evaluator retains and releases at every step. */
static inline void core_retain_object(void *object) {
    if (object != NULL) {
        ((struct object *)object)->references++;
    }
}

static inline void core_release_object(istle_context *context, void *object) {
    struct object *counted = object;
    if (counted == NULL) {
        return;
    }
    if (counted->references > 1) {
        counted->references--;
        return;
    }
    core_release_last(context, counted);
}

/* The types whose values have an object, which the empty list does not. */
#define CORE_COUNTED_TYPES                                                                         \
    (1u << ISTLE_STRING | 1u << ISTLE_BUFFER | 1u << ISTLE_LIST | 1u << ISTLE_VECTOR |             \
     1u << ISTLE_TABLE | 1u << ISTLE_ERROR | 1u << ISTLE_FUNCTION | 1u << ISTLE_RESOURCE |         \
     1u << ISTLE_FIBER | 1u << ISTLE_CELL | 1u << ISTLE_CHANNEL)

/* Inline, as most values that the evaluator passes around have no object to count. */
static inline struct object *core_counted_object(struct value value) {
    return (unsigned)value.type < 32 && (CORE_COUNTED_TYPES >> value.type & 1u) != 0
               ? value.as.object
               : NULL;
}

static inline struct value core_retain(struct value value) {
    struct object *object = core_counted_object(value);
    if (object != NULL) {
        object->references++;
    }
    return value;
}

static inline void core_release(istle_context *context, struct value value) {
    struct object *object = core_counted_object(value);
    if (object != NULL) {
        core_release_object(context, object);
    }
}

/* --- Making values, which take over the references they are given --- */

static inline struct value core_nil(void) { return (struct value){.type = ISTLE_NIL}; }

static inline struct value core_boolean(bool boolean) {
    return (struct value){.type = ISTLE_BOOLEAN, .as.boolean = boolean};
}

static inline struct value core_integer(int64_t integer) {
    return (struct value){.type = ISTLE_INTEGER, .as.integer = integer};
}

/* The number must be finite. */
static inline struct value core_float(double floating) {
    return (struct value){.type = ISTLE_FLOAT, .as.floating = floating};
}

static inline struct value core_string(struct string *string) {
    return (struct value){.type = ISTLE_STRING, .as.string = string};
}

static inline struct value core_buffer(struct string *bytes) {
    return (struct value){.type = ISTLE_BUFFER, .as.string = bytes};
}

static inline struct value core_vector(struct vector *vector) {
    return (struct value){.type = ISTLE_VECTOR, .as.vector = vector};
}

static inline struct value core_table(struct table *table) {
    return (struct value){.type = ISTLE_TABLE, .as.table = table};
}

/* The caller fills in the bytes, which a null byte already follows. */
struct string *core_string_new(istle_context *context, size_t length);

/* The length of the longest valid UTF-8 prefix. */
size_t core_utf8_prefix(const char *bytes, size_t length);

/* A copy of the bytes, as a string or a buffer. A string faults if they are not valid UTF-8. */
istle_status core_copy_text(istle_context *context, istle_type type, const char *bytes,
                            size_t length, struct value *result);

/* A vector of these values, and a table of these pairs, each key followed by its value. */
struct vector *core_vector_of(istle_context *context, size_t count, const struct value *elements);
struct table *core_table_of(istle_context *context, size_t count, const struct value *pairs);

/* The keyword with this name, which must be valid and comes without the colon. */
struct value core_keyword_named(istle_context *context, const char *name);

/* A string with the value written as in source code. It takes over nothing. */
struct value core_to_text(istle_context *context, struct value value);

/* An error, as istle_error makes it. It takes over the details, a table. */
istle_status core_error_with(istle_context *context, const char *kind, const char *message,
                             struct table *details, struct value *result);

/* --- Reading values, which gives no references --- */

/* The bytes of the name of a keyword, without the colon, followed by a null byte. */
const char *core_keyword_name(struct value keyword, size_t *length);

/* A key of a table and its value. */
struct pair {
    const struct value *key;
    const struct value *value;
};

struct vector_cursor {
    const struct vector_node *root;
    const struct vector_node *leaf; /* NULL at the start */
    uint32_t shift;
    size_t position;
    size_t remaining;
};

/* One level for each five bits of a 32-bit hash, then one for keys with the same hash. */
#define CORE_TABLE_LEVELS 8

struct table_cursor {
    const struct table_node *root;
    uint32_t indexes[CORE_TABLE_LEVELS]; /* the path to the next pair */
};

/*
 * Walks through the elements of a collection or an error. Those of a table are each key followed by
 * its value. Holds no references.
 */
struct cursor {
    istle_type type;
    union {
        const struct node *list;
        struct vector_cursor vector;
        struct table_cursor table;
    } as;
    const struct value *value; /* in a table, the one that comes next; NULL before a key */
};

struct cursor core_cursor(struct value collection);

/* Takes the next element, without a reference to it. Returns whether there was one. */
bool core_cursor_next(struct cursor *cursor, struct value *element);

size_t core_table_length(const struct table *table); /* in pairs */
struct table_cursor core_table_cursor(const struct table *table);
bool core_table_next(struct table_cursor *cursor, struct pair *pair); /* false at the end */

#endif
