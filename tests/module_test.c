#include "internal.h"
#include "test.h"

#include <string.h>

/* Covers core/module.c, with modules read from memory. */

#define MAX_FILES 16

/* Pairs of a path and its source, ending with NULL, and how often each one was read. */
struct modules {
    const char *const *files;
    int reads[MAX_FILES];
};

static istle_status read_module(istle_context *context, const char *path, void *data,
                                istle_value *source) {
    struct modules *modules = data;
    for (size_t i = 0; modules->files[2 * i] != NULL; i++) {
        if (strcmp(modules->files[2 * i], path) == 0) {
            modules->reads[i]++;
            const char *text = modules->files[2 * i + 1];
            if (strcmp(text, "integer") == 0) {
                *source = istle_integer(context, 1);
                return ISTLE_OK;
            }
            if (strcmp(text, "silent") == 0) {
                return ISTLE_FAULT;
            }
            *source = istle_buffer(context, text, strlen(text));
            return ISTLE_OK;
        }
    }
    char message[256];
    snprintf(message, sizeof message, "cannot read %s", path);
    return istle_fault(context, message);
}

/* Evaluates the program with the modules and compares the last value as text, or the fault. */
static bool runs(const char *const *files, const char *name, const char *source,
                 const char *expected) {
    struct modules modules = {.files = files};
    istle_context *context = istle_context_create(NULL);
    istle_set_module_reader(context, read_module, &modules);
    istle_value result;
    const char *actual;
    size_t length;
    istle_status status = istle_evaluate(context, name, source, strlen(source), &result);
    if (status == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = fault_line(istle_fault_message(context));
    }
    bool same = strcmp(actual, expected) == 0 && status != ISTLE_INCOMPLETE;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    CHECK(context->depth == 0);
    istle_context_destroy(context);
    return same;
}

static const char *const geometry[] = {
    "geometry.ist",
    "(export area perimeter unless-zero)\n"
    "(define square (function (x) (* x x)))\n"
    "(define area (function (side) (square side)))\n"
    "(define perimeter (function (side) (* 4 side)))\n"
    "(define zero? (function (x) (= x 0)))\n"
    "(define unless-zero (macro (x (rest body))\n"
    "  (template (if (zero? (unquote x)) nil (do (unquote-splicing body))))))\n",
    NULL,
};

static void test_use(void) {
    CHECK(runs(geometry, "main.ist", "(use \"geometry\" area perimeter) [(area 3) (perimeter 3)]",
               "[9 12]"));
    CHECK(runs(geometry, "main.ist", "(use \"geometry\") 1", "1"));
    CHECK(
        runs(geometry, "main.ist", "(use \"geometry\" area) (use \"geometry\" perimeter) 1", "1"));
    /* Private names stay in the module, whoever uses it. */
    CHECK(runs(geometry, "main.ist", "(use \"geometry\" area) (square 2)",
               "main.ist:1:24: undefined name: square"));
    CHECK(runs(geometry, "main.ist", "(use \"geometry\" square)",
               "main.ist:1:1: use: module geometry.ist does not export square"));
    /* An exported macro calls the private function of its module. */
    CHECK(runs(geometry, "main.ist",
               "(use \"geometry\" unless-zero) (define zero? 1) [(unless-zero 0 1) (unless-zero 2 "
               "3)]",
               "[nil 3]"));
    CHECK(runs(geometry, "main.ist", "(use \"geometry\" unless-zero) (list unless-zero)",
               "main.ist:1:36: unless-zero is a macro, not a value"));
    /* The value is copied: the program can use it, but not define the name again by use. */
    CHECK(runs(geometry, "main.ist", "(define area 1) (use \"geometry\" area)",
               "main.ist:1:17: use: area is already defined"));
    CHECK(runs(geometry, "main.ist", "(use \"geometry\" map)",
               "main.ist:1:1: use: module geometry.ist does not export map"));
}

static const char *const chain[] = {
    "lib/a.ist",
    "(export total) (use \"b\" value) (use \"../shared\" base) (define total (+ value base))",
    "lib/b.ist",
    "(export value) (use \"/root/shared\" base) (define value (* base 10))",
    "shared.ist",
    "(export base) (define base 1)",
    "/root/shared.ist",
    "(export base) (define base 2)",
    NULL,
};

