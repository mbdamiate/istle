#include "istle.h"
#include "test.h"

#include <stdlib.h>
#include <string.h>

/* Names that a library defines when something first uses one of them (ADR-062). */

istle_init istle_event_loop_init;
istle_init istle_standard_streams_init;
istle_init istle_networking_init;
istle_init istle_text_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_http_init;
istle_init istle_websockets_init;
istle_init istle_dates_init;
istle_init istle_command_line_init;
istle_init istle_terminal_init;

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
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

static bool faulted_with(istle_context *context, istle_status status, const char *message) {
    bool same =
        status == ISTLE_FAULT && strcmp(fault_line(istle_fault_message(context)), message) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", istle_fault_message(context));
    }
    return same;
}

/* --- A library whose names wait --- */

static const char *const names[] = {"twice", "unlike", "limit"};
enum { NAME_COUNT = sizeof names / sizeof names[0] };

static int definitions;  /* how many times define_names ran */
static int faults_first; /* how many of its next runs fault, after giving one name a value */

static istle_status define_names(istle_context *context) {
    static const char source[] =
        "(define twice \"Twice the number.\" (function (x) (let (all (append [x] x))"
        "  (+ (first all) (get all 1)))))"
        "(define unlike \"The other branch.\" (macro (condition a b)"
        "  (template (if (unquote condition) (unquote b) (unquote a)))))"
        "(define limit (loop (i 0) (if (= i 1000) i (again (+ i 1)))))";
    definitions++;
    if (faults_first > 0) {
        faults_first--;
        istle_evaluate(context, NULL, "(define twice 1)", strlen("(define twice 1)"), NULL);
        return istle_fault(context, "not yet");
    }
    return istle_evaluate(context, NULL, source, sizeof source - 1, NULL);
}

