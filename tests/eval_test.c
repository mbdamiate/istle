#include "internal.h"
#include "test.h"

#include <string.h>

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(const char *source, const char *expected) {
    istle_context *context = istle_context_create(NULL);
    istle_value result;
    const char *actual;
    size_t length;
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = fault_line(istle_fault_message(context));
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    CHECK(context->depth == 0);
    istle_context_destroy(context);
    return same;
}

/* A let with more names than a name can be frames out of (ADR-032). */
static void test_local_name_limits(void) {
    enum { NAMES = 65535 };
    size_t size = NAMES * 16 + 64;
    char *source = istle_allocate(size);
    size_t length = (size_t)snprintf(source, size, "(let (");
    for (int i = 0; i < NAMES; i++) {
        length += (size_t)snprintf(source + length, size - length, "n%d %d ", i, i);
    }
    snprintf(source + length, size - length, ") n0)");
    CHECK(gives(source, "t:1:1: local names are nested more than 65534 deep"));
    istle_free(source);
}

static void test_values(void) {
    CHECK(gives("", "nil"));
    CHECK(gives("1 \"two\"", "\"two\""));
    CHECK(gives("()", "()"));
    CHECK(gives("missing", "t:1:1: undefined name: missing"));
    CHECK(gives("if", "t:1:1: if is a special form, not a value"));
}

static void test_define(void) {
    CHECK(gives("(define x 1)", "1"));
    CHECK(gives("(define x 1) (define x (+ x 1)) x", "2"));
    CHECK(gives("(define x)", "t:1:1: define: expected a name and a value"));
    CHECK(gives("(define 1 2)", "t:1:1: expected a name, got an integer"));
    CHECK(gives("(define if 2)", "t:1:1: if is a special form and cannot be redefined"));
    CHECK(gives("(let () (define x 1))", "t:1:9: define: only allowed outside fn and let"));
    CHECK(gives("(let (y (define x 1)) y)", "t:1:9: define: only allowed outside fn and let"));
    CHECK(gives("((fn () (define x 1)))", "t:1:9: define: only allowed outside fn and let"));
}

static void test_functions(void) {
    CHECK(gives("((fn (x y) (- x y)) 5 3)", "2"));
    CHECK(gives("(fn)", "t:1:1: fn: expected a list of parameters"));
    CHECK(gives("(fn x x)", "t:1:1: fn: expected a list of parameters"));
    CHECK(gives("(fn (1) 1)", "t:1:1: expected a name, got an integer"));
    CHECK(gives("(fn (let) 1)", "t:1:1: let is a special form and cannot be redefined"));
    CHECK(gives("(fn (a b a) 1)", "t:1:1: fn: repeated parameter: a"));
    CHECK(gives("(define f (fn (x) x)) (f)", "t:1:23: f: expected 1 argument, got 0"));
    CHECK(gives("((fn () 1) 1 2)", "t:1:1: expected 0 arguments, got 2"));
    CHECK(gives("((fn (x y) x) 1 missing)", "t:1:17: undefined name: missing"));
    CHECK(gives("(1 2)", "t:1:1: cannot call an integer"));
    CHECK(gives("(\"f\")", "t:1:1: cannot call a string"));
}

static void test_let(void) {
    CHECK(gives("(let (x 1 f (fn () x)) (f))", "1"));
    CHECK(gives("(let)", "t:1:1: let: expected a list of names and values"));
    CHECK(gives("(let (x) x)", "t:1:1: let: expected a list of names and values"));
    CHECK(gives("(let (1 2) 3)", "t:1:1: expected a name, got an integer"));
    CHECK(gives("(let (f (fn () (f))) (f))", "t:1:17: undefined name: f"));
}

static void test_if_and_quote(void) {
    CHECK(gives("(if true 1 missing)", "1"));
    CHECK(gives("(if)", "t:1:1: if: expected a condition and one or two expressions"));
    CHECK(gives("(if 1 2 3 4)", "t:1:1: if: expected a condition and one or two expressions"));
    CHECK(gives("(quote)", "t:1:1: quote: expected one form"));
    CHECK(gives("(quote a b)", "t:1:1: quote: expected one form"));
}

