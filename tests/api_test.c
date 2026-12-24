#include "istle.h"
#include "test.h"

#include <math.h>
#include <string.h>

/* Uses only the public header, as an owner or a library would. */

static istle_status evaluate(istle_context *context, const char *source, istle_value *result) {
    return istle_evaluate(context, "t", source, strlen(source), result);
}

static bool faulted_with(istle_context *context, istle_status status, const char *message) {
    bool same =
        status == ISTLE_FAULT && strcmp(fault_line(istle_fault_message(context)), message) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", istle_fault_message(context));
    }
    return same;
}

/* --- A library --- */

static istle_status repeat(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    const char *bytes;
    size_t length;
    int64_t times;
    char buffer[64];
    if (count != 2) {
        return istle_fault(context, "repeat: expected a string and a number");
    }
    if (istle_get_string(context, arguments[0], &bytes, &length) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &times) != ISTLE_OK) {
        return ISTLE_FAULT;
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

static istle_status silent_fault(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    (void)context, (void)count, (void)arguments, (void)result;
    return ISTLE_FAULT;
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
        return ISTLE_FAULT;
    }
    return istle_evaluate(context, "inner", bytes, length, result);
}

static istle_status find(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    if (count != 1) {
        return istle_fault(context, "find: expected a name");
    }
    istle_value pair[2] = {NULL, arguments[0]};
    if (istle_keyword(context, "name", &pair[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_error(context, "not-found", "no such thing", istle_table(context, 1, pair),
                       result);
}

static istle_status init(istle_context *context) {
    if (istle_library_declare(context, "test", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "repeat", repeat) != ISTLE_OK ||
        istle_function_register(context, "nothing", nothing) != ISTLE_OK ||
        istle_function_register(context, "silent-fault", silent_fault) != ISTLE_OK ||
        istle_function_register(context, "find", find) != ISTLE_OK ||
        istle_function_register(context, "many-values", many_values) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "run", run);
}

static void test_library(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_owner_load(context, init) == ISTLE_OK);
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

    CHECK(faulted_with(context, evaluate(context, "(repeat)", NULL),
                       "t:1:1: repeat: expected a string and a number"));
    CHECK(faulted_with(context, evaluate(context, "(repeat 1 2)", NULL),
                       "t:1:1: expected a string, got an integer"));
    CHECK(faulted_with(context, evaluate(context, "(silent-fault)", NULL),
                       "t:1:1: function faulted without a message"));
    istle_context_destroy(context);
}

static void test_nested_evaluation(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_owner_load(context, init) == ISTLE_OK);
    istle_value result;
    int64_t number = 0;
    CHECK(evaluate(context, "(+ 1 (run \"(+ 1 1)\"))", &result) == ISTLE_OK);
    CHECK(istle_get_integer(context, result, &number) == ISTLE_OK && number == 3);
    CHECK(faulted_with(context, evaluate(context, "(run \"missing\")", NULL),
                       "inner:1:1: undefined name: missing"));

    /* A function keeps running after it is redefined, even once its source is gone. */
    CHECK(evaluate(context, "(define f (function () (run \"(define f 1)\") (+ 2 3)))", NULL) ==
          ISTLE_OK);
    CHECK(evaluate(context, "(f)", &result) == ISTLE_OK);
    CHECK(istle_get_integer(context, result, &number) == ISTLE_OK && number == 5);
    CHECK(evaluate(context, "f", &result) == ISTLE_OK);
    CHECK(istle_get_integer(context, result, &number) == ISTLE_OK && number == 1);
    istle_context_destroy(context);
}

static istle_status init_silent(istle_context *context) {
    (void)context;
    return ISTLE_FAULT;
}

static istle_status init_wrong_abi(istle_context *context) {
    return istle_library_declare(context, "future", ISTLE_ABI_VERSION + 1);
}

static istle_status init_undeclared(istle_context *context) {
    (void)context;
    return ISTLE_OK;
}

static istle_status init_early_register(istle_context *context) {
    return istle_function_register(context, "nothing", nothing);
}

static istle_status init_bad_name(istle_context *context) {
    if (istle_library_declare(context, "bad", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    static const char *const names[] = {"", "two words", "1st", "nil", "a:b", "\xFF", "a/b"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        CHECK(istle_function_register(context, names[i], nothing) == ISTLE_FAULT);
    }
    return ISTLE_FAULT;
}

static istle_status init_library(istle_context *context) {
    return istle_library_declare(context, "base", ISTLE_ABI_VERSION);
}

static istle_status init_faulty_library(istle_context *context) {
    init_library(context);
    return istle_fault(context, "not today");
}

static istle_status init_dependent(istle_context *context) {
    if (istle_library_declare(context, "dependent", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_library_require(context, "base");
}

static istle_status init_own_dependency(istle_context *context) {
    if (istle_library_declare(context, "own", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_library_require(context, "own");
}

static istle_status init_early_require(istle_context *context) {
    return istle_library_require(context, "base");
}

/* Loads what it depends on by itself. */
static istle_status init_outer(istle_context *context) {
    if (istle_library_declare(context, "outer", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_library_load(context, init_library) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_library_require(context, "base");
}

static void test_required_libraries(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(faulted_with(context, istle_library_load(context, init_dependent),
                       "library dependent needs base, which is not loaded"));
    CHECK(faulted_with(context, istle_library_load(context, init_faulty_library), "not today"));
    CHECK(istle_library_load(context, init_dependent) == ISTLE_FAULT);
    CHECK(istle_library_load(context, init_library) == ISTLE_OK);
    CHECK(istle_library_load(context, init_dependent) == ISTLE_OK);
    CHECK(faulted_with(context, istle_library_load(context, init_own_dependency),
                       "library own needs own, which is not loaded"));
    CHECK(faulted_with(context, istle_library_load(context, init_early_require),
                       "cannot require base before istle_library_declare"));
    istle_context_destroy(context);

    context = istle_context_create(NULL);
    CHECK(istle_library_load(context, init_outer) == ISTLE_OK);
    istle_context_destroy(context);
}

/* The keys of a table, as text, in the order in which it has them. */
static void write_keys(const unsigned char *seed, char *text, size_t size) {
    istle_context *context = istle_context_create(seed);
    istle_value keys;
    const char *bytes = "";
    size_t length;
    CHECK(evaluate(context, "(keys (table 0 0 1 0 2 0 3 0 4 0 5 0 :a 0 \"b\" 0 (quote c) 0))",
                   &keys) == ISTLE_OK);
    CHECK(istle_get_string(context, istle_to_text(context, keys), &bytes, &length) == ISTLE_OK);
    snprintf(text, size, "%s", bytes);
    istle_context_destroy(context);
}

static void test_seeds(void) {
    unsigned char seed[ISTLE_SEED_SIZE] = {0};
    char fixed[128];
    char other[128];
    write_keys(NULL, fixed, sizeof fixed);
    write_keys(seed, other, sizeof other); /* NULL stands for zeros */
    CHECK(strcmp(fixed, other) == 0);
    for (size_t i = 0; i < ISTLE_SEED_SIZE; i++) { /* every byte counts */
        seed[i] = 1;
        write_keys(seed, other, sizeof other);
        CHECK(strcmp(fixed, other) != 0 && strlen(fixed) == strlen(other));
        seed[i] = 0;
    }
}

static void test_rejected_libraries(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(faulted_with(context, istle_library_load(context, init_wrong_abi),
                       "library future was built for ABI 5, but this is ABI 4"));
    CHECK(faulted_with(context, istle_library_load(context, init_undeclared),
                       "library did not declare its name and ABI version"));
    CHECK(faulted_with(context, istle_library_load(context, init_silent),
                       "library faulted without a message"));
    CHECK(faulted_with(context, istle_library_load(context, init_early_register),
                       "cannot register nothing before istle_library_declare"));
    CHECK(faulted_with(context, istle_library_load(context, init_bad_name),
                       "cannot register a function with the name: a/b"));
    istle_context_destroy(context);
}

static void test_values(void) {
    istle_context *context = istle_context_create(NULL);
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

    CHECK(faulted_with(context, istle_string(context, "\xFF", 1, &string),
                       "string is not valid UTF-8"));
    CHECK(faulted_with(context, istle_get_boolean(context, istle_nil(context), &boolean),
                       "expected a boolean, got nil"));
    CHECK(faulted_with(context,
                       istle_get_string(context, istle_integer(context, 1), &bytes, &length),
                       "expected a string, got an integer"));
    istle_context_destroy(context);
}

static void test_floats(void) {
    istle_context *context = istle_context_create(NULL);
    istle_value value;
    double number = 0;
    CHECK(istle_float(context, 1.5, &value) == ISTLE_OK);
    CHECK(istle_type_of(value) == ISTLE_FLOAT);
    CHECK(istle_get_float(context, value, &number) == ISTLE_OK && number == 1.5);
    CHECK(faulted_with(context, istle_float(context, HUGE_VAL, &value),
                       "float is not a finite number"));
    CHECK(faulted_with(context, istle_get_float(context, istle_integer(context, 1), &number),
                       "expected a float, got an integer"));
    istle_context_destroy(context);
}

static void test_keywords_and_tables(void) {
    istle_context *context = istle_context_create(NULL);
    istle_value pairs[6];
    istle_value value;
    const char *name;
    int64_t number = 0;
    CHECK(istle_keyword(context, "a", &pairs[0]) == ISTLE_OK);
    pairs[1] = istle_integer(context, 1);
    CHECK(istle_keyword(context, "nil", &pairs[2]) == ISTLE_OK);
    pairs[3] = istle_nil(context);
    pairs[4] = pairs[0];
    pairs[5] = istle_integer(context, 2);
    CHECK(istle_type_of(pairs[0]) == ISTLE_KEYWORD);
    CHECK(istle_get_keyword(context, pairs[0], &name) == ISTLE_OK && strcmp(name, "a") == 0);

    istle_value table = istle_table(context, 3, pairs);
    CHECK(istle_type_of(table) == ISTLE_TABLE);
    CHECK(istle_table_get(context, table, pairs[0], &value) == ISTLE_OK);
    CHECK(istle_get_integer(context, value, &number) == ISTLE_OK && number == 2);
    CHECK(istle_table_get(context, table, pairs[1], &value) == ISTLE_OK);
    CHECK(istle_type_of(value) == ISTLE_NIL);
    CHECK(istle_type_of(istle_table(context, 0, NULL)) == ISTLE_TABLE);

    static const char *const names[] = {"", "two words", "1st", ":a", "\xFF"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        CHECK(istle_keyword(context, names[i], &value) == ISTLE_FAULT);
    }
    CHECK(faulted_with(context, istle_get_keyword(context, table, &name),
                       "expected a keyword, got a table"));
    CHECK(faulted_with(context, istle_table_get(context, pairs[0], pairs[0], &value),
                       "expected a table, got a keyword"));
    istle_context_destroy(context);
}

static void test_errors(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_owner_load(context, init) == ISTLE_OK);
    istle_value error;
    istle_value data;
    istle_value key;
    istle_value value;
    const char *text;
    size_t length;

    /* The owner reads what the library reported. */
    CHECK(evaluate(context, "(find 1)", &error) == ISTLE_OK);
    CHECK(istle_type_of(error) == ISTLE_ERROR);
    CHECK(istle_error_data(context, error, &data) == ISTLE_OK);
    CHECK(istle_keyword(context, "kind", &key) == ISTLE_OK);
    CHECK(istle_table_get(context, data, key, &value) == ISTLE_OK);
    CHECK(istle_get_keyword(context, value, &text) == ISTLE_OK && strcmp(text, "not-found") == 0);
    CHECK(istle_keyword(context, "message", &key) == ISTLE_OK);
    CHECK(istle_table_get(context, data, key, &value) == ISTLE_OK);
    CHECK(istle_get_string(context, value, &text, &length) == ISTLE_OK);
    CHECK(strcmp(text, "no such thing") == 0);

    /* The program sees the same format as that of its own errors. */
    CHECK(evaluate(context, "(= (find 1) (error :not-found \"no such thing\" (table :name 1)))",
                   &value) == ISTLE_OK);
    bool same = false;
    CHECK(istle_get_boolean(context, value, &same) == ISTLE_OK && same);
    CHECK(evaluate(context, "((function () (try (find 1)) missing))", &value) == ISTLE_OK);
    CHECK(istle_type_of(value) == ISTLE_ERROR);
    /* A program evaluated by a library is not part of the function that called it. */
    CHECK(faulted_with(context,
                       evaluate(context, "((function () (run \"(try (find 1))\")))", &value),
                       "inner:1:1: uncaught error: "
                       "(error :not-found \"no such thing\" (table :name 1))"));

    /* Without a result, the last value is discarded too. */
    CHECK(faulted_with(context, evaluate(context, "(find 1)", NULL),
                       "t:1:1: uncaught error: "
                       "(error :not-found \"no such thing\" (table :name 1))"));
    CHECK(evaluate(context, "(define x (find 1))", NULL) == ISTLE_OK);

    CHECK(istle_error(context, "a", "b", NULL, &value) == ISTLE_OK);
    CHECK(faulted_with(context, istle_error(context, "a b", "c", NULL, &value),
                       "invalid name for a keyword: a b"));
    CHECK(faulted_with(context, istle_error(context, "a", "\xFF", NULL, &value),
                       "string is not valid UTF-8"));
    CHECK(faulted_with(context, istle_error(context, "a", "b", key, &value),
                       "expected a table, got a keyword"));
    CHECK(faulted_with(context, istle_error_data(context, key, &value),
                       "expected an error, got a keyword"));
    istle_context_destroy(context);
}

static void test_incomplete(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_owner_load(context, init) == ISTLE_OK);
    CHECK(evaluate(context, "(define x 1) (+ x", NULL) == ISTLE_INCOMPLETE);
    CHECK(strcmp(istle_fault_message(context), "t:1:14: list is never closed") == 0);
    CHECK(evaluate(context, "x", NULL) == ISTLE_FAULT); /* nothing was evaluated */
    /* Inside a library call, the outer source is complete. */
    CHECK(faulted_with(context, evaluate(context, "(run \"(\")", NULL),
                       "inner:1:1: list is never closed"));
    istle_context_destroy(context);
}

static void test_scopes(void) {
    istle_context *context = istle_context_create(NULL);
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

static void test_context_survives_faults(void) {
    istle_context *context = istle_context_create(NULL);
    istle_value result;
    int64_t number = 0;
    CHECK(strcmp(istle_fault_message(context), "") == 0);
    CHECK(evaluate(context, "(define x 1) (missing)", &result) == ISTLE_FAULT);
    CHECK(evaluate(context, "(+ x 1)", &result) == ISTLE_OK);
    CHECK(strcmp(istle_fault_message(context), "") == 0);
    CHECK(istle_get_integer(context, result, &number) == ISTLE_OK && number == 2);
    istle_context_destroy(context);
    istle_context_destroy(NULL);
}

static void test_contexts_are_independent(void) {
    istle_context *a = istle_context_create(NULL);
    istle_context *b = istle_context_create(NULL);
    CHECK(evaluate(a, "(define x 1)", NULL) == ISTLE_OK);
    CHECK(evaluate(b, "x", NULL) == ISTLE_FAULT);
    istle_context_destroy(a);
    istle_context_destroy(b);
}

static void test_globals(void) {
    istle_context *context = istle_context_create(NULL);
    istle_value value;
    int64_t number = 0;
    CHECK(istle_global_define(context, "x", istle_integer(context, 1)) == ISTLE_OK);
    CHECK(evaluate(context, "(define y (+ x 1))", NULL) == ISTLE_OK);
    CHECK(istle_global_get(context, "y", &value) == ISTLE_OK);
    CHECK(istle_get_integer(context, value, &number) == ISTLE_OK && number == 2);
    CHECK(faulted_with(context, istle_global_get(context, "z", &value), "undefined name: z"));
    CHECK(faulted_with(context, istle_global_define(context, "let", value),
                       "cannot define a value with the name: let"));
    CHECK(faulted_with(context, istle_global_define(context, "a b", value),
                       "cannot define a value with the name: a b"));
    istle_context_destroy(context);
}

static void test_buffers(void) {
    istle_context *context = istle_context_create(NULL);
    const char *bytes;
    size_t length;
    istle_value buffer = istle_buffer(context, "a\0\xFF", 3);
    CHECK(istle_type_of(buffer) == ISTLE_BUFFER);
    CHECK(istle_get_buffer(context, buffer, &bytes, &length) == ISTLE_OK);
    CHECK(length == 3 && memcmp(bytes, "a\0\xFF", 3) == 0);
    CHECK(istle_get_buffer(context, istle_buffer(context, NULL, 0), &bytes, &length) == ISTLE_OK);
    CHECK(length == 0);
    CHECK(faulted_with(context, istle_get_string(context, buffer, &bytes, &length),
                       "expected a string, got a buffer"));
    CHECK(faulted_with(context, istle_get_buffer(context, istle_nil(context), &bytes, &length),
                       "expected a buffer, got nil"));
    istle_context_destroy(context);
}

/* --- Resources and pins --- */

/* A resource that counts its releases and may keep another value pinned. */
struct box {
    int released;
    istle_value pinned;
};

static void release_box(void *data) {
    struct box *box = data;
    box->released++;
    istle_unpin(box->pinned);
}

static const istle_resource_type box_type = {.name = "box", .release = release_box};
static const istle_resource_type other_type = {.name = "other"};

static void test_resources(void) {
    istle_context *context = istle_context_create(NULL);
    struct box box = {0};
    void *data = NULL;
    istle_scope scope = istle_scope_open(context);
    istle_value value = istle_resource(context, &box_type, &box);
    istle_value other = istle_resource(context, &other_type, NULL);
    CHECK(istle_type_of(value) == ISTLE_RESOURCE);
    CHECK(istle_get_resource(context, value, &box_type, &data) == ISTLE_OK && data == &box);
    CHECK(faulted_with(context, istle_get_resource(context, other, &box_type, &data),
                       "expected a resource of the type box, got one of the type other"));
    CHECK(faulted_with(context, istle_get_resource(context, istle_nil(context), &box_type, &data),
                       "expected a resource of the type box, got nil"));
    istle_stream_answer answer;
    CHECK(faulted_with(context, istle_stream_close(context, value, &answer),
                       "expected a stream, got a resource"));

    /* It lives for as long as a program refers to it. */
    CHECK(istle_global_define(context, "box", value) == ISTLE_OK);
    CHECK(istle_global_define(context, "other", other) == ISTLE_OK);
    istle_scope_close(context, scope);
    istle_value text;
    const char *bytes;
    size_t length;
    CHECK(evaluate(context, "[box (= box box) (= box other) (get (table box 1) box)]", &text) ==
          ISTLE_OK);
    CHECK(istle_get_string(context, istle_to_text(context, text), &bytes, &length) == ISTLE_OK);
    CHECK(strcmp(bytes, "[<box> true false 1]") == 0);
    CHECK(box.released == 0);
    istle_context_destroy(context);
    CHECK(box.released == 1);

    context = istle_context_create(NULL);
    box.released = 0;
    scope = istle_scope_open(context);
    istle_resource(context, &box_type, &box);
    istle_scope_close(context, scope);
    CHECK(box.released == 1);
    istle_context_destroy(context);
    CHECK(box.released == 1);
}

/*
 * A function made in the value of a name of let or loop does not keep the frame that holds it, a
 * cycle that reference counting would never free (ADR-032).
 */
static void test_frames_without_cycles(void) {
    istle_context *context = istle_context_create(NULL);
    struct box box = {0};
    istle_scope scope = istle_scope_open(context);
    CHECK(istle_global_define(context, "box", istle_resource(context, &box_type, &box)) ==
          ISTLE_OK);
    istle_scope_close(context, scope);
    istle_value result;
    CHECK(evaluate(context,
                   "(let (kept box f (function () kept)) (f))"
                   "(loop (i 0 kept box f (function () kept))"
                   "  (if (= i 2) (f) (again (+ i 1) kept (function () kept))))"
                   "((function (kept) (let (g (function () kept)) (g))) box) nil",
                   &result) == ISTLE_OK);
    CHECK(istle_global_define(context, "box", istle_nil(context)) == ISTLE_OK);
    CHECK(box.released == 1);
    istle_context_destroy(context);
    CHECK(box.released == 1);
}

static void test_pins(void) {
    istle_context *context = istle_context_create(NULL);
    struct box boxes[4] = {0};
    istle_scope scope = istle_scope_open(context);
    istle_value inner = istle_pin(context, istle_resource(context, &box_type, &boxes[0]));
    istle_value again = istle_pin(context, inner);
    istle_scope_close(context, scope);
    CHECK(istle_type_of(inner) == ISTLE_RESOURCE && boxes[0].released == 0);
    istle_unpin(inner);
    CHECK(boxes[0].released == 0);

    /* Releasing a resource unpins the one it was built on. */
    boxes[1].pinned = again;
    scope = istle_scope_open(context);
    istle_resource(context, &box_type, &boxes[1]);
    istle_scope_close(context, scope);
    CHECK(boxes[0].released == 1 && boxes[1].released == 1);
    istle_unpin(NULL);

    /* A resource that pins itself, and one only a global refers to, until the context ends. */
    scope = istle_scope_open(context);
    boxes[2].pinned = istle_pin(context, istle_resource(context, &box_type, &boxes[2]));
    boxes[3].pinned = istle_pin(
        context, istle_string(context, "kept", 4, &inner) == ISTLE_OK ? inner : istle_nil(context));
    istle_value last = istle_resource(context, &box_type, &boxes[3]);
    CHECK(istle_global_define(context, "last", last) == ISTLE_OK);
    istle_pin(context, istle_integer(context, 1)); /* never unpinned */
    istle_scope_close(context, scope);
    CHECK(boxes[2].released == 0 && boxes[3].released == 0);
    istle_context_destroy(context);
    CHECK(boxes[2].released == 1 && boxes[3].released == 1);
}

static void test_vectors(void) {
    istle_context *context = istle_context_create(NULL);
    enum { COUNT = 100 };
    istle_value elements[COUNT];
    for (int64_t i = 0; i < COUNT; i++) {
        elements[i] = istle_integer(context, i);
    }
    istle_value empty = istle_vector(context, 0, NULL);
    CHECK(istle_type_of(empty) == ISTLE_VECTOR);
    istle_value nested[] = {empty, istle_vector(context, 2, elements)};
    CHECK(istle_global_define(context, "nested", istle_vector(context, 2, nested)) == ISTLE_OK);
    CHECK(istle_global_define(context, "long", istle_vector(context, COUNT, elements)) == ISTLE_OK);
    istle_value result;
    bool same = false;
    CHECK(evaluate(context, "(= nested [[] [0 1]])", &result) == ISTLE_OK);
    CHECK(istle_get_boolean(context, result, &same) == ISTLE_OK && same);
    int64_t last = 0;
    CHECK(evaluate(context, "(get long 99)", &result) == ISTLE_OK);
    CHECK(istle_get_integer(context, result, &last) == ISTLE_OK && last == 99);
    istle_context_destroy(context);
}

/* Elements of lists and vectors, which live after their sequence is gone. */
static void test_elements(void) {
    istle_context *context = istle_context_create(NULL);
    istle_value sequence;
    size_t count = 1;
    istle_value *elements = NULL;
    CHECK(evaluate(context, "()", &sequence) == ISTLE_OK);
    CHECK(istle_get_elements(context, sequence, &count, &elements) == ISTLE_OK);
    CHECK(count == 0 && elements == NULL);
    istle_scope scope = istle_scope_open(context);
    CHECK(evaluate(context, "(list 1 (vector \"two\") :three)", &sequence) == ISTLE_OK);
    istle_scope inner = istle_scope_open(context);
    CHECK(istle_get_elements(context, sequence, &count, &elements) == ISTLE_OK);
    CHECK(count == 3);
    int64_t first = 0;
    CHECK(istle_get_integer(context, elements[0], &first) == ISTLE_OK && first == 1);
    CHECK(istle_type_of(elements[1]) == ISTLE_VECTOR &&
          istle_type_of(elements[2]) == ISTLE_KEYWORD);
    istle_free(elements);
    istle_scope_close(context, inner);
    enum { COUNT = 1000 };
    istle_value numbers[COUNT];
    for (int64_t i = 0; i < COUNT; i++) {
        numbers[i] = istle_integer(context, i * 2);
    }
    CHECK(istle_get_elements(context, istle_vector(context, COUNT, numbers), &count, &elements) ==
          ISTLE_OK);
    int64_t last = 0;
    CHECK(count == COUNT && istle_get_integer(context, elements[COUNT - 1], &last) == ISTLE_OK &&
          last == 2 * (COUNT - 1));
    istle_free(elements);
    istle_scope_close(context, scope);
    CHECK(faulted_with(context,
                       istle_get_elements(context, istle_integer(context, 1), &count, &elements),
                       "expected a list or a vector, got an integer"));
    istle_context_destroy(context);
}

/* Pairs of tables, which live after their table is gone. */
static void test_pairs(void) {
    istle_context *context = istle_context_create(NULL);
    istle_value table;
    size_t count = 1;
    istle_value *pairs = NULL;
    CHECK(evaluate(context, "(table)", &table) == ISTLE_OK);
    CHECK(istle_get_pairs(context, table, &count, &pairs) == ISTLE_OK);
    CHECK(count == 0 && pairs == NULL);
    istle_scope scope = istle_scope_open(context);
    CHECK(evaluate(context, "(table :a 1 \"b\" [2])", &table) == ISTLE_OK);
    istle_scope inner = istle_scope_open(context);
    CHECK(istle_get_pairs(context, table, &count, &pairs) == ISTLE_OK);
    CHECK(count == 2);
    for (size_t i = 0; i < count; i++) {
        istle_value value;
        CHECK(istle_table_get(context, table, pairs[2 * i], &value) == ISTLE_OK);
        CHECK(istle_type_of(value) == istle_type_of(pairs[2 * i + 1]));
    }
    istle_free(pairs);
    istle_scope_close(context, inner);
    enum { COUNT = 1000 };
    istle_value numbers[2 * COUNT];
    for (int64_t i = 0; i < 2 * COUNT; i++) {
        numbers[i] = istle_integer(context, i);
    }
    CHECK(istle_get_pairs(context, istle_table(context, COUNT, numbers), &count, &pairs) ==
          ISTLE_OK);
    int64_t sum = 0;
    for (size_t i = 0; i < count; i++) {
        int64_t key = 0;
        int64_t value = 0;
        CHECK(istle_get_integer(context, pairs[2 * i], &key) == ISTLE_OK &&
              istle_get_integer(context, pairs[2 * i + 1], &value) == ISTLE_OK && value == key + 1);
        sum += key;
    }
    CHECK(count == COUNT && sum == (int64_t)COUNT * (COUNT - 1));
    istle_free(pairs);
    istle_scope_close(context, scope);
    CHECK(faulted_with(context, istle_get_pairs(context, istle_integer(context, 1), &count, &pairs),
                       "expected a table, got an integer"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_library);
    RUN(test_nested_evaluation);
    RUN(test_seeds);
    RUN(test_rejected_libraries);
    RUN(test_required_libraries);
    RUN(test_values);
    RUN(test_floats);
    RUN(test_keywords_and_tables);
    RUN(test_vectors);
    RUN(test_elements);
    RUN(test_pairs);
    RUN(test_errors);
    RUN(test_incomplete);
    RUN(test_globals);
    RUN(test_buffers);
    RUN(test_resources);
    RUN(test_frames_without_cycles);
    RUN(test_pins);
    RUN(test_scopes);
    RUN(test_memory);
    RUN(test_context_survives_faults);
    RUN(test_contexts_are_independent);
    return test_report("api");
}
