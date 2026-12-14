#include "istle.h"

#include "linenoise/linenoise.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

/*
 * The repl plugin: reads expressions from standard input, evaluates them and prints the results.
 * Reading blocks until streams and fibers arrive. Faults go to standard error, and the session goes
 * on.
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

static void report_fault(const istle_context *context) {
    fflush(stdout); /* keeps the output ahead of the message */
    fprintf(stderr, "%s\n", istle_fault_message(context));
}

/* Evaluates the input and forgets it, unless more lines could complete it. */
static void evaluate(istle_context *context, struct input *input) {
    istle_scope scope = istle_scope_open(context);
    istle_value value;
    istle_status status = istle_evaluate(context, "repl", input->bytes, input->length, &value);
    if (status == ISTLE_OK) {
        const char *bytes;
        size_t length;
        istle_get_string(context, istle_to_text(context, value), &bytes, &length);
        fwrite(bytes, 1, length, stdout); /* the embedder checks stdout at the end */
        putchar('\n');
    } else if (status == ISTLE_FAULT) {
        report_fault(context);
    }
    if (status != ISTLE_INCOMPLETE) {
        input->length = 0;
    }
    istle_scope_close(context, scope);
}

static istle_status repl(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    (void)arguments, (void)result;
    if (count != 0) {
        return istle_fault(context, "repl: expected no arguments");
    }
    linenoiseSetMultiLine(1); /* wraps long lines instead of scrolling them */
    struct input input = {0};
    for (;;) {
        fflush(stdout); /* linenoise writes around the buffer of stdio */
        errno = 0;
        /* Edits the line in a terminal; otherwise just reads it, with no prompt. */
        char *line = linenoise(input.length == 0 ? "> " : ". ");
        if (line == NULL && errno == EAGAIN) { /* Ctrl-C */
            input.length = 0;
            continue;
        }
        if (line == NULL) {
            break;
        }
        if (input.length > 0 || !is_blank(line)) {
            linenoiseHistoryAdd(line);
            add_line(&input, line);
            evaluate(context, &input);
        }
        linenoiseFree(line);
    }
    if (input.length > 0) {
        report_fault(context); /* says what was left incomplete */
    }
    istle_free(input.bytes);
    return ISTLE_OK;
}

istle_init istle_repl_init;

istle_status istle_repl_init(istle_context *context) {
    if (istle_plugin_declare(context, "repl", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "repl", repl);
}
