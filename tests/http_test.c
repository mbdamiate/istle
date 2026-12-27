#include "istle.h"
#include "test.h"
#include "use.h"

#include <string.h>

/* Covers libraries/http/: what it needs, what it defines and its faults. */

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
    CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_networking_init, "networking") == ISTLE_OK);
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_http_init, "http") == ISTLE_OK);
    return context;
}

static void test_needs_networking(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_library_load(context, istle_http_init) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context),
                 "library http needs networking, which is not loaded") == 0);
    istle_context_destroy(context);
}

/* Only the functions of the library become global names, and none of them is one of its C part. */
static void test_names(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "[(type-of http/serve) (type-of http/request)]", "[:function :function]"));
    CHECK(
        gives(context,
              "[(type-of http/parse-url-path) (type-of http/url-path-of) (type-of http/parse-query)"
              " (type-of http/query-pairs) (type-of http/query-of)]",
              "[:function :function :function :function :function]"));
    CHECK(gives(context,
                "[(type-of http/connections) (type-of http/parse-multipart)"
                " (type-of http/receive-parts) (type-of http/multipart-of)]",
                "[:function :function :function :function]"));
    CHECK(gives(context, "open-body", "t:1:1: undefined name: open-body"));
    CHECK(gives(context, "read-until", "t:1:1: undefined name: read-until"));
    CHECK(gives(context, "parse-headers", "t:1:1: undefined name: parse-headers"));
    istle_context_destroy(context);
}

/*
 * The library works without compression, and asking for it is then a defect of the program, which a
 * server reports.
 */
static void test_without_compression(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define listener (networking/listen \"127.0.0.1\" 0 1000))"
                "(define url (string \"http://127.0.0.1:\""
                "                    (text/of (networking/listening-port listener))))"
                "(define large (reduce (function (text i) (string text text)) \"text\""
                "                      [1 2 3 4 5 6 7 8 9]))"
                "(define reported (cell nil))"
                "(define server"
                "  (start http/serve listener"
                "         (function (request)"
                "           (table :status 200 :compress (not (= (get request :path) \"/five\"))"
                "                  :body large))"
                "         (table :report (function (failure request)"
                "           (set-cell reported (get (error-data failure) :message))))))"
                "(length (get (http/request (table :url url)) :body))",
                "2048"));
    CHECK(gives(context, "(http/request (table :url url :decompress true))",
                "t:1:1: undefined name: compression/reader"));
    CHECK(gives(context,
                "[(get (http/request (table :url url :headers (table \"accept-encoding\" "
                "\"gzip\"))) :status) (do (pause) (cell-value reported))]",
                "[500 \"t:1:318: undefined name: compression/compress\"]"));
    istle_context_destroy(context);
}

/* Wrong arguments are faults that point to the program. */
static void test_faults(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(http/request (table))",
                "t:1:1: string: expected a string or a buffer, got nil"));
    CHECK(gives(
        context, "(http/serve 1 (function (request) nil))",
        "t:1:1: networking/accept: expected a resource of the type listener, got an integer"));
    CHECK(gives(context,
                "(http/serve (networking/listen \"127.0.0.1\" 0) first (table :report \"x\"))",
                "t:1:1: http/serve: the :report must be a function"));
    CHECK(gives(context, "(http/parse-url-path nil)",
                "t:1:1: http/parse-url-path: expected a string or a buffer, got :nil"));
    CHECK(gives(context, "(http/parse-query 1)",
                "t:1:1: http/query-pairs: expected a string or a buffer, got :integer"));
    CHECK(gives(context, "(http/url-path-of [\"a\" 1])",
                "t:1:1: http/url-path-of: expected strings, got :integer"));
    CHECK(gives(context, "(http/query-of (table :page \"1\"))",
                "t:1:1: http/query-of: expected strings, got :keyword"));
    CHECK(gives(context, "(http/query-of [[\"page\" 1]])",
                "t:1:1: http/query-of: expected strings, got :integer"));
    CHECK(gives(context, "(http/connections (table :idle-limit -1))",
                "t:1:1: http/connections: :idle-limit and :count-limit must be integers from zero "
                "on"));
    CHECK(gives(context, "(http/connections (table :count-limit \"1\"))",
                "t:1:1: http/connections: :idle-limit and :count-limit must be integers from zero "
                "on"));
    CHECK(gives(context, "(http/request (table :url \"http://127.0.0.1:1\" :connections 1))",
                "t:1:1: http/request: the :connections must be a value that http/connections "
                "gave"));
    CHECK(gives(context,
                "(let (closed (http/connections))"
                "  (close closed)"
                "  (http/request (table :url \"http://127.0.0.1:1\" :connections closed)))",
                "t:1:51: http/request: the :connections are closed"));
    CHECK(gives(context, "(http/parse-multipart (table) (table :part-limit -1))",
                "t:1:1: http/parse-multipart: :count-limit and :part-limit must be integers from "
                "zero on"));
    CHECK(gives(context, "(http/receive-parts (table) print-to (table :count-limit 1.5))",
                "t:1:1: http/receive-parts: :count-limit and :part-limit must be integers from "
                "zero on"));
    CHECK(gives(context, "(http/multipart-of [1])",
                "t:1:1: http/multipart-of: a part must be a table, got :integer"));
    CHECK(gives(context, "(http/multipart-of [(table :body \"x\")])",
                "t:1:1: http/multipart-of: the :name and the :file-name of a part must be "
                "strings"));
    CHECK(gives(context, "(http/multipart-of [(table :name \"a\" :file-name 1 :body \"x\")])",
                "t:1:1: http/multipart-of: the :name and the :file-name of a part must be "
                "strings"));
    CHECK(gives(context, "(http/multipart-of [(table :name \"a\")])",
                "t:1:1: http/multipart-of: the :body of a part must be a string or a buffer"));
    static const char *const headers[] = {"\"a\" \"x\\r\\ny: z\"", "\"a b\" \"x\"", "\"a\" 1",
                                          "\"Content-Disposition\" \"form-data\""};
    for (size_t i = 0; i < sizeof headers / sizeof headers[0]; i++) {
        char source[200];
        snprintf(source, sizeof source,
                 "(http/multipart-of [(table :name \"a\" :body \"x\" :headers (table %s))])",
                 headers[i]);
        CHECK(gives(context, source,
                    "t:1:1: http/multipart-of: the :headers of a part must be a table of names and "
                    "strings without line breaks, other than content-disposition"));
    }
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_needs_networking);
    RUN(test_names);
    RUN(test_without_compression);
    RUN(test_faults);
    return test_report("http");
}