static void test_paths(void) {
    CHECK(runs(chain, "main.ist", "(use \"lib/a\" total) total", "21"));
    CHECK(runs(chain, "dir/main.ist", "(use \"../lib/./a\" total) total", "21"));
    CHECK(runs(chain, "dir/main.ist", "(use \"lib/a\" total) total",
               "dir/main.ist:1:1: cannot read dir/lib/a.ist"));
    CHECK(runs(chain, NULL, "(use \"lib//a\" total) total", "21"));
    CHECK(runs(chain, "repl", "(use \"x/../lib/a\" total) total", "21"));
    CHECK(runs(chain, "lib/x/main.ist", "(use \"../../shared\" base) base", "1"));
    CHECK(runs(chain, "main.ist", "(use \"../../shared\" base) base",
               "main.ist:1:1: cannot read ../../shared.ist"));
    CHECK(runs(chain, "/elsewhere/main.ist", "(use \"../../root/shared\" base) base", "2"));
}

static void test_once(void) {
    static const char *const files[] = {
        "a.ist", "(export x) (use \"c\" n) (define x n)",
        "b.ist", "(export y) (use \"c\" n) (define y n)",
        "c.ist", "(export n) (define n (cell 0))",
        NULL,
    };
    struct modules modules = {.files = files};
    istle_context *context = istle_context_create(NULL);
    istle_set_module_reader(context, read_module, &modules);
    const char *source = "(use \"a\" x) (use \"b\" y) (set-cell x 5) (cell-value y)";
    istle_value result;
    CHECK(istle_evaluate(context, "main.ist", source, strlen(source), &result) == ISTLE_OK);
    int64_t value = 0;
    CHECK(istle_get_integer(context, result, &value) == ISTLE_OK && value == 5);
    CHECK(modules.reads[0] == 1 && modules.reads[1] == 1 && modules.reads[2] == 1);
    istle_context_destroy(context);
}

static void test_names(void) {
    static const char *const files[] = {
        /* A module can give a global name a value of its own, and even rest. */
        "own.ist",
        "(export f g) (define map (function (a b) :own)) (define f (function () (map 1 2)))\n"
        "(define rest 1) (define g (function (a (rest others)) [others rest]))",
        /* Names of the program are not those of a module. */
        "private.ist",
        "(export f) (define f (function () (helper))) (define helper (function () :private))",
        "missing.ist",
        "(export f) (define f (function () (helper)))",
        /* A name brought in is private to the module that brings it in. */
        "user.ist",
        "(export total) (use \"own\" f) (define total (f))",
        "taken.ist",
        "(define f 1) (use \"own\" f)",
        "global.ist",
        "(use \"defines\" first)",
        "defines.ist",
        "(export first) (define first 1)",
        "reexport.ist",
        "(export f) (use \"own\" f)",
        "maker.ist",
        "(export make) (define make (macro () (template (define made 1))))",
        "made.ist",
        "(use \"maker\" make) (make)",
        "nested.ist",
        "(export x) (define x (function () (export y)))",
        NULL,
    };
    CHECK(runs(files, "main.ist", "(use \"own\" f g) [(f) (first [1]) (g 1 2 3)]",
               "[:own 1 [(2 3) 1]]"));
    CHECK(runs(files, "main.ist", "(define helper (function () :program)) (use \"private\" f) (f)",
               ":private"));
    CHECK(runs(files, "main.ist", "(define helper 1) (use \"missing\" f) (f)",
               "missing.ist:1:36: undefined name: helper"));
    CHECK(runs(files, "main.ist", "(use \"user\" total) total", ":own"));
    CHECK(runs(files, "main.ist", "(use \"user\" total) (use \"own\" g) (g 1)", "[() 1]"));
    CHECK(runs(files, "main.ist", "(use \"taken\")", "taken.ist:1:14: use: f is already defined"));
    CHECK(runs(files, "main.ist", "(use \"global\")",
               "global.ist:1:1: use: first is already defined"));
    CHECK(runs(files, "main.ist", "(use \"reexport\")",
               "main.ist:1:1: module reexport.ist exports f, which it brought in with use"));
    CHECK(runs(files, "main.ist", "(use \"made\")",
               "made.ist:1:20: in macro make: define: a module can only define its own names, "
               "not made"));
    CHECK(runs(files, "main.ist", "(use \"nested\" x) (x)",
               "nested.ist:1:35: export: only allowed at the top level"));
}

