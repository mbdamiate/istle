#include "istle.h"
#include "test.h"

#include <math.h>
#include <string.h>

/* Uses only the public header, as an embedder or a plugin would. */

static istle_status evaluate(istle_context *context, const char *source, istle_value *result) {
    return istle_evaluate(context, "t", source, strlen(source), result);
}

static bool failed_with(istle_context *context, istle_status status, const char *message) {
    bool same = status == ISTLE_ERROR && strcmp(istle_error_message(context), message) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", istle_error_message(context));
    }
    return same;
}

/* --- A plugin --- */

static istle_status repeat(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    const char *bytes;
    size_t length;
    int64_t times;
    char buffer[64];
    if (count != 2) {
        return istle_fail(context, "repeat: expected a string and a number");
    }
    if (istle_get_string(context, arguments[0], &bytes, &length) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &times) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    size_t used = 0;
    for (int64_t i = 0; i < times && used + length <= sizeof buffer; i++) {
        memcpy(buffer + used, bytes, length);
        used += length;
    }
    return istle_string(context, buffer, used, result);
}

static istle_status nothing(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    (void)context, (void)count, (void)arguments, (void)result;
    return ISTLE_OK;
}

static istle_status silent_failure(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    (void)context, (void)count, (void)arguments, (void)result;
    return ISTLE_ERROR;
}

static istle_status many_values(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    (void)count, (void)arguments;
    for (int64_t i = 0; i < 1000; i++) {
        istle_to_text(context, istle_integer(context, i));
    }
    *result = istle_integer(context, 1000);
    return ISTLE_OK;
}

