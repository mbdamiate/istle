#include "arithmetic.h"
#include "internal.h"

#include <inttypes.h>
#include <math.h>
#include <string.h>

/* The core functions of the Istle Reference. */

istle_status core_check_count(istle_context *context, const char *name, size_t count,
                              size_t expected) {
    if (count == expected) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected %zu argument%s, got %zu", name, expected,
                      expected == 1 ? "" : "s", count);
}

istle_status core_check_type(istle_context *context, const char *name, istle_value value,
                             istle_type type) {
    if (value->value.type == type) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected %s, got %s", name, core_type_name(type),
                      core_type_name(value->value.type));
}

istle_status core_check_value_type(istle_context *context, const char *name, struct value value,
                                   istle_type type) {
    if (value.type == type) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected %s, got %s", name, core_type_name(type),
                      core_type_name(value.type));
}

static istle_status check_sequence(istle_context *context, const char *name, struct value value) {
    if (core_is_sequence(value)) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected a list or a vector, got %s", name,
                      core_type_name(value.type));
}

static bool is_number(struct value value) {
    return value.type == ISTLE_INTEGER || value.type == ISTLE_FLOAT;
}

static istle_status check_number(istle_context *context, const char *name, struct value value) {
    if (is_number(value)) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected a number, got %s", name, core_type_name(value.type));
}

