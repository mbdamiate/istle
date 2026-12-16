#include "internal.h"
#include "test.h"

#include <string.h>

/* Covers core/expand.c and core/template.c. */

#define UNLESS                                                                                     \
    "(define unless (macro (c (rest body)) (template (if (fill c) nil (do (fill-all body))))))\n"
#define OR "(define or (macro (a b) (template (let (v (fill a)) (if v v (fill b))))))\n"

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

static void test_definition(void) {
    CHECK(gives("(define m (macro () 1))", "nil"));
    CHECK(gives("(define m (macro () 1)) (m)", "1"));
    CHECK(gives("(define m (macro ())) [(m)]", "[nil]"));
    CHECK(gives("(define m (macro))", "t:1:1: macro: expected a list of parameters"));
    CHECK(gives("(define m (macro (a a)))", "t:1:1: macro: repeated parameter: a"));
    CHECK(gives("(macro () 1)", "t:1:1: macro: only allowed as the value of define"));
    CHECK(gives("(let (m (macro () 1)) m)", "t:1:9: macro: only allowed as the value of define"));
    CHECK(gives("(fn () (define m (macro () 1))) ((fn () (define m (macro () 1))))",
                "t:1:41: define: only allowed outside fn and let"));
    CHECK(gives("(define m (macro () 1)) (list m)", "t:1:31: m is a macro, not a value"));
    CHECK(gives("(define m (macro () 1)) (define m 2) m", "2"));
    CHECK(gives("(define f (fn () (m))) (define m (macro () 1)) (f)",
                "t:1:18: m is a macro, and was not defined before the whole expression"));
    CHECK(gives("(define f (fn (m) (m 1))) (define m (macro () 1)) (f -)", "-1"));
}

static void test_expansion(void) {
    CHECK(gives(UNLESS "(expand '(unless a b c))", "(if a nil (do b c))"));
    CHECK(gives(UNLESS "(expand '(f [(unless a b)]))", "(f [(if a nil (do b))])"));
    CHECK(gives(UNLESS "(expand '(quote (unless a b)))", "(quote (unless a b))"));
    CHECK(gives(UNLESS "(expand '(template ((unless a) (fill (unless a b)))))",
                "(template ((unless a) (fill (if a nil (do b)))))"));
    CHECK(gives(UNLESS "(expand '(unless a (unless b c)))", "(if a nil (do (if b nil (do c))))"));
    /* Local names hide macros only where they are visible. */
    CHECK(gives("(define m (macro () 1)) (expand '[(fn (m) (m)) (m)])", "[(fn (m) (m)) 1]"));
    CHECK(
        gives("(define m (macro () 1)) (expand '(fn (a (rest m)) (m)))", "(fn (a (rest m)) (m))"));
    CHECK(gives("(define m (macro () 1)) (expand '[(let (a (m) m (m) b (m)) (m)) (m)])",
                "[(let (a 1 m 1 b (m)) (m)) 1]"));
    /* Malformed code is left for the evaluator. */
    CHECK(gives("(expand '((let) (let x) (let (a)) (let (1 2)) (fn) (fn x) (quote) ()))",
                "((let) (let x) (let (a)) (let (1 2)) (fn) (fn x) (quote) ())"));
    CHECK(gives("(expand)", "t:1:1: expand: expected 1 argument, got 0"));
    CHECK(gives("(define m (macro () '(m))) (m)",
                "t:1:28: in macro m: macro expansion is nested too deeply"));
    CHECK(gives("(define m (macro () (expand '(m)))) (m)",
                "t:1:21: macro expansion is nested too deeply"));
    CHECK(gives("(define deep (fn (n form) (if (= n 0) form (deep (- n 1) (list form)))))"
                "(expand (deep 100000 1))",
                "t:1:73: macro expansion is nested too deeply"));
}