static void test_core_function_faults(void) {
    CHECK(gives("(first)", "t:1:1: first: expected 1 argument, got 0"));
    CHECK(gives("(first nil)", "t:1:1: first: expected a list or a vector, got nil"));
    CHECK(gives("(rest 1)", "t:1:1: rest: expected a list or a vector, got an integer"));
    CHECK(gives("(prepend 1)", "t:1:1: prepend: expected 2 arguments, got 1"));
    CHECK(gives("(prepend 1 2)", "t:1:1: prepend: expected a list or a vector, got an integer"));
    CHECK(gives("(empty? \"\")", "true"));
    CHECK(gives("(empty? \"é\")", "false"));
    CHECK(gives("(empty? 1)",
                "t:1:1: empty?: expected a list, a vector, a table, a buffer or a string, got an "
                "integer"));
    CHECK(gives("(-)", "t:1:1: -: expected at least 1 argument, got 0"));
    CHECK(gives("(+ 1 true)", "t:1:1: +: expected a number, got a boolean"));
    CHECK(gives("(- 'a 1)", "t:1:1: -: expected a number, got a symbol"));
    CHECK(gives("(= 1)", "t:1:1: =: expected 2 arguments, got 1"));
    CHECK(gives("(< 1 2 3)", "t:1:1: <: expected 2 arguments, got 3"));
    CHECK(gives("(< 1 first)", "t:1:1: <: expected a number, got a function"));
    CHECK(gives("(< 'a 1)", "t:1:1: <: expected a number or a string, got a symbol"));
    CHECK(gives("(< 1 \"a\")", "t:1:1: <: expected a number, got a string"));
    CHECK(gives("(< \"a\" 1)", "t:1:1: <: expected a string, got an integer"));
}

static void test_buffer_faults(void) {
    CHECK(gives("(buffer :a)",
                "t:1:1: buffer: expected a string, a buffer or an integer, got a keyword"));
    CHECK(gives("(buffer 256)", "t:1:1: buffer: expected a byte from 0 to 255, got 256"));
    CHECK(gives("(buffer 1 -1)", "t:1:1: buffer: expected a byte from 0 to 255, got -1"));
    CHECK(
        gives("(string \"a\" 1)", "t:1:1: string: expected a string or a buffer, got an integer"));
}

static void test_fiber_faults(void) {
    CHECK(gives("(start)", "t:1:1: start: expected at least 1 argument, got 0"));
    CHECK(gives("(start 1)", "t:1:1: start: expected a function, got an integer"));
    CHECK(gives("(wait)", "t:1:1: wait: expected 1 or 2 arguments, got 0"));
    CHECK(gives("(wait 1)", "t:1:1: wait: expected a fiber, got an integer"));
    CHECK(gives("(pause 1)", "t:1:1: pause: expected no arguments, got 1"));
}

static void test_equality(void) {
    CHECK(gives("[(= true true) (= true false) (= false nil) (= nil nil)]",
                "[true false false true]"));
    CHECK(gives("(define f (fn () 1)) [(= f f) (= f (fn () 1)) (get (table f 1 true 2) f)]",
                "[true false 1]"));
    CHECK(gives("(get (table true 1 false 2) false)", "2"));
}

static void test_string_order(void) {
    CHECK(gives("[(< \"a\" \"b\") (< \"b\" \"a\") (< \"a\" \"a\")]", "[true false false]"));
    CHECK(gives("[(< \"\" \"a\") (< \"a\" \"\") (< \"\" \"\")]", "[true false false]"));
    CHECK(gives("[(< \"app\" \"apple\") (< \"apple\" \"app\")]", "[true false]"));
    CHECK(gives("[(< \"Z\" \"a\") (< \"z\" \"é\") (< \"é\" \"z\")]", "[true true false]"));
    CHECK(gives("[(< \"\uFF5E\" \"\U0001F600\")]", "[true]"));
}

