#include "internal.h"

#include <inttypes.h>
#include <math.h>

/* The core functions of the Istle Naming Guide. */

static istle_status check_count(istle_context *context, const char *name, size_t count,
                                size_t expected) {
    if (count == expected) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected %zu argument%s, got %zu", name, expected,
                      expected == 1 ? "" : "s", count);
}

static istle_status check_type(istle_context *context, const char *name, istle_value value,
                               istle_type type) {
    if (value->value.type == type) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected %s, got %s", name, core_type_name(type),
                      core_type_name(value->value.type));
}

static istle_status check_sequence(istle_context *context, const char *name, istle_value value) {
    if (core_is_sequence(value->value)) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected a list or a vector, got %s", name,
                      core_type_name(value->value.type));
}

static bool is_number(struct value value) {
    return value.type == ISTLE_INTEGER || value.type == ISTLE_FLOAT;
}

static istle_status check_number(istle_context *context, const char *name, istle_value value) {
    if (is_number(value->value)) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected a number, got %s", name,
                      core_type_name(value->value.type));
}

/* Checks the arguments of a function that takes a single sequence. */
static istle_status check_one_sequence(istle_context *context, const char *name, size_t count,
                                       const istle_value *arguments) {
    if (check_count(context, name, count, 1) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return check_sequence(context, name, arguments[0]);
}

/*
 * Moves the value out of an argument, leaving nil. If the program does not refer to the value
 * anymore, this was the only reference to it, and an update can reuse its memory.
 */
static struct value take(istle_value argument) {
    struct istle_slot *slot = (struct istle_slot *)argument; /* only handles are read-only */
    struct value value = slot->value;
    slot->value = core_nil();
    return value;
}

static bool has_index(const struct vector *vector, int64_t index) {
    return index >= 0 && (uint64_t)index < vector->length;
}

/* --- Sequences --- */

static istle_status first(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    if (check_one_sequence(context, "first", count, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct cursor cursor = core_cursor(arguments[0]->value);
    struct value element;
    if (core_cursor_next(&cursor, &element)) {
        *result = core_handle(context, core_retain(element));
    }
    return ISTLE_OK;
}

static istle_status rest(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    if (check_one_sequence(context, "rest", count, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value sequence = arguments[0]->value;
    if (sequence.type == ISTLE_VECTOR) {
        *result = core_handle(context, core_vector(core_vector_rest(sequence.as.vector)));
        return ISTLE_OK;
    }
    const struct node *list = sequence.as.list;
    *result = core_handle(context, core_retain(core_list(list == NULL ? NULL : list->rest)));
    return ISTLE_OK;
}

/* A tree that grows to the right has no room at the front, so this copies the vector. */
static struct vector *prepend_to_vector(struct value element, struct value sequence) {
    struct cursor cursor = core_cursor(sequence);
    struct vector *vector = core_vector_new();
    do {
        vector = core_vector_append(vector, core_retain(element));
    } while (core_cursor_next(&cursor, &element));
    return vector;
}

static istle_status prepend(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    if (check_count(context, "prepend", count, 2) != ISTLE_OK ||
        check_sequence(context, "prepend", arguments[1]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value element = arguments[0]->value;
    struct value sequence = arguments[1]->value;
    if (sequence.type == ISTLE_VECTOR) {
        *result = core_handle(context, core_vector(prepend_to_vector(element, sequence)));
        return ISTLE_OK;
    }
    core_retain(element);
    core_retain(sequence);
    *result = core_handle(context, core_list(core_node_new(element, sequence.as.list)));
    return ISTLE_OK;
}

/* A list that also has the element at the end, which takes a copy. */
static struct node *append_to_list(const struct node *list, struct value element) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (; list != NULL; list = list->rest) {
        *tail = core_node_new(core_retain(list->first), NULL);
        tail = &(*tail)->rest;
    }
    *tail = core_node_new(core_retain(element), NULL);
    return first;
}

static istle_status append(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    if (check_count(context, "append", count, 2) != ISTLE_OK ||
        check_sequence(context, "append", arguments[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value element = arguments[1]->value;
    if (arguments[0]->value.type == ISTLE_LIST) {
        struct node *list = append_to_list(arguments[0]->value.as.list, element);
        *result = core_handle(context, core_list(list));
        return ISTLE_OK;
    }
    struct vector *vector = take(arguments[0]).as.vector;
    *result = core_handle(context, core_vector(core_vector_append(vector, core_retain(element))));
    return ISTLE_OK;
}

static istle_status list(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    struct node *node = NULL;
    while (count > 0) {
        node = core_node_new(core_retain(arguments[--count]->value), node);
    }
    *result = core_handle(context, core_list(node));
    return ISTLE_OK;
}

static istle_status vector(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    struct vector *vector = core_vector_new();
    for (size_t i = 0; i < count; i++) {
        vector = core_vector_append(vector, core_retain(arguments[i]->value));
    }
    *result = core_handle(context, core_vector(vector));
    return ISTLE_OK;
}

/* --- Tables --- */

/* Checks the arguments of a function that takes a table and perhaps more. */
static istle_status check_table(istle_context *context, const char *name, size_t count,
                                size_t expected, const istle_value *arguments) {
    if (check_count(context, name, count, expected) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return check_type(context, name, arguments[0], ISTLE_TABLE);
}

static istle_status table(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    if (count % 2 != 0) {
        return core_fault(context, "table: expected each key with its value, got %zu argument%s",
                          count, count == 1 ? "" : "s");
    }
    struct table *table = core_table_new();
    for (size_t i = 0; i < count; i += 2) {
        table = core_table_put(table, core_retain(arguments[i]->value),
                               core_retain(arguments[i + 1]->value));
    }
    *result = core_handle(context, core_table(table));
    return ISTLE_OK;
}

static istle_status remove_key(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    if (check_table(context, "remove", count, 2, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct table *table = take(arguments[0]).as.table;
    *result = core_handle(context, core_table(core_table_remove(table, arguments[1]->value)));
    return ISTLE_OK;
}

static istle_status has(istle_context *context, size_t count, const istle_value *arguments,
                        istle_value *result) {
    if (check_table(context, "has?", count, 2, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct table *table = arguments[0]->value.as.table;
    *result = istle_boolean(context, core_table_get(table, arguments[1]->value) != NULL);
    return ISTLE_OK;
}

static istle_status keys(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    if (check_table(context, "keys", count, 1, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct table_cursor cursor = core_table_cursor(arguments[0]->value.as.table);
    struct vector *vector = core_vector_new();
    struct pair pair;
    while (core_table_next(&cursor, &pair)) {
        vector = core_vector_append(vector, core_retain(*pair.key));
    }
    *result = core_handle(context, core_vector(vector));
    return ISTLE_OK;
}

static istle_status values(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    if (check_table(context, "values", count, 1, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct table_cursor cursor = core_table_cursor(arguments[0]->value.as.table);
    struct vector *vector = core_vector_new();
    struct pair pair;
    while (core_table_next(&cursor, &pair)) {
        vector = core_vector_append(vector, core_retain(*pair.value));
    }
    *result = core_handle(context, core_vector(vector));
    return ISTLE_OK;
}

/* --- Sequences and tables --- */

/* Checks the arguments of a function that takes a collection and perhaps more. */
static istle_status check_collection(istle_context *context, const char *name, size_t count,
                                     size_t expected, const istle_value *arguments) {
    if (check_count(context, name, count, expected) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (core_is_collection(arguments[0]->value)) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s: expected a list, a vector or a table, got %s", name,
                      core_type_name(arguments[0]->value.type));
}

static istle_status is_empty(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    if (check_collection(context, "empty?", count, 1, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct cursor cursor = core_cursor(arguments[0]->value);
    struct value ignored;
    *result = istle_boolean(context, !core_cursor_next(&cursor, &ignored));
    return ISTLE_OK;
}

static istle_status length(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    if (check_collection(context, "length", count, 1, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value collection = arguments[0]->value;
    size_t elements = 0;
    if (collection.type == ISTLE_TABLE) {
        elements = collection.as.table->length;
    } else if (collection.type == ISTLE_VECTOR) {
        elements = collection.as.vector->length;
    } else {
        for (const struct node *node = collection.as.list; node != NULL; node = node->rest) {
            elements++;
        }
    }
    *result = istle_integer(context, (int64_t)elements);
    return ISTLE_OK;
}

static istle_status get_from_sequence(istle_context *context, const istle_value *arguments,
                                      istle_value *result) {
    if (check_type(context, "get", arguments[1], ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value sequence = arguments[0]->value;
    int64_t index = arguments[1]->value.as.integer;
    if (sequence.type == ISTLE_VECTOR) {
        if (has_index(sequence.as.vector, index)) {
            struct value item = core_vector_get(sequence.as.vector, (size_t)index);
            *result = core_handle(context, core_retain(item));
        }
        return ISTLE_OK;
    }
    const struct node *node = index < 0 ? NULL : sequence.as.list;
    while (node != NULL && index > 0) {
        node = node->rest;
        index--;
    }
    if (node != NULL) {
        *result = core_handle(context, core_retain(node->first));
    }
    return ISTLE_OK;
}

static istle_status get(istle_context *context, size_t count, const istle_value *arguments,
                        istle_value *result) {
    if (check_collection(context, "get", count, 2, arguments) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (arguments[0]->value.type != ISTLE_TABLE) {
        return get_from_sequence(context, arguments, result);
    }
    const struct value *value = core_table_get(arguments[0]->value.as.table, arguments[1]->value);
    if (value != NULL) {
        *result = core_handle(context, core_retain(*value));
    }
    return ISTLE_OK;
}

static istle_status put(istle_context *context, size_t count, const istle_value *arguments,
                        istle_value *result) {
    if (check_count(context, "put", count, 3) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value collection = arguments[0]->value;
    struct value key = arguments[1]->value;
    struct value value = arguments[2]->value;
    if (collection.type == ISTLE_TABLE) {
        struct table *table = take(arguments[0]).as.table;
        table = core_table_put(table, core_retain(key), core_retain(value));
        *result = core_handle(context, core_table(table));
        return ISTLE_OK;
    }
    if (collection.type != ISTLE_VECTOR) {
        return core_fault(context, "put: expected a table or a vector, got %s",
                          core_type_name(collection.type));
    }
    if (check_type(context, "put", arguments[1], ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!has_index(collection.as.vector, key.as.integer)) {
        return core_fault(context, "put: no index %" PRId64 " in a vector of length %zu",
                          key.as.integer, collection.as.vector->length);
    }
    struct vector *vector = take(arguments[0]).as.vector;
    vector = core_vector_put(vector, (size_t)key.as.integer, core_retain(value));
    *result = core_handle(context, core_vector(vector));
    return ISTLE_OK;
}

/* --- Errors --- */

static istle_status error(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    if (count != 2 && count != 3) {
        return core_fault(context, "error: expected 2 or 3 arguments, got %zu", count);
    }
    if (check_type(context, "error", arguments[0], ISTLE_KEYWORD) != ISTLE_OK ||
        check_type(context, "error", arguments[1], ISTLE_STRING) != ISTLE_OK ||
        (count == 3 && check_type(context, "error", arguments[2], ISTLE_TABLE) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    const struct value *details = count == 3 ? &arguments[2]->value : NULL;
    *result = core_handle(context, core_error(arguments[0]->value, arguments[1]->value, details));
    return ISTLE_OK;
}

static istle_status is_error(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    if (check_count(context, "error?", count, 1) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = istle_boolean(context, arguments[0]->value.type == ISTLE_ERROR);
    return ISTLE_OK;
}

static istle_status error_data(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    if (check_count(context, "error-data", count, 1) != ISTLE_OK ||
        check_type(context, "error-data", arguments[0], ISTLE_ERROR) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_handle(context, core_error_data(context, arguments[0]->value));
    return ISTLE_OK;
}

/* --- Numbers --- */

struct operation {
    const char *name;
    bool (*integers)(int64_t a, int64_t b, int64_t *result); /* returns whether it overflowed */
    double (*floats)(double a, double b);
};

static bool add_integers(int64_t a, int64_t b, int64_t *result) {
    return __builtin_add_overflow(a, b, result);
}

static bool subtract_integers(int64_t a, int64_t b, int64_t *result) {
    return __builtin_sub_overflow(a, b, result);
}

static bool multiply_integers(int64_t a, int64_t b, int64_t *result) {
    return __builtin_mul_overflow(a, b, result);
}

static double add_floats(double a, double b) { return a + b; }

static double subtract_floats(double a, double b) { return a - b; }

static double multiply_floats(double a, double b) { return a * b; }

static const struct operation addition = {"+", add_integers, add_floats};
static const struct operation subtraction = {"-", subtract_integers, subtract_floats};
static const struct operation multiplication = {"*", multiply_integers, multiply_floats};

static istle_status apply(istle_context *context, const struct operation *operation,
                          struct value *total, struct value number) {
    if (total->type == ISTLE_INTEGER && number.type == ISTLE_INTEGER) {
        if (operation->integers(total->as.integer, number.as.integer, &total->as.integer)) {
            return core_fault(context, "%s: result does not fit in 64 bits", operation->name);
        }
        return ISTLE_OK;
    }
    *total = core_float(operation->floats(core_to_float(*total), core_to_float(number)));
    if (!isfinite(total->as.floating)) {
        return core_fault(context, "%s: result does not fit in a float", operation->name);
    }
    return ISTLE_OK;
}

/* Combines the arguments from left to right. With none, the result is the given number. */
static istle_status combine(istle_context *context, const struct operation *operation,
                            int64_t otherwise, size_t count, const istle_value *arguments,
                            istle_value *result) {
    struct value total = core_integer(otherwise);
    for (size_t i = 0; i < count; i++) {
        if (check_number(context, operation->name, arguments[i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (i == 0) {
            total = arguments[i]->value;
        } else if (apply(context, operation, &total, arguments[i]->value) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    *result = core_handle(context, total);
    return ISTLE_OK;
}

static istle_status add(istle_context *context, size_t count, const istle_value *arguments,
                        istle_value *result) {
    return combine(context, &addition, 0, count, arguments, result);
}

static istle_status multiply(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    return combine(context, &multiplication, 1, count, arguments, result);
}

static istle_status subtract(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    if (count == 0) {
        return core_fault(context, "-: expected at least 1 argument, got 0");
    }
    if (count > 1) {
        return combine(context, &subtraction, 0, count, arguments, result);
    }
    /* A single argument is negated. */
    if (check_number(context, "-", arguments[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value number = arguments[0]->value;
    if (number.type == ISTLE_FLOAT) { /* 0 - 0.0 would lose the sign */
        *result = core_handle(context, core_float(-number.as.floating));
        return ISTLE_OK;
    }
    struct value total = core_integer(0);
    if (apply(context, &subtraction, &total, number) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_handle(context, total);
    return ISTLE_OK;
}

/* --- Comparison --- */

static istle_status equal(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    if (check_count(context, "=", count, 2) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = istle_boolean(context, core_equal(arguments[0]->value, arguments[1]->value));
    return ISTLE_OK;
}

static istle_status less(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    if (check_count(context, "<", count, 2) != ISTLE_OK ||
        check_number(context, "<", arguments[0]) != ISTLE_OK ||
        check_number(context, "<", arguments[1]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = istle_boolean(context, core_less(arguments[0]->value, arguments[1]->value));
    return ISTLE_OK;
}

void core_register_builtins(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
    } builtins[] = {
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
        {"=", equal},
        {"<", less},
        {"error", error},
        {"error?", is_error},
        {"error-data", error_data},
    };
    for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++) {
        core_define_native(context, builtins[i].name, builtins[i].function);
    }
}
