#include "istle.h"
#include "test.h"
#include "use.h"

#include <string.h>

/*
 * Covers libraries/tls/: its faults, and TLS over streams in memory that take a few bytes at a time
 * and are often not ready, which connections inside one machine rarely are. tests/lang/tls.ist
 * covers it over connections.
 */

istle_init istle_event_loop_init;
istle_init istle_text_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_tls_init;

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

/* --- Streams in memory --- */

/* Bytes that one end writes and the other reads. Both ends share it. */
struct pipe {
    char *bytes;
    size_t start; /* of the bytes not read yet */
    size_t length;
    bool closed;
    int references;
};

struct end {
    struct pipe *in;
    struct pipe *out;
    unsigned turn; /* decides when the end is not ready, and how much it takes */
};

static void release_pipe(struct pipe *pipe) {
    if (--pipe->references == 0) {
        istle_free(pipe->bytes);
        istle_free(pipe);
    }
}

/* Not ready one time in three, with nothing to wait for, so the fiber only lets the others run. */
static bool is_ready(struct end *end) { return ++end->turn % 3 != 0; }

static istle_status read_end(istle_context *context, void *data, char *bytes, size_t capacity,
                             istle_stream_answer *answer) {
    (void)context;
    struct end *end = data;
    struct pipe *in = end->in;
    if (in->length == in->start) {
        answer->state = in->closed ? ISTLE_STREAM_END : ISTLE_STREAM_NOT_READY;
        return ISTLE_OK;
    }
    if (!is_ready(end)) {
        answer->state = ISTLE_STREAM_NOT_READY;
        return ISTLE_OK;
    }
    size_t count = 1 + end->turn % 7;
    count = count < capacity ? count : capacity;
    count = count < in->length - in->start ? count : in->length - in->start;
    memcpy(bytes, in->bytes + in->start, count);
    in->start += count;
    if (in->start == in->length) {
        in->start = 0;
        in->length = 0;
    }
    answer->count = count;
    return ISTLE_OK;
}

static istle_status write_end(istle_context *context, void *data, const char *bytes, size_t length,
                              istle_stream_answer *answer) {
    (void)context;
    struct end *end = data;
    if (!is_ready(end)) {
        answer->state = ISTLE_STREAM_NOT_READY;
        return ISTLE_OK;
    }
    size_t count = 1 + end->turn % 5;
    count = count < length ? count : length;
    end->out->bytes = istle_reallocate(end->out->bytes, end->out->length + count);
    memcpy(end->out->bytes + end->out->length, bytes, count);
    end->out->length += count;
    answer->count = count;
    return ISTLE_OK;
}

static istle_status close_end(istle_context *context, void *data, istle_stream_answer *answer) {
    (void)context;
    (void)answer;
    struct end *end = data;
    end->out->closed = true;
    end->in->closed = true;
    return ISTLE_OK;
}

static void release_end(void *data) {
    struct end *end = data;
    release_pipe(end->in);
    release_pipe(end->out);
    istle_free(end);
}

static const istle_stream_operations end_operations = {
    .read = read_end, .write = write_end, .close = close_end};
static const istle_resource_type end_type = {
    .name = "end", .release = release_end, .stream = &end_operations};

static struct pipe *create_pipe(void) {
    struct pipe *pipe = istle_allocate(sizeof *pipe);
    *pipe = (struct pipe){.references = 2};
    return pipe;
}

/* (memory-pair): a vector of two streams, each of which reads what the other writes. */
static istle_status memory_pair(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    (void)count;
    (void)arguments;
    struct pipe *one = create_pipe();
    struct pipe *other = create_pipe();
    struct end *first = istle_allocate(sizeof *first);
    struct end *second = istle_allocate(sizeof *second);
    *first = (struct end){.in = one, .out = other};
    *second = (struct end){.in = other, .out = one, .turn = 1};
    istle_value ends[] = {istle_resource(context, &end_type, first),
                          istle_resource(context, &end_type, second)};
    *result = istle_vector(context, 2, ends);
    return ISTLE_OK;
}

static istle_status memory_init(istle_context *context) {
    if (istle_plugin_declare(context, "memory", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "memory-pair", memory_pair);
}

static const char definitions[] =
    "(define certificates (table :certificate \"tests/tls/server.pem\""
    "                            :key \"tests/tls/server-key.pem\"))"
    "(define trusted (table :trust \"tests/tls/authority.pem\"))"
    "(define kind-of (function (value)"
    "  (if (error? value) (get (error-data value) :kind) value)))";

static istle_context *create_context(bool with_event_loop) {
    istle_context *context = istle_context_create(NULL);
    if (with_event_loop) {
        CHECK(istle_plugin_load(context, istle_event_loop_init) == ISTLE_OK);
    }
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK);
    CHECK(load_and_use(context, istle_tls_init, "tls") == ISTLE_OK);
    CHECK(istle_embedder_load(context, memory_init) == ISTLE_OK);
    CHECK(istle_evaluate(context, "t", definitions, strlen(definitions), NULL) == ISTLE_OK);
    return context;
}

/* --- Tests --- */

static void test_defines(void) {
    istle_context *context = create_context(false);
    CHECK(gives(context, "[(type-of tls/client) (type-of tls/server)]", "[:function :function]"));
    istle_context_destroy(context);
}