static void test_vectors(void) {
    CHECK(gives("(define x 1) [x (+ x 1) [x] 'x \"s\"]", "[1 2 [1] x \"s\"]"));
    CHECK(gives("((fn (x) [x x]) 1)", "[1 1]"));
    CHECK(gives("'[a (b c)]", "[a (b c)]"));
    CHECK(gives("[1\n missing]", "t:2:2: undefined name: missing"));
    CHECK(gives("(let (x 1) [(define y 1)])", "t:1:13: define: only allowed outside fn and let"));
    CHECK(gives("([1] 0)", "t:1:1: cannot call a vector"));
    CHECK(gives("(:a 0)", "t:1:1: cannot call a keyword"));
    CHECK(gives("(fn [x] x)", "t:1:1: fn: expected a list of parameters"));
    CHECK(gives("(let [x 1] x)", "t:1:1: let: expected a list of names and values"));
}

static void test_get_and_length(void) {
    CHECK(gives("(get [1] 0.0)", "t:1:1: get: expected an integer, got a float"));
    CHECK(gives("(get [1])", "t:1:1: get: expected 2 arguments, got 1"));
    CHECK(gives("(get nil 0)",
                "t:1:1: get: expected a list, a vector, a table or a buffer, got nil"));
    CHECK(gives("(get [1] -9223372036854775808)", "nil"));
    CHECK(gives("(get '(1) 9223372036854775807)", "nil"));
    CHECK(gives("(length \"abc\")", "3"));
    CHECK(gives("(length \"olá\")", "4"));
    CHECK(gives("(get \"abc\" 0)",
                "t:1:1: get: expected a list, a vector, a table or a buffer, got a string"));
}

static void test_updates(void) {
    CHECK(gives("(put [1 2] 2 3)", "t:1:1: put: no index 2 in a vector of length 2"));
    CHECK(gives("(put [1] -1 3)", "t:1:1: put: no index -1 in a vector of length 1"));
    CHECK(gives("(put [1] 0.0 3)", "t:1:1: put: expected an integer, got a float"));
    CHECK(gives("(put '(1) 0 3)", "t:1:1: put: expected a table or a vector, got a list"));
    CHECK(gives("(put [1] 0)", "t:1:1: put: expected 3 arguments, got 2"));
    CHECK(gives("(append 1 2)", "t:1:1: append: expected a list or a vector, got an integer"));
    CHECK(gives("(append (table) 2)", "t:1:1: append: expected a list or a vector, got a table"));
    CHECK(gives("(first (table))", "t:1:1: first: expected a list or a vector, got a table"));
}

static void test_tables(void) {
    CHECK(gives("(table)", "(table)"));
    CHECK(gives("(table :a [(table 1 ())])", "(table :a [(table 1 ())])"));
    CHECK(gives("(table :a)", "t:1:1: table: expected each key with its value, got 1 argument"));
    CHECK(
        gives("(table 1 2 3)", "t:1:1: table: expected each key with its value, got 3 arguments"));
    CHECK(gives("(remove [1] 0)", "t:1:1: remove: expected a table, got a vector"));
    CHECK(gives("(has? nil 0)", "t:1:1: has?: expected a table, got nil"));
    CHECK(gives("(keys)", "t:1:1: keys: expected 1 argument, got 0"));
    CHECK(gives("(values '())", "t:1:1: values: expected a table, got a list"));
    CHECK(gives("((table :a 1) :a)", "t:1:1: cannot call a table"));
}

/* Remembers the object it receives and how many references there are to it. */
static const struct object *seen[4];
static uint32_t seen_references[4];
static size_t seen_count;

static istle_status see(istle_context *context, size_t count, const istle_value *arguments,
                        istle_value *result) {
    (void)context, (void)count;
    seen[seen_count] = arguments[0]->value.as.object;
    seen_references[seen_count++] = arguments[0]->value.as.object->references;
    *result = arguments[0];
    return ISTLE_OK;
}

static bool tree_walker; /* whether the last context ran on the oracle, which never moves names */

static bool reuses(const char *source) {
    istle_context *context = istle_context_create(NULL);
    tree_walker = context->tree_walker;
    core_define_native(context, "see", see);
    seen_count = 0;
    CHECK(istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK);
    CHECK(seen_count == 2);
    istle_context_destroy(context);
    return seen_references[0] == 1 && seen[0] == seen[1];
}

