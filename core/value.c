#include "internal.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

/* --- Construction --- */

struct string *core_string_new(istle_context *context, size_t length) {
    struct string *string = core_allocate_object(context, sizeof *string + length + 1);
    string->object = core_object(context, OBJECT_STRING);
    string->length = length;
    string->storage = NULL;
    string->bytes = string->own_bytes;
    string->bytes[length] = '\0';
    return string;
}

struct string *core_string_shorten(istle_context *context, struct string *string, size_t length) {
    size_t size = sizeof *string + string->length + 1;
    string = core_resize_object(context, string, size, sizeof *string + length + 1);
    string->object.hashed = false; /* the bytes are not the same any more */
    string->length = length;
    string->bytes = string->own_bytes;
    string->bytes[length] = '\0';
    return string;
}

enum { BUFFER_STORAGE_MINIMUM = 64 };

struct string *core_buffer_extend(istle_context *context, const struct string *first, size_t more) {
    struct buffer_storage *storage = first->storage;
    size_t end = storage == NULL ? 0 : (size_t)(first->bytes - storage->bytes) + first->length;
    if (storage == NULL || end != storage->used || storage->capacity - end < more) {
        /* A new storage, with room to grow as much again. */
        size_t length = first->length + more;
        size_t capacity = length < BUFFER_STORAGE_MINIMUM / 2 ? BUFFER_STORAGE_MINIMUM : 2 * length;
        storage = core_allocate(context, sizeof *storage + capacity);
        *storage =
            (struct buffer_storage){.references = 0, .used = first->length, .capacity = capacity};
        memcpy(storage->bytes, first->bytes, first->length);
        end = first->length;
    }
    storage->used = end + more;
    storage->references++;
    struct string *buffer = core_allocate_object(context, sizeof *buffer);
    buffer->object = core_object(context, OBJECT_STRING);
    buffer->length = first->length + more;
    buffer->storage = storage;
    buffer->bytes = storage->bytes + end - first->length;
    return buffer;
}

struct node *core_node_new(istle_context *context, struct value first, struct node *rest) {
    struct node *node = core_allocate_object(context, sizeof *node);
    *node =
        (struct node){.object = core_object(context, OBJECT_NODE), .first = first, .rest = rest};
    return node;
}

struct frame *core_frame_new(istle_context *context, struct frame *parent, size_t count) {
    struct frame *frame =
        core_allocate_object(context, sizeof *frame + count * sizeof frame->slots[0]);
    frame->object = core_object(context, OBJECT_FRAME);
    frame->parent = parent;
    frame->count = count;
    for (size_t i = 0; i < count; i++) {
        frame->slots[i] = core_nil();
    }
    return frame;
}

struct frame *core_frame_from(istle_context *context, struct frame *parent, size_t count,
                              const struct value *values) {
    struct frame *frame =
        core_allocate_object(context, sizeof *frame + count * sizeof frame->slots[0]);
    frame->object = core_object(context, OBJECT_FRAME);
    frame->parent = parent;
    frame->count = count;
    if (count > 0) {
        memcpy(frame->slots, values, count * sizeof frame->slots[0]);
    }
    return frame;
}

