#include "internal.h"
#include "test.h"

#include <string.h>

istle_init istle_prelude_init;

/*
 * Covers the names of libraries (ADR-073), in core/api.c and core/module.c, with small libraries.
 */

static istle_status give_two(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    (void)count;
    (void)arguments;
    *result = istle_integer(context, 2);
    return ISTLE_OK;
}

static istle_status define_source(istle_context *context, const char *name, const char *source) {
    return istle_evaluate(context, name, source, strlen(source), NULL);
}

/* Some names in C and some in Istle, which call each other by either name. */
static istle_status shapes_init(istle_context *context) {
    static const char source[] =
        "(define double \"Twice.\" (function (x) (* (shapes/two) x)))\n"
        "(define area (function (side) (reduce + 0 [(double side) (shapes/double side)])))\n"
        "(define when-large (macro (x form) (template (if (< 9 (shapes/area (unquote x)))\n"
        "  (unquote form) nil))))";
    if (istle_library_declare(context, "shapes", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "two", give_two) != ISTLE_OK ||
        istle_global_define(context, "sides", istle_integer(context, 4)) != ISTLE_OK ||
        istle_documentation_set(context, "sides", "Of a square.") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return define_source(context, "shapes.ist", source);
}

/* Has names that the other one has too, and calls that one. */
static istle_status solids_init(istle_context *context) {
    static const char source[] = "(use shapes area)\n"
                                 "(define volume (function (side) (* side (area side))))\n"
                                 "(define sides 6)";
    if (istle_library_declare(context, "solids", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_library_require(context, "shapes") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return define_source(context, "solids.ist", source);
}

/* Can do without a library that is not there. */
static istle_status optional_init(istle_context *context) {
    return istle_library_declare(context, "optional", ISTLE_ABI_VERSION) != ISTLE_OK
               ? ISTLE_FAULT
               : define_source(context, "optional.ist",
                               "(use absent) (define try-it (function () (absent/name 1)))");
}

static istle_status program_init(istle_context *context) {
    return istle_library_declare(context, "program", ISTLE_ABI_VERSION) != ISTLE_OK
               ? ISTLE_FAULT
               : istle_global_define(context, "arguments", istle_integer(context, 7));
}

static istle_status read_module(istle_context *context, const char *path, void *data,
                                istle_value *source) {
    (void)path;
    const char *text = data;
    *source = istle_buffer(context, text, strlen(text));
    return ISTLE_OK;
}

static istle_context *create(const char *module) {
    istle_context *context = istle_context_create(NULL);
    istle_set_module_reader(context, read_module, (void *)module);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_library_load(context, shapes_init) == ISTLE_OK);
    CHECK(istle_library_load(context, solids_init) == ISTLE_OK);
    CHECK(istle_library_load(context, optional_init) == ISTLE_OK);
    CHECK(istle_owner_load(context, program_init) == ISTLE_OK);
    return context;
}

static bool gives(istle_context *context, const char *source, const char *expected) {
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
        fprintf(stderr, "%s\ngot: %s\n", source, actual);
    }
    return same;
}

/* The same, in a new context where a module has the other source. */
static bool runs(const char *module, const char *source, const char *expected) {
    istle_context *context = create(module);
    bool same = gives(context, source, expected);
    CHECK(context->depth == 0);
    istle_context_destroy(context);
    return same;
}

static void test_whole_names(void) {
    CHECK(runs("", "(use shapes) [(shapes/two) shapes/sides (shapes/area 3)]", "[2 4 12]"));
    CHECK(runs("", "(use shapes) (use solids) [shapes/sides solids/sides (solids/volume 2)]",
               "[4 6 16]"));
    CHECK(runs("", "(use shapes) [(shapes/when-large 1 :a) (shapes/when-large 3 :a)]", "[nil :a]"));
    CHECK(runs("", "(use shapes) [(documentation shapes/double) (documentation shapes/sides)]",
               "[\"Twice.\" \"Of a square.\"]"));
    /* What the owner defines has no prefix. */
    CHECK(runs("", "arguments", "7"));
    CHECK(runs("", "program/arguments", "t:1:1: undefined name: program/arguments"));
    /* The short name is free. */
    CHECK(runs("", "(use shapes) area", "t:1:14: undefined name: area"));
    CHECK(runs("", "(use shapes) (define area 5) [area (shapes/area 3)]", "[5 12]"));
}

static void test_without_use(void) {
    CHECK(runs("", "1\n(list (shapes/area 3))", "t:2:8: shapes/area needs (use shapes) before it"));
    CHECK(runs("", "(function () shapes/sides)",
               "t:1:14: shapes/sides needs (use shapes) before it"));
    CHECK(runs("", "[1 shapes/sides]", "t:1:4: shapes/sides needs (use shapes) before it"));
    CHECK(
        runs("", "shapes/sides (use shapes)", "t:1:1: shapes/sides needs (use shapes) before it"));
    /* Quoted, it is data. */
    CHECK(runs("", "(quote shapes/sides)", "shapes/sides"));
    /* A name that the library does not have. */
    CHECK(runs("", "(use shapes) (shapes/none)", "t:1:15: undefined name: shapes/none"));
    /* Each file has its own uses, and so has the code of a macro. */
    CHECK(runs("(export f) (define f (function () (shapes/two)))", "(use shapes) (use \"m\" f)",
               "m.ist:1:36: shapes/two needs (use shapes) before it"));
    CHECK(runs("(export f) (use shapes) (define f (function () (shapes/two)))", "(use \"m\" f) (f)",
               "2"));
    CHECK(runs("(export f) (use shapes) (define f (function () (shapes/two)))",
               "(use \"m\" f) (shapes/two)", "t:1:14: shapes/two needs (use shapes) before it"));
    CHECK(runs("(export m) (use shapes) (define m (macro () (template (shapes/two))))",
               "(use \"m\" m) (m)", "2"));
}

static void test_short_names(void) {
    CHECK(runs("", "(use shapes area sides) [(area 3) sides (shapes/area 3)]", "[12 4 12]"));
    CHECK(runs("", "(use shapes when-large) (when-large 3 :a)", ":a"));
    CHECK(runs("", "(use shapes double) (documentation double)", "\"Twice.\""));
    CHECK(runs("(export f) (use shapes area) (define f (function () (area 3)))",
               "(use \"m\" f) (f)", "12"));
    CHECK(runs("(export area) (use shapes area)", "(use \"m\" area)",
               "t:1:1: module m.ist exports area, which it brought in with use"));
    CHECK(runs("", "(use shapes none)", "t:1:1: use: library shapes does not have none"));
    CHECK(runs("", "(use nothing)", "t:1:1: use: there is no library nothing"));
    CHECK(runs("", "(use shapes 1)", "t:1:1: use: expected names, got an integer"));
    CHECK(runs("", "(define area 1) (use shapes area)", "t:1:17: use: area is already defined"));
    CHECK(
        runs("", "(use shapes sides) (use solids sides)", "t:1:20: use: sides is already defined"));
    /* The same one again does nothing, as in a REPL. */
    CHECK(runs("", "(use shapes sides) (use shapes sides) sides", "4"));
}

/* What a program or a module defines is for its own code: libraries keep what they had. */
static void test_definitions(void) {
    static const char redefined[] = "(define reduce (function (x) x))";
    char module[256];
    CHECK(runs("", "(use shapes) (define reduce (function (x) x)) [(reduce 1) (shapes/area 3)]",
               "[1 12]"));
    snprintf(module, sizeof module, "(export f) %s (define f (function () (reduce 5)))", redefined);
    CHECK(runs(module, "(use \"m\" f) [(f) (reduce + 0 [1 2])]", "[5 3]"));
    istle_context *context = create("");
    CHECK(gives(context, redefined, "<function>"));
    CHECK(gives(context, "(use shapes) [(reduce 1) (shapes/area 3)]", "[1 12]"));
    CHECK(gives(context, "(define arguments 8) arguments", "8"));
    /* A definition that faults leaves the name as it was, and can come again. */
    CHECK(gives(context, "(define first (missing))", "t:1:16: undefined name: missing"));
    CHECK(gives(context, "(first [1 2])", "1"));
    CHECK(gives(context, "(define first (list first))", "t:1:21: undefined name: first"));
    CHECK(gives(context,
                "(define whole first) (define first (function (x) [(whole x)])) (first [3])",
                "[3]"));
    istle_value arguments;
    int64_t integer = 0;
    CHECK(istle_global_get(context, "arguments", &arguments) == ISTLE_OK &&
          istle_get_integer(context, arguments, &integer) == ISTLE_OK && integer == 7);
    istle_context_destroy(context);

    CHECK(runs("", "(use shapes) (define shapes/area 1)",
               "t:1:14: define: a program can only define its own names, not shapes/area"));
    /* A name that the library lacks could be one of its own later. */
    CHECK(runs("", "(define shapes/none 1)",
               "t:1:1: define: a program can only define its own names, not shapes/none"));
    CHECK(runs("(define shapes/none 1)", "(use \"m\")",
               "m.ist:1:1: define: a module can only define its own names, not shapes/none"));
    CHECK(runs("", "(define other/name 1) other/name", "1"));
    CHECK(runs("(use shapes) (define shapes/area 1)", "(use \"m\")",
               "m.ist:1:14: define: a module can only define its own names, not shapes/area"));
}

/* --- What a library cannot do --- */

static istle_status slash_init(istle_context *context) {
    return istle_library_declare(context, "a/b", ISTLE_ABI_VERSION);
}

static istle_status old_init(istle_context *context) {
    return istle_library_declare(context, "old", 3);
}

static istle_status nested_init(istle_context *context) {
    return istle_library_declare(context, "nested", ISTLE_ABI_VERSION) != ISTLE_OK
               ? ISTLE_FAULT
               : define_source(context, "nested.ist", "(do (define hidden 1))");
}

static istle_status intruding_init(istle_context *context) {
    return istle_library_declare(context, "intruding", ISTLE_ABI_VERSION) != ISTLE_OK
               ? ISTLE_FAULT
               : define_source(context, "intruding.ist", "(define shapes/area 1)");
}

static istle_status careless_init(istle_context *context) {
    return istle_library_declare(context, "careless", ISTLE_ABI_VERSION) != ISTLE_OK
               ? ISTLE_FAULT
               : define_source(context, "careless.ist", "(define f (function () (shapes/two)))");
}

static void test_libraries(void) {
    static const struct {
        istle_init *init;
        const char *message;
    } wrong[] = {
        {slash_init, "a library cannot have the name: a/b"},
        {old_init, "library old was built for ABI 3, but this is ABI 4"},
        {nested_init,
         "nested.ist:1:5: define: a library can only define its own names, not hidden"},
        {intruding_init,
         "intruding.ist:1:1: define: a library can only define its own names, not shapes/area"},
        {careless_init, "careless.ist:1:25: shapes/two needs (use shapes) before it"},
    };
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        istle_context *context = create("");
        CHECK(istle_library_load(context, wrong[i].init) == ISTLE_FAULT);
        const char *message = fault_line(istle_fault_message(context));
        bool same = strcmp(message, wrong[i].message) == 0;
        CHECK(same);
        if (!same) {
            fprintf(stderr, "got: %s\n", message);
        }
        istle_context_destroy(context);
    }
    /* Only a call of the library that is not there faults. */
    CHECK(runs("", "(use optional) (optional/try-it)",
               "optional.ist:1:43: undefined name: absent/name"));
}

