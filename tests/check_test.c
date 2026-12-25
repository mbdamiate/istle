#include "internal.h"
#include "test.h"
#include "use.h"

#include <string.h>

/* Covers core/check.c: istle_check (ADR-047), with modules read from memory. */

istle_init istle_prelude_init;

/* Pairs of a path and its source, ending with NULL, and how often each one was read. */
struct modules {
    const char *const *files;
    int reads[16];
};

static istle_status read_module(istle_context *context, const char *path, void *data,
                                istle_value *source) {
    struct modules *modules = data;
    for (size_t i = 0; modules->files != NULL && modules->files[2 * i] != NULL; i++) {
        if (strcmp(modules->files[2 * i], path) == 0) {
            modules->reads[i]++;
            const char *text = modules->files[2 * i + 1];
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
static bool finds(struct modules *modules, const char *name, const char *source,
                  const char *expected) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_owner_load(context, register_print) == ISTLE_OK);
    istle_set_module_reader(context, read_module, modules);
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
    struct modules modules = {0};
    return finds(&modules, "main.ist", source, expected);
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

/* ADR-075 */
static void test_types_in_patterns(void) {
    CHECK(checks("(define f (function (v) (match v (type (or :nil :list) n) n other other)))", ""));
    CHECK(checks("(define f (function (v) (match v 1 2 (type :number n) n other other)))",
                 "P main.ist:1:38: pattern: no type is called :number"));
}

/* ADR-050 */
static void test_documentation(void) {
    CHECK(checks("(define f \"Adds.\" (function (x) (+ x 1))) (f 2) (documentation f)", ""));
    /* The value is known, and so are the arguments of the function. */
    CHECK(checks("(define f \"Adds.\" (function (x) (+ x 1)))\n(f 1 2)",
                 "P main.ist:2:1: f: expected 1 argument, got 2"));
    CHECK(checks("(define m \"Code.\" (macro (x) x)) (m 1) (documentation m)", ""));
    CHECK(checks("(define x 1 2)",
                 "P main.ist:1:1: define: the documentation must be a string, not an integer"));
    CHECK(checks("(documentation if) (documentation map) (documentation print)", ""));
    CHECK(
        checks("(documentation later)\n(define later 1)", "P main.ist:1:1: undefined name: later"));
    CHECK(checks("(define f (function () (documentation later)))\n(define later (f))", ""));
    CHECK(checks("(define f (function () (documentation missing)))",
                 "P main.ist:1:24: undefined name: missing"));
    CHECK(checks("(let (x 1) (documentation x))",
                 "P main.ist:1:12: documentation: x is a local name, which has none"));
    /* A name whose value only running gives is defined all the same. */
    CHECK(checks("(define x \"Text.\" (+ 1 2)) (documentation x)", ""));
    CHECK(checks("(define x \"Text.\" (+ 1 2))\n(define m (macro () (documentation x)))\n(m)",
                 "N main.ist:3:1: not checked: a macro needs the value of x, which only running "
                 "gives"));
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
    /* Functions of libraries written in Istle too, unless the program defines them again. */
    CHECK(checks("(define g (function () (not 1 2)))",
                 "P main.ist:1:24: not: expected 1 argument, got 2"));
    CHECK(checks("(define g (function () (not 1 2))) (define not (function (a b) a))",
                 "P main.ist:1:24: not: expected 1 argument, got 2"));
    /* Functions of the core check their own arguments; for libraries in C, see arguments_test.c. */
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
    struct modules modules = {.files = geometry};
    CHECK(finds(&modules, "program.ist", "(use \"geometry\" area scale) (area 1 2) (print scale)",
                "P geometry.ist:6:30: undefined name: missing\n"
                "P program.ist:1:29: area: expected 1 argument, got 2"));
    /* Each module once, whoever uses it. */
    CHECK(modules.reads[0] == 1);
    struct modules twice = {.files = geometry};
    CHECK(finds(&twice, "program.ist", "(use \"user\" total) (use \"geometry\" perimeter)",
                "P geometry.ist:6:30: undefined name: missing"));
    CHECK(twice.reads[0] == 1);
    CHECK(finds(&modules, "program.ist", "(use \"geometry\" square)",
                "P geometry.ist:6:30: undefined name: missing\n"
                "P program.ist:1:1: use: module geometry.ist does not export square"));
    CHECK(finds(&modules, "program.ist", "(use \"nowhere\" x) (print x)",
                "P program.ist:1:1: cannot read nowhere.ist"));
    /* A module that cannot be read shows once, and its names do not show as undefined. */
    CHECK(finds(&modules, "program.ist", "(use \"broken\" x) (use \"broken\" w) (print x w)",
                "P broken.ist:1:12: list is never closed"));
    CHECK(finds(&modules, "program.ist", "(use \"taker\" take) (take)",
                "P taker.ist:1:15: cannot read nowhere.ist"));
    CHECK(finds(&modules, "program.ist", "(use \"cycle\" y)",
                "P main.ist:1:12: use: modules use each other in a cycle: cycle.ist -> main.ist "
                "-> cycle.ist"));
    CHECK(finds(&modules, "program.ist", "(use \"bad-export\")",
                "P program.ist:1:1: module bad-export.ist exports nothing, which it does not "
                "define"));
    CHECK(finds(&modules, "program.ist", "(define area 1) (use \"geometry\" area)",
                "P geometry.ist:6:30: undefined name: missing\n"
                "P program.ist:1:17: use: area is already defined"));
}

static void test_module_by_itself(void) {
    struct modules modules = {.files = geometry};
    /* A file with an export is checked as a module. */
    CHECK(finds(&modules, "geometry.ist", geometry[1],
                "P geometry.ist:6:30: undefined name: missing"));
    CHECK(finds(&modules, "bad-export.ist", "(export nothing)",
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
    CHECK(strcmp(found, "P undefined name: print\nP undefined name: gone") == 0);
    istle_context_destroy(context);
}

/* --- istle_check_names (ADR-049) --- */

/* The names reported, but the built-ins, a line each, and how many built-ins came before them. */
static char named[8192];
static istle_name kept[256];
static char kept_text[256][64];
static size_t kept_count;
static size_t built_in_count;
static size_t number_count;
static bool built_ins_first;
static bool print_built_in_found;

static const char *const kind_names[] = {"built-in",  "function", "macro", "value",
                                         "parameter", "local",    "use"};

static void collect_name(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    (void)data;
    number_count++;
    if (name->kind == ISTLE_NAME_BUILT_IN) {
        built_ins_first = built_ins_first && kept_count == 0;
        built_in_count++;
        if (strcmp(name->name, "map") == 0) {
            print_built_in_found =
                name->parameters != NULL && strcmp(name->parameters, "(fn sequence)") == 0 &&
                name->documentation != NULL && name->source == NULL && name->line == 0;
        }
        return;
    }
    size_t used = strlen(named);
    char *line = named + used;
    size_t room = sizeof named - used;
    int written =
        snprintf(line, room, "%s%s %s %s:%u:%u", used == 0 ? "" : "\n", kind_names[name->kind],
                 name->name, name->source, name->line, name->column);
    if (name->end_line != 0) {
        written += snprintf(line + written, room - (size_t)written, " to %u:%u", name->end_line,
                            name->end_column);
    }
    if (name->parameters != NULL) {
        written += snprintf(line + written, room - (size_t)written, " %s", name->parameters);
    }
    if (name->documentation != NULL) {
        written += snprintf(line + written, room - (size_t)written, " \"%s\"", name->documentation);
    }
    if (name->exported) {
        written += snprintf(line + written, room - (size_t)written, " exported");
    }
    if (name->kind == ISTLE_NAME_USE) {
        size_t definition = name->definition;
        if (definition == 0) {
            snprintf(line + written, room - (size_t)written, " -> none");
        } else if (definition <= built_in_count) {
            snprintf(line + written, room - (size_t)written, " -> built-in");
        } else {
            const istle_name *target = &kept[definition - built_in_count - 1];
            snprintf(line + written, room - (size_t)written, " -> %s:%u:%u", target->name,
                     target->line, target->column);
        }
    } else if (kept_count < 256) {
        snprintf(kept_text[kept_count], sizeof kept_text[0], "%s", name->name);
        kept[kept_count] = *name;
        kept[kept_count].name = kept_text[kept_count];
        kept_count++;
    }
}

/* Gives the names of the source with the modules, and compares them, with what the check found. */
static bool names_found(struct modules *modules, const char *name, const char *source,
                        const char *expected_names, const char *expected_findings) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_owner_load(context, register_print) == ISTLE_OK);
    istle_set_module_reader(context, read_module, modules);
    named[0] = '\0';
    found[0] = '\0';
    kept_count = 0;
    built_in_count = 0;
    number_count = 0;
    built_ins_first = true;
    print_built_in_found = false;
    CHECK(istle_check_names(context, name, source, strlen(source), collect, collect_name, NULL) ==
          ISTLE_OK);
    bool same = strcmp(named, expected_names) == 0 && strcmp(found, expected_findings) == 0;
    if (!same) {
        fprintf(stderr, "named:\n%s\nexpected:\n%s\nfound:\n%s\nexpected:\n%s\n", named,
                expected_names, found, expected_findings);
    }
    CHECK(context->depth == 0 && context->checker == NULL && context->module == NULL);
    istle_value result;
    CHECK(istle_evaluate(context, NULL, "(+ 1 2)", 7, &result) == ISTLE_OK);
    istle_context_destroy(context);
    return same;
}

static bool names(const char *source, const char *expected) {
    struct modules modules = {0};
    return names_found(&modules, "main.ist", source, expected, "");
}

static void test_names_of_globals(void) {
    CHECK(names("(define pair (function (a b) [a b]))\n(define m (macro () 1))\n(define n 2)\n"
                "(pair n (m))",
                "function pair main.ist:1:9 (a b)\n"
                "parameter a main.ist:1:25 to 1:33\n"
                "parameter b main.ist:1:27 to 1:33\n"
                "macro m main.ist:2:9 ()\n"
                "value n main.ist:3:9\n"
                "use a main.ist:1:31 -> a:1:25\n"
                "use b main.ist:1:33 -> b:1:27\n"
                "use m main.ist:4:10 -> m:2:9\n"
                "use pair main.ist:4:2 -> pair:1:9\n"
                "use n main.ist:4:7 -> n:3:9"));
    /* The built-ins come first, in the order of their names, with their parameters. */
    CHECK(built_ins_first && built_in_count > 50 && print_built_in_found);
    /* A use inside a function finds a definition after it, and a built-in has none. */
    CHECK(names("(define f (function () (later)))\n(define later (function () (print 1)))",
                "function f main.ist:1:9 ()\n"
                "function later main.ist:2:9 ()\n"
                "use later main.ist:1:25 -> later:2:9\n"
                "use print main.ist:2:29 -> none"));
    /* A name defined twice is used by its first definition; one not defined has none. */
    CHECK(names_found(&(struct modules){0}, "main.ist", "(define x 1) (define x 2) (print x y)",
                      "value x main.ist:1:9\n"
                      "value x main.ist:1:22\n"
                      "use print main.ist:1:28 -> none\n"
                      "use x main.ist:1:34 -> x:1:9\n"
                      "use y main.ist:1:36 -> none",
                      "P main.ist:1:36: undefined name: y"));
}

static void test_names_of_locals(void) {
    CHECK(names("(let (x 1\n      y (+ x 1))\n  (loop (i 0)\n    (if (< i y) (again (+ i 1)) x)))",
                "local x main.ist:1:7 to 4:33\n"
                "local y main.ist:2:7 to 4:33\n"
                "local i main.ist:3:10 to 4:33\n"
                "use + main.ist:2:10 -> none\n"
                "use x main.ist:2:12 -> x:1:7\n"
                "use < main.ist:4:10 -> none\n"
                "use i main.ist:4:12 -> i:3:10\n"
                "use y main.ist:4:14 -> y:2:7\n"
                "use + main.ist:4:25 -> none\n"
                "use i main.ist:4:27 -> i:3:10\n"
                "use x main.ist:4:33 -> x:1:7"));
    /* A name is seen up to the last place inside the form that binds it, not after. */
    CHECK(names("(define f (function (a (rest more)) (let (b a) b)))\n(f 1)",
                "function f main.ist:1:9 (a (rest more))\n"
                "parameter a main.ist:1:22 to 1:48\n"
                "parameter more main.ist:1:30 to 1:48\n"
                "local b main.ist:1:43 to 1:48\n"
                "use a main.ist:1:45 -> a:1:22\n"
                "use b main.ist:1:48 -> b:1:43\n"
                "use f main.ist:2:2 -> f:1:9"));
    /* A local name used by a function inside its scope. */
    CHECK(names("(let (n 1) (function () n))", "local n main.ist:1:7 to 1:25\n"
                                               "use n main.ist:1:25 -> n:1:7"));
}

static void test_names_of_patterns_and_macros(void) {
    /* The names of a pattern, without those that it makes, and its parameters as written. */
    CHECK(names("(define f (function ([a b]) (+ a b)))", "function f main.ist:1:9 ([a b])\n"
                                                         "local a main.ist:1:23 to 1:34\n"
                                                         "local b main.ist:1:25 to 1:34\n"
                                                         "use + main.ist:1:30 -> none\n"
                                                         "use a main.ist:1:32 -> a:1:23\n"
                                                         "use b main.ist:1:34 -> b:1:25"));
    CHECK(names("(match [1 2] [x y] x)", "local x main.ist:1:15 to 1:20\n"
                                         "local y main.ist:1:17 to 1:20\n"
                                         "use x main.ist:1:20 -> x:1:15"));
    /* What a macro writes is not a use, and what it defines is at the place of the call. */
    CHECK(names("(define define-one (macro (name) (template (define (unquote name) 1))))\n"
                "(define-one one)\n(print one)",
                "macro define-one main.ist:1:9 (name)\n"
                "parameter name main.ist:1:28 to 1:61\n"
                "value one main.ist:2:1\n"
                "use name main.ist:1:61 -> name:1:28\n"
                "use define-one main.ist:2:2 -> define-one:1:9\n"
                "use print main.ist:3:2 -> none\n"
                "use one main.ist:3:8 -> one:2:1"));
    /* What a macro is given in a list keeps its places. */
    CHECK(names("(let (x 1) (when true (print x)))", "local x main.ist:1:7 to 1:30\n"
                                                     "use when main.ist:1:13 -> none\n"
                                                     "use print main.ist:1:24 -> none\n"
                                                     "use x main.ist:1:30 -> x:1:7"));
}

static void test_places_in_patterns(void) {
    /* A name that is a whole pattern, one after rest, and those that a where uses twice. */
    CHECK(names("(match 1 other other)", "local other main.ist:1:10 to 1:16\n"
                                         "use other main.ist:1:16 -> other:1:10"));
    CHECK(names("(let ([a (rest b)] [1 2]) b)", "local a main.ist:1:8 to 1:27\n"
                                                "local b main.ist:1:16 to 1:27\n"
                                                "use b main.ist:1:27 -> b:1:16"));
    CHECK(names("(match 1 (where n (< n 3)) n)", "local n main.ist:1:17 to 1:24\n"
                                                 "local n main.ist:1:17 to 1:28\n"
                                                 "use < main.ist:1:20 -> none\n"
                                                 "use n main.ist:1:22 -> n:1:17\n"
                                                 "use n main.ist:1:28 -> n:1:17"));
    /* Those of a pattern by type, whole or inside another. */
    CHECK(names("(match 1 (type :integer n) n)", "local n main.ist:1:25 to 1:28\n"
                                                 "use n main.ist:1:28 -> n:1:25"));
    CHECK(names("(match [1] [(type :list [a])] a (table :k (type (or :nil :list) b)) b)",
                "local a main.ist:1:26 to 1:31\n"
                "local b main.ist:1:65 to 1:69\n"
                "use a main.ist:1:31 -> a:1:26\n"
                "use b main.ist:1:69 -> b:1:65"));
}

static void test_names_through_macros(void) {
    /* The name of the macro, and names alone among its operands, also one written twice. */
    CHECK(names("(define both (macro (a b) (template (if (unquote a) (unquote b) nil))))\n"
                "(let (x 1) (both x x))",
                "macro both main.ist:1:9 (a b)\n"
                "parameter a main.ist:1:22 to 1:62\n"
                "parameter b main.ist:1:24 to 1:62\n"
                "local x main.ist:2:7 to 2:20\n"
                "use a main.ist:1:50 -> a:1:22\n"
                "use b main.ist:1:62 -> b:1:24\n"
                "use both main.ist:2:13 -> both:1:9\n"
                "use x main.ist:2:18 -> x:2:7\n"
                "use x main.ist:2:20 -> x:2:7"));
    /* Names that a macro takes out of a list, or that it binds. */
    CHECK(names("(define with (macro (binding body)\n"
                "  (template (let ((unquote (first binding)) (unquote (get binding 1)))\n"
                "    (unquote body)))))\n"
                "(define y 1)\n(with (x y) x)",
                "macro with main.ist:1:9 (binding body)\n"
                "parameter binding main.ist:1:22 to 3:14\n"
                "parameter body main.ist:1:30 to 3:14\n"
                "value y main.ist:4:9\n"
                "local x main.ist:5:13 to 5:13\n"
                "use first main.ist:2:29 -> none\n"
                "use binding main.ist:2:35 -> binding:1:22\n"
                "use get main.ist:2:55 -> none\n"
                "use binding main.ist:2:59 -> binding:1:22\n"
                "use body main.ist:3:14 -> body:1:30\n"
                "use with main.ist:5:2 -> with:1:9\n"
                "use y main.ist:5:10 -> y:4:9"));
    /* The parameters of a function, and a macro that uses another one. */
    CHECK(names("(define taking (macro (name body) (template (function ((unquote name)) (unquote "
                "body)))))\n"
                "(define outer (macro (name body) (template (taking (unquote name) (unquote "
                "body)))))\n(outer x x)",
                "macro taking main.ist:1:9 (name body)\n"
                "parameter name main.ist:1:24 to 1:81\n"
                "parameter body main.ist:1:29 to 1:81\n"
                "macro outer main.ist:2:9 (name body)\n"
                "parameter name main.ist:2:23 to 2:76\n"
                "parameter body main.ist:2:28 to 2:76\n"
                "parameter x main.ist:3:10 to 3:10\n"
                "use name main.ist:1:65 -> name:1:24\n"
                "use body main.ist:1:81 -> body:1:29\n"
                "use name main.ist:2:61 -> name:2:23\n"
                "use body main.ist:2:76 -> body:2:28\n"
                "use outer main.ist:3:2 -> outer:2:9\n"
                "use x main.ist:3:8 -> x:3:10"));
    /* A name of the macro itself has no place, even next to one that the source writes. */
    CHECK(names("(define z 1)\n(define add-z (macro (a) (template (+ z (unquote a)))))\n"
                "(define q 2)\n(add-z q)",
                "value z main.ist:1:9\n"
                "macro add-z main.ist:2:9 (a)\n"
                "parameter a main.ist:2:23 to 2:50\n"
                "value q main.ist:3:9\n"
                "use a main.ist:2:50 -> a:2:23\n"
                "use add-z main.ist:4:2 -> add-z:2:9\n"
                "use q main.ist:4:8 -> q:3:9"));
    /* One that the macro only quotes is not a use. */
    CHECK(names("(define z 1)\n(define name-of (macro (a) (template (quote (unquote a)))))\n"
                "(name-of z)",
                "value z main.ist:1:9\n"
                "macro name-of main.ist:2:9 (a)\n"
                "parameter a main.ist:2:25 to 2:54\n"
                "use a main.ist:2:54 -> a:2:25\n"
                "use name-of main.ist:3:2 -> name-of:2:9"));
}

static void test_names_of_modules(void) {
    struct modules modules = {.files = geometry};
    CHECK(names_found(&modules, "program.ist", "(use \"geometry\" area)\n(area 2)",
                      "function square geometry.ist:2:9 (x)\n"
                      "parameter x geometry.ist:2:27 to 2:35\n"
                      "function area geometry.ist:3:9 (side) exported\n"
                      "parameter side geometry.ist:3:25 to 3:39\n"
                      "function perimeter geometry.ist:4:9 (side) exported\n"
                      "parameter side geometry.ist:4:30 to 4:41\n"
                      "value scale geometry.ist:5:9 exported\n"
                      "function unused geometry.ist:6:9 ()\n"
                      "use area geometry.ist:1:9 -> area:3:9\n"
                      "use perimeter geometry.ist:1:14 -> perimeter:4:9\n"
                      "use scale geometry.ist:1:24 -> scale:5:9\n"
                      "use * geometry.ist:2:31 -> none\n"
                      "use x geometry.ist:2:33 -> x:2:27\n"
                      "use x geometry.ist:2:35 -> x:2:27\n"
                      "use square geometry.ist:3:32 -> square:2:9\n"
                      "use side geometry.ist:3:39 -> side:3:25\n"
                      "use * geometry.ist:4:37 -> none\n"
                      "use side geometry.ist:4:41 -> side:4:30\n"
                      "use first geometry.ist:5:16 -> none\n"
                      "use list geometry.ist:5:23 -> none\n"
                      "use missing geometry.ist:6:30 -> none\n"
                      "use area program.ist:1:17 -> area:3:9\n"
                      "use area program.ist:2:2 -> area:3:9",
                      "P geometry.ist:6:30: undefined name: missing"));
}

static void count_without_source(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    size_t *count = data;
    if (name->kind == ISTLE_NAME_LOCAL && name->source == NULL && strcmp(name->name, "a") == 0) {
        (*count)++;
    }
}

static void test_names_of_unreadable_source(void) {
    struct modules modules = {0};
    CHECK(names_found(&modules, "main.ist", "(define x (function (a) a)", "",
                      "P main.ist:1:1: list is never closed"));
    CHECK(number_count == 0);
    /* An empty source still has the built-ins. */
    CHECK(names("(define f \"Adds.\n  One.\" (function (x) x))\n(documentation f)",
                "function f main.ist:1:9 (x) \"Adds.\nOne.\"\n"
                "parameter x main.ist:2:20 to 2:23\n"
                "use x main.ist:2:23 -> x:2:20\n"
                "use f main.ist:3:16 -> f:1:9"));
    CHECK(names("", ""));
    CHECK(number_count > 50);
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_check_names(context, "main.ist", "1", 1, NULL, NULL, NULL) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context),
                 "istle_check_names: expected a function to report names to") == 0);
    /* Without a report of problems, and without a name, which leaves the places without one. */
    size_t without_source = 0;
    CHECK(istle_check_names(context, NULL, "(let (a 1) a)", 13, NULL, count_without_source,
                            &without_source) == ISTLE_OK);
    CHECK(without_source == 1);
    istle_context_destroy(context);
}

