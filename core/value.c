#include "internal.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum object_kind { OBJECT_STRING, OBJECT_NODE, OBJECT_VECTOR, OBJECT_FRAME, OBJECT_FUNCTION };

/* --- Construction --- */

struct value core_nil(void) { return (struct value){.type = ISTLE_NIL}; }

struct value core_boolean(bool boolean) {
    return (struct value){.type = ISTLE_BOOLEAN, .as.boolean = boolean};
}

struct value core_integer(int64_t integer) {
    return (struct value){.type = ISTLE_INTEGER, .as.integer = integer};
}

struct value core_float(double floating) {
    return (struct value){.type = ISTLE_FLOAT, .as.floating = floating};
}

struct value core_list(struct node *list) {
    return (struct value){.type = ISTLE_LIST, .as.list = list};
}

struct value core_symbol_value(struct symbol *symbol) {
    return (struct value){.type = ISTLE_SYMBOL, .as.symbol = symbol};
}

struct value core_keyword(struct symbol *name) {
    return (struct value){.type = ISTLE_KEYWORD, .as.symbol = name};
}

struct value core_vector(struct vector *vector) {
    return (struct value){.type = ISTLE_VECTOR, .as.vector = vector};
}

static struct object new_object(enum object_kind kind) {
    return (struct object){.references = 1, .kind = (uint8_t)kind};
}

struct string *core_string_new(size_t length) {
    struct string *string = istle_allocate(sizeof *string + length + 1);
    string->object = new_object(OBJECT_STRING);
    string->length = length;
    string->bytes[length] = '\0';
    return string;
}

struct node *core_node_new(struct value first, struct node *rest) {
    struct node *node = istle_allocate(sizeof *node);
    *node = (struct node){.object = new_object(OBJECT_NODE), .first = first, .rest = rest};
    return node;
}

struct vector *core_vector_new(size_t capacity) {
    struct vector *vector = istle_allocate(sizeof *vector + capacity * sizeof vector->storage[0]);
    *vector = (struct vector){.object = new_object(OBJECT_VECTOR)};
    vector->items = vector->storage;
    return vector;
}

void core_vector_append(struct vector *vector, struct value item) {
    vector->storage[vector->length++] = item;
}

struct vector *core_vector_rest(struct vector *vector) {
    struct vector *rest = core_vector_new(0);
    if (vector->length > 1) {
        rest->owner = vector->owner == NULL ? vector : vector->owner;
        core_retain_object(rest->owner);
        rest->length = vector->length - 1;
        rest->items = vector->items + 1;
    }
    return rest;
}

struct frame *core_frame_new(struct frame *parent, const struct symbol *name, struct value value) {
    struct frame *frame = istle_allocate(sizeof *frame);
    *frame = (struct frame){
        .object = new_object(OBJECT_FRAME), .parent = parent, .name = name, .value = value};
    return frame;
}

struct function *core_function_new(istle_function *native, struct node *parameters,
                                   struct node *body, struct frame *scope) {
    struct function *function = istle_allocate(sizeof *function);
    *function = (struct function){.object = new_object(OBJECT_FUNCTION),
                                  .native = native,
                                  .parameters = parameters,
                                  .body = body,
                                  .scope = scope};
    return function;
}

/* --- Reference counting --- */

static struct object *counted_object(struct value value) {
    switch (value.type) {
    case ISTLE_STRING:
    case ISTLE_LIST:
    case ISTLE_VECTOR:
    case ISTLE_FUNCTION:
        return value.as.object;
    default:
        return NULL;
    }
}

struct value core_retain(struct value value) {
    core_retain_object(counted_object(value));
    return value;
}

void core_release(struct value value) { core_release_object(counted_object(value)); }

void core_retain_object(void *object) {
    if (object != NULL) {
        ((struct object *)object)->references++;
    }
}

static void drop(void *pointer, struct object **dead) {
    struct object *object = pointer;
    if (object != NULL && --object->references == 0) {
        object->next_dead = *dead;
        *dead = object;
    }
}

/* Works through a list of dead objects rather than recursing, so depth is no concern. */
void core_release_object(void *pointer) {
    struct object *dead = NULL;
    drop(pointer, &dead);
    while (dead != NULL) {
        struct object *object = dead;
        dead = object->next_dead;
        switch ((enum object_kind)object->kind) {
        case OBJECT_STRING:
            break;
        case OBJECT_NODE: {
            struct node *node = (struct node *)object;
            drop(counted_object(node->first), &dead);
            drop(node->rest, &dead);
            break;
        }
        case OBJECT_VECTOR: {
            struct vector *vector = (struct vector *)object;
            if (vector->owner != NULL) {
                drop(vector->owner, &dead);
                break;
            }
            for (size_t i = 0; i < vector->length; i++) {
                drop(counted_object(vector->items[i]), &dead);
            }
            istle_free(vector->positions);
            break;
        }
        case OBJECT_FRAME: {
            struct frame *frame = (struct frame *)object;
            drop(counted_object(frame->value), &dead);
            drop(frame->parent, &dead);
            break;
        }
        case OBJECT_FUNCTION: {
            struct function *function = (struct function *)object;
            drop(function->parameters, &dead);
            drop(function->body, &dead);
            drop(function->scope, &dead);
            break;
        }
        }
        istle_free(object);
    }
}

