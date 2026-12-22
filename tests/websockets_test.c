#include "istle.h"
#include "test.h"

#include <string.h>

/* Covers plugins/websockets/: what it needs, what it defines, its faults and the limits of a
 * context. The conversations are in tests/lang/websockets.ist. */

istle_init istle_event_loop_init;
istle_init istle_networking_init;
istle_init istle_text_init;
istle_init istle_prelude_init;
istle_init istle_http_init;
istle_init istle_websockets_init;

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
    CHECK(istle_plugin_load(context, istle_websockets_init) == ISTLE_OK);
    return context;
}

static void test_needs_http(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_text_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_websockets_init) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context),
                 "plugin websockets needs http, which is not loaded") == 0);
    istle_context_destroy(context);
}

/* Only the functions of the plugin become global names, and none of them gives SHA-1. */
static void test_names(void) {
    istle_context *context = create_context();
    CHECK(
        gives(context,
              "[(type-of open-websocket) (type-of accept-websocket) (type-of send-message)"
              " (type-of receive-message) (type-of close-websocket) (type-of websocket-protocol)]",
              "[:function :function :function :function :function :function]"));
    CHECK(gives(context, "answer-key", "t:1:1: undefined name: answer-key"));
    CHECK(gives(context, "new-key", "t:1:1: undefined name: new-key"));
    CHECK(gives(context, "create-websocket", "t:1:1: undefined name: create-websocket"));
    istle_context_destroy(context);
}

/* Wrong arguments are faults that point to the program. */
static void test_faults(void) {
    istle_context *context = create_context();
    static const char *const cases[][2] = {
        {"(open-websocket 1)", "t:1:1: position-of: expected a string or a buffer"},
        {"(open-websocket \"ws://x\" (table :message-limit -1))",
         "t:1:1: open-websocket: the :message-limit must be an integer from zero on"},
        {"(open-websocket \"ws://x\" (table :protocols [\"a b\"]))",
         "t:1:1: open-websocket: the :protocols must be a vector of names of protocols"},
        {"(open-websocket \"ws://x\" (table :protocols \"a\"))",
         "t:1:1: open-websocket: the :protocols must be a vector of names of protocols"},
        {"(accept-websocket (table :headers (table)) nil (table :origins \"a\"))",
         "t:1:1: accept-websocket: the :origins must be :any or a vector of origins"},
        {"(send-message 1 \"a\")",
         "t:1:1: send-message: expected a resource of the type websocket, got an integer"},
        {"(send-message)", "t:1:1: send-message: expected a websocket and a message"},
        {"(receive-message nil)",
         "t:1:1: receive-message: expected a resource of the type websocket, got nil"},
        {"(receive-message)", "t:1:1: receive-message: expected a websocket"},
        {"(close-websocket)",
         "t:1:1: close-websocket: expected a websocket and, optionally, a code and a reason"},
        {"(close-websocket nil)",
         "t:1:1: close-websocket: expected a resource of the type websocket, got nil"},
        {"(websocket-protocol)", "t:1:1: websocket-protocol: expected a websocket"},
        {"(websocket-protocol nil)",
         "t:1:1: websocket-protocol: expected a resource of the type websocket, got nil"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        CHECK(gives(context, cases[i][0], cases[i][1]));
    }
    istle_context_destroy(context);
}

static const char conversation[] =
    "(define listener (listen \"127.0.0.1\" 0 5000))"
    "(define server"
    "  (start serve-http listener"
    "         (function (request)"
    "           (accept-websocket request"
    "             (function (websocket)"
    "               (loop ()"
    "                 (let (message (try (receive-message websocket)))"
    "                   (if message (do (try (send-message websocket message)) (again)) nil))))))))"
    "(define websocket"
    "  (open-websocket (string \"ws://127.0.0.1:\" (text-of (listening-port listener)))))";

static void test_faults_of_open_ones(void) {
    istle_context *context = create_context();
    CHECK(gives(context, conversation, "<websocket>"));
    CHECK(gives(context, "websocket", "<websocket>"));
    CHECK(gives(context, "(send-message websocket :a)",
                "t:1:1: send-message: expected a string or a buffer"));
    CHECK(gives(context, "(read websocket)", "t:1:1: cannot read from the stream websocket"));
    static const char code[] = "t:1:1: close-websocket: expected a code that can be sent, such as "
                               "1000 or one from 3000 to 4999";
    CHECK(gives(context, "(close-websocket websocket 1005)", code));
    CHECK(gives(context, "(close-websocket websocket 66536)", code));
    CHECK(gives(context, "(close-websocket websocket nil)", code));
    static const char reason[] =
        "t:1:1: close-websocket: expected a reason, a string of at most 123 bytes";
    CHECK(gives(context, "(close-websocket websocket 1000 1)", reason));
    CHECK(gives(context,
                "(close-websocket websocket 1000 (loop (text \"a\")"
                "  (if (< (length text) 124) (again (string text text)) text)))",
                reason));
    /* None of them ended the conversation. */
    CHECK(gives(context, "(do (send-message websocket \"here\") (receive-message websocket))",
                "\"here\""));
    CHECK(gives(context, "(do (close-websocket websocket) (close listener) (wait server))", "nil"));
    istle_context_destroy(context);
}

/* What arrives counts for the limits of the context that receives it (ADR-055). */
static void test_limits(void) {
    istle_context *context = create_context();
    CHECK(gives(context, conversation, "<websocket>"));
    CHECK(gives(context,
                "(define large (loop (text \"a\")"
                "  (if (< (length text) 1000000) (again (string text text)) text)))"
                "(length large)",
                "1048576"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 10000) == ISTLE_OK);
    istle_limit limit;
    istle_value result;
    static const char source[] = "(do (send-message websocket large) (receive-message websocket))";
    CHECK(istle_evaluate(context, "t", source, sizeof source - 1, &result) == ISTLE_FAULT);
    CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_STEPS);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_needs_http);
    RUN(test_names);
    RUN(test_faults);
    RUN(test_faults_of_open_ones);
    RUN(test_limits);
    return test_report("websockets");
}
