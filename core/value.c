#include "internal.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum object_kind { OBJECT_STRING, OBJECT_NODE, OBJECT_FRAME, OBJECT_FUNCTION };

/* --- Construction --- */

struct value core_nil(void) { return (struct value){.type = ISTLE_NIL}; }

struct value core_boolean(bool boolean) {
    return (struct value){.type = ISTLE_BOOLEAN, .as.boolean = boolean};
}

struct value core_integer(int64_t integer) {
    return (struct value){.type = ISTLE_INTEGER, .as.integer = integer};
}

struct value core_list(struct node *list) {
    return (struct value){.type = ISTLE_LIST, .as.list = list};
}

struct value core_symbol_value(struct symbol *symbol) {
    return (struct value){.type = ISTLE_SYMBOL, .as.symbol = symbol};
}

static struct object new_object(enum object_kind kind) {
    return (struct object){.references = 1, .kind = (uint8_t)kind};
}

struct string *core_string_new(size_t length) {
    struct string *string = core_allocate(sizeof *string + length + 1);
    string->object = new_object(OBJECT_STRING);
    string->length = length;
    string->bytes[length] = '\0';
    return string;
}

struct node *core_node_new(struct value first, struct node *rest) {
    struct node *node = core_allocate(sizeof *node);
    *node = (struct node){.object = new_object(OBJECT_NODE), .first = first, .rest = rest};
    return node;
}

struct frame *core_frame_new(struct frame *parent, const struct symbol *name, struct value value) {
    struct frame *frame = core_allocate(sizeof *frame);
    *frame = (struct frame){
        .object = new_object(OBJECT_FRAME), .parent = parent, .name = name, .value = value};
    return frame;
}

struct function *core_function_new(istle_function *native, struct node *parameters,
                                   struct node *body, struct frame *scope) {
    struct function *function = core_allocate(sizeof *function);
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
        core_free(object);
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
    case ISTLE_STRING:
        return "a string";
    case ISTLE_SYMBOL:
        return "a symbol";
    case ISTLE_LIST:
        return "a list";
    case ISTLE_FUNCTION:
        return "a function";
    }
    return "an unknown value";
}

/* A growable stack of lists still to visit, so that nested lists need no recursion. */
struct pending {
    const struct node **items;
    size_t count;
    size_t capacity;
};

static void push(struct pending *pending, const struct node *node) {
    if (pending->count == pending->capacity) {
        pending->capacity = pending->capacity == 0 ? 16 : pending->capacity * 2;
        pending->items =
            core_reallocate(pending->items, pending->capacity * sizeof *pending->items);
    }
    pending->items[pending->count++] = node;
}

static const struct node *pop(struct pending *pending) { return pending->items[--pending->count]; }

static bool equal_unless_lists(struct value a, struct value b) {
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
    case ISTLE_STRING:
        return a.as.string->length == b.as.string->length &&
               memcmp(a.as.string->bytes, b.as.string->bytes, a.as.string->length) == 0;
    case ISTLE_SYMBOL:
        return a.as.symbol == b.as.symbol;
    case ISTLE_LIST:
        return true; /* the caller compares the elements */
    case ISTLE_FUNCTION:
        return a.as.function == b.as.function;
    }
    return false;
}

bool core_equal(struct value a, struct value b) {
    if (a.type != ISTLE_LIST || b.type != ISTLE_LIST) {
        return equal_unless_lists(a, b);
    }
    struct pending pending = {0};
    push(&pending, a.as.list);
    push(&pending, b.as.list);
    bool equal = true;
    while (equal && pending.count > 0) {
        const struct node *right = pop(&pending);
        const struct node *left = pop(&pending);
        while (equal && left != right) { /* a shared tail is equal */
            if (left == NULL || right == NULL || !equal_unless_lists(left->first, right->first)) {
                equal = false;
                break;
            }
            if (left->first.type == ISTLE_LIST) {
                push(&pending, left->first.as.list);
                push(&pending, right->first.as.list);
            }
            left = left->rest;
            right = right->rest;
        }
    }
    core_free(pending.items);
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
        text->bytes = core_reallocate(text->bytes, text->capacity);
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

static void append_unless_list(struct text *text, struct value value) {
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
    case ISTLE_STRING:
        append_quoted(text, value.as.string);
        break;
    case ISTLE_SYMBOL:
        append(text, value.as.symbol->name, value.as.symbol->length);
        break;
    case ISTLE_LIST:
        break; /* the caller writes the elements */
    case ISTLE_FUNCTION:
        append_words(text, "<function>");
        break;
    }
}

static void append_list(struct text *text, const struct node *node) {
    struct pending pending = {0};
    append_words(text, "(");
    for (;;) {
        if (node == NULL) {
            append_words(text, ")");
            if (pending.count == 0) {
                break;
            }
            node = pop(&pending);
        } else if (node->first.type == ISTLE_LIST) {
            push(&pending, node->rest);
            node = node->first.as.list;
            append_words(text, "(");
            continue;
        } else {
            append_unless_list(text, node->first);
            node = node->rest;
        }
        if (node != NULL) {
            append_words(text, " ");
        }
    }
    core_free(pending.items);
}

struct value core_to_text(struct value value) {
    struct text text = {0};
    if (value.type == ISTLE_LIST) {
        append_list(&text, value.as.list);
    } else {
        append_unless_list(&text, value);
    }
    struct string *string = core_string_new(text.length);
    memcpy(string->bytes, text.bytes, text.length);
    core_free(text.bytes);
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