static void test_templates(void) {
    CHECK(gives("(template a)", "a"));
    CHECK(gives("(template (a (fill (+ 1 2)) [b (fill 4)] ()))", "(a 3 [b 4] ())"));
    CHECK(gives("(template ((fill-all [1 2]) (fill-all '()) [(fill-all '(3 4))]))", "(1 2 [3 4])"));
    CHECK(gives("(template '(a (fill 1) (fill-all [2])))", "(quote (a 1 2))"));
    CHECK(gives("(template)", "t:1:1: template: expected one form"));
    CHECK(gives("(template (a (fill)))", "t:1:14: fill: expected one expression"));
    CHECK(gives("(template [a (fill 1 2)])", "t:1:14: fill: expected one expression"));
    CHECK(gives("(template (a (fill missing)))", "t:1:20: undefined name: missing"));
    CHECK(gives("(template (a (fill-all 1)))",
                "t:1:14: fill-all: expected a list or a vector, got an integer"));
    CHECK(gives("(template (fill-all [1]))",
                "t:1:1: fill-all: only allowed inside a list or a vector"));
    CHECK(gives("(template (a (template b)))",
                "t:1:14: template: cannot be inside another template"));
    CHECK(gives("(fill 1)", "t:1:1: fill: only allowed inside template"));
    CHECK(gives("(fill-all 1)", "t:1:1: fill-all: only allowed inside template"));
    /* A gap can propagate an error. */
    CHECK(gives("((fn () (template [(a (fill (try (error :k \"m\"))))])))", "(error :k \"m\")"));
}

static void test_unique_names(void) {
    CHECK(gives(OR "(let (v 5) (or false v))", "5"));
    CHECK(gives("(template (do v (let (v 1 w v) (f v w)) 'v))",
                "(do v.1 (let (v.1 1 w.2 v.1) (f v.1 w.2)) (quote v))"));
    CHECK(
        gives("(template (fn (a (rest rest)) (rest a)))", "(fn (a.1 (rest rest.2)) (rest.2 a.1))"));
    /* Gaps and what they bring keep their names. */
    CHECK(gives("(let (p '(v)) (template (let ((fill 'v) 1 a v) (fn (fill p) v))))",
                "(let (v 1 a.1 v) (fn (v) v))"));
    CHECK(gives("(template (let ((fill-all '(x 1)) a x) a))", "(let (x 1 a.1 x) a.1)"));
    CHECK(gives("(template (fn ((fill-all '(x y))) x))", "(fn (x y) x)"));
    CHECK(gives("(template (fn (fill-all ['(x) 'x])))", "(fn (x) x)"));
    CHECK(gives("(template (define v 1))", "(define v 1)"));
    CHECK(gives("[(unique-symbol 'a) (unique-symbol 'a) (unique-symbol (unique-symbol 'b))]",
                "[a.1 a.2 b.4]"));
    CHECK(gives("(= (unique-symbol 'a) (unique-symbol 'a))", "false"));
    CHECK(gives("(unique-symbol \"a\")", "t:1:1: unique-symbol: expected a symbol, got a string"));
    CHECK(gives("a.1", "t:1:2: unexpected character: ."));
}

static void test_positions(void) {
    /* Code of the caller keeps its positions. */
    CHECK(gives(UNLESS "(unless false\n  (first 1))",
                "t:3:3: first: expected a list or a vector, got an integer"));
    CHECK(gives(UNLESS "(unless\n (first 1))",
                "t:3:3: first: expected a list or a vector, got an integer"));
    CHECK(gives(UNLESS "(unless [1\n missing])", "t:3:2: undefined name: missing"));
    /* Code of the macro has the position of the call. */
    CHECK(gives("(define m (macro (x) (template (first (fill x)))))\n (m 1)",
                "t:2:2: in macro m: first: expected a list or a vector, got an integer"));
    CHECK(gives("(define m (macro () '(list [(first 1)])))\n (m)",
                "t:2:2: in macro m: first: expected a list or a vector, got an integer"));
    CHECK(gives(UNLESS "(unless missing 1)", "t:2:1: in macro unless: undefined name: missing"));
    /* When a macro uses another, the one in the source counts. */
    CHECK(gives("(define a (macro () '(first 1))) (define b (macro () '(list (a))))\n(b)",
                "t:2:1: in macro b: first: expected a list or a vector, got an integer"));
    CHECK(gives("(define f (macro (x) (template (list (fill x)))))"
                "(define a (macro () '(first 1)))\n(f\n (a))",
                "t:3:3: in macro a: first: expected a list or a vector, got an integer"));
}