static void test_faults(void) {
    static const char *const files[] = {
        "a.ist",       "(use \"b\")",    "b.ist",
        "(use \"c\")", "c.ist",          "(use \"a\")",
        "self.ist",    "(use \"self\")", "export.ist",
        "(export x)",  "open.ist",       "(export x) (define x",
        "integer.ist", "integer",        "silent.ist",
        "silent",      "fault.ist",      "(define x 1) (first 1)",
        NULL,
    };
    CHECK(runs(files, "main.ist", "(use \"a\")",
               "c.ist:1:1: use: modules use each other in a cycle: a.ist -> b.ist -> c.ist -> "
               "a.ist"));
    CHECK(runs(files, "main.ist", "1\n  (use \"self\")",
               "self.ist:1:1: use: modules use each other in a cycle: self.ist -> self.ist"));
    CHECK(runs(files, "main.ist", "(use \"none\" x)", "main.ist:1:1: cannot read none.ist"));
    CHECK(runs(files, "main.ist", "(use \"export\" x)",
               "main.ist:1:1: module export.ist exports x, which it does not define"));
    CHECK(runs(files, "main.ist", "(use \"open\" x)", "open.ist:1:12: list is never closed"));
    CHECK(runs(files, "main.ist", "(use \"integer\")",
               "main.ist:1:1: the module reader gave an integer for integer.ist, not a string or "
               "a buffer"));
    CHECK(runs(files, "main.ist", "(use \"silent\")",
               "main.ist:1:1: the module reader faulted without a message"));
    CHECK(runs(files, "main.ist", "(use \"fault\")",
               "fault.ist:1:14: first: expected a list or a vector, got an integer"));
    CHECK(runs(files, "main.ist", "(use x)", "main.ist:1:1: use: there is no library x"));
    CHECK(runs(files, "main.ist", "(use)",
               "main.ist:1:1: use: expected the name of a library, the path of a module as a "
               "string, or a package"));
    CHECK(runs(files, "main.ist", "(use \"\")",
               "main.ist:1:1: use: the path of a module cannot be empty or have a null byte"));
    CHECK(runs(files, "main.ist", "(use \"a\" 1)",
               "main.ist:1:1: use: expected names, got an integer"));
    CHECK(runs(files, "main.ist", "(use \"a\" if)", "main.ist:1:1: use: if is a special form"));
    CHECK(runs(files, "main.ist", "(export x)", "main.ist:1:1: export: only allowed in a module"));
    CHECK(runs(files, "main.ist", "(do (use \"a\"))",
               "main.ist:1:5: use: only allowed at the top level"));
    CHECK(runs(files, "main.ist", "(define use 1)",
               "main.ist:1:1: use is a special form and cannot be redefined"));

    istle_context *context = istle_context_create(NULL);
    const char *source = "(use \"a\")";
    CHECK(istle_evaluate(context, "main.ist", source, strlen(source), NULL) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context),
                 "main.ist:1:1: use: no module reader to read a.ist") == 0);
    istle_context_destroy(context);
}