static istle_status init(istle_context *context) {
    if (istle_library_declare(context, "later", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, NAME_COUNT, names, define_names);
}

static istle_context *create(void) {
    istle_context *context = istle_context_create(NULL);
    definitions = 0;
    faults_first = 0;
    CHECK(istle_owner_load(context, init) == ISTLE_OK);
    CHECK(definitions == 0);
    return context;
}

static void test_first_use(void) {
    static const char *const uses[][2] = {
        {"(twice 4)", "8"},
        {"[limit limit]", "[1000 1000]"},
        {"(unlike false 1 (first 1))", "1"},
        {"((function (f) (f 3)) twice)", "6"},
        {"(documentation unlike)", "\"The other branch.\""},
        {"(documentation limit)", "nil"},
        {"(expand (quote (unlike a b c)))", "(if a c b)"},
        {"(define both (function (x) (unlike true x (twice x)))) (both 2)", "4"},
        {"(define ten (macro () (quote (twice 5)))) (ten)", "10"},
    };
    for (size_t i = 0; i < sizeof uses / sizeof uses[0]; i++) {
        istle_context *context = create();
        CHECK(gives(context, uses[i][0], uses[i][1]));
        CHECK(gives(context, "(twice limit)", "2000"));
        CHECK(definitions == 1);
        istle_context_destroy(context);
    }
}

/* What only looks like a use of the names does not define them. */
static void test_no_use(void) {
    istle_context *context = create();
    CHECK(gives(context, "(let (twice 1 limit 2) [twice limit])", "[1 2]"));
    CHECK(gives(context, "((function (unlike) (unlike 1)) (function (x) x))", "1"));
    CHECK(gives(context, "[(quote (twice limit)) :limit \"unlike\"]",
                "[(twice limit) :limit \"unlike\"]"));
    CHECK(gives(context, "(define own 1) (define own 2) own", "2"));
    CHECK(gives(context, "other", "t:1:1: undefined name: other"));
    CHECK(definitions == 0);
    istle_context_destroy(context);
}

/*
 * Code compiled before the library was loaded finds the names too, though it was expanded before.
 */
static void test_code_from_before(void) {
    static const char *const calls[][2] = {
        {"(call)", "8"},
        {"(value)", "1000"},
        {"(macro-call)",
         "t:1:112: unlike is a macro, and was not defined before the whole expression"},
        {"(macro-value)", "t:1:169: unlike is a macro, not a value"},
    };
    for (size_t i = 0; i < sizeof calls / sizeof calls[0]; i++) {
        istle_context *context = istle_context_create(NULL);
        CHECK(gives(context,
                    "(define call (function () (twice 4))) (define value (function () limit))"
                    " (define macro-call (function () (list (unlike 1 2 3))))"
                    " (define macro-value (function () (list unlike))) 1",
                    "1"));
        definitions = 0;
        CHECK(istle_owner_load(context, init) == ISTLE_OK && definitions == 0);
        CHECK(gives(context, calls[i][0], calls[i][1]));
        CHECK(definitions == 1);
        istle_context_destroy(context);
    }
}

/*
 * The library finds the names of the core and of other libraries as they were when it was loaded.
 */
static void test_definitions_of_the_program(void) {
    istle_context *context = create();
    CHECK(gives(context,
                "(define first (macro (x) 100)) (define append nil)"
                "[(unlike false 1 2) limit]",
                "[1 1000]"));
    CHECK(definitions == 1);
    istle_context_destroy(context);

    context = create();
    CHECK(gives(context, "(define twice 5) [twice limit]", "[5 1000]"));
    CHECK(gives(context, "(documentation twice)", "nil"));
    CHECK(definitions == 1);
    istle_context_destroy(context);

    context = create();
    CHECK(istle_global_define(context, "own", istle_integer(context, 1)) == ISTLE_OK);
    CHECK(definitions == 0);
    CHECK(istle_global_define(context, "limit", istle_integer(context, 7)) == ISTLE_OK);
    CHECK(definitions == 1);
    CHECK(gives(context, "[(twice 1) limit]", "[2 7]"));
    istle_context_destroy(context);
}

static istle_status redefining_init(istle_context *context) {
    if (istle_library_declare(context, "redefining", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_global_define(context, "own", istle_integer(context, 1)) != ISTLE_OK ||
        istle_global_define(context, "own", istle_integer(context, 2)) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    CHECK(definitions == 0); /* a name of its own is not one that others found */
    return istle_global_define(context, "limit", istle_integer(context, 3));
}

/* What was defined after a library was loaded is nothing that it could find. */
static istle_status last_init(istle_context *context) {
    if (istle_library_declare(context, "last", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_global_define(context, "last-name", istle_integer(context, 1));
}

static void test_definitions_of_libraries(void) {
    istle_context *context = create();
    CHECK(istle_owner_load(context, last_init) == ISTLE_OK);
    CHECK(gives(context, "(define last-name 2) last-name", "2"));
    CHECK(istle_owner_load(context, last_init) == ISTLE_OK);
    CHECK(istle_global_define(context, "last-name", istle_integer(context, 3)) == ISTLE_OK);
    CHECK(gives(context, "last-name", "2")); /* the program has its own */
    CHECK(definitions == 0);
    istle_context_destroy(context);

    context = create();
    CHECK(istle_owner_load(context, redefining_init) == ISTLE_OK);
    CHECK(definitions == 1);
    CHECK(gives(context, "[own limit (twice 1)]", "[2 3 2]"));
    istle_context_destroy(context);

    /* A name that has a value already is read by code that was compiled with it. */
    context = istle_context_create(NULL);
    CHECK(gives(context, "(define limit 1) (define read (function () limit)) (read)", "1"));
    definitions = 0;
    CHECK(istle_owner_load(context, init) == ISTLE_OK);
    CHECK(definitions == 1);
    CHECK(gives(context, "(read)", "1000"));
    istle_context_destroy(context);
}

static void test_from_c(void) {
    istle_context *context = create();
    istle_value value;
    int64_t limit = 0;
    CHECK(istle_global_get(context, "limit", &value) == ISTLE_OK);
    CHECK(istle_get_integer(context, value, &limit) == ISTLE_OK && limit == 1000);
    CHECK(faulted_with(context, istle_global_get(context, "unlike", &value),
                       "unlike is a macro, not a value"));
    istle_context_destroy(context);

    context = create();
    CHECK(istle_documentation_set(context, "limit", "A number.") == ISTLE_OK);
    CHECK(gives(context, "(documentation limit)", "\"A number.\""));
    istle_context_destroy(context);
}

/* --- Faults --- */

static void test_faults(void) {
    static const char *const uses[][2] = {
        {"(list\n (twice 1))", "t:2:2: not yet"},
        {"(list limit)", "t:1:7: not yet"},
        {"(list (unlike 1 2 3))", "t:1:7: not yet"},
    };
    for (size_t i = 0; i < sizeof uses / sizeof uses[0]; i++) {
        istle_context *context = create();
        faults_first = 1;
        CHECK(gives(context, uses[i][0], uses[i][1]));
        CHECK(gives(context, "[(twice 1) limit]", "[2 1000]")); /* runs it again */
        CHECK(definitions == 2);
        istle_context_destroy(context);
    }
}

static istle_status define_one(istle_context *context) {
    return istle_global_define(context, "twice", istle_nil(context));
}

static istle_status incomplete_init(istle_context *context) {
    if (istle_library_declare(context, "incomplete", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, NAME_COUNT, names, define_one);
}

static istle_status declare_again(istle_context *context) {
    return istle_library_declare(context, "again", ISTLE_ABI_VERSION);
}

static istle_status declaring_init(istle_context *context) {
    if (istle_library_declare(context, "declaring", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, NAME_COUNT, names, declare_again);
}

static istle_status silent(istle_context *context) {
    (void)context;
    return ISTLE_FAULT;
}

static istle_status silent_init(istle_context *context) {
    if (istle_library_declare(context, "silent", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, NAME_COUNT, names, silent);
}

static istle_status undeclared_init(istle_context *context) {
    return istle_names_define_later(context, NAME_COUNT, names, define_names);
}

static istle_status empty_init(istle_context *context) {
    if (istle_library_declare(context, "empty", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, 0, NULL, define_names);
}

static istle_status invalid_init(istle_context *context) {
    static const char *const invalid[] = {"fine", "a b"};
    if (istle_library_declare(context, "invalid", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, 2, invalid, define_names);
}

static istle_status failing_init(istle_context *context) {
    if (init(context) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_fault(context, "failed after all");
}

static void test_wrong_libraries(void) {
    static const struct {
        istle_init *init;
        const char *message; /* when it is loaded, or else when a name is used */
        bool loads;
    } wrong[] = {
        {incomplete_init, "t:1:1: library incomplete did not define unlike", true},
        {declaring_init, "t:1:1: library declaring was declared already", true},
        {silent_init, "t:1:1: library faulted without a message", true},
        {undeclared_init, "cannot define names later before istle_library_declare", false},
        {empty_init, "istle_names_define_later: expected at least one name", false},
        {invalid_init, "cannot define a value with the name: a b", false},
        {failing_init, "failed after all", false},
    };
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        istle_context *context = istle_context_create(NULL);
        istle_status status = istle_owner_load(context, wrong[i].init);
        if (wrong[i].loads) {
            CHECK(status == ISTLE_OK);
            CHECK(gives(context, "limit", wrong[i].message));
            CHECK(gives(context, "limit", wrong[i].message));
        } else {
            CHECK(faulted_with(context, status, wrong[i].message));
            CHECK(gives(context, "limit", "t:1:1: undefined name: limit"));
        }
        CHECK(gives(context, "(+ 1 2)", "3"));
        istle_context_destroy(context);
    }
}

/* --- Limits --- */

static void test_limits(void) {
    istle_context *context = create();
    istle_limit limit;
    /* The loop of a thousand turns that gives limit its value is not for the program to pay. */
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 3) == ISTLE_OK);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_NESTING, 1) == ISTLE_OK);
    CHECK(gives(context, "(+ limit 1)", "1001"));
    CHECK(definitions == 1);
    CHECK(gives(context, "(loop () (again))", "t:1:10: the limit of steps was reached"));
    istle_context_destroy(context);

    context = create();
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 1) == ISTLE_OK);
    CHECK(gives(context, "limit", "the limit of memory was reached"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 0) == ISTLE_OK);
    CHECK(definitions == 0);

    /* Whatever limit stops the library in the middle, the names are there once there is room. */
    int stopped = 0;
    for (int64_t memory = 1000; memory < 1 << 20; memory += 500) {
        istle_context_destroy(context);
        context = create();
        CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, memory) == ISTLE_OK);
        if (istle_evaluate(context, "t", "limit", strlen("limit"), NULL) == ISTLE_OK) {
            break;
        }
        CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_MEMORY);
        stopped += definitions > 0;
        CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 0) == ISTLE_OK);
        CHECK(gives(context, "[(twice 2) limit]", "[4 1000]"));
    }
    CHECK(stopped > 0);
    istle_context_destroy(context);
}

