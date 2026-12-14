#ifndef ISTLE_INTERNAL_H
#define ISTLE_INTERNAL_H

/* Shared by the files of the core. Plugins never include this header. */

#include "istle.h"

/* Both limits keep recursion within an 8 MiB C stack, sanitized builds included. */
#define CORE_MAX_READ_DEPTH 1000
#define CORE_MAX_EVALUATION_DEPTH 5000

/* --- Values --- */

enum object_kind {
    OBJECT_STRING,
    OBJECT_NODE,
    OBJECT_VECTOR,
    OBJECT_VECTOR_NODE,
    OBJECT_TABLE,
    OBJECT_TABLE_NODE,
    OBJECT_FRAME,
    OBJECT_FUNCTION,
    OBJECT_RESOURCE
};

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
        struct string *string; /* of a buffer too */
        struct symbol *symbol; /* of a keyword too */
        struct node *list;     /* of an error too */
        struct vector *vector;
        struct table *table;
        struct function *function;
        struct resource *resource;
    } as;
};

/* The bytes are valid UTF-8 in a string, and can be any in a buffer. */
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
    SPECIAL_TRY,
    SPECIAL_QUOTE,
    SPECIAL_MACRO,
    SPECIAL_TEMPLATE,
    SPECIAL_FILL,
    SPECIAL_FILL_ALL
};

/* Unique per name within a context, so symbols are compared by address. */
struct symbol {
    struct symbol *next; /* in the same bucket */
    uint32_t hash;
    enum special_form special;
    bool defined;
    bool macro;          /* defined as one, so the global is its function and not a value */
    struct value global; /* meaningful when defined */
    size_t length;
    char name[]; /* followed by a null byte */
};

struct position {
    const struct symbol *source; /* NULL when the node does not come from source text */
    const struct symbol *macro;  /* when it made the node, and the position is that of its call */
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

/* A slot of a leaf is an item; any other is a child. */
union vector_slot {
    struct value item;
    struct vector_node *child;
};

struct vector_node {
    struct object object;
    bool leaf;
    uint32_t count;
    union vector_slot slots[];
};

/* The items start at an offset in the tree, as rest leaves out the first without copying. */
struct vector {
    struct object object;
    size_t offset;
    size_t length;
    uint32_t shift;             /* of a position, to get the slot in the root */
    struct vector_node *root;   /* NULL before the first item */
    struct position *positions; /* of each item; NULL when they do not come from source text */
};

struct table {
    struct object object;
    size_t length;
    struct table_node *root; /* NULL before the first pair */
    uint32_t hash;           /* meaningful when hashed */
    bool hashed;
};

/* A key of a table and its value, without references to them. */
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

struct resource {
    struct object object;
    const istle_resource_type *type;
    void *data;
    bool closed; /* only streams close */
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

/* A handle outside any scope. */
struct pin {
    struct istle_slot slot; /* first, since its address is the handle */
    struct pin *next;
    struct pin **link; /* the pointer to this pin, in the list or in the previous pin */
};

struct istle_context {
    struct symbol **buckets;
    size_t bucket_count;
    size_t symbol_count;
    struct symbol *quote;
    struct symbol *rest;
    uint64_t unique_count; /* of unique symbols created */
    struct slot_chunk *slots;
    struct pin *pins;
    size_t depth; /* of nested evaluations */
    bool plugin_declared;
    char *fault; /* the message; NULL when there is none */
    bool fault_located;