/* --- istle_check and istle_lint --- */

static char found[1024];

static void collect(istle_context *context, istle_finding finding, const char *message,
                    void *data) {
    (void)context;
    (void)data;
    size_t used = strlen(found);
    int written = snprintf(found + used, sizeof found - used, "%s%c %s", used == 0 ? "" : "\n",
                           finding == ISTLE_WARNING ? 'W' : 'P', fault_line(message));
    CHECK(written >= 0 && (size_t)written < sizeof found - used);
}

static bool finds(const char *source, const char *problems, const char *warnings) {
    istle_context *context = create("");
    found[0] = '\0';
    CHECK(istle_check(context, "t", source, strlen(source), collect, NULL) == ISTLE_OK);
    bool same = strcmp(found, problems) == 0;
    if (!same) {
        fprintf(stderr, "%s\nfound: %s\n", source, found);
    }
    found[0] = '\0';
    CHECK(istle_lint(context, "t", source, strlen(source), collect, NULL) == ISTLE_OK);
    size_t skipped = strlen(problems);
    const char *rest = strncmp(found, problems, skipped) == 0 ? found + skipped : found;
    rest += rest[0] == '\n';
    if (strcmp(rest, warnings) != 0) {
        fprintf(stderr, "%s\nlinted: %s\n", source, found);
        same = false;
    }
    /* Neither leaves a use for the code that comes later. */
    CHECK(gives(context, "(shapes/two)", "t:1:2: shapes/two needs (use shapes) before it"));
    istle_context_destroy(context);
    return same;
}

