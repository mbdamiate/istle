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
 * the context and are not counted. The empty list has no object.
 */
struct value {
    istle_type type;
    union {
        bool boolean;
        int64_t integer;
        struct object *object;
        struct string *string;
        struct symbol *symbol;
        struct node *list;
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

/* Slots never move, since handles point at them. */
struct slot_chunk {
    struct slot_chunk *previous;
    struct slot_chunk *next;
    size_t used;
    struct istle_slot slots[CORE_SLOTS_PER_CHUNK];
};

/* A point in the stack of slots to return to. */
struct slot_mark {
    struct slot_chunk *chunk;
    size_t used;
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

/* alloc.c: these never return NULL. */
void *core_allocate(size_t size);
void *core_reallocate(void *memory, size_t size);
void core_free(void *memory);

/* value.c */
struct value core_nil(void);
struct value core_boolean(bool boolean);
struct value core_integer(int64_t integer);
struct value core_list(struct node *list);
struct value core_symbol_value(struct symbol *symbol);

/* The constructors below take over the references they are given. */
struct string *core_string_new(size_t length); /* the caller fills in the bytes */
struct node *core_node_new(struct value first, struct node *rest);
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

/* The length of the longest valid UTF-8 prefix. */
size_t core_utf8_prefix(const char *bytes, size_t length);

/* context.c */
struct symbol *core_intern(istle_context *context, const char *name, size_t length);
void core_define(struct symbol *symbol, struct value value); /* takes over the value */
void core_define_native(istle_context *context, const char *name, istle_function *function);

/* Moves a value into the current scope and returns its handle. */
istle_value core_handle(istle_context *context, struct value value);
struct slot_mark core_scope_open(const istle_context *context);
void core_scope_close(istle_context *context, struct slot_mark mark);

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
istle_status core_fail(istle_context *context, const char *format, ...);
void core_clear_error(istle_context *context);

/* Puts a position before the message, unless it already has one. */
void core_locate_error(istle_context *context, struct position position);

/* reader.c */
istle_status core_read(istle_context *context, const struct symbol *source, const char *bytes,
                       size_t length, struct node **program);
bool core_is_symbol_name(const char *name);

/* eval.c: evaluates the first element of a node, whose position locates errors. */
istle_status core_evaluate(istle_context *context, const struct node *at, struct value *result);

/* builtins.c */
void core_register_builtins(istle_context *context);

#endif
