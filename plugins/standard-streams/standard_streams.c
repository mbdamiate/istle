#define _DEFAULT_SOURCE /* glibc hides parts of POSIX from -std=c11 */

#include "istle.h"

#include <errno.h>
#include <poll.h>
#include <unistd.h>

/*
 * The standard-streams plugin: standard input, output and error as streams.
 *
 * The descriptors belong to the process, so closing a stream leaves its descriptor open. They may
 * also be shared with other processes, such as the shell, so they are not made non-blocking.
 * Reading asks first whether there is something to read. Writing blocks until fibers arrive in P07.
 */

/* macOS refuses to write more than INT_MAX bytes at once. */
#define MAX_WRITE ((size_t)1 << 30)

struct standard_stream {
    int descriptor;
    const char *failure; /* the message of the error */
};

static istle_status read_input(istle_context *context, void *data, char *bytes, size_t capacity,
                               istle_stream_answer *answer) {
    const struct standard_stream *stream = data;
    struct pollfd input = {.fd = stream->descriptor, .events = POLLIN};
    ssize_t count = -1;
    int ready = poll(&input, 1, 0);
    if (ready > 0) { /* even if only to find the end or a failure */
        count = read(stream->descriptor, bytes, capacity);
    }
    if (count > 0) {
        answer->count = (size_t)count;
    } else if (count == 0) {
        answer->state = ISTLE_STREAM_END;
    } else if (ready == 0 || errno == EINTR || errno == EAGAIN) {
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
    size_t size = length < MAX_WRITE ? length : MAX_WRITE;
    ssize_t count;
    while ((count = write(stream->descriptor, bytes, size)) <= 0) {
        if (count < 0 && errno == EAGAIN) { /* another process made the descriptor non-blocking */
            struct pollfd output = {.fd = stream->descriptor, .events = POLLOUT};
            poll(&output, 1, -1);
        } else if (count == 0 || errno != EINTR) {
            answer->state = ISTLE_STREAM_ERROR;
            return istle_error(context, "write-failed", stream->failure, NULL, &answer->error);
        }
    }
    answer->count = (size_t)count;
    return ISTLE_OK;
}

static const istle_stream_operations input_operations = {.read = read_input};
static const istle_stream_operations output_operations = {.write = write_output};

istle_init istle_standard_streams_init;

istle_status istle_standard_streams_init(istle_context *context) {
    static struct {
        istle_resource_type type;
        struct standard_stream stream;
    } streams[] = {
        {{.name = "standard-input", .stream = &input_operations},
         {STDIN_FILENO, "cannot read from standard input"}},
        {{.name = "standard-output", .stream = &output_operations},
         {STDOUT_FILENO, "cannot write to standard output"}},
        {{.name = "standard-error", .stream = &output_operations},
         {STDERR_FILENO, "cannot write to standard error"}},
    };
    if (istle_plugin_declare(context, "standard-streams", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < sizeof streams / sizeof streams[0]; i++) {
        istle_value stream = istle_resource(context, &streams[i].type, &streams[i].stream);
        if (istle_global_define(context, streams[i].type.name, stream) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}
