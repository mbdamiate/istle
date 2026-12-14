#include "internal.h"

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

/* Checks the arguments of a function that takes a single list. */
static istle_status check_list(istle_context *context, const char *name, size_t count,
                               const istle_value *arguments) {
    if (check_count(context, name, count, 1) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    return check_type(context, name, arguments[0], ISTLE_LIST);
}

/* --- Lists --- */

static istle_status first(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    if (check_list(context, "first", count, arguments) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    const struct node *list = arguments[0]->value.as.list;
    if (list != NULL) {
        *result = core_handle(context, core_retain(list->first));
    }
    return ISTLE_OK;
}

static istle_status rest(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    if (check_list(context, "rest", count, arguments) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    const struct node *list = arguments[0]->value.as.list;
    *result = core_handle(context, core_retain(core_list(list == NULL ? NULL : list->rest)));
    return ISTLE_OK;
}

static istle_status prepend(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    if (check_count(context, "prepend", count, 2) != ISTLE_OK ||
        check_type(context, "prepend", arguments[1], ISTLE_LIST) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    struct value element = core_retain(arguments[0]->value);
    struct value list = core_retain(arguments[1]->value);
    *result = core_handle(context, core_list(core_node_new(element, list.as.list)));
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

static istle_status is_empty(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    if (check_list(context, "empty?", count, arguments) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    *result = istle_boolean(context, arguments[0]->value.as.list == NULL);
    return ISTLE_OK;
}

/* --- Numbers --- */

/* Each combines two integers and returns whether the result overflowed. */
typedef bool operation(int64_t a, int64_t b, int64_t *result);

static bool add_integers(int64_t a, int64_t b, int64_t *result) {
    return __builtin_add_overflow(a, b, result);
}

static bool subtract_integers(int64_t a, int64_t b, int64_t *result) {
    return __builtin_sub_overflow(a, b, result);
}

static bool multiply_integers(int64_t a, int64_t b, int64_t *result) {
    return __builtin_mul_overflow(a, b, result);
}

/* Combines the arguments from left to right, starting from the given number. */
static istle_status combine(istle_context *context, const char *name, operation *operation,
                            int64_t total, size_t count, const istle_value *arguments,
                            istle_value *result) {
    for (size_t i = 0; i < count; i++) {
        if (check_type(context, name, arguments[i], ISTLE_INTEGER) != ISTLE_OK) {
            return ISTLE_ERROR;
        }
        if (operation(total, arguments[i]->value.as.integer, &total)) {
            return core_fail(context, "%s: result does not fit in 64 bits", name);
        }
    }
    *result = istle_integer(context, total);
    return ISTLE_OK;
}

static istle_status add(istle_context *context, size_t count, const istle_value *arguments,
                        istle_value *result) {
    return combine(context, "+", add_integers, 0, count, arguments, result);
}

static istle_status multiply(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    return combine(context, "*", multiply_integers, 1, count, arguments, result);
}

static istle_status subtract(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    if (count == 0) {
        return core_fail(context, "-: expected at least 1 argument, got 0");
    }
    if (count == 1) { /* a single argument is negated */
        return combine(context, "-", subtract_integers, 0, count, arguments, result);
    }
    if (check_type(context, "-", arguments[0], ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    return combine(context, "-", subtract_integers, arguments[0]->value.as.integer, count - 1,
                   arguments + 1, result);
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
        check_type(context, "<", arguments[0], ISTLE_INTEGER) != ISTLE_OK ||
        check_type(context, "<", arguments[1], ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    *result =
        istle_boolean(context, arguments[0]->value.as.integer < arguments[1]->value.as.integer);
    return ISTLE_OK;
}

void core_register_builtins(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
    } builtins[] = {
        {"first", first},     {"rest", rest}, {"prepend", prepend}, {"list", list},
        {"empty?", is_empty}, {"+", add},     {"-", subtract},      {"*", multiply},
        {"=", equal},         {"<", less},
    };
    for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++) {
        core_define_native(context, builtins[i].name, builtins[i].function);
    }
}