/* --- What is in progress when a name is used --- */

/* No other fiber runs meanwhile, and the errors that fibers lost come when they would have. */
static void test_fibers(void) {
    istle_context *context = create();
    CHECK(gives(context,
                "(define seen (cell 0))"
                "(define other (start (function () (set-cell seen 1))))"
                "(expand (quote (unlike a b c)))"
                "(define before (cell-value seen))"
                "(wait other) [before (cell-value seen)]",
                "[0 1]"));
    istle_context_destroy(context);
}

static istle_status read_module(istle_context *context, const char *path, void *data,
                                istle_value *source) {
    (void)path;
    const char *text = data;
    return istle_string(context, text, strlen(text), source);
}

static void test_modules(void) {
    static char using[] = "(export f) (define f (function (x) (unlike false (twice x) 0)))";
    static char defining[] = "(export limit) (define limit 1)";
    istle_context *context = create();
    istle_set_module_reader(context, read_module, using);
    CHECK(gives(context, "(use \"using\" f) (f limit)", "2000"));
    istle_context_destroy(context);

    /* A module can have a name of its own, but bringing it in would hide that of the library. */
    context = create();
    istle_set_module_reader(context, read_module, defining);
    CHECK(gives(context, "(use \"defining\" limit)", "t:1:1: use: limit is already defined"));
    CHECK(gives(context, "limit", "1000"));
    istle_context_destroy(context);
}