static void test_checks(void) {
    CHECK(finds("(use shapes area) [(area 1) (shapes/two)]", "", ""));
    /* Each library shows once. */
    CHECK(finds("(shapes/two) (shapes/two) (solids/volume 1)",
                "P t:1:2: shapes/two needs (use shapes) before it\n"
                "P t:1:28: solids/volume needs (use solids) before it",
                ""));
    CHECK(finds("(use shapes) (shapes/area 1 2)",
                "P t:1:14: shapes/area: expected 1 argument, got 2", ""));
    CHECK(finds("(use shapes area) (area 1 2)", "P t:1:19: area: expected 1 argument, got 2", ""));
    CHECK(finds("(use nothing)", "P t:1:1: use: there is no library nothing", ""));
    CHECK(finds("(use shapes none)", "P t:1:1: use: library shapes does not have none",
                "W t:1:6: unused library: shapes"));
    CHECK(finds("(use shapes)", "", "W t:1:6: unused library: shapes"));
    CHECK(finds("(use shapes area sides) sides", "", "W t:1:13: unused name: area"));
}

int main(void) {
    RUN(test_whole_names);
    RUN(test_without_use);
    RUN(test_short_names);
    RUN(test_definitions);
    RUN(test_libraries);
    RUN(test_checks);
    return test_report("library_names");
}