    /*
     * While an error leaves a function because of try, evaluations end as they do in a fault,
     * except that this is set.
     */
    bool propagating;
    struct value propagated; /* meaningful when propagating, which owns it */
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
struct value core_table(struct table *table);
struct value core_string(struct string *string);
struct value core_buffer(struct string *bytes);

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

struct object core_object(enum object_kind kind);       /* with one reference */
struct object *core_counted_object(struct value value); /* NULL when there is none to count */

const char *core_type_name(istle_type type); /* with its article */
struct value core_to_text(struct value value);

bool core_is_sequence(struct value value);   /* a list or a vector */
bool core_is_collection(struct value value); /* a sequence or a table */
bool core_has_elements(struct value value);  /* a collection or an error */
bool core_is_stream(struct value value);
struct cursor core_cursor(struct value collection);

/* The special form that a form is a call of, if any. */
enum special_form core_special(struct value form);

/* Whether the parameter is (rest name), which takes the remaining arguments. */
bool core_is_rest_parameter(const istle_context *context, struct value parameter);

struct node *core_list_copy(const struct node *list); /* with the positions */

/* Takes the next element, without a reference to it. Returns whether there was one. */
bool core_cursor_next(struct cursor *cursor, struct value *element);

/* Makes room for one more item in an array, which it may move. */
void *core_make_room(void *items, size_t count, size_t *capacity, size_t item_size);

/* The length of the longest valid UTF-8 prefix. */
size_t core_utf8_prefix(const char *bytes, size_t length);

/*
 * vector.c: updates take over the vector and the item, and return the new vector. They reuse
 * whatever nothing else refers to.
 */
struct vector *core_vector_new(void);
struct vector *core_vector_append(struct vector *vector, struct value item);
struct vector *core_vector_put(struct vector *vector, size_t index, struct value item);

/* The index must exist. Gives no reference to the item. */
struct value core_vector_get(const struct vector *vector, size_t index);

/* A new vector with all but the first item, if any, which shares the tree of this one. */
struct vector *core_vector_rest(const struct vector *vector);

/* These copy the positions too. */
struct vector *core_vector_from_list(const struct node *list);
struct node *core_vector_to_list(const struct vector *vector);

struct vector_cursor core_vector_cursor(const struct vector *vector);
const struct value *core_vector_next(struct vector_cursor *cursor); /* NULL at the end */

/* table.c: updates work like those of vectors, except that core_table_remove only reads the key. */
struct table *core_table_new(void);
struct table *core_table_put(struct table *table, struct value key, struct value value);
struct table *core_table_remove(struct table *table, struct value key);

/* NULL when the table does not have the key. */
const struct value *core_table_get(const struct table *table, struct value key);

/*
 * Finds the only pair whose key may be equal to this one, which the caller checks. It allows
 * comparing nested tables without recursion, unless different keys have the same hash.
 */
bool core_table_candidate(const struct table *table, struct value key, struct pair *pair);

struct table_cursor core_table_cursor(const struct table *table);
bool core_table_next(struct table_cursor *cursor, struct pair *pair); /* false at the end */

/* Visits every object that a node refers to, and NULL where there is none. */
void core_table_node_visit(struct object *node, void (*visit)(void *object, void *data),
                           void *data);

/* error.c */

/* Takes a keyword, a string and a table, which may be NULL, without taking over the references. */
struct value core_error(struct value kind, struct value message, const struct value *details);

/* A new table that describes an error. */
struct value core_error_data(istle_context *context, struct value error);

/* Faults because nothing handles the error. */
istle_status core_fault_uncaught(istle_context *context, struct value error);

/* compare.c */
bool core_equal(struct value a, struct value b);
uint32_t core_hash(struct value value);
uint32_t core_hash_bytes(const char *bytes, size_t length);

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
void core_define(struct symbol *symbol, struct value value);          /* takes over the value */
void core_define_macro(struct symbol *symbol, struct value function); /* takes it over */
void core_define_native(istle_context *context, const char *name, istle_function *function);

/* A new symbol, named after another, that no source text can write. */
struct symbol *core_unique_symbol(istle_context *context, const struct symbol *name);

/* Moves a value into the current scope and returns its handle. */
istle_value core_handle(istle_context *context, struct value value);

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
istle_status core_fault(istle_context *context, const char *format, ...);
void core_clear_fault(istle_context *context);

/* Goes one level deeper, up to a limit. After ISTLE_OK, the caller decrements the depth. */
istle_status core_enter(istle_context *context, const char *activity);

/* Puts a position before the message, unless it already has one. */
void core_locate_fault(istle_context *context, struct position position);

/* reader.c: gives ISTLE_INCOMPLETE when the source ends in the middle of a form. */
istle_status core_read(istle_context *context, const struct symbol *source, const char *bytes,
                       size_t length, struct node **program);
bool core_is_name(const char *name);        /* of a symbol or a keyword */
bool core_is_symbol_name(const char *name); /* leaves out nil, true and false */

/* Where an expression is. It decides what define and try can do. */
enum place { TOP_LEVEL, INSIDE_LET, INSIDE_FUNCTION };

/* eval.c: evaluates the first element of a node, whose position locates faults. */
istle_status core_evaluate(istle_context *context, const struct node *at, struct frame *scope,
                           enum place place, struct value *result);

/* Calls the macro that the first element names with the others, which are not evaluated. */
istle_status core_apply_macro(istle_context *context, const struct node *call,
                              struct value *result);

/* Releases the value of an expression, which nobody will see. Faults if it is an error. */
istle_status core_discard(istle_context *context, const struct node *at, struct value value);

/* expand.c: copies a node by itself, with the macros in its first element expanded. */
istle_status core_expand(istle_context *context, const struct node *at, struct node **result);

/* template.c */
istle_status core_fill_template(istle_context *context, struct value form, struct frame *scope,
                                enum place place, struct value *result);

/* builtins.c */
void core_register_builtins(istle_context *context);

#endif