static void count_finding(istle_context *context, istle_finding finding, const char *message,
                          void *data) {
    (void)context, (void)finding;
    fprintf(stderr, "%s\n", message);
    ++*(int *)data;
}

static void find_name(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    if (strcmp(name->name, "unlike") == 0 && name->kind == ISTLE_NAME_BUILT_IN &&
        name->documentation != NULL && strcmp(name->documentation, "The other branch.") == 0) {
        ++*(int *)data;
    }
}

static void test_checks(void) {
    static const char source[] = "(define f (function (x) (unlike x (twice 1) limit))) (f 1)";
    int findings = 0;
    int found = 0;
    istle_context *context = create();
    CHECK(istle_check(context, "t", source, sizeof source - 1, count_finding, &findings) ==
          ISTLE_OK);
    CHECK(findings == 0 && definitions == 1);
    istle_context_destroy(context);

    context = create();
    CHECK(istle_global_names(context, find_name, &found) == ISTLE_OK && found == 1);
    istle_context_destroy(context);

    context = create();
    faults_first = 1;
    CHECK(faulted_with(context, istle_global_names(context, find_name, &found), "not yet"));
    faults_first = 1;
    CHECK(faulted_with(context,
                       istle_check_names(context, "t", source, sizeof source - 1, count_finding,
                                         find_name, &found),
                       "not yet"));
    istle_context_destroy(context);
}

/* --- The libraries of the project --- */

struct name_list {
    char *items[1024];
    size_t count;
};

static void keep_name(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    struct name_list *list = data;
    if (list->count < sizeof list->items / sizeof list->items[0]) {
        list->items[list->count] = istle_allocate(strlen(name->name) + 1);
        strcpy(list->items[list->count++], name->name);
    }
}

static istle_context *create_with_libraries(void) {
    static istle_init *const libraries[] = {
        istle_event_loop_init,   istle_standard_streams_init,
        istle_networking_init,   istle_text_init,
        istle_prelude_init,      istle_sequences_init,
        istle_http_init,         istle_dates_init,
        istle_command_line_init, istle_websockets_init,
        istle_terminal_init,
    };
    istle_context *context = istle_context_create(NULL);
    for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
        CHECK(istle_library_load(context, libraries[i]) == ISTLE_OK);
    }
    return context;
}

/* Every name that their sources define is among those that they list, or it would be missing. */
static void test_lists_are_complete(void) {
    struct name_list list = {.count = 0};
    istle_context *context = create_with_libraries();
    CHECK(istle_global_names(context, keep_name, &list) == ISTLE_OK);
    istle_context_destroy(context);
    CHECK(list.count > 100 && list.count < sizeof list.items / sizeof list.items[0]);
    for (size_t i = 0; i < list.count; i++) {
        char source[256];
        context = create_with_libraries();
        int library = (int)strcspn(list.items[i], "/");
        bool prefixed = library > 0 && list.items[i][library] == '/';
        snprintf(source, sizeof source, "%s%.*s%s(documentation %s)", prefixed ? "(use " : "",
                 prefixed ? library : 0, list.items[i], prefixed ? ") " : "", list.items[i]);
        if (istle_evaluate(context, "t", source, strlen(source), NULL) != ISTLE_OK) {
            CHECK(!"a name that a library defines is not in its list");
            fprintf(stderr, "%s: %s\n", list.items[i], istle_fault_message(context));
        }
        istle_context_destroy(context);
        istle_free(list.items[i]);
    }
}

int main(void) {
    RUN(test_first_use);
    RUN(test_no_use);
    RUN(test_code_from_before);
    RUN(test_definitions_of_the_program);
    RUN(test_definitions_of_libraries);
    RUN(test_from_c);
    RUN(test_faults);
    RUN(test_wrong_libraries);
    RUN(test_limits);
    RUN(test_fibers);
    RUN(test_modules);
    RUN(test_checks);
    RUN(test_lists_are_complete);
    return test_report("later");
}
