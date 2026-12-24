#include "istle.h"
#include "test.h"
#include "use.h"

#include <string.h>

/* Covers libraries/sequences/: its faults and its need of the prelude. */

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
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK);
    return context;
}

static void test_needs_the_prelude(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_sequences_init) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context),
                 "library sequences needs prelude, which is not loaded") == 0);
    CHECK(gives(context, "(sequences/sort 1)", "t:1:2: undefined name: sequences/sort"));
    istle_context_destroy(context);
}

/* They point to the program, even when there would be nothing to do. */
static void test_faults(void) {
    static const char *const calls[] = {
        "(sequences/sort < 5)",         "(sequences/reverse 5)", "(sequences/concatenate 5)",
        "(sequences/concatenate [] 5)", "(sequences/take 0 5)",  "(sequences/take 1 5)",
        "(sequences/drop 0 5)",
    };
    istle_context *context = create_context();
    for (size_t i = 0; i < sizeof calls / sizeof calls[0]; i++) {
        CHECK(gives(context, calls[i], "t:1:1: rest: expected a list or a vector, got an integer"));
    }
    CHECK(gives(context, "(sequences/take 0 (table))",
                "t:1:1: rest: expected a list or a vector, got a table"));
    CHECK(
        gives(context, "(sequences/take 1.5 [1])", "t:1:1: get: expected an integer, got a float"));
    CHECK(gives(context, "(sequences/drop nil [])", "t:1:1: get: expected an integer, got nil"));
    CHECK(
        gives(context, "(sequences/range 0.0 1)", "t:1:1: get: expected an integer, got a float"));
    CHECK(gives(context, "(sequences/range 0 \"1\")",
                "t:1:1: get: expected an integer, got a string"));
    CHECK(gives(context, "(list\n (sequences/sort < [1 \"a\"]))",
                "t:2:2: <: expected a string, got an integer"));
    CHECK(gives(context, "(sequences/sum 5)",
                "t:1:1: rest: expected a list or a vector, got an integer"));
    CHECK(gives(context, "(sequences/sum [\"a\"])", "t:1:1: +: expected a number, got a string"));
    CHECK(gives(context, "(sequences/minimum 5)",
                "t:1:1: first: expected a list or a vector, got an integer"));
    CHECK(gives(context, "(sequences/minimum [nil])",
                "t:1:1: <: expected a number or a string, got nil"));
    CHECK(gives(context, "(sequences/maximum [1 \"a\"])",
                "t:1:1: <: expected a number, got a string"));
    istle_context_destroy(context);
}

static void test_faults_by_key(void) {
    static const char *const calls[] = {"sequences/reduce-by first + 0", "sequences/group-by first",
                                        "sequences/count-by first"};
    static const char *const names[] = {"sequences/reduce-by", "sequences/group-by",
                                        "sequences/count-by"};
    istle_context *context = create_context();
    for (size_t i = 0; i < sizeof calls / sizeof calls[0]; i++) {
        char source[100];
        char expected[100];
        snprintf(source, sizeof source, "(%s 5)", calls[i]);
        CHECK(gives(context, source, "t:1:1: rest: expected a list or a vector, got an integer"));
        snprintf(source, sizeof source, "(%s [] nil)", calls[i]);
        CHECK(gives(context, source, "t:1:1: has?: expected a table, got nil"));
        snprintf(source, sizeof source, "(%s [] (table) 1)", calls[i]);
        snprintf(expected, sizeof expected, "t:1:1: %s: expected at most one table of results",
                 names[i]);
        CHECK(gives(context, source, expected));
    }
    istle_context_destroy(context);
}