static void test_faults(void) {
    istle_context *context = create_context(false);
    CHECK(gives(context, "(tls/client 1)",
                "t:1:1: tls/client: expected a stream, a host and, optionally, options"));
    CHECK(
        gives(context, "(tls/client 1 2)", "t:1:1: tls/client: expected a string, got an integer"));
    CHECK(gives(context, "(tls/client 1 \"\")",
                "t:1:1: tls/client: expected the name or the address of a host"));
    CHECK(gives(context, "(tls/client 1 \"localhost\" 3)",
                "t:1:1: tls/client: expected the options to be a table"));
    CHECK(gives(context, "(tls/client 1 \"localhost\" (table :trust 3))",
                "t:1:1: tls/client: expected the option :trust to be the path of a file"));
    CHECK(gives(context, "(tls/client 42 \"localhost\")",
                "t:1:1: tls/client: expected a stream, got an integer"));
    CHECK(gives(context, "(tls/server 1)", "t:1:1: tls/server: expected a stream and options"));
    CHECK(gives(context, "(tls/server 1 (table :certificate \"a.pem\"))",
                "t:1:1: tls/server: expected the options :certificate and :key"));
    CHECK(gives(context, "(tls/server 1 (table :certificate 1 :key \"a.pem\"))",
                "t:1:1: tls/server: expected the option :certificate to be the path of a file"));
    CHECK(gives(context, "(tls/server 42 certificates)",
                "t:1:1: tls/server: expected a stream, got an integer"));
    istle_context_destroy(context);
}

/* Each side writes what the other reads, over streams that are often not ready. */
static void test_slow_streams(bool with_event_loop) {
    istle_context *context = create_context(with_event_loop);
    CHECK(gives(context,
                "(define pair (memory-pair))"
                "(define sent (buffer (text/join (map (function (i) \"0123456789\") "
                "(sequences/range 0 20000)) \"\")))"
                "(define server (start (function ()"
                "  (let (secure (try (tls/server (get pair 1) certificates))"
                "        got (loop (got (buffer))"
                "              (if (< (length got) (length sent))"
                "                (again (buffer got (try (read secure))))"
                "                got)))"
                "    (try (write-all secure (buffer \"got \" (text/of (length got)))))"
                "    (close secure)"
                "    (= got sent)))))"
                "(define secure (try (tls/client (get pair 0) \"localhost\" trusted)))"
                "(define writer (start (function () (do (try (write-all secure sent)) nil))))"
                "(define answer (try (read-all secure)))"
                "(close secure)"
                "[(string answer) (wait writer) (wait server)]",
                "[\"got 200000\" nil true]"));
    istle_context_destroy(context);
}

static void test_slow_streams_without_event_loop(void) { test_slow_streams(false); }
static void test_slow_streams_with_event_loop(void) { test_slow_streams(true); }

/* A handshake that fails closes the stream below, whose other end then ends. */
static void test_failure_closes_below(void) {
    istle_context *context = create_context(false);
    CHECK(gives(
        context,
        "(define pair (memory-pair))"
        "(define server (start (function () (kind-of (tls/server (get pair 1) certificates)))))"
        "[(kind-of (tls/client (get pair 0) \"localhost\")) (wait server)]",
        "[:untrusted-certificate :tls-failure]"));
    CHECK(gives(context,
                "(define pair (memory-pair))"
                "(define peer (get pair 1))"
                "(define server (start (function () (do (close peer) nil))))"
                "[(get (error-data (tls/client (get pair 0) \"localhost\" trusted)) :message)"
                " (wait server)]",
                "[\"cannot speak TLS with localhost: the other side ended before the handshake\" "
                "nil]"));
    CHECK(gives(context,
                "(define pair (memory-pair))"
                "(define server (tls/server (get pair 1) (table :certificate \"missing.pem\""
                "                                               :key \"missing.pem\")))"
                "[(get (error-data server) :context) (read (get pair 0))]",
                "[(table :file \"missing.pem\") nil]"));
    istle_context_destroy(context);
}

/* Two fibers that write at once lose and repeat nothing, though their pieces may mix. */
static void test_writers_at_once(void) {
    istle_context *context = create_context(false);
    CHECK(gives(
        context,
        "(define pair (memory-pair))"
        "(define a (buffer (text/join (map (function (i) \"a\") (sequences/range 0 70000)) \"\")))"
        "(define b (buffer (text/join (map (function (i) \"b\") (sequences/range 0 70000)) \"\")))"
        "(define server (start (function ()"
        "  (let (secure (try (tls/server (get pair 1) certificates))"
        "        got (try (read-all secure)))"
        "    (close secure)"
        "    [(length got) (- (length (text/split got (buffer \"a\"))) 1)]))))"
        "(define secure (try (tls/client (get pair 0) \"localhost\" trusted)))"
        "(define first-writer (start write-all secure a))"
        "(define second-writer (start write-all secure b))"
        "(wait first-writer)"
        "(wait second-writer)"
        "(close secure)"
        "(wait server)",
        "[140000 70000]"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_defines);
    RUN(test_faults);
    RUN(test_slow_streams_without_event_loop);
    RUN(test_slow_streams_with_event_loop);
    RUN(test_failure_closes_below);
    RUN(test_writers_at_once);
    return test_report("tls");
}
