#include "internal.h"
#include "test.h"
#include "use.h"

#include <string.h>

/* Covers core/lint.c: istle_lint (ADR-054), with modules read from memory. */

istle_init istle_prelude_init;

/* Pairs of a path and its source, ending with NULL. */
static const char *const *files;

static istle_status read_module(istle_context *context, const char *path, void *data,
                                istle_value *source) {
    (void)data;
    for (size_t i = 0; files != NULL && files[i] != NULL; i += 2) {
        if (strcmp(files[i], path) == 0) {
            *source = istle_buffer(context, files[i + 1], strlen(files[i + 1]));
            return ISTLE_OK;
        }
    }
    return istle_fault(context, "cannot read the module");
}

/* What the linter found, a line for each finding: W for a warning, P for a problem. */
static char found[4096];

static void collect(istle_context *context, istle_finding finding, const char *message,
                    void *data) {
    (void)context;
    (void)data;
    size_t used = strlen(found);
    snprintf(found + used, sizeof found - used, "%s%c %s", used == 0 ? "" : "\n",
             finding == ISTLE_WARNING   ? 'W'
             : finding == ISTLE_PROBLEM ? 'P'
                                        : 'N',
             fault_line(message));
}

static bool warns(const char *source, const char *expected) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_embedder_load(context, register_print) == ISTLE_OK);
    istle_set_module_reader(context, read_module, NULL);
    found[0] = '\0';
    CHECK(istle_lint(context, "a.ist", source, strlen(source), collect, NULL) == ISTLE_OK);
    bool same = strcmp(found, expected) == 0;
    if (!same) {
        fprintf(stderr, "%s\nfound:\n%s\nexpected:\n%s\n", source, found, expected);
    }
    CHECK(context->depth == 0 && context->checker == NULL && context->module == NULL);
    /* istle_check never gives a warning. */
    found[0] = '\0';
    CHECK(istle_check(context, "b.ist", source, strlen(source), collect, NULL) == ISTLE_OK);
    CHECK(strchr(found, 'W') == NULL);
    istle_context_destroy(context);
    return same;
}

static void test_locals(void) {
    CHECK(warns("(let (x 1 y 2) (print x))", "W a.ist:1:11: unused name: y"));
    CHECK(warns("(let (x 1 y x) (print y))", ""));
    CHECK(warns("(let (x 1) (let (x 2) (print x)))", "W a.ist:1:7: unused name: x"));
    CHECK(warns("(loop (i 0 other 1) (if (= i 3) i (again (+ i 1) 1)))",
                "W a.ist:1:12: unused name: other"));
    CHECK(warns("(let (x 1) (print (function () x)))", ""));
    CHECK(warns("(let (unused-x (print 1)) nil)", ""));
    CHECK(warns("(let (unused 1) nil)", "W a.ist:1:7: unused name: unused"));
}

/* Parameters and the names in patterns are often there only for the shape. */
static void test_left_out(void) {
    CHECK(warns("(print (function (a (rest b)) 1))", ""));
    CHECK(warns("(print (function ([a b]) a))", ""));
    CHECK(warns("(let ([a b] [1 2] (table :c c) (table :c 1)) (print a))", ""));
    CHECK(warns("(loop ([a b] [1 2] i 0) (if (= i 1) a (again [1 2] 1)))", ""));
    CHECK(warns("(print (match 1 [a b] 1 (error kind) 2 other 3))", ""));
}

static void test_macros(void) {
    /* A name that reaches code through several macros is read. */
    CHECK(warns("(define twice (macro (form) (template (do (unquote form) (unquote form)))))\n"
                "(define show (macro (name) (template (twice (print (unquote name))))))\n"
                "(let (y 1) (show y))",
                ""));
    /* A warning in code that a macro copies shows once, and what a macro makes gives none. */
    CHECK(warns("(define twice (macro (form) (template (do (unquote form) (unquote form)))))\n"
                "(twice (let (x 1) nil))",
                "W a.ist:2:14: unused name: x"));
    CHECK(
        warns("(define m (macro () (template (let (x 1) (do 2 (if true 3 (try 4)))))))\n(m)", ""));
    CHECK(warns("(when true (print 1))", ""));
    /* A name that only a template or quoted data has is read. */
    CHECK(warns("(define helper 1)\n(define m (macro () (template helper)))\n(m)", ""));
    CHECK(warns("(define helper 1)\n(print (quote (helper)))", ""));
    CHECK(warns("(define m (macro () 1))", "W a.ist:1:9: unused name: m"));
    /* So is one in a form that could not be checked. */
    CHECK(warns("(define helper 1)\n(define late (+ 1 2))\n"
                "(define m (macro (x) (list (quote +) late x)))\n(m helper)",
                ""));
}