static void test_faults_of_tables(void) {
    static const char *const cases[][2] = {
        {"(sequences/sort-by first < 5)", "rest: expected a list or a vector, got an integer"},
        {"(sequences/sort-by first < [[1] [\"a\"]])", "<: expected a string, got an integer"},
        {"(sequences/pairs [1])", "keys: expected a table, got a vector"},
        {"(sequences/pairs nil)", "keys: expected a table, got nil"},
        {"(sequences/map-values not [])", "keys: expected a table, got a vector"},
        {"(sequences/table-from-pairs 5)", "rest: expected a list or a vector, got an integer"},
        {"(sequences/table-from-pairs [[1]])",
         "sequences/table-from-pairs: expected each pair to be a key and a value"},
        {"(sequences/table-from-pairs [[1 2 3]])",
         "sequences/table-from-pairs: expected each pair to be a key and a value"},
        {"(sequences/table-from-pairs [nil])",
         "sequences/table-from-pairs: expected each pair to be a key and a value"},
    };
    istle_context *context = create_context();
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char expected[100];
        snprintf(expected, sizeof expected, "t:1:1: %s", cases[i][1]);
        CHECK(gives(context, cases[i][0], expected));
    }
    istle_context_destroy(context);
}

/* A path that is not a sequence is refused even when it would not be followed. */
static void test_faults_of_paths(void) {
    static const char *const cases[][2] = {
        {"(sequences/update 1 :a not)",
         "get: expected a list, a vector, a table or a buffer, got an integer"},
        {"(sequences/update [1] 1 type-of)", "put: no index 1 in a vector of length 1"},
        {"(sequences/get-in nil 5)", "rest: expected a list or a vector, got an integer"},
        {"(sequences/get-in (table) (table))", "rest: expected a list or a vector, got a table"},
        {"(sequences/get-in (table :a 1) [:a :b])",
         "get: expected a list, a vector, a table or a buffer, got an integer"},
        {"(sequences/get-in (error :a \"b\") [:a])",
         "get: expected a list, a vector, a table or a buffer, got an error"},
        {"(sequences/put-in (table) (table) 1)", "rest: expected a list or a vector, got a table"},
        {"(sequences/put-in [1] [3] 1)", "put: no index 3 in a vector of length 1"},
        {"(sequences/put-in (list 1) [0] 1)", "put: expected a table or a vector, got a list"},
        {"(sequences/put-in (table :a false) [:a :b] 1)",
         "get: expected a list, a vector, a table or a buffer, got a boolean"},
        {"(sequences/update-in 1 5 not)", "rest: expected a list or a vector, got an integer"},
        {"(sequences/update-in [1] [\"a\"] not)", "get: expected an integer, got a string"},
    };
    istle_context *context = create_context();
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char expected[120];
        snprintf(expected, sizeof expected, "t:1:1: %s", cases[i][1]);
        CHECK(gives(context, cases[i][0], expected));
    }
    istle_context_destroy(context);
}

/* What the library uses inside is not a global name. */
static void test_names(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(merge 1)", "t:1:2: undefined name: merge"));
    CHECK(gives(context, "(define take 1) (define concatenate 2) (sequences/sort < [3 1 2])",
                "[1 2 3]"));
    istle_context_destroy(context);
}

/* Every order of five elements, two of them equal. */
static void test_every_order(void) {
    istle_context *context = create_context();
    CHECK(gives(
        context,
        "(define before? (function (a b) (< (first a) (first b))))"
        "(define expected (quote ((1 a) (2 a) (2 b) (3 a) (4 a))))"
        "(define without (function (index all)"
        "  (sequences/concatenate (sequences/take index all) (sequences/drop (+ index 1) all))))"
        "(define stable? (function (all) (or (empty? all)"
        "  (and (or (not (= (first all) (quote (2 b))))"
        "           (empty? (filter (function (one) (= one (quote (2 a)))) all)))"
        "       (stable? (rest all))))))"
        "(define check (function (chosen others)"
        "  (if (empty? others)"
        "    (if (or (not (stable? chosen)) (= (sequences/sort before? chosen) expected)) 0 1)"
        "    (reduce + 0 (map (function (index)"
        "      (check (append chosen (get others index)) (without index others)))"
        "      (sequences/range 0 (length others)))))))"
        "(check () expected)",
        "0"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_needs_the_prelude);
    RUN(test_faults);
    RUN(test_faults_by_key);
    RUN(test_faults_of_tables);
    RUN(test_faults_of_paths);
    RUN(test_names);
    RUN(test_every_order);
    return test_report("sequences");
}
