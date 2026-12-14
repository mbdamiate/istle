#ifndef ISTLE_INTERNAL_H
#define ISTLE_INTERNAL_H

/* Shared by the files of the core. Plugins never include this header. */

#include "istle.h"

/* Both limits keep recursion within an 8 MiB C stack, sanitized builds included. */
#define CORE_MAX_READ_DEPTH 1000
#define CORE_MAX_EVALUATION_DEPTH 5000

/* --- Values --- */

/* Starts every reference-counted heap object. */
struct object {
    struct object *next_dead; /* used only while releasing */
    uint32_t references;
    uint8_t kind;
};

/*
 * Whoever holds a value owns one reference to its object. Symbols are the exception: they belong to
 * the context and are not counted, and neither are keywords, which share the structure of the
 * symbol of the same name. The empty list has no object.
 */
struct value {
    istle_type type;
    union {
        bool boolean;
        int64_t integer;
        double floating; /* always finite */
        struct object *object;
        struct string *string;
        struct symbol *symbol; /* of a keyword too */
        struct node *list;
        struct vector *vector;
        struct function *function;
    } as;
};

struct string {
    struct object object;
    size_t length;
    char bytes[]; /* followed by a null byte */
};

enum special_form {
    NOT_SPECIAL,
    SPECIAL_DEFINE,
    SPECIAL_FN,
    SPECIAL_LET,
    SPECIAL_IF,
    SPECIAL_DO,
    SPECIAL_QUOTE
};

/* Unique per name within a context, so symbols are compared by address. */
struct symbol {
    struct symbol *next; /* in the same bucket */
    uint32_t hash;
    enum special_form special;
    bool defined;
    struct value global; /* meaningful when defined */
    size_t length;
    char name[]; /* followed by a null byte */
};

struct position {
    const struct symbol *source; /* NULL when the node does not come from source text */
    uint32_t line;
    uint32_t column;
};

/* A list is its first node. The position is that of the element, not of the list. */
struct node {
    struct object object;
    struct value first;
    struct node *rest;
    struct position position;
};

/* The items are in the storage of this vector, or in that of its owner, which it shares. */
struct vector {
    struct object object;
    struct vector *owner; /* NULL when the items are its own */
    size_t length;
    const struct value *items;
    struct position *positions; /* of each item; NULL when they do not come from source text */
    struct value storage[];
};

/* Walks through the elements of a list or a vector. Holds no references. */
struct cursor {
    bool is_list;
    const struct node *node;
    const struct value *items;
    size_t remaining; /* of the items */
};

/* One local name. Frames are chained from the innermost name outwards. */
struct frame {
    struct object object;
    struct frame *parent;
    const struct symbol *name;
    struct value value;
};

struct function {
    struct object object;
    istle_function *native; /* NULL for a function written in Istle */
    struct node *parameters;
    struct node *body;
    struct frame *scope;
};

/* --- Context --- */

struct istle_slot {
    struct value value;
};

#define CORE_SLOTS_PER_CHUNK 256

/* Slots never move, since handles point at them. A scope is the number of slots in use. */
struct slot_chunk {
    size_t before; /* slots in the previous chunks */
    struct slot_chunk *previous;
    struct slot_chunk *next;
    size_t used;
    struct istle_slot slots[CORE_SLOTS_PER_CHUNK];
};

struct istle_context {
    struct symbol **buckets;
    size_t bucket_count;
    size_t symbol_count;
    struct symbol *quote;
    struct slot_chunk *slots;
    size_t depth; /* of nested evaluations */
    bool plugin_declared;
    char *error; /* NULL when there is none */
    bool error_located;
};

/* value.c */
struct value core_nil(void);
struct value core_boolean(bool boolean);
struct value core_integer(int64_t integer);
struct value core_float(double floating); /* must be finite */
struct value core_list(struct node *list);
struct value core_symbol_value(struct symbol *symbol);
struct value core_keyword(struct symbol *name);
struct value core_vector(struct vector *vector);

/* The constructors below take over the references they are given. */
struct string *core_string_new(size_t length); /* the caller fills in the bytes */
struct node *core_node_new(struct value first, struct node *rest);

/* An empty vector with room for the capacity, which core_vector_append fills. */
struct vector *core_vector_new(size_t capacity);
void core_vector_append(struct vector *vector, struct value item);

/* A new vector with all but the first item, if any, which shares the storage of this one. */
struct vector *core_vector_rest(struct vector *vector);

struct frame *core_frame_new(struct frame *parent, const struct symbol *name, struct value value);
struct function *core_function_new(istle_function *native, struct node *parameters,
                                   struct node *body, struct frame *scope);

struct value core_retain(struct value value);
void core_release(struct value value);
void core_retain_object(void *object);  /* ignores NULL */
void core_release_object(void *object); /* ignores NULL */

const char *core_type_name(istle_type type); /* with its article */
bool core_equal(struct value a, struct value b);
struct value core_to_text(struct value value);

bool core_is_sequence(struct value value);
struct cursor core_cursor(struct value sequence);
size_t core_cursor_count(struct cursor cursor); /* of the elements left */

/* Takes the next element, without a reference to it. Returns whether there was one. */
bool core_cursor_next(struct cursor *cursor, struct value *element);

/* The length of the longest valid UTF-8 prefix. */
size_t core_utf8_prefix(const char *bytes, size_t length);

/* number.c */

/* Reads digits, with or without a fraction and an exponent. False if it does not fit in a float. */
bool core_parse_float(const char *bytes, size_t length, double *result);

#define CORE_FLOAT_TEXT_SIZE 32

/* Writes the shortest text that reads back as the same float, and never as an integer. */
void core_format_float(double number, char text[CORE_FLOAT_TEXT_SIZE]);

double core_to_float(struct value number);      /* rounds large integers */
bool core_less(struct value a, struct value b); /* compares numbers exactly */

/* context.c */
struct symbol *core_intern(istle_context *context, const char *name, size_t length);
void core_define(struct symbol *symbol, struct value value); /* takes over the value */
void core_define_native(istle_context *context, const char *name, istle_function *function);

/* Moves a value into the current scope and returns its handle. */
istle_value core_handle(istle_context *context, struct value value);

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
istle_status core_fail(istle_context *context, const char *format, ...);
void core_clear_error(istle_context *context);

/* Puts a position before the message, unless it already has one. */
void core_locate_error(istle_context *context, struct position position);

/* reader.c: gives ISTLE_INCOMPLETE when the source ends in the middle of a form. */
istle_status core_read(istle_context *context, const struct symbol *source, const char *bytes,
                       size_t length, struct node **program);
bool core_is_symbol_name(const char *name);

/* eval.c: evaluates the first element of a node, whose position locates errors. */
istle_status core_evaluate(istle_context *context, const struct node *at, struct value *result);

/* builtins.c */
void core_register_builtins(istle_context *context);

#endif
