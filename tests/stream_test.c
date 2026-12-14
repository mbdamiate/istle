#include "istle.h"
#include "test.h"

#include <string.h>

/* Streams that the test simulates, seen from programs and from C. */

struct simulated {
    const char *input; /* what is left to read */
    char output[256];
    size_t written;
    size_t step;    /* the most bytes read or written at once */
    int not_ready;  /* how many of the next operations are not ready */
    bool failing;   /* every operation gives an error */
    bool faulting;  /* or a fault, without a message */
    bool confusing; /* or an answer that makes no sense */
    int closed;
    int released;
};

static bool is_interrupted(istle_context *context, struct simulated *stream, bool writing,
                           istle_stream_answer *answer, istle_status *status) {
    *status = ISTLE_OK;
    if (stream->faulting) {
        *status = ISTLE_FAULT;
    } else if (stream->confusing) {
        answer->state = ISTLE_STREAM_READY;
        answer->count = 1000000;
    } else if (stream->failing) {
        answer->state = ISTLE_STREAM_ERROR;
        *status = istle_error(context, "broken", "no luck", NULL, &answer->error);
    } else if (stream->not_ready > 0) {
        stream->not_ready--;
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait = (istle_wait){.descriptor = 7, .writing = writing};
    } else {
        return false;
    }
    return true;
}

static istle_status read_simulated(istle_context *context, void *data, char *bytes, size_t capacity,
                                   istle_stream_answer *answer) {
    struct simulated *stream = data;
    istle_status status;
    if (is_interrupted(context, stream, false, answer, &status)) {
        return status;
    }
    size_t count = strlen(stream->input);
    count = count < stream->step ? count : stream->step;
    count = count < capacity ? count : capacity;
    memcpy(bytes, stream->input, count);
    stream->input += count;
    answer->count = count;
    answer->state = count == 0 ? ISTLE_STREAM_END : ISTLE_STREAM_READY;
    return ISTLE_OK;
}

static istle_status write_simulated(istle_context *context, void *data, const char *bytes,
                                    size_t length, istle_stream_answer *answer) {
    struct simulated *stream = data;
    istle_status status;
    if (is_interrupted(context, stream, true, answer, &status)) {
        return status;
    }
    size_t count = length < stream->step ? length : stream->step;
    size_t room = sizeof stream->output - 1 - stream->written;
    count = count < room ? count : room;
    memcpy(stream->output + stream->written, bytes, count);
    stream->written += count;
    answer->count = count;
    return ISTLE_OK;
}

static istle_status close_simulated(istle_context *context, void *data,
                                    istle_stream_answer *answer) {
    struct simulated *stream = data;
    istle_status status;
    if (!is_interrupted(context, stream, true, answer, &status)) {
        stream->closed++;
    }
    return status;
}

static void release_simulated(void *data) { ((struct simulated *)data)->released++; }

static const istle_stream_operations operations = {
    .read = read_simulated, .write = write_simulated, .close = close_simulated};
static const istle_resource_type simulated_type = {
    .name = "simulated", .release = release_simulated, .stream = &operations};

static const istle_stream_operations no_operations = {0};
static const istle_resource_type useless_type = {.name = "useless", .stream = &no_operations};

/* A context where the name s refers to the stream. */
static istle_context *start(struct simulated *stream) {
    istle_context *context = istle_context_create();
    stream->step = stream->step == 0 ? 1000 : stream->step;
    stream->input = stream->input == NULL ? "" : stream->input;
    istle_scope scope = istle_scope_open(context);
    CHECK(istle_global_define(context, "s", istle_resource(context, &simulated_type, stream)) ==
          ISTLE_OK);
    istle_scope_close(context, scope);
    return context;
}

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = istle_fault_message(context);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    return same;
}

#define NOT_READY "(error :not-ready \"the stream is not ready\")"

static void test_read(void) {
    struct simulated stream = {.input = "hello", .step = 3, .not_ready = 1};
    istle_context *context = start(&stream);
    CHECK(gives(context, "s", "<simulated>"));
    CHECK(gives(context, "(read s)", NOT_READY));
    CHECK(gives(context, "(read s)", "(buffer \"hel\")"));
    CHECK(gives(context, "(read s)", "(buffer \"lo\")"));
    CHECK(gives(context, "(read s)", "nil"));
    CHECK(gives(context, "(read s)", "nil"));
    stream.failing = true;
    CHECK(gives(context, "(read s)", "(error :broken \"no luck\")"));
    CHECK(gives(context, "(read)", "t:1:1: read: expected 1 argument, got 0"));
    CHECK(gives(context, "(read 1)", "t:1:1: read: expected a stream, got an integer"));
    istle_context_destroy(context);
}

static void test_write(void) {
    struct simulated stream = {.step = 3, .not_ready = 1};
    istle_context *context = start(&stream);
    CHECK(gives(context, "(write s (buffer \"hello\"))", NOT_READY));
    CHECK(gives(context, "(write s (buffer \"hello\"))", "(buffer \"lo\")"));
    CHECK(gives(context, "(write s (buffer \"lo\"))", "(buffer)"));
    CHECK(strcmp(stream.output, "hello") == 0);
    stream.failing = true;
    CHECK(gives(context, "(write s (buffer))", "(buffer)")); /* does not reach the plugin */
    CHECK(gives(context, "(write s (buffer 1))", "(error :broken \"no luck\")"));
    CHECK(gives(context, "(write s \"a\")", "t:1:1: write: expected a buffer, got a string"));
    CHECK(gives(context, "(write \"a\" s)", "t:1:1: write: expected a stream, got a string"));
    istle_context_destroy(context);
}

