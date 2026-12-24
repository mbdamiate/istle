#include "istle.h"
#include "test.h"
#include "use.h"

#include <string.h>

/* Covers libraries/prelude/ and code without a name, which the prelude is. */

istle_init istle_prelude_init;
istle_init istle_text_init;

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *name, const char *source,
                  const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    if (istle_evaluate(context, name, source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = fault_line(istle_fault_message(context));
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    return same;
}

static void test_faults(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    /* They point to the program, and not into the prelude. */
    CHECK(gives(context, "t", "(list\n (map - 5))",
                "t:2:2: rest: expected a list or a vector, got an integer"));
    CHECK(gives(context, "t", "(list (reduce + 0 (table)))",
                "t:1:7: rest: expected a list or a vector, got a table"));
    CHECK(gives(context, "t", "(list (map 1 [2]))", "t:1:7: cannot call an integer"));
    CHECK(gives(context, "t", "(list (> 1 nil))",
                "t:1:7: <: expected a number or a string, got nil"));
    CHECK(gives(context, "t", "(list (when))", "t:1:7: when: expected at least 1 argument, got 0"));
    /* The functions that they call have their own positions. */
    CHECK(gives(context, "t", "(map (function (x)\n (first x)) [1])",
                "t:2:2: first: expected a list or a vector, got an integer"));
    istle_context_destroy(context);
}

/* Each use of a macro gets names of its own. The prelude itself uses the first one. */
static void test_expansion(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(gives(context, "t", "(expand (quote (or a (or b value))))",
                "(let (value.7 a) (if value.7 value.7 "
                "(let (value.8 b) (if value.8 value.8 value))))"));
    istle_context_destroy(context);
}

static void test_left_out(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(gives(context, "t", "(not 1)", "t:1:2: undefined name: not"));
    CHECK(gives(context, "t", "(first [1])", "1"));
    istle_context_destroy(context);
}

static void test_assert(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    CHECK(gives(context, "t", "[(assert true) (assert 0) (assert (= 1 1) (first 1))]",
                "[nil nil nil]"));
    CHECK(gives(context, "t", "(assert (= 1\n 2))",
                "t:1:1: in macro assert: assertion failed: (= 1 2): got 1 and 2"));
    CHECK(gives(context, "t", "[(assert nil)]", "t:1:2: in macro assert: assertion failed: nil"));
    CHECK(gives(context, "t", "(assert false (string \"a\" \"b\"))", "t:1:1: in macro assert: ab"));
    /* An error is not what the condition asked for, unless it asks for one. */
    CHECK(
        gives(context, "t", "(assert (error :a \"b\"))",
              "t:1:1: in macro assert: assertion failed: (error :a \"b\"): got (error :a \"b\")"));
    CHECK(gives(context, "t", "(assert (error :a \"b\") \"saving\")",
                "t:1:1: in macro assert: saving: got (error :a \"b\")"));
    CHECK(gives(context, "t", "(assert (error? (error :a \"b\")))", "nil"));
    /* It evaluates the condition once, and the names of the caller do not get in the way. */
    CHECK(gives(context, "t",
                "(define c (cell 0)) (assert (do (set-cell c (+ (cell-value c) 1)) true)) "
                "(cell-value c)",
                "1"));
    CHECK(gives(context, "t", "(let (fault 1 value 2 error? 3 string 4) (assert (= value 3)))",
                "t:1:42: in macro assert: assertion failed: (= value 3): got 2 and 3"));
    /* A comparison shows both sides, each evaluated once and in order. */
    CHECK(gives(context, "t",
                "(define c (cell [])) (define note (function (n) (do (set-cell c (append "
                "(cell-value c) n)) n))) [(assert (= (note 1) (note 1))) (assert (< (note 2) "
                "(note 3))) (assert (> 2 1)) (assert (<= 1 1)) (assert (>= 1 1)) (cell-value c)]",
                "[nil nil nil nil nil [1 1 2 3]]"));
    CHECK(gives(context, "t", "(assert (>= (length [1]) (+ 1 1)))",
                "t:1:1: in macro assert: assertion failed: (>= (length [1]) (+ 1 1)): "
                "got 1 and 2"));
    CHECK(gives(context, "t", "(assert (= \"1\" 1))",
                "t:1:1: in macro assert: assertion failed: (= \"1\" 1): got \"1\" and 1"));
    CHECK(gives(context, "t", "(assert (= 1 2) \"adding\")", "t:1:1: in macro assert: adding"));
    CHECK(gives(context, "t", "(let (a 1 b 2) (assert (= b a)))",
                "t:1:16: in macro assert: assertion failed: (= b a): got 2 and 1"));
    /* An error on one side is a value to compare. */
    CHECK(gives(context, "t", "(assert (= (error :a \"b\") 1))",
                "t:1:1: in macro assert: assertion failed: (= (error :a \"b\") 1): "
                "got (error :a \"b\") and 1"));
    /* What is not a comparison of two values is evaluated as it is. */
    CHECK(gives(context, "t", "(assert (not true))",
                "t:1:1: in macro assert: assertion failed: (not true)"));
    CHECK(gives(context, "t", "[(assert [1 2 3]) (assert \"abc\")]", "[nil nil]"));
    CHECK(gives(context, "t", "(let (= (function (a b) (error :a \"b\"))) (assert (= 1 1)))",
                "t:1:42: in macro assert: assertion failed: (= 1 1): got (error :a \"b\")"));
    CHECK(gives(context, "t", "(assert)", "t:1:1: assert: expected at least 1 argument, got 0"));
    CHECK(gives(context, "t", "(assert 1 2 3)",
                "t:1:1: in macro assert: uncaught error: (error :invalid-form "
                "\"assert: expected a condition and at most one message\")"));
    istle_context_destroy(context);
}

static void test_redefinition(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(gives(context, "t", "(define or (function (a b) [a b])) (or 1 2)", "[1 2]"));
    CHECK(gives(context, "t", "(let (filter 1 when 2) [filter when])", "[1 2]"));
    istle_context_destroy(context);
}

static void test_code_without_a_name(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(gives(context, NULL, "(+ 1 2)", "3"));
    CHECK(gives(context, NULL, "(first 1)", "first: expected a list or a vector, got an integer"));
    CHECK(gives(context, NULL, ")", "unexpected )"));
    CHECK(gives(context, NULL,
                "(define f (function (x) (first x) 1)) (define m (macro (x) (first x)))", "nil"));
    CHECK(gives(context, "t", "[(f 1)]",
                "t:1:2: first: expected a list or a vector, got an integer"));
    CHECK(gives(context, "t", "[(m 1)]",
                "t:1:2: first: expected a list or a vector, got an integer"));
    /* A fiber that it starts belongs to the caller too. */
    CHECK(gives(context, NULL, "(define g (function () (start first 1) nil))", "<function>"));
    CHECK(gives(context, "t", "[(g) (pause)]",
                "t:1:2: first: expected a list or a vector, got an integer"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_faults);
    RUN(test_expansion);
    RUN(test_left_out);
    RUN(test_assert);
    RUN(test_redefinition);
    RUN(test_code_without_a_name);
    return test_report("prelude");
}
