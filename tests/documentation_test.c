#include "internal.h"
#include "test.h"

#include <string.h>

/* Covers core/documentation.c (ADR-050), with modules read from memory. */

static const char *const *modules; /* pairs of a path and its source, ending with NULL */

static istle_status read_module(istle_context *context, const char *path, void *data,
                                istle_value *source) {
    (void)data;
    for (size_t i = 0; modules != NULL && modules[2 * i] != NULL; i++) {
        if (strcmp(modules[2 * i], path) == 0) {
            *source = istle_buffer(context, modules[2 * i + 1], strlen(modules[2 * i + 1]));
            return ISTLE_OK;
        }
    }
    return istle_fault(context, "no such module");
}

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives_in(istle_context *context, const char *source, const char *expected) {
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
    return same;
}

static bool gives(const char *source, const char *expected) {
    istle_context *context = istle_context_create(NULL);
    istle_set_module_reader(context, read_module, NULL);
    bool same = gives_in(context, source, expected);
    istle_context_destroy(context);
    return same;
}

static void test_define(void) {
    CHECK(gives("(define x \"A number.\" 1)", "1"));
    CHECK(gives("(define x \"A number.\" 1) (documentation x)", "\"A number.\""));
    CHECK(gives("(define f \"Adds.\" (function (a) (+ a 1))) (list (f 1) (documentation f))",
                "(2 \"Adds.\")"));
    CHECK(gives("(define m \"Gives code.\" (macro (a) a)) (list (m 1) (documentation m))",
                "(1 \"Gives code.\")"));
    CHECK(gives("(do (define x \"A number.\" 1) (documentation x))", "\"A number.\""));
    /* Without a text, a string is the value, as always. */
    CHECK(gives("(define x \"A number.\") (list x (documentation x))", "(\"A number.\" nil)"));
    CHECK(gives("(define x \"\" 1) (documentation x)", "\"\""));
    /* It is about the global name, which a local one does not hide it from. */
    CHECK(gives("(define x \"A number.\" 1) ((function () (documentation x)))", "\"A number.\""));
}

static void test_refused(void) {
    CHECK(gives("(define x 1 2)",
                "t:1:1: define: the documentation must be a string, not an integer"));
    CHECK(gives("(define x (string \"a\") 2)",
                "t:1:1: define: the documentation must be a string, not a list"));
    CHECK(gives("(define x \"a\" 1 2)", "t:1:1: define: expected a name and a value"));
    CHECK(gives("(define if \"a\" 1)", "t:1:1: if is a special form and cannot be redefined"));
    CHECK(gives("(define f \"a\" (macro 1))", "t:1:1: macro: expected a list of parameters"));
    CHECK(gives("(let () (define x \"a\" 1))",
                "t:1:9: define: only allowed outside function and let"));
    CHECK(gives("(define documentation 1)",
                "t:1:1: documentation is a special form and cannot be redefined"));
    CHECK(gives("documentation", "t:1:1: documentation is a special form, not a value"));
    CHECK(gives("(documentation)", "t:1:1: documentation: expected a name"));
    CHECK(gives("(documentation 1)", "t:1:1: documentation: expected a name"));
    CHECK(gives("(documentation first rest)", "t:1:1: documentation: expected a name"));
    CHECK(gives("(documentation missing)", "t:1:1: undefined name: missing"));
    CHECK(gives("(let (x 1) (documentation x))",
                "t:1:12: documentation: x is a local name, which has none"));
    CHECK(gives("((function (first) (documentation first)) 1)",
                "t:1:20: documentation: first is a local name, which has none"));
}

static void test_defining_again(void) {
    CHECK(gives("(define x \"One.\" 1) (define x 2) (documentation x)", "nil"));
    CHECK(gives("(define x \"One.\" 1) (define x \"Two.\" 2) (documentation x)", "\"Two.\""));
    CHECK(
        gives("(define x \"One.\" (macro () 1)) (define x (macro () 2)) (documentation x)", "nil"));
    /* A value that faults changes nothing. */
    istle_context *context = istle_context_create(NULL);
    CHECK(gives_in(context, "(define x \"One.\" 1)", "1"));
    CHECK(gives_in(context, "(define x \"Two.\" (missing))", "t:1:19: undefined name: missing"));
    CHECK(gives_in(context, "(documentation x)", "\"One.\""));
    istle_context_destroy(context);
}