static void test_close(void) {
    struct simulated stream = {.not_ready = 1};
    istle_context *context = start(&stream);
    CHECK(gives(context, "(close s)", NOT_READY));
    CHECK(gives(context, "(write s (buffer \"last\"))", "(buffer)")); /* still open */
    CHECK(gives(context, "(close s)", "nil"));
    CHECK(gives(context, "(close s)", "nil"));
    CHECK(stream.closed == 1);
    CHECK(gives(context, "(read s)", "t:1:1: cannot read from a closed stream"));
    CHECK(gives(context, "(write s (buffer))", "t:1:1: cannot write to a closed stream"));
    CHECK(stream.released == 0);
    istle_context_destroy(context);
    CHECK(stream.closed == 1 && stream.released == 1);

    /* One that fails to close is closed all the same. */
    struct simulated failing = {.failing = true};
    context = start(&failing);
    CHECK(gives(context, "(close s)", "(error :broken \"no luck\")"));
    CHECK(gives(context, "(close s)", "nil"));
    istle_context_destroy(context);

    /* One that is never closed is released. */
    struct simulated forgotten = {0};
    context = start(&forgotten);
    CHECK(gives(context, "(define s nil)", "nil"));
    CHECK(forgotten.closed == 0 && forgotten.released == 1);
    istle_context_destroy(context);
    CHECK(forgotten.released == 1);
}

static void test_print(void) {
    struct simulated stream = {.step = 2};
    istle_context *context = start(&stream);
    CHECK(gives(context, "(print 1)", "t:1:1: undefined name: standard-output"));
    CHECK(gives(context, "(define standard-output 1) (print 1)",
                "t:1:28: print: expected standard-output to be a stream, got an integer"));
    CHECK(gives(context, "(define standard-output s) (print \"a b\" [\"c\"] :d)", "nil"));
    CHECK(gives(context, "(print)", "nil"));
    CHECK(gives(context, "(print-to s 1 \"\")", "nil"));
    CHECK(gives(context, "(print-to s)", "nil"));
    CHECK(strcmp(stream.output, "a b [\"c\"] :d\n\n1 \n\n") == 0);
    CHECK(gives(context, "(print-to 1 s)", "t:1:1: print-to: expected a stream, got an integer"));
    CHECK(gives(context, "(print-to)", "t:1:1: print-to: expected at least 1 argument, got 0"));
    stream.not_ready = 1;
    CHECK(gives(context, "(print 1)", NOT_READY));
    stream.failing = true;
    CHECK(gives(context, "(print 1)", "(error :broken \"no luck\")"));
    CHECK(gives(context, "(print 1) 2", "t:1:1: uncaught error: (error :broken \"no luck\")"));
    istle_context_destroy(context);
}

static void test_unsupported_operations(void) {
    istle_context *context = istle_context_create();
    CHECK(istle_global_define(context, "u", istle_resource(context, &useless_type, NULL)) ==
          ISTLE_OK);
    CHECK(gives(context, "(read u)", "t:1:1: cannot read from the stream useless"));
    CHECK(gives(context, "(write u (buffer 1))", "t:1:1: cannot write to the stream useless"));
    CHECK(gives(context, "(close u)", "nil"));
    istle_context_destroy(context);
}

static void test_defective_plugins(void) {
    struct simulated stream = {.faulting = true};
    istle_context *context = start(&stream);
    CHECK(gives(context, "(read s)", "t:1:1: the stream simulated faulted without a message"));
    stream.faulting = false;
    stream.confusing = true;
    CHECK(gives(context, "(read s)", "t:1:1: the stream simulated gave an invalid answer"));
    CHECK(gives(context, "(write s (buffer 1))",
                "t:1:1: the stream simulated gave an invalid answer"));
    istle_context_destroy(context);
}

static void test_from_c(void) {
    struct simulated stream = {.input = "hello", .not_ready = 2};
    istle_context *context = start(&stream);
    istle_value value;
    istle_stream_answer answer;
    char bytes[4];
    CHECK(istle_global_get(context, "s", &value) == ISTLE_OK);
    CHECK(istle_stream_read(context, value, bytes, sizeof bytes, &answer) == ISTLE_OK);
    CHECK(answer.state == ISTLE_STREAM_NOT_READY);
    CHECK(answer.wait.descriptor == 7 && !answer.wait.writing);
    CHECK(istle_stream_write(context, value, "a", 1, &answer) == ISTLE_OK);
    CHECK(answer.state == ISTLE_STREAM_NOT_READY && answer.wait.writing);
    CHECK(istle_stream_read(context, value, bytes, sizeof bytes, &answer) == ISTLE_OK);
    CHECK(answer.state == ISTLE_STREAM_READY && answer.count == 4);
    CHECK(answer.wait.descriptor == -1 && memcmp(bytes, "hell", 4) == 0);
    CHECK(istle_stream_read(context, value, bytes, 0, &answer) == ISTLE_OK);
    CHECK(answer.state == ISTLE_STREAM_READY && answer.count == 0);
    CHECK(istle_stream_read(context, value, bytes, sizeof bytes, &answer) == ISTLE_OK);
    CHECK(istle_stream_read(context, value, bytes, sizeof bytes, &answer) == ISTLE_OK);
    CHECK(answer.state == ISTLE_STREAM_END);
    CHECK(istle_stream_close(context, value, &answer) == ISTLE_OK);
    CHECK(answer.state == ISTLE_STREAM_READY);
    CHECK(istle_stream_read(context, istle_nil(context), bytes, 1, &answer) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "expected a stream, got nil") == 0);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_read);
    RUN(test_write);
    RUN(test_close);
    RUN(test_print);
    RUN(test_unsupported_operations);
    RUN(test_defective_plugins);
    RUN(test_from_c);
    return test_report("stream");
}