/* A fault that a module gives on purpose points to whoever called the module (ADR-041). */
static void test_faults_on_purpose(void) {
    static const char *const files[] = {
        "m.ist",
        "(export half tail deep own run spawn refuse name)\n"
        "(define check (function (n) (if (= (type-of n) :integer) nil (fault \"bad\"))))\n"
        "(define half (function (n) (check n) (quotient n 2)))\n"
        "(define tail (function (n) (check n)))\n"
        "(define deep (function (n) (tail (half n)) 1))\n"
        "(define own (function () (fault \"own\" :here) 1))\n"
        "(define run (function (action) (action) 1))\n"
        "(define spawn (function () (wait (start check nil))))\n"
        "(define refuse (macro () (fault \"refused\")))\n"
        "(define name (function () (quote (half [check]))))",
        "between.ist",
        "(export pass) (use \"m\" tail)\n(define pass (function (n) (tail n)))",
        "top.ist",
        "(use \"m\" half)\n(half nil)",
        NULL,
    };
#define USE "(use \"m\" half tail deep own run spawn refuse name)\n"
    CHECK(runs(files, "main.ist", USE "(half nil)", "main.ist:2:1: bad"));
    CHECK(runs(files, "main.ist", USE "[(tail nil)]", "main.ist:2:2: bad"));
    CHECK(runs(files, "main.ist", USE "(tail nil)", "main.ist:2:1: bad"));
    CHECK(runs(files, "main.ist", USE "(deep nil)", "main.ist:2:1: bad"));
    CHECK(runs(files, "main.ist", USE "((function () (tail nil)))", "main.ist:2:15: bad"));
    CHECK(runs(files, "main.ist", USE "((function () (tail nil) 1))", "main.ist:2:15: bad"));
    CHECK(runs(files, "main.ist", USE "(own)", "m.ist:6:26: own"));
    /* A function of the program that the module calls is not the module. */
    CHECK(
        runs(files, "main.ist", USE "(run (function () (fault \"mine\")))", "main.ist:2:19: mine"));
    CHECK(runs(files, "main.ist", USE "(run (function () (tail nil) 1))", "main.ist:2:19: bad"));
    /* Nobody outside called the fiber that the module started. */
    CHECK(runs(files, "main.ist", USE "(spawn)", "m.ist:2:62: bad"));
    CHECK(runs(files, "main.ist", USE "(wait (start tail nil))", "main.ist:2:7: bad"));
    CHECK(runs(files, "main.ist", USE "(refuse)", "main.ist:2:1: refused"));
    /* Another module that calls it is outside too. */
    CHECK(runs(files, "main.ist", "(use \"between\" pass) (pass nil)", "between.ist:2:28: bad"));
    CHECK(runs(files, "main.ist", "(use \"top\")", "top.ist:2:1: bad"));
    /* Private names are written as the source writes them. */
    CHECK(runs(files, "main.ist", USE "(name)", "(half [check])"));
#undef USE
}

/* A module that faulted is read again the next time something uses it. */
static void test_retry(void) {
    static const char *const files[] = {
        "flaky.ist",
        "(export x) (define x (first 1))",
        NULL,
    };
    struct modules modules = {.files = files};
    istle_context *context = istle_context_create(NULL);
    istle_set_module_reader(context, read_module, &modules);
    const char *source = "(use \"flaky\" x)";
    CHECK(istle_evaluate(context, "repl", source, strlen(source), NULL) == ISTLE_FAULT);
    CHECK(istle_evaluate(context, "repl", source, strlen(source), NULL) == ISTLE_FAULT);
    CHECK(modules.reads[0] == 2);
    istle_context_destroy(context);
}

/* Finds every package in packages/<name>, and refuses the one named none. */
static istle_status find_package(istle_context *context, const char *source, const char *package,
                                 const char *module, void *data, istle_value *path) {
    CHECK(strcmp(source, data) == 0);
    if (strcmp(package, "none") == 0) {
        return istle_fault(context, "no such package");
    }
    char text[128];
    snprintf(text, sizeof text, "packages/%s/%s.ist", package, module == NULL ? package : module);
    return istle_string(context, text, strlen(text), path);
}

