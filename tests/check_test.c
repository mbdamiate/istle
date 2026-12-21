#include "internal.h"
#include "test.h"

#include <string.h>

/* Covers core/check.c: istle_check (ADR-047), with modules read from memory. */

istle_init istle_prelude_init;

/* Pairs of a path and its source, ending with NULL, and how often each one was read. */
struct library {
    const char *const *files;
    int reads[16];
};

static istle_status read_module(istle_context *context, const char *path, void *data,
                                istle_value *source) {
    struct library *library = data;
    for (size_t i = 0; library->files != NULL && library->files[2 * i] != NULL; i++) {
        if (strcmp(library->files[2 * i], path) == 0) {
            library->reads[i]++;
            const char *text = library->files[2 * i + 1];
            *source = istle_buffer(context, text, strlen(text));
            return ISTLE_OK;
        }
    }
    char message[256];
    snprintf(message, sizeof message, "cannot read %s", path);
    return istle_fault(context, message);
}

/* What the check found, a line for each finding: P for a problem, N for a form not checked. */
static char found[4096];

static void collect(istle_context *context, istle_finding finding, const char *message,
                    void *data) {
    (void)context;
    (void)data;
    size_t used = strlen(found);
    snprintf(found + used, sizeof found - used, "%s%c %s", used == 0 ? "" : "\n",
             finding == ISTLE_PROBLEM ? 'P' : 'N', fault_line(message));
}

/* Checks the source with the modules, and compares what it found. */
static bool finds(struct library *library, const char *name, const char *source,
                  const char *expected) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    istle_set_module_reader(context, read_module, library);
    found[0] = '\0';
    CHECK(istle_check(context, name, source, strlen(source), collect, NULL) == ISTLE_OK);
    bool same = strcmp(found, expected) == 0;
    if (!same) {
        fprintf(stderr, "found:\n%s\nexpected:\n%s\n", found, expected);
    }
    /* The context is as it was, and still works. */
    CHECK(context->depth == 0 && context->checker == NULL && context->module == NULL);
    istle_value result;
    CHECK(istle_evaluate(context, NULL, "(+ 1 2)", 7, &result) == ISTLE_OK);
    istle_context_destroy(context);
    return same;
}

static bool checks(const char *source, const char *expected) {
    struct library library = {0};
    return finds(&library, "main.ist", source, expected);
}

static void test_clean(void) {
    CHECK(checks("", ""));
    CHECK(checks("(define add-one (function (x) (+ x 1))) (add-one 2)", ""));
    CHECK(checks("(when true (print 1)) (unless false 2)", ""));
    /* Nothing runs: neither the output nor a fault of a value of the wrong type. */
    CHECK(checks("(print (+ 1 \"two\"))", ""));
    CHECK(checks("(define f (function (n) (match n [a b] a [a (rest others)] others))) (f [1 2])",
                 ""));
}

static void test_reading(void) {
    CHECK(checks("(define f (function (x) x)", "P main.ist:1:1: list is never closed"));
    CHECK(checks("(print 1) )", "P main.ist:1:11: unexpected )"));
}

static void test_forms(void) {
    CHECK(checks("(define f (function (x) (if x)))",
                 "P main.ist:1:25: if: expected a condition and one or two expressions"));
    CHECK(checks("(define f (function (x x) x))",
                 "P main.ist:1:11: function: repeated parameter: x"));
    CHECK(checks("(define f (function () (define g 1)))",
                 "P main.ist:1:24: define: only allowed outside function and let"));
    CHECK(checks("(loop (n 0) (if (< n 3) (+ 1 (again (+ n 1))) n))",
                 "P main.ist:1:30: again: only allowed in tail position of loop"));
    /* Each one, and those in functions that never run. */
    CHECK(checks("(define f (function () (quote)))\n(try)",
                 "P main.ist:1:24: quote: expected one form\n"
                 "P main.ist:2:1: try: expected one expression"));
}

