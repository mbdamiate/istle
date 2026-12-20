#include "istle.h"
#include "test.h"

#include <string.h>

/* Covers plugins/http/: what it needs, what it defines and its faults. */

istle_init istle_event_loop_init;
istle_init istle_networking_init;
istle_init istle_text_init;
istle_init istle_prelude_init;
istle_init istle_http_init;

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = istle_fault_message(context);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    istle_scope_close(context, scope);
    return same;
}

static istle_context *create_context(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_event_loop_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_networking_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_text_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_http_init) == ISTLE_OK);
    return context;
}

static void test_needs_networking(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_text_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_http_init) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context),
                 "plugin http needs networking, which is not loaded") == 0);
    istle_context_destroy(context);
}

/* Only the two functions become global names. */
static void test_names(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "[(type-of serve-http) (type-of request-http)]", "[:function :function]"));
    CHECK(gives(context, "read-until", "t:1:1: undefined name: read-until"));
    CHECK(gives(context, "parse-headers", "t:1:1: undefined name: parse-headers"));
    istle_context_destroy(context);
}

/* Wrong arguments are faults that point to the program. */
static void test_faults(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(request-http (table))",
                "t:1:1: string: expected a string or a buffer, got nil"));
    CHECK(gives(context, "(serve-http 1 (function (request) nil))",
                "t:1:1: accept: expected a resource of the type listener, got an integer"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_needs_networking);
    RUN(test_names);
    RUN(test_faults);
    return test_report("http");
}