/*
 * An update reuses a temporary value, or a local one at its last use on the machine (ADR-034), but
 * never one that the program can still see.
 */
static void test_reuse(void) {
    CHECK(reuses("(see (put (see (table :a 1)) :b 2))"));
    CHECK(reuses("(see (remove (see (table :a 1)) :a))"));
    CHECK(reuses("(see (put (see [1 2]) 0 2))"));
    CHECK(reuses("(see (append (see [1 2]) 3))"));
    CHECK(reuses("(let (t (table :a 1)) (see (put (see t) :b 2)))") == !tree_walker);
    CHECK(reuses("((fn (v) (see (append (see v) 3))) [1 2])") == !tree_walker);
    CHECK(reuses("(loop (v [1 2] i 0) (if (= i 1) v (again (see (append (see v) 3)) 1)))") ==
          !tree_walker);
    CHECK(!reuses("(let (t (table :a 1)) (see (put (see t) :b 2)) t)"));
    CHECK(!reuses("(let (t (table :a 1)) (if (see (put (see t) :b 2)) t))"));
    CHECK(!reuses("(let (t (table :a 1) f (fn () t)) (see (put (see t) :b 2)))"));
    CHECK(!reuses("(let (t (table :a 1)) (loop (i 0) (if (= i 1) nil (do (see (put (see t) :b 2)) "
                  "(again 1)))))"));
    CHECK(!reuses("(loop (v [1 2] w 0) (do (see (append (see v) 3)) v))"));
    CHECK(!reuses("(define v [1 2]) (see (append (see v) 3))"));
    CHECK(!reuses("(see (append (see '[1 2]) 3))"));
}

static void test_overflow(void) {
    CHECK(gives("(* 1e308 10)", "t:1:1: *: result does not fit in a float"));
    CHECK(gives("(- -1.7e308 1.7e308)", "t:1:1: -: result does not fit in a float"));
    CHECK(gives("(+ 9223372036854775807 1.0)", "9.223372036854776e18"));
    CHECK(gives("(+ 9223372036854775807 1)", "t:1:1: +: result does not fit in 64 bits"));
    CHECK(gives("(- -9223372036854775808)", "t:1:1: -: result does not fit in 64 bits"));
    CHECK(gives("(- -9223372036854775808 1)", "t:1:1: -: result does not fit in 64 bits"));
    CHECK(gives("(* 4611686018427387904 2)", "t:1:1: *: result does not fit in 64 bits"));
    CHECK(gives("(* 4611686018427387904 -2)", "-9223372036854775808"));
}

/* Each way to recurse uses the C stack differently, and all must stop at the limit. */
static void test_depth(void) {
    CHECK(
        gives("(define f (fn (n) (+ 1 (f n)))) (f 1)", "t:1:24: evaluation is nested too deeply"));
    CHECK(gives("(define f (fn (n) (f (f n)))) (f 1)", "t:1:22: evaluation is nested too deeply"));
    CHECK(gives("(define f (fn (n) ((f n)))) (f 1)", "t:1:20: evaluation is nested too deeply"));
    CHECK(
        gives("(define f (fn (n) (do (f n) 1))) (f 1)", "t:1:23: evaluation is nested too deeply"));
    CHECK(
        gives("(define f (fn (n) (if (f n) 1))) (f 1)", "t:1:23: evaluation is nested too deeply"));
    CHECK(gives("(define f (fn (n) (let (x (f n)) x))) (f 1)",
                "t:1:27: evaluation is nested too deeply"));
    CHECK(gives("(define f (fn (n) [(f n)])) (f 1)", "t:1:20: evaluation is nested too deeply"));
}