/* --- Inspection --- */

const char *core_type_name(istle_type type) {
    switch (type) {
    case ISTLE_NIL:
        return "nil";
    case ISTLE_BOOLEAN:
        return "a boolean";
    case ISTLE_INTEGER:
        return "an integer";
    case ISTLE_FLOAT:
        return "a float";
    case ISTLE_STRING:
        return "a string";
    case ISTLE_SYMBOL:
        return "a symbol";
    case ISTLE_KEYWORD:
        return "a keyword";
    case ISTLE_LIST:
        return "a list";
    case ISTLE_VECTOR:
        return "a vector";
    case ISTLE_FUNCTION:
        return "a function";
    }
    return "an unknown value";
}

bool core_is_sequence(struct value value) {
    return value.type == ISTLE_LIST || value.type == ISTLE_VECTOR;
}

struct cursor core_cursor(struct value sequence) {
    if (sequence.type == ISTLE_LIST) {
        return (struct cursor){.is_list = true, .node = sequence.as.list};
    }
    const struct vector *vector = sequence.as.vector;
    return (struct cursor){.items = vector->items, .remaining = vector->length};
}

size_t core_cursor_count(struct cursor cursor) {
    size_t count = cursor.remaining;
    for (const struct node *node = cursor.node; node != NULL; node = node->rest) {
        count++;
    }
    return count;
}

bool core_cursor_next(struct cursor *cursor, struct value *element) {
    if (cursor->node != NULL) {
        *element = cursor->node->first;
        cursor->node = cursor->node->rest;
        return true;
    }
    if (cursor->remaining > 0) {
        *element = *cursor->items++;
        cursor->remaining--;
        return true;
    }
    return false;
}

/* A growable stack of sequences still to visit, so that nested ones need no recursion. */
struct pending {
    struct cursor *items;
    size_t count;
    size_t capacity;
};

static void push(struct pending *pending, struct value sequence) {
    if (pending->count == pending->capacity) {
        pending->capacity = pending->capacity == 0 ? 16 : pending->capacity * 2;
        pending->items =
            istle_reallocate(pending->items, pending->capacity * sizeof *pending->items);
    }
    pending->items[pending->count++] = core_cursor(sequence);
}

/* Leaves out the elements of sequences, which the caller compares. */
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
        return a.as.string->length == b.as.string->length &&
               memcmp(a.as.string->bytes, b.as.string->bytes, a.as.string->length) == 0;
    case ISTLE_SYMBOL:
    case ISTLE_KEYWORD:
        return a.as.symbol == b.as.symbol;
    case ISTLE_LIST:
        return true;
    case ISTLE_VECTOR:
        return a.as.vector->length == b.as.vector->length;
    case ISTLE_FUNCTION:
        return a.as.function == b.as.function;
    }
    return false;
}

/* Compares two sequences, leaving their nested sequences in pending. */
static bool equal_elements(struct pending *pending, struct cursor left, struct cursor right) {
    /* Stops early at elements that both share. */
    while (left.node != right.node || left.items != right.items) {
        struct value a;
        struct value b;
        bool more = core_cursor_next(&left, &a);
        if (core_cursor_next(&right, &b) != more) {
            return false;
        }
        if (!more) {
            return true;
        }
        if (!equal_outside(a, b)) {
            return false;
        }
        if (core_is_sequence(a)) {
            push(pending, a);
            push(pending, b);
        }
    }
    return true;
}

bool core_equal(struct value a, struct value b) {
    if (!equal_outside(a, b)) {
        return false;
    }
    if (!core_is_sequence(a)) {
        return true;
    }
    struct pending pending = {0};
    push(&pending, a);
    push(&pending, b);
    bool equal = true;
    while (equal && pending.count > 0) {
        pending.count -= 2;
        equal = equal_elements(&pending, pending.items[pending.count],
                               pending.items[pending.count + 1]);
    }
    istle_free(pending.items);
    return equal;
}

struct text {
    char *bytes;
    size_t length;
    size_t capacity;
};

