#include "internal.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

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

struct value core_table(struct table *table) {
    return (struct value){.type = ISTLE_TABLE, .as.table = table};
}

struct value core_string(struct string *string) {
    return (struct value){.type = ISTLE_STRING, .as.string = string};
}

struct value core_buffer(struct string *bytes) {
    return (struct value){.type = ISTLE_BUFFER, .as.string = bytes};
}

struct value core_function(struct function *function) {
    return (struct value){.type = ISTLE_FUNCTION, .as.function = function};
}

struct value core_fiber(struct fiber *fiber) {
    return (struct value){.type = ISTLE_FIBER, .as.fiber = fiber};
}

struct value core_cell(struct cell *cell) {
    return (struct value){.type = ISTLE_CELL, .as.cell = cell};
}

struct value core_channel(struct channel *channel) {
    return (struct value){.type = ISTLE_CHANNEL, .as.channel = channel};
}

struct object core_object(enum object_kind kind) {
    return (struct object){.references = 1, .kind = (uint8_t)kind};
}

struct string *core_string_new(size_t length) {
    struct string *string = istle_allocate(sizeof *string + length + 1);
    string->object = core_object(OBJECT_STRING);
    string->length = length;
    string->storage = NULL;
    string->bytes = string->own_bytes;
    string->bytes[length] = '\0';
    return string;
}

enum { BUFFER_STORAGE_MINIMUM = 64 };

struct string *core_buffer_extend(const struct string *first, size_t more) {
    struct buffer_storage *storage = first->storage;
    size_t end = storage == NULL ? 0 : (size_t)(first->bytes - storage->bytes) + first->length;
    if (storage == NULL || end != storage->used || storage->capacity - end < more) {
        /* A new storage, with room to grow as much again. */
        size_t length = first->length + more;
        size_t capacity = length < BUFFER_STORAGE_MINIMUM / 2 ? BUFFER_STORAGE_MINIMUM : 2 * length;
        storage = istle_allocate(sizeof *storage + capacity);
        *storage =
            (struct buffer_storage){.references = 0, .used = first->length, .capacity = capacity};
        memcpy(storage->bytes, first->bytes, first->length);
        end = first->length;
    }
    storage->used = end + more;
    storage->references++;
    struct string *buffer = istle_allocate(sizeof *buffer);
    buffer->object = core_object(OBJECT_STRING);
    buffer->length = first->length + more;
    buffer->storage = storage;
    buffer->bytes = storage->bytes + end - first->length;
    return buffer;
}

struct node *core_node_new(struct value first, struct node *rest) {
    struct node *node = istle_allocate(sizeof *node);
    *node = (struct node){.object = core_object(OBJECT_NODE), .first = first, .rest = rest};
    return node;
}

struct frame *core_frame_new(struct frame *parent, size_t count) {
    struct frame *frame = istle_allocate(sizeof *frame + count * sizeof frame->slots[0]);
    frame->object = core_object(OBJECT_FRAME);
    frame->parent = parent;
    frame->count = count;
    for (size_t i = 0; i < count; i++) {
        frame->slots[i] = core_nil();
    }
    return frame;
}

struct function *core_function_new(istle_function *native, struct node *parameters,
                                   struct node *body, struct frame *scope) {
    struct function *function = istle_allocate(sizeof *function);
    *function = (struct function){.object = core_object(OBJECT_FUNCTION),
                                  .native = native,
                                  .parameters = parameters,
                                  .body = body,
                                  .scope = scope};
    for (const struct node *node = parameters; node != NULL; node = node->rest) {
        function->parameter_count++;
    }
    return function;
}

/* --- Reference counting --- */

struct object *core_counted_object(struct value value) {
    switch (value.type) {
    case ISTLE_STRING:
    case ISTLE_BUFFER:
    case ISTLE_LIST:
    case ISTLE_VECTOR:
    case ISTLE_TABLE:
    case ISTLE_ERROR:
    case ISTLE_FUNCTION:
    case ISTLE_RESOURCE:
    case ISTLE_FIBER:
    case ISTLE_CELL:
    case ISTLE_CHANNEL:
        return value.as.object;
    default:
        return NULL;
    }
}

struct value core_retain(struct value value) {
    core_retain_object(core_counted_object(value));
    return value;
}

void core_release(struct value value) { core_release_object(core_counted_object(value)); }

void core_retain_object(void *object) {
    if (object != NULL) {
        ((struct object *)object)->references++;
    }
}