static void test_errors(void) {
    CHECK(gives("(error :a \"b\")", "(error :a \"b\")"));
    CHECK(gives("(error :a \"b\" (table :c 1))", "(error :a \"b\" (table :c 1))"));
    CHECK(gives("[(error :a \"b\") '(1)]", "[(error :a \"b\") (1)]"));
    CHECK(gives("(error? (error :a \"b\"))", "true"));
    CHECK(gives("(error? (error-data (error :a \"b\")))", "false"));
    CHECK(gives("(= (error-data (error :a \"b\")) (table :kind :a :message \"b\"))", "true"));
    CHECK(gives("(get (error-data (error :a \"b\" (table :c 1))) :context)", "(table :c 1)"));
    CHECK(gives("(if (error :a \"b\") 1 2)", "1"));

    CHECK(gives("(= (error :a \"b\") (error :a \"b\"))", "true"));
    CHECK(gives("(= (error :a \"b\") (error :a \"c\"))", "false"));
    CHECK(gives("(= (error :a \"b\") (error :a \"b\" (table)))", "false"));
    CHECK(gives("(= (error :a \"b\") (list :a \"b\"))", "false"));
    CHECK(gives("(get (table (error :a \"b\") 1) (error :a \"b\"))", "1"));

    CHECK(gives("(error :a)", "t:1:1: error: expected 2 or 3 arguments, got 1"));
    CHECK(gives("(error \"a\" \"b\")", "t:1:1: error: expected a keyword, got a string"));
    CHECK(gives("(error :a :b)", "t:1:1: error: expected a string, got a keyword"));
    CHECK(gives("(error :a \"b\" nil)", "t:1:1: error: expected a table, got nil"));
    CHECK(gives("(error?)", "t:1:1: error?: expected 1 argument, got 0"));
    CHECK(gives("(error-data 1)", "t:1:1: error-data: expected an error, got an integer"));
    CHECK(gives("(first (error :a \"b\"))",
                "t:1:1: first: expected a list or a vector, got an error"));
    CHECK(gives("(length (error :a \"b\"))",
                "t:1:1: length: expected a list, a vector, a table, a buffer or a string, got an "
                "error"));
}

#define FAIL "(define fail (fn () (error :a \"b\"))) "

static void test_try(void) {
    CHECK(gives("(try 1)", "1"));
    CHECK(gives(FAIL "((fn () (try (fail)) missing))", "(error :a \"b\")"));
    CHECK(gives(FAIL "((fn () (+ 1 (try (fail)) missing)))", "(error :a \"b\")"));
    CHECK(gives(FAIL "((fn () [1 (try (fail)) missing]))", "(error :a \"b\")"));
    CHECK(gives(FAIL "((fn () (let (x (try (fail))) missing)))", "(error :a \"b\")"));
    CHECK(gives(FAIL "((fn () (if (try (fail)) missing)))", "(error :a \"b\")"));
    CHECK(gives(FAIL "((fn () ((try (fail)) missing)))", "(error :a \"b\")"));
    CHECK(gives(FAIL "((fn () ((fn (x y) missing) 1 (try (fail)))))", "(error :a \"b\")"));
    CHECK(gives(FAIL "((fn () (try (try (fail)))))", "(error :a \"b\")"));
    /* Only the innermost function returns. */
    CHECK(gives(FAIL "((fn () (error? ((fn () (try (fail)) missing)))))", "true"));
    CHECK(gives(FAIL "(define f (fn () (try (fail)) missing)) ((fn () (f)))", "(error :a \"b\")"));
    /* An argument belongs to the caller, even when the call is a tail call. */
    CHECK(gives(FAIL "(define f (fn (x) missing)) ((fn () (f (try (fail)))))", "(error :a \"b\")"));

    CHECK(gives(FAIL "(try (fail))", "t:1:38: uncaught error: (error :a \"b\")"));
    CHECK(gives(FAIL "(let (x (try (fail))) 1)", "t:1:46: uncaught error: (error :a \"b\")"));
    CHECK(gives("(try)", "t:1:1: try: expected one expression"));
    CHECK(gives("(try 1 2)", "t:1:1: try: expected one expression"));
    CHECK(gives("(define try 1)", "t:1:1: try is a special form and cannot be redefined"));
    CHECK(gives("((fn () (try (missing))))", "t:1:15: undefined name: missing"));
}