/* Evaluates its argument, which may redefine the function that called it. */
static istle_status run(istle_context *context, size_t count, const istle_value *arguments,
                        istle_value *result) {
    const char *bytes;
    size_t length;
    if (count != 1 || istle_get_string(context, arguments[0], &bytes, &length) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    return istle_evaluate(context, "inner", bytes, length, result);
}

static istle_status init(istle_context *context) {
    if (istle_plugin_declare(context, "test", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "repeat", repeat) != ISTLE_OK ||
        istle_function_register(context, "nothing", nothing) != ISTLE_OK ||
        istle_function_register(context, "silent-failure", silent_failure) != ISTLE_OK ||
        istle_function_register(context, "many-values", many_values) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    return istle_function_register(context, "run", run);
}

static void test_plugin(void) {
    istle_context *context = istle_context_create();
    CHECK(istle_plugin_load(context, init) == ISTLE_OK);
    istle_value result;
    const char *bytes;
    size_t length;

    CHECK(evaluate(context, "(repeat \"ab\" 3)", &result) == ISTLE_OK);
    CHECK(istle_get_string(context, result, &bytes, &length) == ISTLE_OK);
    CHECK(length == 6 && strcmp(bytes, "ababab") == 0);
    CHECK(evaluate(context, "(nothing 1 2 3 4 5 6 7 8 9)", &result) == ISTLE_OK);
    CHECK(istle_type_of(result) == ISTLE_NIL);
    CHECK(evaluate(context, "(many-values)", &result) == ISTLE_OK);
    CHECK(istle_type_of(result) == ISTLE_INTEGER);

    CHECK(failed_with(context, evaluate(context, "(repeat)", NULL),
                      "t:1:1: repeat: expected a string and a number"));
    CHECK(failed_with(context, evaluate(context, "(repeat 1 2)", NULL),
                      "t:1:1: expected a string, got an integer"));
    CHECK(failed_with(context, evaluate(context, "(silent-failure)", NULL),
                      "t:1:1: function failed without a message"));
    istle_context_destroy(context);
}

static void test_nested_evaluation(void) {
    istle_context *context = istle_context_create();
    CHECK(istle_plugin_load(context, init) == ISTLE_OK);
    istle_value result;
    int64_t number = 0;
    CHECK(evaluate(context, "(+ 1 (run \"(+ 1 1)\"))", &result) == ISTLE_OK);
    CHECK(istle_get_integer(context, result, &number) == ISTLE_OK && number == 3);
    CHECK(failed_with(context, evaluate(context, "(run \"missing\")", NULL),
                      "inner:1:1: undefined name: missing"));

    /* A function keeps running after it is redefined, even once its source is gone. */
    CHECK(evaluate(context, "(define f (fn () (run \"(define f 1)\") (+ 2 3)))", NULL) == ISTLE_OK);
    CHECK(evaluate(context, "(f)", &result) == ISTLE_OK);
    CHECK(istle_get_integer(context, result, &number) == ISTLE_OK && number == 5);
    CHECK(evaluate(context, "f", &result) == ISTLE_OK);
    CHECK(istle_get_integer(context, result, &number) == ISTLE_OK && number == 1);
    istle_context_destroy(context);
}

static istle_status init_wrong_abi(istle_context *context) {
    return istle_plugin_declare(context, "future", ISTLE_ABI_VERSION + 1);
}

static istle_status init_undeclared(istle_context *context) {
    (void)context;
    return ISTLE_OK;
}

static istle_status init_early_register(istle_context *context) {
    return istle_function_register(context, "nothing", nothing);
}

static istle_status init_bad_name(istle_context *context) {
    if (istle_plugin_declare(context, "bad", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    static const char *const names[] = {"", "two words", "1st", "nil", "a:b", "\xFF", "let"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        CHECK(istle_function_register(context, names[i], nothing) == ISTLE_ERROR);
    }
    return ISTLE_ERROR;
}

static void test_rejected_plugins(void) {
    istle_context *context = istle_context_create();
    CHECK(failed_with(context, istle_plugin_load(context, init_wrong_abi),
                      "plugin future was built for ABI 1, but this is ABI 0"));
    CHECK(failed_with(context, istle_plugin_load(context, init_undeclared),
                      "plugin did not declare its name and ABI version"));
    CHECK(failed_with(context, istle_plugin_load(context, init_early_register),
                      "cannot register nothing before istle_plugin_declare"));
    CHECK(failed_with(context, istle_plugin_load(context, init_bad_name),
                      "cannot register a function with the name: let"));
    istle_context_destroy(context);
}

static void test_values(void) {
    istle_context *context = istle_context_create();
    bool boolean = false;
    int64_t integer = 0;
    const char *bytes;
    size_t length;
    istle_value string;

    CHECK(istle_type_of(istle_nil(context)) == ISTLE_NIL);
    CHECK(istle_get_boolean(context, istle_boolean(context, true), &boolean) == ISTLE_OK);
    CHECK(boolean);
    CHECK(istle_get_integer(context, istle_integer(context, INT64_MIN), &integer) == ISTLE_OK);
    CHECK(integer == INT64_MIN);
    CHECK(istle_string(context, "a\0b", 3, &string) == ISTLE_OK);
    CHECK(istle_get_string(context, string, &bytes, &length) == ISTLE_OK);
    CHECK(length == 3 && memcmp(bytes, "a\0b", 4) == 0);
    CHECK(istle_string(context, NULL, 0, &string) == ISTLE_OK);

    CHECK(failed_with(context, istle_string(context, "\xFF", 1, &string),
                      "string is not valid UTF-8"));
    CHECK(failed_with(context, istle_get_boolean(context, istle_nil(context), &boolean),
                      "expected a boolean, got nil"));
    CHECK(failed_with(context,
                      istle_get_string(context, istle_integer(context, 1), &bytes, &length),
                      "expected a string, got an integer"));
    istle_context_destroy(context);
}

static void test_floats(void) {
    istle_context *context = istle_context_create();
    istle_value value;
    double number = 0;
    CHECK(istle_float(context, 1.5, &value) == ISTLE_OK);
    CHECK(istle_type_of(value) == ISTLE_FLOAT);
    CHECK(istle_get_float(context, value, &number) == ISTLE_OK && number == 1.5);
    CHECK(failed_with(context, istle_float(context, HUGE_VAL, &value),
                      "float is not a finite number"));
    CHECK(failed_with(context, istle_get_float(context, istle_integer(context, 1), &number),
                      "expected a float, got an integer"));
    istle_context_destroy(context);
}

static void test_incomplete(void) {
    istle_context *context = istle_context_create();
    CHECK(istle_plugin_load(context, init) == ISTLE_OK);
    CHECK(evaluate(context, "(define x 1) (+ x", NULL) == ISTLE_INCOMPLETE);
    CHECK(strcmp(istle_error_message(context), "t:1:14: list is never closed") == 0);
    CHECK(evaluate(context, "x", NULL) == ISTLE_ERROR); /* nothing was evaluated */
    /* Inside a plugin call, the outer source is complete. */
    CHECK(failed_with(context, evaluate(context, "(run \"(\")", NULL),
                      "inner:1:1: list is never closed"));
    istle_context_destroy(context);
}

static void test_scopes(void) {
    istle_context *context = istle_context_create();
    istle_value kept = istle_integer(context, 1);
    istle_scope empty = istle_scope_open(context);
    for (int i = 0; i < 1000; i++) {
        istle_scope scope = istle_scope_open(context);
        istle_value result;
        CHECK(scope == empty);
        CHECK(evaluate(context, "[1 2 3]", &result) == ISTLE_OK);
        istle_to_text(context, result);
        istle_scope_open(context); /* closed along with the outer one */
        for (int j = 0; j < i; j++) {
            istle_nil(context);
        }
        istle_scope_close(context, scope);
    }
    CHECK(istle_type_of(kept) == ISTLE_INTEGER);
    istle_context_destroy(context);
}

static void test_memory(void) {
    char *memory = istle_allocate(0);
    memory = istle_reallocate(memory, 4);
    memcpy(memory, "abc", 4);
    memory = istle_reallocate(memory, 1000);
    CHECK(strcmp(memory, "abc") == 0);
    istle_free(memory);
    istle_free(NULL);
}

static void test_context_survives_errors(void) {
    istle_context *context = istle_context_create();
    istle_value result;
    int64_t number = 0;
    CHECK(strcmp(istle_error_message(context), "") == 0);
    CHECK(evaluate(context, "(define x 1) (missing)", &result) == ISTLE_ERROR);
    CHECK(evaluate(context, "(+ x 1)", &result) == ISTLE_OK);
    CHECK(strcmp(istle_error_message(context), "") == 0);
    CHECK(istle_get_integer(context, result, &number) == ISTLE_OK && number == 2);
    istle_context_destroy(context);
    istle_context_destroy(NULL);
}

static void test_contexts_are_independent(void) {
    istle_context *a = istle_context_create();
    istle_context *b = istle_context_create();
    CHECK(evaluate(a, "(define x 1)", NULL) == ISTLE_OK);
    CHECK(evaluate(b, "x", NULL) == ISTLE_ERROR);
    istle_context_destroy(a);
    istle_context_destroy(b);
}

int main(void) {
    RUN(test_plugin);
    RUN(test_nested_evaluation);
    RUN(test_rejected_plugins);
    RUN(test_values);
    RUN(test_floats);
    RUN(test_incomplete);
    RUN(test_scopes);
    RUN(test_memory);
    RUN(test_context_survives_errors);
    RUN(test_contexts_are_independent);
    return test_report("api");
}
