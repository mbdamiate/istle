#include "istle.h"

#include "linenoise/linenoise.h"

#include <errno.h>
#include <string.h>

/*
 * The repl plugin: reads expressions from standard input, evaluates them and writes the results to
 * the stream standard-output. Faults go to standard-error, and the session goes on. Both are global
 * names, which another plugin defines. Reading does not use a stream, and it blocks until fibers
 * arrive in P07.
 */

/* The lines read since the last complete input. */
struct input {
    char *bytes;
    size_t length;
    size_t capacity;
};

static void add_line(struct input *input, const char *line) {
    size_t length = strlen(line);
    if (input->capacity - input->length < length + 1) {
        input->capacity = (input->length + length + 1) * 2;
        input->bytes = istle_reallocate(input->bytes, input->capacity);
    }
    memcpy(input->bytes + input->length, line, length);
    input->length += length;
    input->bytes[input->length++] = '\n';
}

/* Whether the line has only blanks and a comment. */
static bool is_blank(const char *line) {
    line += strspn(line, " \t\r\n");
    return *line == '\0' || *line == ';';
}

/*
 * Writes the bytes and a line break to the stream that a global name refers to. *failure receives
 * the error if they cannot be written, and is otherwise left alone.
 */
static istle_status write_line(istle_context *context, const char *stream_name, const char *bytes,
                               size_t length, istle_value *failure) {
    istle_value stream;
    if (istle_global_get(context, stream_name, &stream) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    char *line = istle_allocate(length + 1);
    memcpy(line, bytes, length);
    line[length++] = '\n';
    istle_status status = ISTLE_OK;
    istle_stream_answer answer = {.state = ISTLE_STREAM_READY};
    for (size_t written = 0; written < length; written += answer.count) {
        status = istle_stream_write(context, stream, line + written, length - written, &answer);
        if (status != ISTLE_OK || answer.state != ISTLE_STREAM_READY) {
            break;
        }
    }
    istle_free(line);
    if (status == ISTLE_OK && answer.state == ISTLE_STREAM_ERROR) {
        *failure = answer.error;
    } else if (status == ISTLE_OK && answer.state == ISTLE_STREAM_NOT_READY) {
        status = istle_error(context, "not-ready", "the stream is not ready", NULL, failure);
    }
    return status;
}

static istle_status report_fault(istle_context *context, istle_value *failure) {
    const char *message = istle_fault_message(context);
    const char *bytes;
    size_t length;
    /* Writing would discard the message, so this takes a copy. */
    istle_value copy = istle_buffer(context, message, strlen(message));
    istle_get_buffer(context, copy, &bytes, &length);
    return write_line(context, "standard-error", bytes, length, failure);
}

/*
 * Evaluates the input and forgets it, unless more lines could complete it. Faults, or sets
 * *failure, only if the outcome cannot be written.
 */
static istle_status evaluate(istle_context *context, struct input *input, istle_value *failure) {
    istle_value value;
    istle_status status = istle_evaluate(context, "repl", input->bytes, input->length, &value);
    if (status == ISTLE_INCOMPLETE) {
        return ISTLE_OK;
    }
    input->length = 0;
    if (status != ISTLE_OK) {
        return report_fault(context, failure);
    }
    const char *bytes;
    size_t length;
    istle_get_string(context, istle_to_text(context, value), &bytes, &length);
    return write_line(context, "standard-output", bytes, length, failure);
}

static istle_status repl(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    (void)arguments;
    if (count != 0) {
        return istle_fault(context, "repl: expected no arguments");
    }
    linenoiseSetMultiLine(1); /* wraps long lines instead of scrolling them */
    struct input input = {0};
    istle_status status = ISTLE_OK;
    /* Without a way to write, the session ends. Its last scope closes when this returns. */
    while (status == ISTLE_OK && istle_type_of(*result) != ISTLE_ERROR) {
        errno = 0;
        /* Edits the line in a terminal; otherwise just reads it, with no prompt. */
        char *line = linenoise(input.length == 0 ? "> " : ". ");
        if (line == NULL && errno == EAGAIN) { /* Ctrl-C */
            input.length = 0;
            continue;
        }
        if (line == NULL) {
            if (input.length > 0) {
                status = report_fault(context, result); /* says what was left incomplete */
            }
            break;
        }
        if (input.length > 0 || !is_blank(line)) {
            linenoiseHistoryAdd(line);
            add_line(&input, line);
            istle_scope scope = istle_scope_open(context);
            status = evaluate(context, &input, result);
            if (status == ISTLE_OK && istle_type_of(*result) != ISTLE_ERROR) {
                istle_scope_close(context, scope);
            }
        }
        linenoiseFree(line);
    }
    istle_free(input.bytes);
    return status;
}

istle_init istle_repl_init;

istle_status istle_repl_init(istle_context *context) {
    if (istle_plugin_declare(context, "repl", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "repl", repl);
}