/* Checks the arguments of a function that takes a single sequence. */
static istle_status check_one_sequence(istle_context *context, const char *name, size_t count,
                                       struct value *arguments) {
    if (core_check_count(context, name, count, 1) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return check_sequence(context, name, arguments[0]);
}

/*
 * Moves the value out of an argument, leaving nil. If the program does not refer to the value
 * anymore, this was the only reference to it, and an update can reuse its memory.
 */
static struct value take(struct value *argument) {
    struct value value = *argument;
    *argument = core_nil();
    return value;
}

static bool has_index(const struct vector *vector, int64_t index) {
    return index >= 0 && (uint64_t)index < vector->length;
}

/* --- Sequences --- */

static istle_status first(istle_context *context, size_t count, struct value *arguments,
                          struct value *result) {
    if (check_one_sequence(context, "first", count, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct cursor cursor = core_cursor(arguments[0]);
    struct value element;
    if (core_cursor_next(&cursor, &element)) {
        *result = core_retain(element);
    }
    return ISTLE_OK;
}

static istle_status rest(istle_context *context, size_t count, struct value *arguments,
                         struct value *result) {
    if (check_one_sequence(context, "rest", count, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value sequence = arguments[0];
    if (sequence.type == ISTLE_VECTOR) {
        *result = core_vector(core_vector_rest(context, sequence.as.vector));
        return ISTLE_OK;
    }
    const struct node *list = sequence.as.list;
    *result = core_retain(core_list(list == NULL ? NULL : list->rest));
    return ISTLE_OK;
}

/* A tree that grows to the right has no room at the front, so this copies the vector. */
static struct vector *prepend_to_vector(istle_context *context, struct value element,
                                        struct value sequence) {
    struct cursor cursor = core_cursor(sequence);
    struct vector *vector = core_vector_new(context);
    do {
        vector = core_vector_append(context, vector, core_retain(element));
    } while (core_cursor_next(&cursor, &element));
    return vector;
}

static istle_status prepend(istle_context *context, size_t count, struct value *arguments,
                            struct value *result) {
    if (core_check_count(context, "prepend", count, 2) != ISTLE_OK ||
        check_sequence(context, "prepend", arguments[1]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value element = arguments[0];
    struct value sequence = arguments[1];
    if (sequence.type == ISTLE_VECTOR) {
        *result = core_vector(prepend_to_vector(context, element, sequence));
        return ISTLE_OK;
    }
    core_retain(element);
    core_retain(sequence);
    *result = core_list(core_node_new(context, element, sequence.as.list));
    return ISTLE_OK;
}

/* A list that also has the element at the end, which takes a copy. */
static struct node *append_to_list(istle_context *context, const struct node *list,
                                   struct value element) {
    struct node *first = core_list_copy(context, list);
    struct node **tail = &first;
    while (*tail != NULL) {
        tail = &(*tail)->rest;
    }
    *tail = core_node_new(context, core_retain(element), NULL);
    return first;
}

static istle_status append(istle_context *context, size_t count, struct value *arguments,
                           struct value *result) {
    if (core_check_count(context, "append", count, 2) != ISTLE_OK ||
        check_sequence(context, "append", arguments[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value element = arguments[1];
    if (arguments[0].type == ISTLE_LIST) {
        struct node *list = append_to_list(context, arguments[0].as.list, element);
        *result = core_list(list);
        return ISTLE_OK;
    }
    struct vector *vector = take(&arguments[0]).as.vector;
    *result = core_vector(core_vector_append(context, vector, core_retain(element)));
    return ISTLE_OK;
}

static istle_status list(istle_context *context, size_t count, struct value *arguments,
                         struct value *result) {
    (void)context;
    struct node *node = NULL;
    while (count > 0) {
        node = core_node_new(context, core_retain(arguments[--count]), node);
    }
    *result = core_list(node);
    return ISTLE_OK;
}

static istle_status vector(istle_context *context, size_t count, struct value *arguments,
                           struct value *result) {
    (void)context;
    struct vector *vector = core_vector_new(context);
    for (size_t i = 0; i < count; i++) {
        vector = core_vector_append(context, vector, core_retain(arguments[i]));
    }
    *result = core_vector(vector);
    return ISTLE_OK;
}

/* --- Tables --- */

/* Checks the arguments of a function that takes a table and perhaps more. */
static istle_status check_table(istle_context *context, const char *name, size_t count,
                                size_t expected, struct value *arguments) {
    if (core_check_count(context, name, count, expected) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return core_check_value_type(context, name, arguments[0], ISTLE_TABLE);
}

static istle_status table(istle_context *context, size_t count, struct value *arguments,
                          struct value *result) {
    if (count % 2 != 0) {
        return core_fault(context, "table: expected each key with its value, got %zu argument%s",
                          count, count == 1 ? "" : "s");
    }
    struct table *table = core_table_new(context);
    for (size_t i = 0; i < count; i += 2) {
        table = core_table_put(context, table, core_retain(arguments[i]),
                               core_retain(arguments[i + 1]));
    }
    *result = core_table(table);
    return ISTLE_OK;
}

static istle_status remove_key(istle_context *context, size_t count, struct value *arguments,
                               struct value *result) {
    if (check_table(context, "remove", count, 2, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct table *table = take(&arguments[0]).as.table;
    *result = core_table(core_table_remove(context, table, arguments[1]));
    return ISTLE_OK;
}

static istle_status has(istle_context *context, size_t count, struct value *arguments,
                        struct value *result) {
    if (check_table(context, "has?", count, 2, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct table *table = arguments[0].as.table;
    *result = core_boolean(core_table_get(context, table, arguments[1]) != NULL);
    return ISTLE_OK;
}

static istle_status keys(istle_context *context, size_t count, struct value *arguments,
                         struct value *result) {
    if (check_table(context, "keys", count, 1, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct table_cursor cursor = core_table_cursor(arguments[0].as.table);
    struct vector *vector = core_vector_new(context);
    struct pair pair;
    while (core_table_next(&cursor, &pair)) {
        vector = core_vector_append(context, vector, core_retain(*pair.key));
    }
    *result = core_vector(vector);
    return ISTLE_OK;
}

static istle_status values(istle_context *context, size_t count, struct value *arguments,
                           struct value *result) {
    if (check_table(context, "values", count, 1, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct table_cursor cursor = core_table_cursor(arguments[0].as.table);
    struct vector *vector = core_vector_new(context);
    struct pair pair;
    while (core_table_next(&cursor, &pair)) {
        vector = core_vector_append(context, vector, core_retain(*pair.value));
    }
    *result = core_vector(vector);
    return ISTLE_OK;
}

/* --- Sequences, tables and buffers --- */

static bool has_bytes(struct value value) {
    return value.type == ISTLE_STRING || value.type == ISTLE_BUFFER;
}

/* Checks the arguments of a function that takes a collection or a buffer, and perhaps more. */
static istle_status check_collection(istle_context *context, const char *name, size_t count,
                                     size_t expected, struct value *arguments) {
    if (core_check_count(context, name, count, expected) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (core_is_collection(arguments[0]) || arguments[0].type == ISTLE_BUFFER) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected a list, a vector, a table or a buffer, got %s", name,
                      core_type_name(arguments[0].type));
}

/* Checks the single argument of a function that also takes a string, whose bytes it counts. */
static istle_status check_measurable(istle_context *context, const char *name, size_t count,
                                     struct value *arguments) {
    if (core_check_count(context, name, count, 1) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (core_is_collection(arguments[0]) || has_bytes(arguments[0])) {
        return ISTLE_OK;
    }
    return core_fault(context,
                      "%s: expected a list, a vector, a table, a buffer or a string, got %s", name,
                      core_type_name(arguments[0].type));
}

static istle_status is_empty(istle_context *context, size_t count, struct value *arguments,
                             struct value *result) {
    if (check_measurable(context, "empty?", count, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (has_bytes(arguments[0])) {
        *result = core_boolean(arguments[0].as.string->length == 0);
        return ISTLE_OK;
    }
    struct cursor cursor = core_cursor(arguments[0]);
    struct value ignored;
    *result = core_boolean(!core_cursor_next(&cursor, &ignored));
    return ISTLE_OK;
}

static istle_status length(istle_context *context, size_t count, struct value *arguments,
                           struct value *result) {
    if (check_measurable(context, "length", count, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value collection = arguments[0];
    size_t elements = 0;
    if (collection.type == ISTLE_TABLE) {
        elements = collection.as.table->length;
    } else if (collection.type == ISTLE_VECTOR) {
        elements = collection.as.vector->length;
    } else if (has_bytes(collection)) {
        elements = collection.as.string->length;
    } else {
        for (const struct node *node = collection.as.list; node != NULL; node = node->rest) {
            elements++;
        }
    }
    *result = core_integer((int64_t)elements);
    return ISTLE_OK;
}

/* An element of a sequence or a byte of a buffer. */
static istle_status get_at_index(istle_context *context, struct value *arguments,
                                 struct value *result) {
    if (core_check_value_type(context, "get", arguments[1], ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value sequence = arguments[0];
    int64_t index = arguments[1].as.integer;
    if (sequence.type == ISTLE_VECTOR) {
        if (has_index(sequence.as.vector, index)) {
            struct value item = core_vector_get(sequence.as.vector, (size_t)index);
            *result = core_retain(item);
        }
        return ISTLE_OK;
    }
    if (sequence.type == ISTLE_BUFFER) {
        const struct string *buffer = sequence.as.string;
        if (index >= 0 && (uint64_t)index < buffer->length) {
            *result = core_integer((unsigned char)buffer->bytes[index]);
        }
        return ISTLE_OK;
    }
    const struct node *node = index < 0 ? NULL : sequence.as.list;
    while (node != NULL && index > 0) {
        node = node->rest;
        index--;
    }
    if (node != NULL) {
        *result = core_retain(node->first);
    }
    return ISTLE_OK;
}

static istle_status get(istle_context *context, size_t count, struct value *arguments,
                        struct value *result) {
    if (check_collection(context, "get", count, 2, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (arguments[0].type != ISTLE_TABLE) {
        return get_at_index(context, arguments, result);
    }
    const struct value *value = core_table_get(context, arguments[0].as.table, arguments[1]);
    if (value != NULL) {
        *result = core_retain(*value);
    }
    return ISTLE_OK;
}

static istle_status put(istle_context *context, size_t count, struct value *arguments,
                        struct value *result) {
    if (core_check_count(context, "put", count, 3) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value collection = arguments[0];
    struct value key = arguments[1];
    struct value value = arguments[2];
    if (collection.type == ISTLE_TABLE) {
        struct table *table = take(&arguments[0]).as.table;
        table = core_table_put(context, table, core_retain(key), core_retain(value));
        *result = core_table(table);
        return ISTLE_OK;
    }
    if (collection.type != ISTLE_VECTOR) {
        return core_fault(context, "put: expected a table or a vector, got %s",
                          core_type_name(collection.type));
    }
    if (core_check_value_type(context, "put", arguments[1], ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!has_index(collection.as.vector, key.as.integer)) {
        return core_fault(context, "put: no index %" PRId64 " in a vector of length %zu",
                          key.as.integer, collection.as.vector->length);
    }
    struct vector *vector = take(&arguments[0]).as.vector;
    vector = core_vector_put(context, vector, (size_t)key.as.integer, core_retain(value));
    *result = core_vector(vector);
    return ISTLE_OK;
}

/* --- Errors --- */

static istle_status error(istle_context *context, size_t count, struct value *arguments,
                          struct value *result) {
    if (count != 2 && count != 3) {
        return core_fault(context, "error: expected 2 or 3 arguments, got %zu", count);
    }
    if (core_check_value_type(context, "error", arguments[0], ISTLE_KEYWORD) != ISTLE_OK ||
        core_check_value_type(context, "error", arguments[1], ISTLE_STRING) != ISTLE_OK ||
        (count == 3 &&
         core_check_value_type(context, "error", arguments[2], ISTLE_TABLE) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    const struct value *details = count == 3 ? &arguments[2] : NULL;
    *result = core_error(context, arguments[0], arguments[1], details);
    return ISTLE_OK;
}

static istle_status is_error(istle_context *context, size_t count, struct value *arguments,
                             struct value *result) {
    if (core_check_count(context, "error?", count, 1) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_boolean(arguments[0].type == ISTLE_ERROR);
    return ISTLE_OK;
}

static istle_status error_data(istle_context *context, size_t count, struct value *arguments,
                               struct value *result) {
    if (core_check_count(context, "error-data", count, 1) != ISTLE_OK ||
        core_check_value_type(context, "error-data", arguments[0], ISTLE_ERROR) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_error_data(context, arguments[0]);
    return ISTLE_OK;
}

/* A module that refuses what it was given means the code that called it, unless it says :here. */
static istle_status fault(istle_context *context, size_t count, struct value *arguments,
                          struct value *result) {
    (void)result;
    if (count != 1 && count != 2) {
        return core_fault(context, "fault: expected 1 or 2 arguments, got %zu", count);
    }
    if (core_check_value_type(context, "fault", arguments[0], ISTLE_STRING) != ISTLE_OK ||
        (count == 2 &&
         core_check_value_type(context, "fault", arguments[1], ISTLE_KEYWORD) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    if (count == 2 && strcmp(arguments[1].as.symbol->name, "here") != 0) {
        return core_fault(context, "fault: expected :here, got :%s", arguments[1].as.symbol->name);
    }
    core_fault(context, "%s", arguments[0].as.string->bytes);
    context->fault_at_caller = count == 1;
    return ISTLE_FAULT;
}

/* --- Strings and buffers --- */

static size_t length_of(size_t count, const struct value *parts) {
    size_t length = 0;
    for (size_t i = 0; i < count; i++) {
        length += has_bytes(parts[i]) ? parts[i].as.string->length : 1;
    }
    return length;
}

/*
 * Joins strings, buffers and integers, each of which stands for one byte. A buffer built from a
 * buffer goes on in its storage, so that building one a piece at a time is not quadratic.
 */
static struct string *join(istle_context *context, size_t count, const struct value *parts,
                           bool buffer) {
    size_t length = length_of(count, parts);
    size_t first = 0;
    struct string *joined;
    if (buffer && count > 0 && parts[0].type == ISTLE_BUFFER) {
        joined =
            core_buffer_extend(context, parts[0].as.string, length - parts[0].as.string->length);
        first = 1;
    } else {
        joined = core_string_new(context, length);
    }
    char *end = joined->bytes + (first == 1 ? parts[0].as.string->length : 0);
    for (size_t i = first; i < count; i++) {
        struct value part = parts[i];
        if (has_bytes(part)) {
            memcpy(end, part.as.string->bytes, part.as.string->length);
            end += part.as.string->length;
        } else {
            *end++ = (char)(unsigned char)part.as.integer;
        }
    }
    return joined;
}

static istle_status buffer(istle_context *context, size_t count, struct value *arguments,
                           struct value *result) {
    for (size_t i = 0; i < count; i++) {
        struct value part = arguments[i];
        if (part.type != ISTLE_INTEGER && !has_bytes(part)) {
            return core_fault(context, "buffer: expected a string, a buffer or an integer, got %s",
                              core_type_name(part.type));
        }
        if (part.type == ISTLE_INTEGER && (part.as.integer < 0 || part.as.integer > 255)) {
            return core_fault(context, "buffer: expected a byte from 0 to 255, got %" PRId64,
                              part.as.integer);
        }
    }
    if (core_spend(context, 0, length_of(count, arguments)) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_buffer(join(context, count, arguments, true));
    return ISTLE_OK;
}

static istle_status string(istle_context *context, size_t count, struct value *arguments,
                           struct value *result) {
    for (size_t i = 0; i < count; i++) {
        if (!has_bytes(arguments[i])) {
            return core_fault(context, "string: expected a string or a buffer, got %s",
                              core_type_name(arguments[i].type));
        }
    }
    if (core_spend(context, 0, length_of(count, arguments)) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct string *joined = join(context, count, arguments, false);
    if (core_utf8_prefix(joined->bytes, joined->length) < joined->length) {
        core_release_object(context, joined);
        static const char message[] = "the bytes are not valid UTF-8";
        struct string *text = core_string_new(context, sizeof message - 1);
        memcpy(text->bytes, message, sizeof message - 1);
        struct value kind = core_keyword(core_intern(context, "invalid-text", 12));
        *result = core_error(context, kind, core_string(text), NULL);
        core_release_object(context, text);
        return ISTLE_OK;
    }
    *result = core_string(joined);
    return ISTLE_OK;
}

/* --- Streams --- */

#define READ_SIZE 4096

static istle_status check_stream(istle_context *context, const char *name, istle_value value) {
    if (core_is_stream(value->value)) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected a stream, got %s", name,
                      core_type_name(value->value.type));
}

/*
 * Does what a function does when a stream did not do what it asked: gives the error of the stream
 * or, if it is not ready, pauses the fiber until another call with these arguments may go on.
 */
static istle_status give_up(istle_context *context, const istle_stream_answer *answer,
                            istle_function *next, size_t count, const istle_value *arguments,
                            istle_value *result) {
    if (answer->state == ISTLE_STREAM_NOT_READY) {
        return core_pause_for_stream(context, arguments[0], &answer->wait, next, count, arguments);
    }
    *result = answer->error;
    return ISTLE_OK;
}

static istle_status read_stream(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    char bytes[READ_SIZE];
    istle_stream_answer answer;
    if (core_check_count(context, "read", count, 1) != ISTLE_OK ||
        check_stream(context, "read", arguments[0]) != ISTLE_OK ||
        istle_stream_read(context, arguments[0], bytes, sizeof bytes, &answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (answer.state == ISTLE_STREAM_END) {
        return ISTLE_OK;
    }
    if (answer.state != ISTLE_STREAM_READY) {
        return give_up(context, &answer, read_stream, count, arguments, result);
    }
    *result = istle_buffer(context, bytes, answer.count);
    return ISTLE_OK;
}

static istle_status write_stream(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    if (core_check_count(context, "write", count, 2) != ISTLE_OK ||
        check_stream(context, "write", arguments[0]) != ISTLE_OK ||
        core_check_type(context, "write", arguments[1], ISTLE_BUFFER) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct string *buffer = arguments[1]->value.as.string;
    istle_stream_answer answer;
    if (istle_stream_write(context, arguments[0], buffer->bytes, buffer->length, &answer) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (answer.state != ISTLE_STREAM_READY) {
        return give_up(context, &answer, write_stream, count, arguments, result);
    }
    *result = istle_buffer(context, buffer->bytes + answer.count, buffer->length - answer.count);
    return ISTLE_OK;
}

static istle_status close_stream(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    istle_stream_answer answer;
    if (core_check_count(context, "close", count, 1) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (arguments[0]->value.type == ISTLE_CHANNEL) {
        return core_channel_close(context, arguments[0]->value.as.channel);
    }
    if (check_stream(context, "close", arguments[0]) != ISTLE_OK ||
        istle_stream_close(context, arguments[0], &answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return answer.state == ISTLE_STREAM_READY
               ? ISTLE_OK
               : give_up(context, &answer, close_stream, count, arguments, result);
}

/*
 * The values separated by spaces, with a line break at the end. The caller frees it. Gives NULL,
 * with a fault, when a limit is reached.
 */
static char *make_line(istle_context *context, size_t count, const istle_value *values,
                       size_t *length) {
    char *line = istle_allocate(1);
    line[0] = '\n';
    *length = 1;
    for (size_t i = 0; i < count; i++) {
        struct value value = values[i]->value;
        struct value text =
            value.type == ISTLE_STRING ? core_retain(value) : core_to_text(context, value);
        size_t added = text.as.string->length;
        if (core_spend(context, 0, *length + added) != ISTLE_OK) {
            core_release(context, text);
            istle_free(line);
            return NULL;
        }
        line = istle_reallocate(line, *length + added + 1);
        if (i > 0) {
            line[*length - 1] = ' ';
        } else {
            *length = 0;
        }
        memcpy(line + *length, text.as.string->bytes, added);
        *length += added;
        line[(*length)++] = '\n';
        core_release(context, text);
    }
    return line;
}

/* Takes a stream and a buffer, which it writes to the end. */
static istle_status write_all(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    const struct string *buffer = arguments[1]->value.as.string;
    istle_stream_answer answer;
    for (size_t written = 0; written < buffer->length; written += answer.count) {
        const char *left = buffer->bytes + written;
        size_t length = buffer->length - written;
        if (istle_stream_write(context, arguments[0], left, length, &answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer.state != ISTLE_STREAM_READY) {
            istle_value rest[] = {arguments[0], istle_buffer(context, left, length)};
            return give_up(context, &answer, write_all, count, rest, result);
        }
    }
    return ISTLE_OK;
}

static istle_status write_line(istle_context *context, istle_value stream, size_t count,
                               const istle_value *values, istle_value *result) {
    size_t length;
    char *line = make_line(context, count, values, &length);
    if (line == NULL) {
        return ISTLE_FAULT;
    }
    istle_value arguments[] = {stream, istle_buffer(context, line, length)};
    istle_free(line);
    return write_all(context, 2, arguments, result);
}

static istle_status print(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    istle_value stream;
    if (istle_global_get(context, "standard-output", &stream) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!core_is_stream(stream->value)) {
        return core_fault(context, "print: expected standard-output to be a stream, got %s",
                          core_type_name(stream->value.type));
    }
    return write_line(context, stream, count, arguments, result);
}

static istle_status print_to(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    if (count == 0) {
        return core_fault(context, "print-to: expected at least 1 argument, got 0");
    }
    if (check_stream(context, "print-to", arguments[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return write_line(context, arguments[0], count - 1, arguments + 1, result);
}

/* --- Numbers --- */

bool core_calculate_floats(enum calculation calculation, struct value a, struct value b,
                           struct value *result) {
    if (!is_number(a) || !is_number(b)) {
        return false;
    }
    double left = core_to_float(a);
    double right = core_to_float(b);
    switch (calculation) {
    case CALCULATION_ADD:
        return core_fits(left + right, result);
    case CALCULATION_SUBTRACT:
        return core_fits(left - right, result);
    case CALCULATION_MULTIPLY:
        return core_fits(left * right, result);
    case CALCULATION_DIVIDE:
        return right != 0.0 && core_fits(left / right, result);
    case CALCULATION_LESS: /* an integer may not be exact as a float, so core_less compares them */
        *result = core_boolean(left < right);
        return a.type == b.type;
    case CALCULATION_EQUAL: /* values of different types never are */
        *result = core_boolean(a.type == b.type && left == right);
        return true;
    case CALCULATION_REMAINDER:
    case NO_CALCULATION:
        break;
    }
    return false;
}

/* Combines a total with one more number. */
static istle_status apply(istle_context *context, enum calculation calculation, const char *name,
                          struct value *total, struct value number) {
    struct value a = *total;
    if (core_calculate(calculation, a, number, total)) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: result does not fit in %s", name,
                      a.type == ISTLE_INTEGER && number.type == ISTLE_INTEGER ? "64 bits"
                                                                              : "a float");
}

/* Combines the arguments from left to right. With none, the result is the given number. */
static istle_status combine(istle_context *context, enum calculation calculation, const char *name,
                            int64_t otherwise, size_t count, struct value *arguments,
                            struct value *result) {
    struct value total = core_integer(otherwise);
    for (size_t i = 0; i < count; i++) {
        if (check_number(context, name, arguments[i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (i == 0) {
            total = arguments[i];
        } else if (apply(context, calculation, name, &total, arguments[i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    *result = total;
    return ISTLE_OK;
}

/* Two numbers whose result fits are the usual case, which takes no detour. */
static bool calculate_two(enum calculation calculation, size_t count, const struct value *arguments,
                          struct value *result) {
    return count == 2 && core_calculate(calculation, arguments[0], arguments[1], result);
}

static istle_status add(istle_context *context, size_t count, struct value *arguments,
                        struct value *result) {
    if (calculate_two(CALCULATION_ADD, count, arguments, result)) {
        return ISTLE_OK;
    }
    return combine(context, CALCULATION_ADD, "+", 0, count, arguments, result);
}

static istle_status multiply(istle_context *context, size_t count, struct value *arguments,
                             struct value *result) {
    if (calculate_two(CALCULATION_MULTIPLY, count, arguments, result)) {
        return ISTLE_OK;
    }
    return combine(context, CALCULATION_MULTIPLY, "*", 1, count, arguments, result);
}

static istle_status subtract(istle_context *context, size_t count, struct value *arguments,
                             struct value *result) {
    if (calculate_two(CALCULATION_SUBTRACT, count, arguments, result)) {
        return ISTLE_OK;
    }
    if (count == 0) {
        return core_fault(context, "-: expected at least 1 argument, got 0");
    }
    if (count > 1) {
        return combine(context, CALCULATION_SUBTRACT, "-", 0, count, arguments, result);
    }
    /* A single argument is negated. */
    if (check_number(context, "-", arguments[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value number = arguments[0];
    if (number.type == ISTLE_FLOAT) { /* 0 - 0.0 would lose the sign */
        *result = core_float(-number.as.floating);
        return ISTLE_OK;
    }
    struct value total = core_integer(0);
    if (apply(context, CALCULATION_SUBTRACT, "-", &total, number) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = total;
    return ISTLE_OK;
}

/* Divides the first number by the others, or 1 by a single one. The result is always a float. */
static istle_status divide(istle_context *context, size_t count, struct value *arguments,
                           struct value *result) {
    if (calculate_two(CALCULATION_DIVIDE, count, arguments, result)) {
        return ISTLE_OK;
    }
    if (count == 0) {
        return core_fault(context, "/: expected at least 1 argument, got 0");
    }
    for (size_t i = 0; i < count; i++) {
        if (check_number(context, "/", arguments[i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    struct value total = count == 1 ? core_integer(1) : arguments[0];
    for (size_t i = count == 1 ? 0 : 1; i < count; i++) {
        if (core_to_float(arguments[i]) == 0.0) {
            return core_fault(context, "/: division by zero");
        }
        if (apply(context, CALCULATION_DIVIDE, "/", &total, arguments[i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    *result = total;
    return ISTLE_OK;
}

/* Checks the two integers of quotient and remainder. */
static istle_status check_division(istle_context *context, const char *name, size_t count,
                                   struct value *arguments) {
    if (core_check_count(context, name, count, 2) != ISTLE_OK ||
        core_check_value_type(context, name, arguments[0], ISTLE_INTEGER) != ISTLE_OK ||
        core_check_value_type(context, name, arguments[1], ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (arguments[1].as.integer == 0) {
        return core_fault(context, "%s: division by zero", name);
    }
    return ISTLE_OK;
}

/* Rounds toward zero, as C does. */
static istle_status quotient(istle_context *context, size_t count, struct value *arguments,
                             struct value *result) {
    if (check_division(context, "quotient", count, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int64_t a = arguments[0].as.integer;
    int64_t b = arguments[1].as.integer;
    if (a == INT64_MIN && b == -1) {
        return core_fault(context, "quotient: result does not fit in 64 bits");
    }
    *result = core_integer(a / b);
    return ISTLE_OK;
}

/* Has the sign of the first integer, as in C. */
static istle_status remainder_of(istle_context *context, size_t count, struct value *arguments,
                                 struct value *result) {
    return calculate_two(CALCULATION_REMAINDER, count, arguments, result)
               ? ISTLE_OK
               : check_division(context, "remainder", count, arguments);
}

/* Turns a number into an integer, rounded by the given function when it is a float. */
static istle_status to_integer(istle_context *context, const char *name, double (*rounding)(double),
                               size_t count, struct value *arguments, struct value *result) {
    if (core_check_count(context, name, count, 1) != ISTLE_OK ||
        check_number(context, name, arguments[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value number = arguments[0];
    if (number.type == ISTLE_INTEGER) {
        *result = number;
        return ISTLE_OK;
    }
    double rounded = rounding(number.as.floating);
    /* 2^63 is exact as a float, and the smallest integer is its negative. */
    if (!(rounded >= -9223372036854775808.0 && rounded < 9223372036854775808.0)) {
        return core_fault(context, "%s: result does not fit in 64 bits", name);
    }
    *result = core_integer((int64_t)rounded);
    return ISTLE_OK;
}

static istle_status round_number(istle_context *context, size_t count, struct value *arguments,
                                 struct value *result) {
    return to_integer(context, "round", round, count, arguments, result);
}

static istle_status floor_number(istle_context *context, size_t count, struct value *arguments,
                                 struct value *result) {
    return to_integer(context, "floor", floor, count, arguments, result);
}

static istle_status ceiling_number(istle_context *context, size_t count, struct value *arguments,
                                   struct value *result) {
    return to_integer(context, "ceiling", ceil, count, arguments, result);
}

static istle_status truncate_number(istle_context *context, size_t count, struct value *arguments,
                                    struct value *result) {
    return to_integer(context, "truncate", trunc, count, arguments, result);
}

/* Large integers are rounded to the nearest float. */
static istle_status to_float(istle_context *context, size_t count, struct value *arguments,
                             struct value *result) {
    if (core_check_count(context, "float", count, 1) != ISTLE_OK ||
        check_number(context, "float", arguments[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_float(core_to_float(arguments[0]));
    return ISTLE_OK;
}

/* --- Comparison --- */

static istle_status equal(istle_context *context, size_t count, struct value *arguments,
                          struct value *result) {
    if (calculate_two(CALCULATION_EQUAL, count, arguments, result)) {
        return ISTLE_OK;
    }
    if (core_check_count(context, "=", count, 2) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_boolean(core_equal(context, arguments[0], arguments[1]));
    return ISTLE_OK;
}

static istle_status less(istle_context *context, size_t count, struct value *arguments,
                         struct value *result) {
    if (calculate_two(CALCULATION_LESS, count, arguments, result)) {
        return ISTLE_OK;
    }
    if (core_check_count(context, "<", count, 2) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value a = arguments[0];
    struct value b = arguments[1];
    if (a.type == ISTLE_STRING) {
        if (core_check_value_type(context, "<", arguments[1], ISTLE_STRING) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        *result = core_boolean(core_string_less(a.as.string, b.as.string));
        return ISTLE_OK;
    }
    if (!is_number(a)) {
        return core_fault(context, "<: expected a number or a string, got %s",
                          core_type_name(a.type));
    }
    if (check_number(context, "<", arguments[1]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_boolean(core_less(a, b));
    return ISTLE_OK;
}

enum calculation core_calculation_of(core_native *function) {
    return function == add            ? CALCULATION_ADD
           : function == subtract     ? CALCULATION_SUBTRACT
           : function == multiply     ? CALCULATION_MULTIPLY
           : function == divide       ? CALCULATION_DIVIDE
           : function == remainder_of ? CALCULATION_REMAINDER
           : function == less         ? CALCULATION_LESS
           : function == equal        ? CALCULATION_EQUAL
                                      : NO_CALCULATION;
}

static istle_status type_of(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    if (core_check_count(context, "type-of", count, 1) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const char *name = core_type_name(arguments[0]->value.type);
    const char *article_end = strchr(name, ' ');
    return istle_keyword(context, article_end == NULL ? name : article_end + 1, result);
}

/* --- Macros --- */

static istle_status unique_symbol(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    if (core_check_count(context, "unique-symbol", count, 1) != ISTLE_OK ||
        core_check_type(context, "unique-symbol", arguments[0], ISTLE_SYMBOL) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct symbol *symbol = core_unique_symbol(context, arguments[0]->value.as.symbol);
    *result = core_handle(context, core_symbol_value(symbol));
    return ISTLE_OK;
}

static istle_status expand(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    struct node *expanded;
    if (core_check_count(context, "expand", count, 1) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct node form = {.first = arguments[0]->value};
    if (core_expand(context, &form, false, &expanded) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_handle(context, core_retain(expanded->first));
    core_release_object(context, expanded);
    return ISTLE_OK;
}

void core_register_builtins(istle_context *context) {
    /* Those that work on values directly, without handles and scopes. */
    static const struct {
        const char *name;
        core_native *function;
    } on_values[] = {
        {"append", append},
        {"table", table},
        {"put", put},
        {"remove", remove_key},
        {"has?", has},
        {"keys", keys},
        {"values", values},
        {"vector", vector},
        {"length", length},
        {"get", get},
        {"first", first},
        {"rest", rest},
        {"prepend", prepend},
        {"list", list},
        {"empty?", is_empty},
        {"+", add},
        {"-", subtract},
        {"*", multiply},
        {"/", divide},
        {"quotient", quotient},
        {"remainder", remainder_of},
        {"round", round_number},
        {"floor", floor_number},
        {"ceiling", ceiling_number},
        {"truncate", truncate_number},
        {"float", to_float},
        {"=", equal},
        {"<", less},
        {"error", error},
        {"error?", is_error},
        {"error-data", error_data},
        {"fault", fault},
        {"buffer", buffer},
        {"string", string},
    };
    for (size_t i = 0; i < sizeof on_values / sizeof on_values[0]; i++) {
        core_define_core(context, on_values[i].name, on_values[i].function);
    }
    /* Those that use the plugin API, as they pause fibers, run code or write. */
    static const struct {
        const char *name;
        istle_function *function;
    } on_handles[] = {
        {"type-of", type_of},
        {"read", read_stream},
        {"write", write_stream},
        {"close", close_stream},
        {"print", print},
        {"print-to", print_to},
        {"unique-symbol", unique_symbol},
        {"expand", expand},
        {"start", core_start},
        {"wait", core_wait},
        {"cancel", core_cancel},
        {"pause", core_pause},
    };
    for (size_t i = 0; i < sizeof on_handles / sizeof on_handles[0]; i++) {
        core_define_native(context, on_handles[i].name, on_handles[i].function);
    }
    core_register_state(context);
    core_register_patterns(context);
}