static void test_globals(void) {
    CHECK(warns("(define f (function () 1))\n(define x 1)\n(print x)",
                "W a.ist:1:9: unused name: f"));
    CHECK(warns("(define f (function () (g)))\n(define g (function () 1))\n(f)", ""));
    CHECK(warns("(define f (function (n) (f n)))", "W a.ist:1:9: unused name: f"));
    CHECK(warns("(define unused-f 1)", ""));
    CHECK(warns("(define f \"Adds.\" 1)\n(documentation f)", ""));
    /* A name of the core may be read by a module. */
    CHECK(warns("(define print (function (x) x))", "W a.ist:1:9: unused name: print"));
}

static void test_modules(void) {
    static const char *const library[] = {
        "shapes.ist", "(export area side)\n(define area 1)\n(define side 2)\n(define hidden 3)",
        "macros.ist", "(export m)\n(define m (macro (x) x))",
        "open.ist",   "(print",
        NULL};
    files = library;
    CHECK(warns("(use \"shapes\" area side)\n(print area)", "W a.ist:1:20: unused name: side"));
    CHECK(warns("(use \"macros\" m)\n(print (m 1))", ""));
    CHECK(warns("(use \"macros\" m)", "W a.ist:1:15: unused name: m"));
    /* A module: what it exports is used, and what it keeps must be. */
    CHECK(warns("(export a)\n(use \"shapes\" area)\n(define a 1)\n(define b 2)",
                "W a.ist:2:15: unused name: area\nW a.ist:4:9: unused name: b"));
    CHECK(warns("(export a)\n(define a (quote b))\n(define b 2)", ""));
    /* The problems of a module are not of the source given. */
    CHECK(warns("(use \"open\" x)\n(use \"missing\" y)", ""));
    files = NULL;
}

static void test_forms(void) {
    CHECK(warns("(print (if true 1 2))", "W a.ist:1:12: if: the condition is always the same"));
    CHECK(warns("(print (if [1 :a] 1 2))", "W a.ist:1:12: if: the condition is always the same"));
    CHECK(warns("(print (if (print 1) 1 2) (if print 1))", ""));
    CHECK(warns("(do 1 (print 2) print 3)",
                "W a.ist:1:5: the value is never used\nW a.ist:1:17: the value is never used"));
    CHECK(warns("(print (function (x) \"text\" x))", "W a.ist:1:22: the value is never used"));
    CHECK(warns("(let (x 1) x 2)", "W a.ist:1:12: the value is never used"));
    CHECK(warns("(print (try 3) (try (quote x)) (try (print 1)))",
                "W a.ist:1:8: try: the value is never an error\n"
                "W a.ist:1:16: try: the value is never an error"));
    CHECK(warns("(print (table :a 1 \"b\" 2 :a 3 \"b\" 4 print 5 print 6))",
                "W a.ist:1:26: table: repeated key: :a\nW a.ist:1:31: table: repeated key: \"b\""));
    CHECK(warns("(print (function (table) (table :a 1 :a 2)))", ""));
    CHECK(warns("(print (quote (if true 1)))", ""));
}

static void test_problems(void) {
    CHECK(warns("(print 1", "P a.ist:1:1: list is never closed"));
    CHECK(warns("(let (x 1) (print later))", "W a.ist:1:7: unused name: x"));
    /* The names in a wrong form are not known, so none is said to be unused. */
    CHECK(warns("(let (x 1) (if x))", ""));
    CHECK(warns("(let (x 1) (if x))\n(do 1 2)", "W a.ist:2:5: the value is never used"));
    CHECK(warns("", ""));
}

static void test_arguments(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_lint(context, "a.ist", "", 0, NULL, NULL) == ISTLE_FAULT);
    CHECK(istle_lint(context, NULL, "", 0, collect, NULL) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context),
                 "istle_lint: expected a name and a function to report to") == 0);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_locals);
    RUN(test_left_out);
    RUN(test_macros);
    RUN(test_globals);
    RUN(test_modules);
    RUN(test_forms);
    RUN(test_problems);
    RUN(test_arguments);
    return test_report("lint");
}