static void test_discarded_errors(void) {
    CHECK(gives(FAIL "(fail) 1", "t:1:38: uncaught error: (error :a \"b\")"));
    CHECK(gives(FAIL "(do (fail) 1)", "t:1:42: uncaught error: (error :a \"b\")"));
    CHECK(gives(FAIL "(let () (fail) 1)", "t:1:46: uncaught error: (error :a \"b\")"));
    CHECK(gives(FAIL "((fn () (fail) 1))", "t:1:46: uncaught error: (error :a \"b\")"));
    CHECK(gives(FAIL "(define x (fail)) (error? x)", "true"));
    CHECK(gives(FAIL "(do (define x (fail)) (error? x))", "true"));
    CHECK(gives(FAIL "(let (ignored (fail)) 1)", "1"));
    CHECK(gives(FAIL "(fail)", "(error :a \"b\")"));
}

/* Evaluates source that faults and compares the whole message, with the calls in progress. */
static bool faults_with(const char *source, const char *expected) {
    istle_context *context = istle_context_create(NULL);
    istle_value result;
    bool same = istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_FAULT &&
                strcmp(istle_fault_message(context), expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", istle_fault_message(context));
    }
    istle_context_destroy(context);
    return same;
}

static void test_callers(void) {
    CHECK(faults_with("(define f (fn (x) (+ x \"a\")))\n(define g (fn (y) (+ 1 (f y))))\n(g 1)",
                      "t:1:19: +: expected a number, got a string\n"
                      "  in f, called at t:2:24\n"
                      "  in g, called at t:3:1"));
    /* A tail call replaces its caller; a function without a define is fn. */
    CHECK(faults_with(
        "(define f (fn (x) (first x)))\n(define g (fn (y) (f y)))\n((fn () (do (g 1) 1)))",
        "t:1:19: first: expected a list or a vector, got an integer\n"
        "  in f, called at t:2:19\n"
        "  in fn, called at t:3:1"));
    /* The first define names the function, and another name for it does not change that. */
    CHECK(faults_with(
        "(define f (fn () (+ 1 nil)))\n(define h f)\n(define g (fn () (do (h) 1)))\n(g)",
        "t:1:18: +: expected a number, got nil\n"
        "  in f, called at t:3:22\n"
        "  in g, called at t:4:1"));
    /* Twenty calls are all listed; one more cuts the middle. */
    const char *count_down =
        "(define down (fn (n) (if (= n 0) (+ 1 nil) (do (down (- n 1)) n))))\n";
    char source[256];
    char expected[2048];
    snprintf(source, sizeof source, "%s(down 19)", count_down);
    int length = snprintf(expected, sizeof expected, "t:1:34: +: expected a number, got nil");
    for (int i = 0; i < 19; i++) {
        length += snprintf(expected + length, sizeof expected - (size_t)length,
                           "\n  in down, called at t:1:48");
    }
    snprintf(expected + length, sizeof expected - (size_t)length, "\n  in down, called at t:2:1");
    CHECK(faults_with(source, expected));
    snprintf(source, sizeof source, "%s(down 20)", count_down);
    length = snprintf(expected, sizeof expected, "t:1:34: +: expected a number, got nil");
    for (int i = 0; i < 10; i++) {
        length += snprintf(expected + length, sizeof expected - (size_t)length,
                           "\n  in down, called at t:1:48");
    }
    length += snprintf(expected + length, sizeof expected - (size_t)length, "\n  ... 1 more");
    for (int i = 0; i < 9; i++) {
        length += snprintf(expected + length, sizeof expected - (size_t)length,
                           "\n  in down, called at t:1:48");
    }
    snprintf(expected + length, sizeof expected - (size_t)length, "\n  in down, called at t:2:1");
    CHECK(faults_with(source, expected));
}

int main(void) {
    RUN(test_local_name_limits);
    RUN(test_values);
    RUN(test_define);
    RUN(test_functions);
    RUN(test_let);
    RUN(test_if_and_quote);
    RUN(test_core_function_faults);
    RUN(test_buffer_faults);
    RUN(test_fiber_faults);
    RUN(test_equality);
    RUN(test_string_order);
    RUN(test_vectors);
    RUN(test_get_and_length);
    RUN(test_updates);
    RUN(test_tables);
    RUN(test_reuse);
    RUN(test_overflow);
    RUN(test_depth);
    RUN(test_errors);
    RUN(test_try);
    RUN(test_discarded_errors);
    RUN(test_callers);
    return test_report("eval");
}