struct function *core_function_new(istle_context *context, istle_function *native,
                                   struct node *parameters, struct node *body,
                                   struct frame *scope) {
    struct function *function = core_allocate_object(context, sizeof *function);
    *function = (struct function){.object = core_object(context, OBJECT_FUNCTION),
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

/* Puts the object in the list of dead ones if this was the last reference to it. */
static void drop(void *pointer, void *list) {
    struct object *object = pointer;
    struct object **dead = list;
    if (object != NULL && --object->references == 0) {
        object->as.next_dead = *dead;
        *dead = object;
    }
}

/* Works through a list of dead objects rather than recursing, so depth is no concern. */
void core_release_last(istle_context *context, void *pointer) {
    struct object *dead = NULL;
    drop(pointer, &dead);
    while (dead != NULL) {
        struct object *object = dead;
        dead = object->as.next_dead;
        size_t size = 0; /* of the memory of a pooled object */
        context->living[object->kind]--;
        switch ((enum object_kind)object->kind) {
        case OBJECT_STRING: {
            struct string *string = (struct string *)object;
            struct buffer_storage *storage = string->storage;
            if (storage != NULL && --storage->references == 0) {
                core_free(context, storage, sizeof *storage + storage->capacity);
            }
            size = storage != NULL ? sizeof *string : sizeof *string + string->length + 1;
            break;
        }
        case OBJECT_NODE: {
            struct node *node = (struct node *)object;
            drop(core_counted_object(node->first), &dead);
            drop(node->rest, &dead);
            size = sizeof *node;
            break;
        }
        case OBJECT_VECTOR: {
            struct vector *vector = (struct vector *)object;
            drop(vector->root, &dead);
            core_vector_free_positions(context, vector);
            size = sizeof *vector;
            break;
        }
        case OBJECT_VECTOR_NODE: {
            struct vector_node *node = (struct vector_node *)object;
            for (uint32_t i = 0; i < node->count; i++) {
                union vector_slot slot = node->slots[i];
                drop(node->leaf ? core_counted_object(slot.item) : (void *)slot.child, &dead);
            }
            size = core_vector_node_size(node);
            break;
        }
        case OBJECT_TABLE:
            drop(((struct table *)object)->root, &dead);
            size = sizeof(struct table);
            break;
        case OBJECT_TABLE_NODE:
            core_table_node_visit(object, drop, &dead);
            size = core_table_node_size(object);
            break;
        case OBJECT_FRAME: {
            struct frame *frame = (struct frame *)object;
            for (size_t i = 0; i < frame->count; i++) {
                drop(core_counted_object(frame->slots[i]), &dead);
            }
            drop(frame->parent, &dead);
            size = sizeof *frame + frame->count * sizeof frame->slots[0];
            break;
        }
        case OBJECT_FUNCTION: {
            struct function *function = (struct function *)object;
            drop(function->parameters, &dead);
            drop(function->body, &dead);
            drop(function->scope, &dead);
            drop(function->code, &dead);
            size = sizeof *function;
            break;
        }
        case OBJECT_CODE: {
            struct code *code = (struct code *)object;
            for (uint32_t i = 0; i < code->constant_count; i++) {
                drop(core_counted_object(code->constants[i]), &dead);
            }
            for (uint32_t i = 0; i < code->function_count; i++) {
                drop(code->functions[i], &dead);
            }
            drop(code->parameters, &dead);
            drop(code->body, &dead);
            istle_free(code->instructions);
            istle_free(code->positions);
            istle_free(code->constants);
            istle_free(code->functions);
            core_names_free(code->names);
            core_free(context, code, code->memory);
            break;
        }
        case OBJECT_RESOURCE: {
            struct resource *resource = (struct resource *)object;
            if (resource->type->release != NULL) {
                resource->type->release(resource->data);
            }
            core_free(context, resource, sizeof *resource);
            break;
        }
        case OBJECT_FIBER:
            drop(core_counted_object(core_fiber_free((struct fiber *)object)), &dead);
            core_free(context, object, sizeof(struct fiber));
            break;
        case OBJECT_CELL:
            core_cell_free((struct cell *)object, drop, &dead);
            core_free(context, object, sizeof(struct cell));
            break;
        case OBJECT_CHANNEL:
            core_channel_free(context, (struct channel *)object, drop, &dead);
            core_free(context, object, sizeof(struct channel));
            break;
        }
        if (size > 0) {
            core_free_object(context, object, size);
        }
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

const char *core_type_word(istle_type type) {
    const char *name = core_type_name(type);
    const char *article_end = strchr(name, ' ');
    return article_end == NULL ? name : article_end + 1;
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

struct node *core_list_copy(istle_context *context, const struct node *list) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (; list != NULL; list = list->rest) {
        *tail = core_node_new(context, core_retain(list->first), NULL);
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

void *core_make_counted_room(istle_context *context, void *items, size_t count, size_t *capacity,
                             size_t item_size) {
    size_t before = *capacity;
    items = core_make_room(items, count, capacity, item_size);
    core_count_memory(context, (*capacity - before) * item_size);
    return items;
}

/* --- Text --- */

/* It ends early when a limit is reached. */
struct text {
    istle_context *context;
    char *bytes;
    size_t length;
    size_t capacity;
};

static void append(struct text *text, const char *bytes, size_t length) {
    if (length == 0) {
        return; /* the bytes may still be NULL, which memcpy never accepts */
    }
    if (text->bytes == NULL || text->capacity - text->length < length) {
        size_t capacity = (text->length + length) * 2;
        if (!core_walk(text->context, 0, capacity)) {
            return;
        }
        text->capacity = capacity;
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

/* Enough for any number. */
#define NUMBER_TEXT_SIZE CORE_FLOAT_TEXT_SIZE
_Static_assert(CORE_INTEGER_TEXT_SIZE <= NUMBER_TEXT_SIZE, "integers are shorter than floats");

static bool is_number(struct value value) {
    return value.type == ISTLE_INTEGER || value.type == ISTLE_FLOAT;
}

/* Writes the text of a number, and gives its length. */
static size_t format_number(struct value number, char text[NUMBER_TEXT_SIZE]) {
    if (number.type == ISTLE_INTEGER) {
        return (size_t)core_format_integer(number.as.integer, text);
    }
    core_format_float(number.as.floating, text);
    return strlen(text);
}

static void append_atom(struct text *text, struct value value) {
    switch (value.type) {
    case ISTLE_NIL:
        append_words(text, "nil");
        break;
    case ISTLE_BOOLEAN:
        append_words(text, value.as.boolean ? "true" : "false");
        break;
    case ISTLE_INTEGER:
    case ISTLE_FLOAT: {
        char digits[NUMBER_TEXT_SIZE];
        append(text, digits, format_number(value, digits));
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
        /* A private name of a module, as its source writes it (ADR-041). */
        append(text, value.as.symbol->name,
               value.as.symbol->module != NULL ? (size_t)core_shown_length(value.as.symbol)
                                               : value.as.symbol->length);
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
    } while (count > 0 && core_walk(text->context, 1, 0));
    istle_free(nested);
}

struct value core_to_text(istle_context *context, struct value value) {
    if (is_number(value)) { /* short, so it needs no memory that grows */
        char digits[NUMBER_TEXT_SIZE];
        size_t length = format_number(value, digits);
        struct string *number = core_string_new(context, length);
        memcpy(number->bytes, digits, length);
        return core_string(number);
    }
    struct text text = {.context = context};
    if (core_has_elements(value)) {
        append_collection(&text, value);
    } else {
        append_atom(&text, value);
    }
    struct string *string = core_string_new(context, text.length);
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
        /* Eight bytes of ASCII at a time, as most text is. */
        uint64_t word;
        if (length - offset >= sizeof word) {
            memcpy(&word, bytes + offset, sizeof word);
            if ((word & UINT64_C(0x8080808080808080)) == 0) {
                offset += sizeof word;
                continue;
            }
        }
        if ((unsigned char)bytes[offset] < 0x80) {
            offset++;
            continue;
        }
        size_t size = utf8_sequence((const unsigned char *)bytes + offset, length - offset);
        if (size == 0) {
            break;
        }
        offset += size;
    }
    return offset;
}