static void test_names(void) {
    CHECK(checks("(define greet (function (name) (prnt name)))",
                 "P main.ist:1:33: undefined name: prnt"));
    /* A function finds a name that the file defines later, and the top level does not. */
    CHECK(checks("(define f (function () (g))) (define g (function () 1)) (f)", ""));
    CHECK(checks("(print later) (define later 1)", "P main.ist:1:8: undefined name: later"));
    CHECK(checks("(do (define a 1) (print a))", ""));
    CHECK(checks("(print if)", "P main.ist:1:8: if is a special form, not a value"));
    CHECK(checks("(define twice (macro (x) x)) (print twice)",
                 "P main.ist:1:37: twice is a macro, not a value"));
    /* Local names hide global ones, and quoted names are data. */
    CHECK(checks("(define f (function (prnt) (prnt 1))) (quote (prnt 1))", ""));
    /* In the order of their places, whatever finds them. */
    CHECK(checks("(define f (function () missing))\n(print gone)",
                 "P main.ist:1:24: undefined name: missing\n"
                 "P main.ist:2:8: undefined name: gone"));
}

static void test_arguments(void) {
    CHECK(checks("(define pair (function (a b) [a b])) (pair 1)",
                 "P main.ist:1:38: pair: expected 2 arguments, got 1"));
    CHECK(checks("(define f (function (a (rest others)) a)) (f) (f 1 2 3)",
                 "P main.ist:1:43: f: expected at least 1 argument, got 0"));
    CHECK(checks("(define g (function () (pair 1))) (define pair (function (a b) [a b]))",
                 "P main.ist:1:24: pair: expected 2 arguments, got 1"));
    /* At the top level, the function that the name holds then. */
    CHECK(checks("(define f (function (a) a)) (f 1) (define f (function (a b) a)) (f 1 2)", ""));
    /* Inside a function, only a name defined once. */
    CHECK(checks("(define f (function (a) a)) (define g (function () (f 1 2))) "
                 "(define f (function (a b) a))",
                 ""));
    /* Functions of plugins written in Istle too, unless the program defines them again. */
    CHECK(checks("(define g (function () (not 1 2)))",
                 "P main.ist:1:24: not: expected 1 argument, got 2"));
    CHECK(checks("(define g (function () (not 1 2))) (define not (function (a b) a))", ""));
    /* Functions in C check their own arguments. */
    CHECK(checks("(define g (function () (first 1 2)))", ""));
    /* A value that only running gives is not checked. */
    CHECK(checks("(define f (function (a) a)) (define f (first (list (function (a b) a)))) (f 1 2)",
                 ""));
}

static void test_running(void) {
    /* Definitions that run nothing are evaluated, so their macros expand. */
    CHECK(checks("(define twice (macro (x) (template [(unquote x) (unquote x)]))) (twice 1 2)",
                 "P main.ist:1:65: twice: expected 1 argument, got 2"));
    CHECK(checks("(do (define twice (macro (x) x)) (print 1)) (twice 1 2)",
                 "P main.ist:1:45: twice: expected 1 argument, got 2"));
    CHECK(checks("(define factor 3) (define scale (macro (x) (template (* (unquote factor) "
                 "(unquote x))))) (scale 2)",
                 ""));
    CHECK(checks("(define factor (+ 1 2)) (define scale (macro (x) (template (* (unquote factor) "
                 "(unquote x))))) (print (scale 2))",
                 "N main.ist:1:96: not checked: a macro needs the value of factor, which only "
                 "running gives"));
    /* Nothing else runs, not even code that defines nothing. */
    CHECK(checks("(define counter (cell 0)) (cell-value counter)", ""));
    /* A form that does not expand makes its name known, which does not show again. */
    CHECK(checks("(define broken (macro () (+ 1 \"a\"))) (define f (broken)) (print f)",
                 "P main.ist:1:26: +: expected a number, got a string"));
}