/* Puts the object in the list of dead ones if this was the last reference to it. */
static void drop(void *pointer, void *list) {
    struct object *object = pointer;
    struct object **dead = list;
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
        case OBJECT_STRING: {
            struct buffer_storage *storage = ((struct string *)object)->storage;
            if (storage != NULL && --storage->references == 0) {
                istle_free(storage);
            }
            break;
        }
        case OBJECT_NODE: {
            struct node *node = (struct node *)object;
            drop(core_counted_object(node->first), &dead);
            drop(node->rest, &dead);
            break;
        }
        case OBJECT_VECTOR: {
            struct vector *vector = (struct vector *)object;
            drop(vector->root, &dead);
            istle_free(vector->positions);
            break;
        }
        case OBJECT_VECTOR_NODE: {
            struct vector_node *node = (struct vector_node *)object;
            for (uint32_t i = 0; i < node->count; i++) {
                union vector_slot slot = node->slots[i];
                drop(node->leaf ? core_counted_object(slot.item) : (void *)slot.child, &dead);
            }
            break;
        }
        case OBJECT_TABLE:
            drop(((struct table *)object)->root, &dead);
            break;
        case OBJECT_TABLE_NODE:
            core_table_node_visit(object, drop, &dead);
            break;
        case OBJECT_FRAME: {
            struct frame *frame = (struct frame *)object;
            for (size_t i = 0; i < frame->count; i++) {
                drop(core_counted_object(frame->slots[i]), &dead);
            }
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
        case OBJECT_RESOURCE: {
            struct resource *resource = (struct resource *)object;
            if (resource->type->release != NULL) {
                resource->type->release(resource->data);
            }
            break;
        }
        case OBJECT_FIBER:
            drop(core_counted_object(core_fiber_free((struct fiber *)object)), &dead);
            break;
        case OBJECT_CELL:
            core_cell_free((struct cell *)object, drop, &dead);
            break;
        case OBJECT_CHANNEL:
            core_channel_free((struct channel *)object, drop, &dead);
            break;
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
    case ISTLE_BUFFER:
        return "a buffer";
    case ISTLE_SYMBOL:
        return "a symbol";
    case ISTLE_KEYWORD:
        return "a keyword";
    case ISTLE_LIST:
        return "a list";
    case ISTLE_VECTOR:
        return "a vector";
    case ISTLE_TABLE:
        return "a table";
    case ISTLE_ERROR:
        return "an error";
    case ISTLE_FUNCTION:
        return "a function";
    case ISTLE_RESOURCE:
        return "a resource";
    case ISTLE_FIBER:
        return "a fiber";
    case ISTLE_CELL:
        return "a cell";
    case ISTLE_CHANNEL:
        return "a channel";
    }
    return "an unknown value";
}

bool core_is_sequence(struct value value) {
    return value.type == ISTLE_LIST || value.type == ISTLE_VECTOR;
}

bool core_is_collection(struct value value) {
    return core_is_sequence(value) || value.type == ISTLE_TABLE;
}

bool core_has_elements(struct value value) {
    return core_is_collection(value) || value.type == ISTLE_ERROR;
}

bool core_is_stream(struct value value) {
    return value.type == ISTLE_RESOURCE && value.as.resource->type->stream != NULL;
}

enum special_form core_special(struct value form) {
    if (form.type != ISTLE_LIST || form.as.list == NULL ||
        form.as.list->first.type != ISTLE_SYMBOL) {
        return NOT_SPECIAL;
    }
    return form.as.list->first.as.symbol->special;
}

bool core_is_rest_parameter(const istle_context *context, struct value parameter) {
    if (parameter.type != ISTLE_LIST || parameter.as.list == NULL) {
        return false;
    }
    const struct node *list = parameter.as.list;
    return list->first.type == ISTLE_SYMBOL && list->first.as.symbol == context->rest &&
           list->rest != NULL && list->rest->rest == NULL;
}

struct node *core_list_copy(const struct node *list) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (; list != NULL; list = list->rest) {
        *tail = core_node_new(core_retain(list->first), NULL);
        (*tail)->position = list->position;
        tail = &(*tail)->rest;
    }
    return first;
}

struct cursor core_cursor(struct value collection) {
    struct cursor cursor = {.type = collection.type};
    if (collection.type == ISTLE_LIST || collection.type == ISTLE_ERROR) {
        cursor.as.list = collection.as.list;
    } else if (collection.type == ISTLE_VECTOR) {
        cursor.as.vector = core_vector_cursor(collection.as.vector);
    } else {
        cursor.as.table = core_table_cursor(collection.as.table);
    }
    return cursor;
}

