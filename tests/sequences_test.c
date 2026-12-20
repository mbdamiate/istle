#include "istle.h"
#include "test.h"

#include <string.h>

/* Covers plugins/sequences/: its faults and its need of the prelude. */

istle_init istle_prelude_init;
istle_init istle_sequences_init;

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = istle_fault_message(context);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    return same;
}

static istle_context *create_context(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_sequences_init) == ISTLE_OK);
    return context;
}

static void test_needs_the_prelude(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_sequences_init) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context),
                 "plugin sequences needs prelude, which is not loaded") == 0);
    CHECK(gives(context, "(sort 1)", "t:1:2: undefined name: sort"));
    istle_context_destroy(context);
}

/* They point to the program, even when there would be nothing to do. */
static void test_faults(void) {
    static const char *const calls[] = {
        "(sort < 5)", "(reverse 5)", "(concatenate 5)", "(concatenate [] 5)",
        "(take 0 5)", "(take 1 5)",  "(drop 0 5)",
    };
    istle_context *context = create_context();
    for (size_t i = 0; i < sizeof calls / sizeof calls[0]; i++) {
        CHECK(gives(context, calls[i], "t:1:1: rest: expected a list or a vector, got an integer"));
    }
    CHECK(gives(context, "(take 0 (table))",
                "t:1:1: rest: expected a list or a vector, got a table"));
    CHECK(gives(context, "(take 1.5 [1])", "t:1:1: get: expected an integer, got a float"));
    CHECK(gives(context, "(drop nil [])", "t:1:1: get: expected an integer, got nil"));
    CHECK(gives(context, "(range 0.0 1)", "t:1:1: get: expected an integer, got a float"));
    CHECK(gives(context, "(range 0 \"1\")", "t:1:1: get: expected an integer, got a string"));
    CHECK(gives(context, "(list\n (sort < [1 \"a\"]))",
                "t:2:2: <: expected a string, got an integer"));
    istle_context_destroy(context);
}

/* What the library uses inside is not a global name. */
static void test_names(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(merge 1)", "t:1:2: undefined name: merge"));
    CHECK(gives(context, "(define take 1) (define concatenate 2) (sort < [3 1 2])", "[1 2 3]"));
    istle_context_destroy(context);
}

/* Every order of five elements, two of them equal. */
static void test_every_order(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define before? (function (a b) (< (first a) (first b))))"
                "(define expected (quote ((1 a) (2 a) (2 b) (3 a) (4 a))))"
                "(define without (function (index all)"
                "  (concatenate (take index all) (drop (+ index 1) all))))"
                "(define stable? (function (all) (or (empty? all)"
                "  (and (or (not (= (first all) (quote (2 b))))"
                "           (empty? (filter (function (one) (= one (quote (2 a)))) all)))"
                "       (stable? (rest all))))))"
                "(define check (function (chosen others)"
                "  (if (empty? others)"
                "    (if (or (not (stable? chosen)) (= (sort before? chosen) expected)) 0 1)"
                "    (reduce + 0 (map (function (index)"
                "      (check (append chosen (get others index)) (without index others)))"
                "      (range 0 (length others)))))))"
                "(check () expected)",
                "0"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_needs_the_prelude);
    RUN(test_faults);
    RUN(test_names);
    RUN(test_every_order);
    return test_report("sequences");
}