static const char *const geometry[] = {
    "geometry.ist",
    "(export area perimeter scale)\n"
    "(define square (function (x) (* x x)))\n"
    "(define area (function (side) (square side)))\n"
    "(define perimeter (function (side) (* 4 side)))\n"
    "(define scale (first (list 2)))\n"
    "(define unused (function () (missing)))",
    "broken.ist",
    "(export x) (define x 1",
    "cycle.ist",
    "(export y) (use \"main\" z) (define y 1)",
    "main.ist",
    "(export z) (use \"cycle\" y) (define z 1)",
    "bad-export.ist",
    "(export nothing)",
    "taker.ist",
    "(export take) (use \"nowhere\" n) (define take (function () n))",
    "user.ist",
    "(export total) (use \"geometry\" area) (define total (area 2))",
    NULL,
};

static void test_modules(void) {
    struct library library = {.files = geometry};
    CHECK(finds(&library, "program.ist", "(use \"geometry\" area scale) (area 1 2) (print scale)",
                "P geometry.ist:6:30: undefined name: missing\n"
                "P program.ist:1:29: area: expected 1 argument, got 2"));
    /* Each module once, whoever uses it. */
    CHECK(library.reads[0] == 1);
    struct library twice = {.files = geometry};
    CHECK(finds(&twice, "program.ist", "(use \"user\" total) (use \"geometry\" perimeter)",
                "P geometry.ist:6:30: undefined name: missing"));
    CHECK(twice.reads[0] == 1);
    CHECK(finds(&library, "program.ist", "(use \"geometry\" square)",
                "P geometry.ist:6:30: undefined name: missing\n"
                "P program.ist:1:1: use: module geometry.ist does not export square"));
    CHECK(finds(&library, "program.ist", "(use \"nowhere\" x) (print x)",
                "P program.ist:1:1: cannot read nowhere.ist"));
    /* A module that cannot be read shows once, and its names do not show as undefined. */
    CHECK(finds(&library, "program.ist", "(use \"broken\" x) (use \"broken\" w) (print x w)",
                "P broken.ist:1:12: list is never closed"));
    CHECK(finds(&library, "program.ist", "(use \"taker\" take) (take)",
                "P taker.ist:1:15: cannot read nowhere.ist"));
    CHECK(finds(&library, "program.ist", "(use \"cycle\" y)",
                "P main.ist:1:12: use: modules use each other in a cycle: cycle.ist -> main.ist "
                "-> cycle.ist"));
    CHECK(finds(&library, "program.ist", "(use \"bad-export\")",
                "P program.ist:1:1: module bad-export.ist exports nothing, which it does not "
                "define"));
    CHECK(finds(&library, "program.ist", "(define area 1) (use \"geometry\" area)",
                "P geometry.ist:6:30: undefined name: missing\n"
                "P program.ist:1:17: use: area is already defined"));
}

static void test_module_by_itself(void) {
    struct library library = {.files = geometry};
    /* A file with an export is checked as a module. */
    CHECK(finds(&library, "geometry.ist", geometry[1],
                "P geometry.ist:6:30: undefined name: missing"));
    CHECK(finds(&library, "bad-export.ist", "(export nothing)",
                "P module bad-export.ist exports nothing, which it does not define"));
    CHECK(checks("(export x) (define x 1)", ""));
}

static void test_without_report(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_check(context, "main.ist", "1", 1, NULL, NULL) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "istle_check: expected a function to report to") ==
          0);
    /* Code without a name has no place. */
    found[0] = '\0';
    CHECK(istle_check(context, NULL, "(print gone)", 12, collect, NULL) == ISTLE_OK);
    CHECK(strcmp(found, "P undefined name: gone") == 0);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_clean);
    RUN(test_reading);
    RUN(test_forms);
    RUN(test_names);
    RUN(test_arguments);
    RUN(test_running);
    RUN(test_modules);
    RUN(test_module_by_itself);
    RUN(test_without_report);
    return test_report("check");
}