/* Alternates between the key and the value of each pair. */
static const struct value *next_in_table(struct cursor *cursor) {
    const struct value *value = cursor->value;
    cursor->value = NULL;
    struct pair pair;
    if (value != NULL || !core_table_next(&cursor->as.table, &pair)) {
        return value;
    }
    cursor->value = pair.value;
    return pair.key;
}

bool core_cursor_next(struct cursor *cursor, struct value *element) {
    const struct value *next = NULL;
    if (cursor->type == ISTLE_TABLE) {
        next = next_in_table(cursor);
    } else if (cursor->type == ISTLE_VECTOR) {
        next = core_vector_next(&cursor->as.vector);
    } else if (cursor->as.list != NULL) {
        next = &cursor->as.list->first;
        cursor->as.list = cursor->as.list->rest;
    }
    if (next != NULL) {
        *element = *next;
    }
    return next != NULL;
}

void *core_make_room(void *items, size_t count, size_t *capacity, size_t item_size) {
    if (count < *capacity) {
        return items;
    }
    *capacity = *capacity == 0 ? 16 : *capacity * 2;
    return istle_reallocate(items, *capacity * item_size);
}

/* --- Text --- */

struct text {
    char *bytes;
    size_t length;
    size_t capacity;
};

static void append(struct text *text, const char *bytes, size_t length) {
    if (length == 0) {
        return; /* the bytes may still be NULL, which memcpy never accepts */
    }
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

/* As the call that creates it, with the bytes one by one unless they are text. */
static void append_buffer(struct text *text, const struct string *buffer) {
    append_words(text, "(buffer");
    if (core_utf8_prefix(buffer->bytes, buffer->length) < buffer->length) {
        for (size_t i = 0; i < buffer->length; i++) {
            char digits[8];
            snprintf(digits, sizeof digits, " %d", (unsigned char)buffer->bytes[i]);
            append_words(text, digits);
        }
    } else if (buffer->length > 0) {
        append_words(text, " ");
        append_quoted(text, buffer);
    }
    append_words(text, ")");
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
        char digits[CORE_INTEGER_TEXT_SIZE];
        core_format_integer(value.as.integer, digits);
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
    case ISTLE_BUFFER:
        append_buffer(text, value.as.string);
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
    case ISTLE_TABLE:
    case ISTLE_ERROR:
        break; /* the caller writes the elements */
    case ISTLE_FUNCTION:
        append_words(text, "<function>");
        break;
    case ISTLE_RESOURCE:
        append_words(text, "<");
        append_words(text, value.as.resource->type->name);
        append_words(text, ">");
        break;
    case ISTLE_FIBER:
        append_words(text, "<fiber>");
        break;
    case ISTLE_CELL:
        append_words(text, "<cell>");
        break;
    case ISTLE_CHANNEL:
        append_words(text, "<channel>");
        break;
    }
}

static const char *opening(istle_type type) {
    switch (type) {
    case ISTLE_VECTOR:
        return "[";
    case ISTLE_TABLE:
        return "(table";
    case ISTLE_ERROR:
        return "(error";
    default:
        return "(";
    }
}

static void append_collection(struct text *text, struct value collection) {
    /* A growable stack, so that nested collections need no recursion. */
    struct cursor *nested = NULL;
    size_t count = 0;
    size_t capacity = 0;
    struct value value = collection;
    bool separated = true; /* from whatever comes before, by an opening or a space */
    do {
        if (!separated) {
            append_words(text, " ");
        }
        separated = false;
        if (core_has_elements(value)) {
            nested = core_make_room(nested, count, &capacity, sizeof nested[0]);
            nested[count++] = core_cursor(value);
            append_words(text, opening(value.type));
            separated = core_is_sequence(value);
        } else {
            append_atom(text, value);
        }
        while (count > 0 && !core_cursor_next(&nested[count - 1], &value)) {
            append_words(text, nested[--count].type == ISTLE_VECTOR ? "]" : ")");
            separated = false;
        }
    } while (count > 0);
    istle_free(nested);
}

struct value core_to_text(struct value value) {
    struct text text = {0};
    if (core_has_elements(value)) {
        append_collection(&text, value);
    } else {
        append_atom(&text, value);
    }
    struct string *string = core_string_new(text.length);
    if (text.length > 0) {
        memcpy(string->bytes, text.bytes, text.length);
    }
    istle_free(text.bytes);
    return core_string(string);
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