static void append(struct text *text, const char *bytes, size_t length) {
    if (text->capacity - text->length < length) {
        text->capacity = (text->length + length) * 2;
        text->bytes = istle_reallocate(text->bytes, text->capacity);
    }
    memcpy(text->bytes + text->length, bytes, length);
    text->length += length;
}

static void append_words(struct text *text, const char *words) {
    append(text, words, strlen(words));
}

static void append_quoted(struct text *text, const struct string *string) {
    append_words(text, "\"");
    for (size_t i = 0; i < string->length; i++) {
        switch (string->bytes[i]) {
        case '\n':
            append_words(text, "\\n");
            break;
        case '\t':
            append_words(text, "\\t");
            break;
        case '\r':
            append_words(text, "\\r");
            break;
        case '"':
            append_words(text, "\\\"");
            break;
        case '\\':
            append_words(text, "\\\\");
            break;
        default:
            append(text, &string->bytes[i], 1);
        }
    }
    append_words(text, "\"");
}

static void append_atom(struct text *text, struct value value) {
    switch (value.type) {
    case ISTLE_NIL:
        append_words(text, "nil");
        break;
    case ISTLE_BOOLEAN:
        append_words(text, value.as.boolean ? "true" : "false");
        break;
    case ISTLE_INTEGER: {
        char digits[24];
        snprintf(digits, sizeof digits, "%" PRId64, value.as.integer);
        append_words(text, digits);
        break;
    }
    case ISTLE_FLOAT: {
        char digits[CORE_FLOAT_TEXT_SIZE];
        core_format_float(value.as.floating, digits);
        append_words(text, digits);
        break;
    }
    case ISTLE_STRING:
        append_quoted(text, value.as.string);
        break;
    case ISTLE_KEYWORD:
        append_words(text, ":");
        append(text, value.as.symbol->name, value.as.symbol->length);
        break;
    case ISTLE_SYMBOL:
        append(text, value.as.symbol->name, value.as.symbol->length);
        break;
    case ISTLE_LIST:
    case ISTLE_VECTOR:
        break; /* the caller writes the elements */
    case ISTLE_FUNCTION:
        append_words(text, "<function>");
        break;
    }
}

static void append_sequence(struct text *text, struct value sequence) {
    struct pending pending = {0};
    push(&pending, sequence);
    append_words(text, sequence.type == ISTLE_LIST ? "(" : "[");
    bool opened = true; /* nothing was written since the last opening */
    while (pending.count > 0) {
        struct cursor *innermost = &pending.items[pending.count - 1];
        struct value element;
        if (!core_cursor_next(innermost, &element)) {
            append_words(text, innermost->is_list ? ")" : "]");
            pending.count--;
            opened = false;
            continue;
        }
        if (!opened) {
            append_words(text, " ");
        }
        opened = core_is_sequence(element);
        if (opened) {
            push(&pending, element);
            append_words(text, element.type == ISTLE_LIST ? "(" : "[");
        } else {
            append_atom(text, element);
        }
    }
    istle_free(pending.items);
}

struct value core_to_text(struct value value) {
    struct text text = {0};
    if (core_is_sequence(value)) {
        append_sequence(&text, value);
    } else {
        append_atom(&text, value);
    }
    struct string *string = core_string_new(text.length);
    memcpy(string->bytes, text.bytes, text.length);
    istle_free(text.bytes);
    return (struct value){.type = ISTLE_STRING, .as.string = string};
}

/* --- UTF-8 --- */

/* The length of the valid sequence at the start of the bytes, or 0. */
static size_t utf8_sequence(const unsigned char *bytes, size_t length) {
    unsigned char lead = bytes[0];
    if (lead < 0x80) {
        return 1;
    }
    size_t size;
    /* The range of the second byte excludes overlong forms, surrogates and values past U+10FFFF. */
    unsigned char low = 0x80;
    unsigned char high = 0xBF;
    if (lead >= 0xC2 && lead <= 0xDF) {
        size = 2;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        size = 3;
        if (lead == 0xE0) {
            low = 0xA0;
        } else if (lead == 0xED) {
            high = 0x9F;
        }
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        size = 4;
        if (lead == 0xF0) {
            low = 0x90;
        } else if (lead == 0xF4) {
            high = 0x8F;
        }
    } else {
        return 0;
    }
    if (length < size || bytes[1] < low || bytes[1] > high) {
        return 0;
    }
    for (size_t i = 2; i < size; i++) {
        if ((bytes[i] & 0xC0) != 0x80) {
            return 0;
        }
    }
    return size;
}

size_t core_utf8_prefix(const char *bytes, size_t length) {
    size_t offset = 0;
    while (offset < length) {
        size_t size = utf8_sequence((const unsigned char *)bytes + offset, length - offset);
        if (size == 0) {
            break;
        }
        offset += size;
    }
    return offset;
}