static void test_misuse(void) {
    CHECK(gives(UNLESS "(list (unless))", "t:2:7: unless: expected at least 1 argument, got 0"));
    CHECK(gives(OR "(fn () (or 1))", "t:2:8: or: expected 2 arguments, got 1"));
    CHECK(gives("(define m (macro (x) (error :invalid-form \"no pairs\")))\n(fn () (m 1))",
                "t:2:8: in macro m: uncaught error: (error :invalid-form \"no pairs\")"));
    CHECK(gives("(define m (macro (x) (try (error :a \"b\")) 1))\n(m 1)",
                "t:2:1: in macro m: uncaught error: (error :a \"b\")"));
    /* A defect in the macro itself is where it is. */
    CHECK(gives("(define m (macro (x)\n (first x)))\n(m 1)",
                "t:2:2: first: expected a list or a vector, got an integer"));
}

static void test_rest_parameters(void) {
    CHECK(gives("((fn ((rest all)) all))", "()"));
    CHECK(gives("((fn (a (rest all)) all) 1 2 3)", "(2 3)"));
    CHECK(gives("((fn (a b (rest all)) all) 1)", "t:1:1: expected at least 2 arguments, got 1"));
    CHECK(gives("((fn ((rest all)) all) 1 missing)", "t:1:26: undefined name: missing"));
    CHECK(gives("(fn ((rest a) b) 1)", "t:1:1: fn: (rest a) must be the last parameter"));
    CHECK(gives("(fn (a (rest a)) 1)", "t:1:1: fn: repeated parameter: a"));
    CHECK(gives("(fn ((rest a b)) 1)", "t:1:1: expected a name, got a list"));
    CHECK(gives("(fn ((rest 1)) 1)", "t:1:1: expected a name, got an integer"));
    CHECK(gives("(fn ((rest let)) 1)", "t:1:1: let is a special form and cannot be redefined"));
}

static void test_public_api(void) {
    istle_context *context = istle_context_create(NULL);
    const char *source = "(define m (macro () 1))";
    istle_value result;
    CHECK(istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK);
    CHECK(istle_global_get(context, "m", &result) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "m is a macro, not a value") == 0);
    CHECK(istle_global_define(context, "m", istle_integer(context, 1)) == ISTLE_OK);
    CHECK(istle_global_get(context, "m", &result) == ISTLE_OK);
    istle_context_destroy(context);
}

/* A fault deep in a form lets go of the parts already made. */
static void test_faults_inside_forms(void) {
    static const char *const forms[] = {
        "(let (a (list 1 2) b (broken)) a)", "(let (a 1) (list a) (broken))",
        "(fn (a) (list a) (broken))",        "(if 1 [2 (broken)])",
        "(define x (do 1 (broken)))",
    };
    for (size_t i = 0; i < sizeof forms / sizeof forms[0]; i++) {
        char source[256];
        snprintf(source, sizeof source, "(define broken (macro () (error :k \"no\"))) %s",
                 forms[i]);
        istle_context *context = istle_context_create(NULL);
        CHECK(istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_FAULT);
        CHECK(strstr(istle_fault_message(context), "in macro broken: uncaught error: ") != NULL);
        istle_context_destroy(context);
    }
    static const char fault[] = "fill-all: expected a list or a vector, got an integer";
    static const char *const templates[] = {
        "(template (fn ((fill-all 1)) a))",
        "(template (fn (a) a [(fill-all 1)]))",
        "(template (let (a (fill-all 1)) a))",
        "(template (do a (b (fill-all 1))))",
    };
    for (size_t i = 0; i < sizeof templates / sizeof templates[0]; i++) {
        istle_context *context = istle_context_create(NULL);
        CHECK(istle_evaluate(context, "t", templates[i], strlen(templates[i]), NULL) ==
              ISTLE_FAULT);
        CHECK(strstr(istle_fault_message(context), fault) != NULL);
        istle_context_destroy(context);
    }
}

int main(void) {
    RUN(test_definition);
    RUN(test_expansion);
    RUN(test_templates);
    RUN(test_unique_names);
    RUN(test_positions);
    RUN(test_misuse);
    RUN(test_rest_parameters);
    RUN(test_public_api);
    RUN(test_faults_inside_forms);
    return test_report("macro");
}
