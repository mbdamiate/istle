#include "istle.h"
#include "test.h"
#include "use.h"

#include <string.h>

/*
 * Covers libraries/compression/: whole buffers, and streams over others in memory that take a few
 * bytes at a time, are often not ready and can fail. tests/lang/compression.ist exchanges data with
 * the commands gzip and zstd.
 */

istle_init istle_event_loop_init;
istle_init istle_text_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_compression_init;

/* Evaluates the source and compares the last value, as text, or the first line of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = fault_line(istle_fault_message(context));
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %.500s\n", actual);
    }
    istle_scope_close(context, scope);
    return same;
}

/* --- Streams in memory --- */

struct memory {
    char *bytes;
    size_t length;
    size_t position;  /* of the next byte to read */
    int64_t failure;  /* reading or writing this byte is an error, or -1 */
    unsigned turn;    /* decides when the stream is not ready, and how much it takes */
    int64_t closings; /* how many times it answered that it closed */
    bool closing;
};

static istle_status fail(istle_context *context, istle_stream_answer *answer) {
    answer->state = ISTLE_STREAM_ERROR;
    return istle_error(context, "memory-failed", "no", NULL, &answer->error);
}

/* Not ready one time in three, with nothing to wait for, so the fiber only lets the others run. */
static size_t next_count(struct memory *memory, size_t most, istle_stream_answer *answer) {
    if (++memory->turn % 3 == 0) {
        answer->state = ISTLE_STREAM_NOT_READY;
        return 0;
    }
    size_t count = memory->turn % 7 == 0 ? 5000 : 1 + memory->turn % 50;
    return count < most ? count : most;
}

static istle_status read_memory(istle_context *context, void *data, char *bytes, size_t capacity,
                                istle_stream_answer *answer) {
    struct memory *memory = data;
    if (memory->failure >= 0 && memory->position >= (size_t)memory->failure) {
        return fail(context, answer);
    }
    if (memory->position == memory->length) {
        answer->state = ISTLE_STREAM_END;
        return ISTLE_OK;
    }
    size_t left = memory->length - memory->position;
    answer->count = next_count(memory, left < capacity ? left : capacity, answer);
    memcpy(bytes, memory->bytes + memory->position, answer->count);
    memory->position += answer->count;
    return ISTLE_OK;
}

static istle_status write_memory(istle_context *context, void *data, const char *bytes,
                                 size_t length, istle_stream_answer *answer) {
    struct memory *memory = data;
    if (memory->failure >= 0 && memory->length >= (size_t)memory->failure) {
        return fail(context, answer);
    }
    answer->count = next_count(memory, length, answer);
    if (answer->count > 0) {
        memory->bytes = istle_reallocate(memory->bytes, memory->length + answer->count);
        memcpy(memory->bytes + memory->length, bytes, answer->count);
        memory->length += answer->count;
    }
    return ISTLE_OK;
}

static istle_status close_memory(istle_context *context, void *data, istle_stream_answer *answer) {
    (void)context;
    struct memory *memory = data;
    if (!memory->closing) {
        memory->closing = true;
        answer->state = ISTLE_STREAM_NOT_READY;
        return ISTLE_OK;
    }
    memory->closings++;
    return ISTLE_OK;
}

static void release_memory(void *data) {
    struct memory *memory = data;
    istle_free(memory->bytes);
    istle_free(memory);
}

static const istle_stream_operations memory_operations = {
    .read = read_memory, .write = write_memory, .close = close_memory};
static const istle_resource_type memory_type = {
    .name = "memory", .release = release_memory, .stream = &memory_operations};

