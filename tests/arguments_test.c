#include "all_libraries.h"
#include "internal.h"
#include "test.h"

#include <string.h>

/*
 * Covers how many arguments the functions in C of every library take (ADR-083): each one declares
 * it, and a wrong count gives the same message when the call runs and when istle_check finds it.
 */

enum { MOST_CALLS = 400 };

/* A call with a wrong count of arguments, and the message of its function. */
struct wrong_call {
    const char *name;
    size_t count;
    const char *fault;
};

static struct wrong_call calls[MOST_CALLS];
static size_t call_count;

static void add_call(const char *name, size_t count, const char *fault) {
    CHECK(call_count < MOST_CALLS);
    if (call_count < MOST_CALLS) {
        calls[call_count++] = (struct wrong_call){name, count, fault};
    }
}

static void find_calls(const istle_context *context) {
    call_count = 0;
    for (size_t i = 0; i < context->bucket_count; i++) {
        for (const struct symbol *symbol = context->buckets[i]; symbol != NULL;
             symbol = symbol->next) {
            if (!symbol->defined || !symbol->prefixed || symbol->macro ||
                symbol->global.type != ISTLE_FUNCTION) {
                continue;
            }
            const struct function *function = symbol->global.as.function;
            if (function->native == NULL && function->core == NULL) {
                continue;
            }
            const istle_arguments *arguments = function->arguments;
            if (arguments == NULL) {
                test_failures++;
                fprintf(stderr, "%s does not declare its arguments\n", symbol->name);
                continue;
            }
            CHECK(arguments->minimum <= arguments->maximum);
            if (arguments->minimum > 0) {
                add_call(symbol->name, arguments->minimum - 1, arguments->fault);
            }
            if (arguments->maximum != ISTLE_ANY_COUNT) {
                add_call(symbol->name, arguments->maximum + 1, arguments->fault);
            }
        }
    }
    CHECK(call_count > 150);
}

/* Writes the uses of every library, on the first line. */
static size_t write_uses(const istle_context *context, char *text, size_t size) {
    size_t length = 0;
    for (const struct library *library = context->libraries; library != NULL;
         library = library->next) {
        if (library->prefixes) {
            length += (size_t)snprintf(text + length, size - length, "(use %s) ", library->name);
        }
    }
    length += (size_t)snprintf(text + length, size - length, "\n");
    return length;
}

/* Writes a call of the function under the name, on a line of its own. */
static size_t write_call(const struct wrong_call *call, const char *name, char *text, size_t size) {
    size_t length = (size_t)snprintf(text, size, "(%s", name);
    for (size_t i = 0; i < call->count; i++) {
        length += (size_t)snprintf(text + length, size - length, " nil");
    }
    return length + (size_t)snprintf(text + length, size - length, ")\n");
}

static bool faults(istle_context *context, const char *source, const char *place,
                   const struct wrong_call *call) {
    char expected[256];
    istle_value result;
    snprintf(expected, sizeof expected, "t:%s: %s", place, call->fault);
    CHECK(istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_FAULT);
    bool same = strcmp(fault_line(istle_fault_message(context)), expected) == 0;
    if (!same) {
        fprintf(stderr, "%s: got %s\n", expected, istle_fault_message(context));
    }
    return same;
}

/* A wrong count faults before the function runs, which would read arguments that are not there. */
static void test_running(void) {
    istle_context *context = istle_context_create(NULL);
    load_all_libraries(context);
    find_calls(context);
    static char source[4096];
    size_t uses = write_uses(context, source, sizeof source);
    for (size_t i = 0; i < call_count; i++) {
        istle_scope scope = istle_scope_open(context);
        write_call(&calls[i], calls[i].name, source + uses, sizeof source - uses);
        CHECK(faults(context, source, "2:1", &calls[i]));
        /* Through a value, when the compiler does not know the function. */
        size_t length = uses;
        length += (size_t)snprintf(source + length, sizeof source - length, "(let (f %s)\n",
                                   calls[i].name);
        length += write_call(&calls[i], "f", source + length, sizeof source - length);
        snprintf(source + length, sizeof source - length, ")");
        CHECK(faults(context, source, "3:1", &calls[i]));
        istle_scope_close(context, scope);
    }
    istle_context_destroy(context);
}

static size_t found_count;

static void compare(istle_context *context, istle_finding finding, const char *message,
                    void *data) {
    (void)context;
    (void)data;
    char expected[256];
    CHECK(finding == ISTLE_PROBLEM && found_count < call_count);
    if (found_count < call_count) {
        snprintf(expected, sizeof expected, "t:%zu:1: %s", found_count + 2,
                 calls[found_count].fault);
        bool same = strcmp(fault_line(message), expected) == 0;
        CHECK(same);
        if (!same) {
            fprintf(stderr, "%s: found %s\n", expected, message);
        }
    }
    found_count++;
}

static void test_checking(void) {
    enum { SIZE = 1 << 16 };
    static char source[SIZE];
    istle_context *context = istle_context_create(NULL);
    load_all_libraries(context);
    find_calls(context);
    size_t length = write_uses(context, source, SIZE);
    for (size_t i = 0; i < call_count; i++) {
        length += write_call(&calls[i], calls[i].name, source + length, SIZE - length);
    }
    CHECK(length < SIZE - 1);
    CHECK(istle_check(context, "t", source, length, compare, NULL) == ISTLE_OK);
    CHECK(found_count == call_count);
    istle_context_destroy(context);
}

/* Two functions that take the same counts, one on handles and one on values. */
static istle_status on_handles(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    (void)arguments;
    *result = istle_integer(context, (int64_t)count);
    return ISTLE_OK;
}

static istle_status on_values(istle_context *context, size_t count, struct value *arguments,
                              struct value *result) {
    (void)context;
    (void)arguments;
    *result = core_integer((int64_t)count);
    return ISTLE_OK;
}

static istle_status init(istle_context *context) {
    static const istle_definition handles = {
        "handles", on_handles, {1, 2, "handles: expected one or two"}, "On handles."};
    static const struct core_definition values = {
        "values", on_values, {1, 2, "values: expected one or two"}, NULL};
    CHECK(istle_functions_register(context, 1, &handles) == ISTLE_FAULT); /* before its name */
    CHECK(core_functions_register(context, 1, &values) == ISTLE_FAULT);
    if (istle_library_declare(context, "test") != ISTLE_OK ||
        istle_functions_register(context, 1, &handles) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return core_functions_register(context, 1, &values);
}

static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result = NULL;
    const char *text = "";
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &text, &length);
    } else {
        text = fault_line(istle_fault_message(context));
    }
    bool same = strcmp(text, expected) == 0;
    if (!same) {
        fprintf(stderr, "%s: got %s, expected %s\n", source, text, expected);
    }
    istle_scope_close(context, scope);
    return same;
}

static void test_right_counts(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_owner_load(context, init) == ISTLE_OK);
    CHECK(gives(context, "[(handles 1) (handles 1 2) (values 1) (values 1 2)]", "[1 2 1 2]"));
    CHECK(gives(context, "(let (f values) [(f 1) (f 1 2)])", "[1 2]"));
    CHECK(gives(context, "(values 1 2 3)", "t:1:1: values: expected one or two"));
    /* The arguments are evaluated first, so their faults come first. */
    CHECK(gives(context, "(values 1 2 (missing))", "t:1:14: undefined name: missing"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_running);
    RUN(test_checking);
    RUN(test_right_counts);
    return test_report("arguments");
}