/* --- istle_global_names (ADR-051) --- */

struct globals {
    char previous[64];
    char written[1024]; /* those that are not built in, a line each */
    size_t built_in_count;
    bool ordered;
    bool redefined; /* whether a built-in name lost its documentation */
};

static void collect_global(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    struct globals *globals = data;
    globals->ordered = globals->ordered && strcmp(globals->previous, name->name) < 0;
    snprintf(globals->previous, sizeof globals->previous, "%s", name->name);
    CHECK(name->source == NULL && name->line == 0 && name->end_line == 0 && !name->exported &&
          name->definition == 0);
    if (name->kind == ISTLE_NAME_BUILT_IN) {
        globals->built_in_count++;
        CHECK(name->documentation != NULL || globals->redefined);
        return;
    }
    size_t used = strlen(globals->written);
    snprintf(globals->written + used, sizeof globals->written - used, "%s %s %s \"%s\"\n",
             kind_names[name->kind], name->name, name->parameters == NULL ? "-" : name->parameters,
             name->documentation == NULL ? "-" : name->documentation);
}

static bool globals_are(istle_context *context, const char *source, size_t built_in_count,
                        const char *expected) {
    struct globals globals = {.ordered = true, .redefined = strstr(source, "first") != NULL};
    CHECK(istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK);
    CHECK(istle_global_names(context, collect_global, &globals) == ISTLE_OK);
    CHECK(globals.ordered);
    CHECK(globals.built_in_count == built_in_count);
    CHECK(globals.built_in_count > 60);
    if (strcmp(globals.written, expected) != 0) {
        fprintf(stderr, "got:\n%s", globals.written);
        return false;
    }
    return true;
}