/* (memory buffer failure): a stream that has these bytes to read, and keeps those written. */
static istle_status create_memory(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    const char *bytes;
    size_t length;
    int64_t failure = -1;
    if (count < 1 || istle_get_buffer(context, arguments[0], &bytes, &length) != ISTLE_OK ||
        (count == 2 && istle_get_integer(context, arguments[1], &failure) != ISTLE_OK)) {
        return istle_fault(context, "memory: wrong arguments");
    }
    struct memory *memory = istle_allocate(sizeof *memory);
    *memory =
        (struct memory){.bytes = istle_allocate(length + 1), .length = length, .failure = failure};
    memcpy(memory->bytes, bytes, length);
    *result = istle_resource(context, &memory_type, memory);
    return ISTLE_OK;
}

static istle_status memory_bytes(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    void *data;
    (void)count;
    if (istle_get_resource(context, arguments[0], &memory_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct memory *memory = data;
    *result = istle_buffer(context, memory->bytes, memory->length);
    return ISTLE_OK;
}

static istle_status memory_closings(istle_context *context, size_t count,
                                    const istle_value *arguments, istle_value *result) {
    void *data;
    (void)count;
    if (istle_get_resource(context, arguments[0], &memory_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = istle_integer(context, ((const struct memory *)data)->closings);
    return ISTLE_OK;
}

static istle_status memory_init(istle_context *context) {
    if (istle_plugin_declare(context, "memory", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "memory", create_memory) != ISTLE_OK ||
        istle_function_register(context, "memory-bytes", memory_bytes) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "memory-closings", memory_closings);
}

/*
 * noise has bytes that do not compress, and text many that do. squeeze and expand go through
 * streams, and both-formats gives the results of a function for each format.
 */
static const char definitions[] =
    "(define kind-of (function (value)"
    "  (if (error? value) (get (error-data value) :kind) value)))"
    "(define message-of (function (value) (get (error-data value) :message)))"
    "(define both-formats (function (action) [(action :gzip) (action :zstd)]))"
    "(define grow (function (bytes times)"
    "  (if (= times 0) bytes (grow (buffer bytes bytes) (- times 1)))))"
    "(define joined (function (parts) (reduce (function (all part) (buffer all part)) (buffer) "
    "parts)))"
    "(define noise (function (count)"
    "  (loop (left count seed 1 part [] parts [])"
    "    (if (= left 0) (joined (append parts (joined part)))"
    "      (let (next (remainder (+ (* seed 1103515245) 12345) 2147483648)"
    "          longer (append part (quotient seed 8388608)))"
    "        (if (= (length longer) 512)"
    "          (again (- left 1) next [] (append parts (joined longer)))"
    "          (again (- left 1) next longer parts)))))))"
    "(define text (grow (buffer \"The quick brown fox. \") 13))"
    "(define squeeze (function (bytes format options)"
    "  (let (below (memory (buffer)) writer (compression/writer below format options))"
    "    (do (write-all writer bytes) (close writer) (memory-bytes below)))))"
    "(define expand-all (function (bytes format)"
    "  (read-all (compression/reader (memory bytes) format))))";

static istle_context *create_context(bool with_event_loop) {
    istle_context *context = istle_context_create(NULL);
    if (with_event_loop) {
        CHECK(istle_plugin_load(context, istle_event_loop_init) == ISTLE_OK);
    }
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK);
    CHECK(load_and_use(context, istle_compression_init, "compression") == ISTLE_OK);
    CHECK(istle_embedder_load(context, memory_init) == ISTLE_OK);
    CHECK(istle_evaluate(context, "t", definitions, strlen(definitions), NULL) == ISTLE_OK);
    return context;
}

/* --- Tests --- */

static void test_faults(void) {
    static const char *const cases[][2] = {
        {"(compression/compress (buffer))",
         "compression/compress: expected a buffer, a format and maybe options"},
        {"(compression/decompress (buffer) :gzip (table) 1)",
         "compression/decompress: expected a buffer, a format and maybe options"},
        {"(compression/writer 1)",
         "compression/writer: expected a stream, a format and maybe options"},
        {"(compression/reader)",
         "compression/reader: expected a stream, a format and maybe options"},
        {"(compression/compress \"text\" :gzip)",
         "compression/compress: expected a buffer, got a string"},
        {"(compression/compress (buffer) :zip)",
         "compression/compress: the format is :gzip or :zstd"},
        {"(compression/compress (buffer) \"gzip\")",
         "compression/compress: the format is :gzip or :zstd"},
        {"(compression/compress (buffer) :gzip 6)",
         "compression/compress: the options are a table"},
        {"(compression/compress (buffer) :gzip (table :size-limit 1))",
         "compression/compress: the only option is :level"},
        {"(compression/compress (buffer) :gzip (table 1 2))",
         "compression/compress: the only option is :level"},
        {"(compression/decompress (buffer) :gzip (table :level 1))",
         "compression/decompress: the only option is :size-limit"},
        {"(compression/compress (buffer) :gzip (table :level 0))",
         "compression/compress: the :level of :gzip is an integer from 1 to 9"},
        {"(compression/compress (buffer) :gzip (table :level 10))",
         "compression/compress: the :level of :gzip is an integer from 1 to 9"},
        {"(compression/compress (buffer) :zstd (table :level 20))",
         "compression/compress: the :level of :zstd is an integer from 1 to 19"},
        {"(compression/compress (buffer) :zstd (table :level 4294967299))",
         "compression/compress: the :level of :zstd is an integer from 1 to 19"},
        {"(compression/compress (buffer) :zstd (table :level 1.5))",
         "compression/compress: the :level of :zstd is an integer from 1 to 19"},
        {"(compression/decompress (buffer) :gzip (table :size-limit -1))",
         "compression/decompress: the :size-limit is an integer of bytes, from zero on"},
        {"(compression/reader (memory (buffer)) :gzip (table :size-limit nil))",
         "compression/reader: the :size-limit is an integer of bytes, from zero on"},
        {"(compression/writer 1 :gzip)", "compression/writer: expected a stream, got an integer"},
        {"(compression/reader (buffer) :zstd)",
         "compression/reader: expected a stream, got a buffer"},
        {"(let (m (memory (buffer))) (do (close m) (compression/writer m :gzip)))",
         "compression/writer: cannot write to a closed stream"},
        {"(let (m (memory (buffer))) (do (close m) (compression/reader m :gzip)))",
         "compression/reader: cannot read from a closed stream"},
        {"(compression/writer (compression/reader (memory (buffer)) :gzip) :gzip)",
         "compression/writer: cannot write to the stream compressed-reader"},
        {"(read (compression/writer (memory (buffer)) :gzip))",
         "t:1:1: cannot read from the stream compressed-writer"},
    };
    istle_context *context = create_context(false);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        istle_value result;
        const char *source = cases[i][0];
        CHECK(istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_FAULT);
        const char *message = fault_line(istle_fault_message(context));
        bool ends = strstr(message, cases[i][1]) != NULL;
        CHECK(ends);
        if (!ends) {
            fprintf(stderr, "%s gave: %s\n", source, message);
        }
    }
    istle_context_destroy(context);
}

static void test_round_trips(bool with_event_loop) {
    istle_context *context = create_context(with_event_loop);
    /* Empty, short, larger than a piece and than a block of zstd, and with bytes that grow. */
    CHECK(gives(context,
                "(define samples [(buffer) (buffer 0) (buffer \"short\") text (noise 3000)"
                "  (grow (noise 3000) 6) (buffer text (noise 1000) text)])"
                "(define right? (function (bytes format options) (let ("
                "    whole (compression/compress bytes format options) piece (squeeze bytes format "
                "options))"
                "  (and (= (compression/decompress whole format) bytes) (= (compression/decompress "
                "piece format) bytes)"
                "    (= (expand-all whole format) bytes) (= (expand-all piece format) bytes)))))"
                "(both-formats (function (format)"
                "  (map (function (bytes) (right? bytes format (table))) samples)))",
                "[[true true true true true true true] [true true true true true true true]]"));
    CHECK(gives(
        context,
        "(map (function (level) (right? text :gzip (table :level level))) (sequences/range 1 10))",
        "[true true true true true true true true true]"));
    CHECK(gives(context,
                "(map (function (level) (right? text :zstd (table :level level))) [1 2 9 15 19])",
                "[true true true true true]"));
    CHECK(gives(
        context,
        "(both-formats (function (format) (let (size (function (level)"
        "    (length (compression/compress (grow (noise 3000) 3) format (table :level level)))))"
        "  (and (> (size 1) 1000) (<= (size 9) (size 1)) "
        "    (= (compression/compress text format) (compression/compress text format (table :level "
        "      (if (= format :gzip) 6 3))))))))",
        "[true true]"));
    /* No time, no name and always the same system, so the same bytes give the same result. */
    CHECK(gives(context, "(text/slice (compression/compress (buffer \"a\") :gzip) 0 10)",
                "(buffer 31 139 8 0 0 0 0 0 0 3)"));
    istle_context_destroy(context);
}

static void test_with_event_loop(void) { test_round_trips(true); }

static void test_without_event_loop(void) { test_round_trips(false); }

/* Data cut short anywhere is an error, and a changed byte gives an error or the same data. */
static void test_damaged(void) {
    istle_context *context = create_context(false);
    CHECK(
        gives(context,
              "(define original (buffer \"some text, some more text\"))"
              "(both-formats (function (format) (let (bytes (compression/compress original format))"
              "  (= (length bytes) (length (filter (function (count)"
              "      (let (part (text/slice bytes 0 count) message (string \"cannot decompress \""
              "          (if (= format :gzip) \"gzip\" \"zstd\") \": it ends too early\"))"
              "        (and (= (message-of (compression/decompress part format)) message)"
              "          (= (message-of (expand-all part format)) message))))"
              "    (sequences/range 0 (length bytes))))))))",
              "[true true]"));
    CHECK(
        gives(context,
              "(both-formats (function (format) (let (bytes (compression/compress original format))"
              "  (filter (function (place) (let (result (compression/decompress (buffer "
              "(text/slice bytes 0 place)"
              "        (remainder (+ (get bytes place) 1) 256) (text/slice bytes (+ place 1))) "
              "format))"
              "      (not (or (= (kind-of result) :invalid-compressed-data)"
              "        (= result original)))))"
              "    (sequences/range 0 (length bytes))))))",
              "[[] []]"));
    CHECK(gives(context, "(compression/decompress (buffer) :gzip)",
                "(error :invalid-compressed-data \"cannot decompress gzip: it ends too early\" "
                "(table :format :gzip))"));
    CHECK(gives(context, "(compression/decompress (compression/compress original :zstd) :gzip)",
                "(error :invalid-compressed-data \"cannot decompress gzip: incorrect header "
                "check\" (table :format :gzip))"));
    CHECK(gives(context,
                "(kind-of (compression/decompress (compression/compress original :gzip) :zstd))",
                ":invalid-compressed-data"));
    /* A format older than the first stable one, and data that needs 256 MiB. */
    CHECK(gives(context,
                "(message-of (compression/decompress (buffer 39 181 47 253 0 0 0 0 0) :zstd))",
                "\"cannot decompress zstd: Unknown frame descriptor\""));
    CHECK(
        gives(context,
              "(kind-of (compression/decompress (buffer 40 181 47 253 0 144 1 0 0 0 0 0 0) :zstd))",
              ":invalid-compressed-data"));
    istle_context_destroy(context);
}

/* What came before the damage was already given, and the error stays. */
static void test_damaged_stream(void) {
    istle_context *context = create_context(false);
    CHECK(gives(context,
                "(both-formats (function (format) (let ("
                "    bytes (compression/compress (grow (noise 3000) 6) format)"
                "    reader (compression/reader"
                "      (memory (text/slice bytes 0 (- (length bytes) 1))) format)"
                "    first-part (read reader)"
                "    last-part (loop (part first-part) (if (= (type-of part) :buffer)"
                "      (again (read reader)) part)))"
                "  [(type-of first-part) (kind-of last-part) (kind-of (read reader))"
                "    (close reader)])))",
                "[[:buffer :invalid-compressed-data :invalid-compressed-data nil] "
                "[:buffer :invalid-compressed-data :invalid-compressed-data nil]]"));
    istle_context_destroy(context);
}

static void test_members(void) {
    istle_context *context = create_context(false);
    CHECK(gives(
        context,
        "(both-formats (function (format) (let ("
        "    a (compression/compress (buffer \"a\") format) none (compression/compress (buffer) "
        "format)"
        "    b (compression/compress (buffer \"b\") format) all (buffer none a none b none)"
        "    junk (buffer all \"junk\") zeros (buffer all 0 0 0 0))"
        "  [(string (compression/decompress all format)) (string (expand-all all format))"
        "    (kind-of (compression/decompress junk format)) (kind-of (expand-all junk format))"
        "    (kind-of (compression/decompress zeros format)) (kind-of (compression/decompress "
        "(buffer all a "
        "      (text/slice b 0 9)) format))])))",
        "[[\"ab\" \"ab\" :invalid-compressed-data :invalid-compressed-data "
        ":invalid-compressed-data :invalid-compressed-data] "
        "[\"ab\" \"ab\" :invalid-compressed-data :invalid-compressed-data "
        ":invalid-compressed-data :invalid-compressed-data]]"));
    /* Frames of zstd that hold something else, which are left out. */
    CHECK(gives(
        context,
        "(define skip (buffer 80 42 77 24 3 0 0 0 1 2 3))"
        "(define a (compression/compress (buffer \"a\") :zstd))"
        "[(compression/decompress (buffer skip a skip) :zstd) (expand-all (buffer skip a) :zstd)"
        "  (compression/decompress skip :zstd)]",
        "[(buffer \"a\") (buffer \"a\") (buffer)]"));
    istle_context_destroy(context);
}

static void test_size_limit(void) {
    istle_context *context = create_context(false);
    CHECK(gives(context,
                "(define size (length text))"
                "(both-formats (function (format) (let (bytes (compression/compress text format)"
                "    limited (function (limit) (let (options (table :size-limit limit))"
                "      [(kind-of (compression/decompress bytes format options))"
                "        (kind-of (read-all"
                "          (compression/reader (memory bytes) format options)))])))"
                "  [(= (limited size) [text text]) (limited (- size 1)) (limited 0)"
                "    (compression/decompress (compression/compress (buffer) format) format (table "
                ":size-limit 0))])))",
                "[[true [:decompressed-too-large :decompressed-too-large] "
                "[:decompressed-too-large :decompressed-too-large] (buffer)] "
                "[true [:decompressed-too-large :decompressed-too-large] "
                "[:decompressed-too-large :decompressed-too-large] (buffer)]]"));
    CHECK(gives(
        context,
        "(compression/decompress (compression/compress text :gzip) :gzip (table :size-limit 5))",
        "(error :decompressed-too-large \"the decompressed data has more than 5 bytes\" "
        "(table :size-limit 5))"));
    /* Without an option: 64 MiB for a buffer, and as many as there are for a stream. */
    CHECK(
        gives(context,
              "(define zeros (grow (buffer 0 0 0 0 0 0 0 0) 20))"
              "(both-formats (function (format) (let (part (compression/compress zeros format)"
              "    most (grow part 3) more (buffer most (compression/compress (buffer 0) format)))"
              "  [(length (compression/decompress most format)) (kind-of (compression/decompress "
              "more format))"
              "    (let (reader (compression/reader (memory more) format))"
              "      (loop (count 0) (let (bytes (read reader))"
              "        (if (= bytes nil) count (again (+ count (length bytes)))))))])))",
              "[[67108864 :decompressed-too-large 67108865] "
              "[67108864 :decompressed-too-large 67108865]]"));
    istle_context_destroy(context);
}

static void test_closing(void) {
    istle_context *context = create_context(false);
    CHECK(gives(context,
                "(both-formats (function (format) (let (below (memory (buffer))"
                "    writer (compression/writer below format))"
                "  [(close writer) (close writer) (memory-closings below)"
                "    (compression/decompress (memory-bytes below) format)])))",
                "[[nil nil 1 (buffer)] [nil nil 1 (buffer)]]"));
    /* Without closing, the data is cut short. */
    CHECK(gives(context,
                "(both-formats (function (format) (let (below (memory (buffer))"
                "    written (write-all (compression/writer below format) text))"
                "  [written (memory-closings below)"
                "    (kind-of (compression/decompress (memory-bytes below) format))])))",
                "[[nil 0 :invalid-compressed-data] [nil 0 :invalid-compressed-data]]"));
    CHECK(gives(
        context,
        "(both-formats (function (format) (let (below (memory (compression/compress text format))"
        "    reader (compression/reader below format))"
        "  [(type-of (read reader)) (close reader) (close reader)"
        "    (memory-closings below)])))",
        "[[:buffer nil nil 1] [:buffer nil nil 1]]"));
    istle_context_destroy(context);
}

/* The errors of the stream below pass through, and closing still closes it. */
static void test_failures_below(void) {
    istle_context *context = create_context(false);
    CHECK(gives(context,
                "(both-formats (function (format) (let (below (memory (buffer) 0)"
                "    writer (compression/writer below format)"
                "    written (write-all writer (buffer \"a\")))"
                "  [written (kind-of (close writer)) (close writer) (memory-closings below)])))",
                "[[nil :memory-failed nil 1] [nil :memory-failed nil 1]]"));
    CHECK(gives(context,
                "(both-formats (function (format) (let (below (memory (buffer) 1000)"
                "    writer (compression/writer below format))"
                "  [(kind-of (write-all writer (noise 200000)))"
                "    (kind-of (write writer (buffer \"a\"))) (kind-of (close writer))"
                "    (memory-closings below)])))",
                "[[:memory-failed :memory-failed :memory-failed 1] "
                "[:memory-failed :memory-failed :memory-failed 1]]"));
    CHECK(gives(
        context,
        "(both-formats (function (format) (let (below (memory (compression/compress text format) 9)"
        "    reader (compression/reader below format))"
        "  [(kind-of (read-all reader)) (close reader) (memory-closings below)])))",
        "[[:memory-failed nil 1] [:memory-failed nil 1]]"));
    istle_context_destroy(context);
}

/* A large buffer, and an input of members that hold nothing, let the other fibers run. */
static void test_turns(void) {
    istle_context *context = create_context(true);
    CHECK(gives(context,
                "(define large (grow text 4))"
                "(define turns-during (function (action) (let (turns (cell 0)"
                "    other (start (function () (loop () (do"
                "      (set-cell turns (+ (cell-value turns) 1)) (pause) (again)))))"
                "    result (action))"
                "  (do (cancel other) (when (error? result) (fault \"it failed\"))"
                "    (cell-value turns)))))"
                "(both-formats (function (format) (let (packed (compression/compress large format)"
                "    nothing (grow (compression/compress (buffer) format) 15))"
                "  (map (function (action) (> (turns-during action) 3))"
                "    [(function () (compression/compress large format)) (function () "
                "(compression/decompress packed format))"
                "      (function () (compression/decompress nothing format))"
                "      (function () (read-all (compression/reader (memory nothing) format)))]))))",
                "[[true true true true] [true true true true]]"));
    /* A fiber that is cancelled in the middle leaves nothing behind. */
    CHECK(gives(context,
                "(both-formats (function (format) (let ("
                "    fiber (start (function () (compression/compress large format))) turn (pause))"
                "  (do (cancel fiber) (error? (wait fiber))))))",
                "[true true]"));
    istle_context_destroy(context);
}

static bool reaches(istle_limit limit, int64_t value, const char *source) {
    istle_context *context = create_context(false);
    istle_value result;
    istle_limit reached;
    static const char setup[] = "(define packed (both-formats (function (format)"
                                "  (compression/compress (grow text 3) format))))";
    CHECK(istle_evaluate(context, "t", setup, sizeof setup - 1, NULL) == ISTLE_OK);
    CHECK(istle_limit_set(context, limit, value) == ISTLE_OK);
    bool faults = istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_FAULT &&
                  istle_limit_reached(context, &reached) && reached == limit;
    /* The context goes on once it has no limit. */
    CHECK(istle_limit_set(context, limit, 0) == ISTLE_OK);
    CHECK(
        gives(context,
              "(string (compression/decompress (compression/compress (buffer \"a\") :zstd) :zstd))",
              "\"a\""));
    istle_context_destroy(context);
    return faults;
}

static void test_limits(void) {
    enum { MEGABYTE = 1 << 20 };
    static const char *const long_ones[] = {
        "(compression/compress text :gzip)",
        "(compression/compress text :zstd)",
        "(compression/decompress (get packed 0) :gzip)",
        "(compression/decompress (get packed 1) :zstd)",
        "(squeeze text :gzip (table))",
        "(read-all (compression/reader (memory (get packed 1)) :zstd))",
    };
    for (size_t i = 0; i < sizeof long_ones / sizeof long_ones[0]; i++) {
        CHECK(reaches(ISTLE_LIMIT_STEPS, 2000, long_ones[i]));
    }
    CHECK(reaches(ISTLE_LIMIT_MEMORY, 2 * MEGABYTE,
                  "(compression/compress (buffer) :zstd (table :level 19)) "
                  "(compression/compress text :zstd (table :level 19))"));
    CHECK(reaches(ISTLE_LIMIT_MEMORY, 8 * MEGABYTE,
                  "(compression/writer (memory (buffer)) :gzip)"
                  "(write (compression/writer (memory (buffer)) :zstd (table :level 19)) text)"));
    CHECK(
        reaches(ISTLE_LIMIT_MEMORY, 2 * MEGABYTE, "(compression/decompress (get packed 0) :gzip)"));
    /* A frame that says it needs 128 MiB, the most that is accepted. */
    CHECK(reaches(ISTLE_LIMIT_MEMORY, 8 * MEGABYTE,
                  "(compression/decompress (buffer 40 181 47 253 0 136 1 0 0 0 0 0 0) :zstd)"));
}

/* Whichever allocation goes beyond the limit, the fault is that of memory and nothing is lost. */
static void test_every_allocation(void) {
    static const char source[] =
        "[(compression/compress (buffer \"a\") :gzip) (compression/compress (buffer \"a\") :zstd)"
        "  (string (compression/decompress packed :gzip))]";
    static const char setup[] = "(define packed (compression/compress (buffer \"a\") :gzip))";
    istle_context *context = create_context(false);
    istle_limit limit;
    int refused = 0;
    CHECK(istle_evaluate(context, "t", setup, sizeof setup - 1, NULL) == ISTLE_OK);
    for (int64_t bytes = 10000; bytes < 6000000; bytes += bytes / 20) {
        istle_value result;
        CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, bytes) == ISTLE_OK);
        if (istle_evaluate(context, "t", source, sizeof source - 1, &result) != ISTLE_OK) {
            CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_MEMORY);
            refused++;
        }
    }
    CHECK(refused > 10);
    CHECK(gives(context, "(string (compression/decompress packed :gzip))", "\"a\""));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_faults);
    RUN(test_with_event_loop);
    RUN(test_without_event_loop);
    RUN(test_damaged);
    RUN(test_damaged_stream);
    RUN(test_members);
    RUN(test_size_limit);
    RUN(test_closing);
    RUN(test_failures_below);
    RUN(test_turns);
    RUN(test_limits);
    RUN(test_every_allocation);
    return test_report("compression");
}
