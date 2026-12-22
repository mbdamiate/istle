#define _DEFAULT_SOURCE /* glibc hides parts of POSIX from -std=c11 */

#include "istle.h"

#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <unistd.h>

/*
 * The standard-streams plugin: standard input, output and error as streams.
 *
 * The descriptors belong to the process, so closing a stream leaves its descriptor open. They may
 * also be shared with other processes, such as the shell, so they are not made non-blocking.
 * Instead, each operation asks first whether it can go on, and only writes as much as a pipe that
 * is ready takes without blocking.
 */

struct standard_stream {
    int descriptor;
    const char *failure; /* the message of the error */
};

/* Whether an operation can go on, even if only to find the end or a failure. */
static bool is_ready(int descriptor, short events) {
    struct pollfd request = {.fd = descriptor, .events = events};
    return poll(&request, 1, 0) > 0;
}

static bool should_wait(void) { return errno == EINTR || errno == EAGAIN; }

static istle_status read_input(istle_context *context, void *data, char *bytes, size_t capacity,
                               istle_stream_answer *answer) {
    const struct standard_stream *stream = data;
    ssize_t count = -1;
    errno = EAGAIN;
    if (is_ready(stream->descriptor, POLLIN)) {
        count = read(stream->descriptor, bytes, capacity);
    }
    if (count > 0) {
        answer->count = (size_t)count;
    } else if (count == 0) {
        answer->state = ISTLE_STREAM_END;
    } else if (should_wait()) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait.descriptor = stream->descriptor;
    } else {
        answer->state = ISTLE_STREAM_ERROR;
        return istle_error(context, "read-failed", stream->failure, NULL, &answer->error);
    }
    return ISTLE_OK;
}

static istle_status write_output(istle_context *context, void *data, const char *bytes,
                                 size_t length, istle_stream_answer *answer) {
    const struct standard_stream *stream = data;
    ssize_t count = -1;
    errno = EAGAIN;
    if (is_ready(stream->descriptor, POLLOUT)) {
        count = write(stream->descriptor, bytes, length < PIPE_BUF ? length : PIPE_BUF);
    }
    if (count > 0) {
        answer->count = (size_t)count;
    } else if (count < 0 && should_wait()) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait = (istle_wait){.descriptor = stream->descriptor, .writing = true};
    } else {
        answer->state = ISTLE_STREAM_ERROR;
        return istle_error(context, "write-failed", stream->failure, NULL, &answer->error);
    }
    return ISTLE_OK;
}

static const istle_stream_operations input_operations = {.read = read_input};
static const istle_stream_operations output_operations = {.write = write_output};

istle_init istle_standard_streams_init;

istle_status istle_standard_streams_init(istle_context *context) {
    static struct {
        istle_resource_type type;
        struct standard_stream stream;
        const char *documentation;
    } streams[] = {
        {{.name = "standard-input", .stream = &input_operations},
         {STDIN_FILENO, "cannot read from standard input"},
         "The stream that the process reads its input from."},
        {{.name = "standard-output", .stream = &output_operations},
         {STDOUT_FILENO, "cannot write to standard output"},
         "The stream that the process writes its output to."},
        {{.name = "standard-error", .stream = &output_operations},
         {STDERR_FILENO, "cannot write to standard error"},
         "The stream that the process writes its messages to, apart from its output."},
    };
    if (istle_plugin_declare(context, "standard-streams", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < sizeof streams / sizeof streams[0]; i++) {
        istle_value stream = istle_resource(context, &streams[i].type, &streams[i].stream);
        if (istle_global_define(context, streams[i].type.name, stream) != ISTLE_OK ||
            istle_documentation_set(context, streams[i].type.name, streams[i].documentation) !=
                ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}