static void test_global_names(void) {
    static const char *const files[] = {
        "geometry.ist",
        "(export area)\n(define side 2)\n"
        "(define area \"The area.\" (function (a) (* a side)))",
        NULL,
    };
    struct modules modules = {.files = files};
    istle_context *context = istle_context_create(NULL);
    istle_set_module_reader(context, read_module, &modules);
    struct globals before = {.ordered = true};
    CHECK(istle_global_names(context, collect_global, &before) == ISTLE_OK);
    CHECK(before.written[0] == '\0');
    size_t count = before.built_in_count;
    static const char *const definitions = "(define twice \"Doubles.\" (function (n) (* 2 n)))\n"
                                           "(define later (macro (form (rest more)) form))\n"
                                           "(define size 3)\n(define pair (function ([a b]) a))";
    CHECK(globals_are(context, definitions, count,
                      "macro later (form (rest more)) \"-\"\nfunction pair - \"-\"\n"
                      "value size - \"-\"\nfunction twice (n) \"Doubles.\"\n"));
    istle_context_destroy(context);
    /* A name that use brings in, without the private ones of its module or a missing one. */
    context = istle_context_create(NULL);
    istle_set_module_reader(context, read_module, &modules);
    CHECK(globals_are(context, "(use \"geometry\" area) (function () missing)", count,
                      "function area (a) \"The area.\"\n"));
    /* A built-in name that is defined again is still one. */
    CHECK(globals_are(context, "(define first 1)", count, "function area (a) \"The area.\"\n"));
    CHECK(istle_global_names(context, NULL, NULL) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context),
                 "istle_global_names: expected a function to report names to") == 0);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_clean);
    RUN(test_types_in_patterns);
    RUN(test_documentation);
    RUN(test_reading);
    RUN(test_forms);
    RUN(test_names);
    RUN(test_arguments);
    RUN(test_running);
    RUN(test_modules);
    RUN(test_module_by_itself);
    RUN(test_without_report);
    RUN(test_names_of_globals);
    RUN(test_names_of_locals);
    RUN(test_names_of_patterns_and_macros);
    RUN(test_places_in_patterns);
    RUN(test_names_through_macros);
    RUN(test_names_of_modules);
    RUN(test_names_of_unreadable_source);
    RUN(test_global_names);
    return test_report("check");
}