/* Packages, which the owner of the context finds (ADR-090). */
static void test_packages(void) {
    static const char *const files[] = {
        "packages/shapes/shapes.ist",
        "(export area) (use \"parts/square\" square) (define area square)",
        "packages/shapes/parts/square.ist",
        "(export square) (define square (function (x) (* x x)))",
        NULL,
    };
    static const struct {
        const char *source;
        const char *expected;
    } cases[] = {
        {"(use (package shapes) area) (area 3)", "9"},
        {"(use (package shapes \"parts/square\") square) (square 2)", "4"},
        {"(use (package shapes))", "nil"},
        {"(use (package shapes) square)",
         "app/main.ist:1:1: use: module packages/shapes/shapes.ist does not export square"},
        {"(use (package none))", "app/main.ist:1:1: no such package"},
        {"(use (package))",
         "app/main.ist:1:1: use: expected (package name) or (package name \"path\")"},
        {"(use (package \"shapes\"))",
         "app/main.ist:1:1: use: expected (package name) or (package name \"path\")"},
        {"(use (package shapes parts))",
         "app/main.ist:1:1: use: expected (package name) or (package name \"path\")"},
        {"(use (package shapes \"a\" \"b\"))",
         "app/main.ist:1:1: use: expected (package name) or (package name \"path\")"},
        {"(use (packages shapes))",
         "app/main.ist:1:1: use: expected (package name) or (package name \"path\")"},
        {"(use (package shapes \"\"))",
         "app/main.ist:1:1: use: the path of a module cannot be empty or have a null byte"},
        {"(use ())", "app/main.ist:1:1: use: expected the name of a library, the path of a module "
                     "as a string, or a package"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct modules modules = {.files = files};
        istle_context *context = istle_context_create(NULL);
        istle_set_module_reader(context, read_module, &modules);
        char user[] = "app/main.ist";
        istle_set_package_finder(context, find_package, user);
        istle_value result;
        const char *actual;
        size_t length;
        if (istle_evaluate(context, user, cases[i].source, strlen(cases[i].source), &result) ==
            ISTLE_OK) {
            istle_get_string(context, istle_to_text(context, result), &actual, &length);
        } else {
            actual = istle_fault_message(context);
        }
        CHECK(strcmp(actual, cases[i].expected) == 0);
        istle_context_destroy(context);
    }
    CHECK(runs(files, "main.ist", "(use (package a))",
               "main.ist:1:1: use: there are no packages here"));
}

/* The form gives a path from the directory of the source that writes it (ADR-090). */
static void test_source_path(void) {
    static const char *const files[] = {
        "parts/m.ist",
        "(export own from-macro)\n(define own (function () (source-path \"a.css\")))\n"
        "(define from-macro (macro () (template (source-path \"../b.css\"))))",
        NULL,
    };
#define USE "(use \"parts/m\" own from-macro) "
    CHECK(runs(files, "main.ist", USE "[(own) (from-macro) (source-path \"c\")]",
               "[\"parts/a.css\" \"b.css\" \"c\"]"));
#undef USE
    CHECK(runs(files, "x/main.ist",
               "[(source-path \".\") (source-path \"..\") (source-path \"/a/../b\")]",
               "[\"x\" \".\" \"/b\"]"));
    CHECK(runs(files, "/x/main.ist", "(source-path \"y//z\")", "\"/x/y/z\""));
    CHECK(runs(files, "main.ist", "(quote (source-path \"a\"))", "(source-path \"a\")"));
    static const char expected[] = "main.ist:1:1: source-path: expected a path as a string";
    CHECK(runs(files, "main.ist", "(source-path)", expected));
    CHECK(runs(files, "main.ist", "(source-path \"\")", expected));
    CHECK(runs(files, "main.ist", "(source-path \"a\" \"b\")", expected));
    CHECK(runs(files, "main.ist", "(source-path 1)", expected));
    CHECK(runs(files, "main.ist", "(define m (macro () (list (quote source-path) \"a\")))\n(m)",
               "main.ist:2:1: in macro m: source-path: only a source can write it, not code that a "
               "macro puts together"));
}

/* Sources read as data, and faults at the places of what they have (ADR-090). */
static void test_read(void) {
    istle_context *context = istle_context_create(NULL);
    static const char source[] = "(table :a\n  [1 2])\n(first 1)";
    istle_value forms;
    istle_value *items;
    istle_value *elements;
    size_t count;
    CHECK(istle_read(context, "data", source, strlen(source), &forms) == ISTLE_OK);
    CHECK(istle_get_elements(context, forms, &count, &items) == ISTLE_OK && count == 2);
    CHECK(istle_type_of(items[0]) == ISTLE_LIST);
    CHECK(istle_fault_at(context, forms, 1, "bad") == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "data:3:1: bad") == 0);
    CHECK(istle_get_elements(context, items[0], &count, &elements) == ISTLE_OK && count == 3);
    istle_fault_at(context, elements[2], 1, "bad");
    CHECK(strcmp(istle_fault_message(context), "data:2:6: bad") == 0);
    istle_fault_at(context, elements[2], 2, "bad");
    CHECK(strcmp(istle_fault_message(context), "bad") == 0);
    istle_fault_at(context, items[0], 3, "bad");
    CHECK(strcmp(istle_fault_message(context), "bad") == 0);
    istle_free(elements);
    istle_free(items);
    CHECK(istle_read(context, "data", "", 0, &forms) == ISTLE_OK);
    CHECK(istle_read(context, "data", "(", 1, &forms) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "data:1:1: list is never closed") == 0);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_use);
    RUN(test_paths);
    RUN(test_once);
    RUN(test_names);
    RUN(test_faults);
    RUN(test_faults_on_purpose);
    RUN(test_retry);
    RUN(test_packages);
    RUN(test_source_path);
    RUN(test_read);
    return test_report("module");
}