static void test_indentation(void) {
    CHECK(gives("(define x \"One.\n  Two.\n  Three.\" 1) (documentation x)",
                "\"One.\\nTwo.\\nThree.\""));
    CHECK(gives("(define x \"  One.\n    Two.\n  Three.\" 1) (documentation x)",
                "\"  One.\\n  Two.\\nThree.\""));
    /* Blank lines do not count, and lose what they have of it. */
    CHECK(gives("(define x \"One.\n\n   Two.\n \n   Three.\n  \" 1) (documentation x)",
                "\"One.\\n\\nTwo.\\n\\nThree.\\n\""));
    CHECK(gives("(define x \"One.\n  Two.\nThree.\" 1) (documentation x)",
                "\"One.\\n  Two.\\nThree.\""));
    CHECK(gives("(define x \"One.\n\" 1) (documentation x)", "\"One.\\n\""));
}

static void test_macros(void) {
    CHECK(gives("(define define-one (macro (name text)"
                "  (template (define (unquote name) (unquote text) 1))))"
                "(define-one x \"One.\") (documentation x)",
                "\"One.\""));
    CHECK(gives("(define text-of-name (macro (name) (template (documentation (unquote name)))))"
                "(text-of-name first)",
                "\"`(first sequence)`: the first element of a list or a vector, or `nil` if it is "
                "empty.\""));
    /* The text is what the macro gives, and not a form that gives it later. */
    CHECK(gives("(define define-one (macro (name text)"
                "  (template (define (unquote name) (string (unquote text)) 1))))\n"
                "(define-one x \"One.\")",
                "t:2:1: in macro define-one: define: the documentation must be a string, not a "
                "list"));
}

static void test_modules(void) {
    static const char *const files[] = {
        "shapes.ist",
        "(export area twice own)\n"
        "(define area \"The area.\" (function (side) (* side side)))\n"
        "(define twice \"Twice.\" (macro (form) (template (* 2 (unquote form)))))\n"
        "(define hidden \"Not seen outside.\" 1)\n"
        "(define own (function () [(documentation hidden) (documentation first)]))\n",
        NULL,
    };
    modules = files;
    CHECK(gives("(use \"shapes\" area twice) (list (documentation area) (documentation twice))",
                "(\"The area.\" \"Twice.\")"));
    CHECK(gives("(use \"shapes\" own) (get (own) 0)", "\"Not seen outside.\""));
    CHECK(gives("(use \"shapes\" own) (documentation own)", "nil"));
    CHECK(gives("(use \"shapes\" own) (documentation hidden)", "t:1:20: undefined name: hidden"));
    modules = NULL;
}

/* Every special form and every function of the core that a program can write. */
static void test_built_ins(void) {
    istle_context *context = istle_context_create(NULL);
    size_t count = 0;
    for (size_t i = 0; i < context->bucket_count; i++) {
        for (const struct symbol *symbol = context->buckets[i]; symbol != NULL;
             symbol = symbol->next) {
            if ((symbol->defined || symbol->special != NOT_SPECIAL) &&
                strchr(symbol->name, '.') == NULL) {
                count++;
                if (symbol->documentation == NULL) {
                    fprintf(stderr, "no documentation: %s\n", symbol->name);
                }
                CHECK(symbol->documentation != NULL);
            } else {
                CHECK(symbol->documentation == NULL);
            }
        }
    }
    CHECK(count > 60);
    CHECK(gives_in(context, "(= (type-of (documentation if)) :string)", "true"));
    CHECK(gives_in(context, "(define first 1) (documentation first)", "nil"));
    istle_context_destroy(context);
}

static void test_api(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_documentation_set(context, "x", "One.") == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "cannot document x, which has no value") == 0);
    CHECK(istle_documentation_set(context, "if", "One.") == ISTLE_FAULT);
    CHECK(istle_global_define(context, "x", istle_integer(context, 1)) == ISTLE_OK);
    CHECK(istle_documentation_set(context, "x", "One.\n  Two.") == ISTLE_OK);
    CHECK(gives_in(context, "(documentation x)", "\"One.\\nTwo.\""));
    CHECK(istle_documentation_set(context, "x", "\xff") == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "the documentation of x is not valid UTF-8") == 0);
    CHECK(gives_in(context, "(documentation x)", "\"One.\\nTwo.\""));
    CHECK(istle_documentation_set(context, "x", "Again.") == ISTLE_OK);
    CHECK(gives_in(context, "(documentation x)", "\"Again.\""));
    CHECK(istle_global_define(context, "x", istle_integer(context, 2)) == ISTLE_OK);
    CHECK(gives_in(context, "(documentation x)", "nil"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_define);
    RUN(test_refused);
    RUN(test_defining_again);
    RUN(test_indentation);
    RUN(test_macros);
    RUN(test_modules);
    RUN(test_built_ins);
    RUN(test_api);
    return test_report("documentation");
}
