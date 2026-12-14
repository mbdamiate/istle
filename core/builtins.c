#include "internal.h"

#include <math.h>

/* The core functions of the Istle Naming Guide. */

static istle_status check_count(istle_context *context, const char *name, size_t count,
                                size_t expected) {
    if (count == expected) {
        return ISTLE_OK;
    }
    return core_fail(context, "%s: expected %zu argument%s, got %zu", name, expected,
                     expected == 1 ? "" : "s", count);
}

static istle_status check_type(istle_context *context, const char *name, istle_value value,
                               istle_type type) {
    if (value->value.type == type) {
        return ISTLE_OK;
    }
    return core_fail(context, "%s: expected %s, got %s", name, core_type_name(type),
                     core_type_name(value->value.type));
}

static istle_status check_sequence(istle_context *context, const char *name, istle_value value) {
    if (core_is_sequence(value->value)) {
        return ISTLE_OK;
    }
    return core_fail(context, "%s: expected a list or a vector, got %s", name,
                     core_type_name(value->value.type));
}

static bool is_number(struct value value) {
    return value.type == ISTLE_INTEGER || value.type == ISTLE_FLOAT;
}

static istle_status check_number(istle_context *context, const char *name, istle_value value) {
    if (is_number(value->value)) {
        return ISTLE_OK;
    }
    return core_fail(context, "%s: expected a number, got %s", name,
                     core_type_name(value->value.type));
}

/* Checks the arguments of a function that takes a single sequence. */
static istle_status check_one_sequence(istle_context *context, const char *name, size_t count,
                                       const istle_value *arguments) {
    if (check_count(context, name, count, 1) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    return check_sequence(context, name, arguments[0]);
}

/* --- Sequences --- */

static istle_status first(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    if (check_one_sequence(context, "first", count, arguments) != ISTLE_OK) {
        return ISTLE_ERROR;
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
        return ISTLE_ERROR;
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

/* Copies the vector until persistent vectors arrive in P03. */
static struct vector *prepend_to_vector(struct value element, struct value sequence) {
    struct cursor cursor = core_cursor(sequence);
    struct vector *vector = core_vector_new(sequence.as.vector->length + 1);
    do {
        core_vector_append(vector, core_retain(element));
    } while (core_cursor_next(&cursor, &element));
    return vector;
}

static istle_status prepend(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    if (check_count(context, "prepend", count, 2) != ISTLE_OK ||
        check_sequence(context, "prepend", arguments[1]) != ISTLE_OK) {
        return ISTLE_ERROR;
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
    struct vector *vector = core_vector_new(count);
    for (size_t i = 0; i < count; i++) {
        core_vector_append(vector, core_retain(arguments[i]->value));
    }
    *result = core_handle(context, core_vector(vector));
    return ISTLE_OK;
}

static istle_status is_empty(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    if (check_one_sequence(context, "empty?", count, arguments) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    struct cursor cursor = core_cursor(arguments[0]->value);
    struct value ignored;
    *result = istle_boolean(context, !core_cursor_next(&cursor, &ignored));
    return ISTLE_OK;
}

static istle_status length(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    if (check_one_sequence(context, "length", count, arguments) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    size_t elements = core_cursor_count(core_cursor(arguments[0]->value));
    *result = istle_integer(context, (int64_t)elements);
    return ISTLE_OK;
}

static istle_status get(istle_context *context, size_t count, const istle_value *arguments,
                        istle_value *result) {
    if (check_count(context, "get", count, 2) != ISTLE_OK ||
        check_sequence(context, "get", arguments[0]) != ISTLE_OK ||
        check_type(context, "get", arguments[1], ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    struct value sequence = arguments[0]->value;
    int64_t index = arguments[1]->value.as.integer;
    if (index < 0) {
        return ISTLE_OK;
    }
    if (sequence.type == ISTLE_VECTOR) {
        const struct vector *vector = sequence.as.vector;
        if ((uint64_t)index < vector->length) {
            *result = core_handle(context, core_retain(vector->items[index]));
        }
        return ISTLE_OK;
    }
    const struct node *node = sequence.as.list;
    while (node != NULL && index > 0) {
        node = node->rest;
        index--;
    }
    if (node != NULL) {
        *result = core_handle(context, core_retain(node->first));
    }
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
            return core_fail(context, "%s: result does not fit in 64 bits", operation->name);
        }
        return ISTLE_OK;
    }
    *total = core_float(operation->floats(core_to_float(*total), core_to_float(number)));
    if (!isfinite(total->as.floating)) {
        return core_fail(context, "%s: result does not fit in a float", operation->name);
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
            return ISTLE_ERROR;
        }
        if (i == 0) {
            total = arguments[i]->value;
        } else if (apply(context, operation, &total, arguments[i]->value) != ISTLE_OK) {
            return ISTLE_ERROR;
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
        return core_fail(context, "-: expected at least 1 argument, got 0");
    }
    if (count > 1) {
        return combine(context, &subtraction, 0, count, arguments, result);
    }
    /* A single argument is negated. */
    if (check_number(context, "-", arguments[0]) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    struct value number = arguments[0]->value;
    if (number.type == ISTLE_FLOAT) { /* 0 - 0.0 would lose the sign */
        *result = core_handle(context, core_float(-number.as.floating));
        return ISTLE_OK;
    }
    struct value total = core_integer(0);
    if (apply(context, &subtraction, &total, number) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    *result = core_handle(context, total);
    return ISTLE_OK;
}

/* --- Comparison --- */

static istle_status equal(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    if (check_count(context, "=", count, 2) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    *result = istle_boolean(context, core_equal(arguments[0]->value, arguments[1]->value));
    return ISTLE_OK;
}

static istle_status less(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    if (check_count(context, "<", count, 2) != ISTLE_OK ||
        check_number(context, "<", arguments[0]) != ISTLE_OK ||
        check_number(context, "<", arguments[1]) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    *result = istle_boolean(context, core_less(arguments[0]->value, arguments[1]->value));
    return ISTLE_OK;
}

void core_register_builtins(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
    } builtins[] = {
        {"vector", vector}, {"length", length},   {"get", get},    {"first", first},
        {"rest", rest},     {"prepend", prepend}, {"list", list},  {"empty?", is_empty},
        {"+", add},         {"-", subtract},      {"*", multiply}, {"=", equal},
        {"<", less},
    };
    for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++) {
        core_define_native(context, builtins[i].name, builtins[i].function);
    }
}
