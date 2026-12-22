#include "repl.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

/*
 * The repl plugin: reads expressions, evaluates them and writes the results to the stream
 * standard-output. Faults go to standard-error, and the session goes on. Lines come from the
 * terminal, where they can be edited, or else from the stream standard-input. The streams are
 * global names, which another plugin defines.
 *
 * Other fibers run while the REPL waits. Without an event loop, it blocks in a terminal.
 */

struct session {
    struct text input;      /* the lines since the last complete input */
    struct text incomplete; /* what the latest of them leaves open */
    struct text unread;     /* what came from standard-input after the latest line */
    struct text faults;     /* messages still to write */
    bool ended;             /* whether standard-input has */
    char *history;          /* the path of its file, or NULL without one (ADR-051) */
};

enum outcome { LINE_READ, LINE_CANCELLED, LINE_NONE };

void repl_add(struct text *text, const char *bytes, size_t length) {
    if (text->capacity - text->length < length) {
        text->capacity = (text->length + length) * 2;
        text->bytes = istle_reallocate(text->bytes, text->capacity);
    }
    if (length > 0) {
        memcpy(text->bytes + text->length, bytes, length);
        text->length += length;
    }
}

static void add_fault(istle_context *context, struct text *text) {
    const char *message = istle_fault_message(context);
    repl_add(text, message, strlen(message));
    repl_add(text, "\n", 1);
}

/* Lets the other fibers run. False, keeping the message, if one of them faulted first. */
static bool wait_for(istle_context *context, struct session *session, const istle_wait *wait) {
    if (istle_wait_for(context, wait) == ISTLE_OK) {
        return true;
    }
    add_fault(context, &session->faults);
    return false;
}

/* --- Output --- */

/*
 * Writes to the stream that a global name refers to. *failure receives the error if that is not
 * possible, and is otherwise left alone.
 */
static istle_status write_text(istle_context *context, struct session *session,
                               const char *stream_name, const struct text *text,
                               istle_value *failure) {
    istle_value stream;
    if (istle_global_get(context, stream_name, &stream) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t written = 0;
    while (written < text->length) {
        istle_stream_answer answer;
        if (istle_stream_write(context, stream, text->bytes + written, text->length - written,
                               &answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer.state == ISTLE_STREAM_NOT_READY) {
            wait_for(context, session, &answer.wait);
        } else if (answer.state == ISTLE_STREAM_ERROR) {
            *failure = answer.error;
            return ISTLE_OK;
        }
        written += answer.count;
    }
    return ISTLE_OK;
}

/* Writes the messages of faults, including those of other fibers meanwhile. */
static istle_status report_faults(istle_context *context, struct session *session,
                                  istle_value *failure) {
    istle_status status = ISTLE_OK;
    while (status == ISTLE_OK && session->faults.length > 0 &&
           istle_type_of(*failure) != ISTLE_ERROR) {
        struct text messages = session->faults;
        session->faults = (struct text){0};
        status = write_text(context, session, "standard-error", &messages, failure);
        istle_free(messages.bytes);
    }
    return status;
}

/* --- History --- */

/* Goes on without the file after a failure, which it reports once. */
static void leave_history(struct session *session, int error) {
    static const char start[] = "repl: cannot use the history in ";
    const char *reason = strerror(error);
    repl_add(&session->faults, start, strlen(start));
    repl_add(&session->faults, session->history, strlen(session->history));
    repl_add(&session->faults, ": ", 2);
    repl_add(&session->faults, reason, strlen(reason));
    repl_add(&session->faults, "\n", 1);
    istle_free(session->history);
    session->history = NULL;
}

static void remember(struct session *session, const char *line) {
    if (line[0] == '\0' || linenoiseHistoryAdd(line) == 0 || session->history == NULL) {
        return; /* also when it repeats the latest one */
    }
    int error = history_write(session->history, line);
    if (error != 0) {
        leave_history(session, error);
    }
}

/* --- Input --- */

static istle_status edit_line(istle_context *context, struct session *session, const char *prompt,
                              struct text *line, enum outcome *outcome, istle_value *failure) {
    static const istle_wait key = {.descriptor = STDIN_FILENO};
    struct linenoiseState state;
    *outcome = LINE_NONE;
    if (!line_editor_start(&state, prompt)) {
        return ISTLE_OK;
    }
    completion_start(context, &state, &session->input);
    char *edited = linenoiseEditMore;
    istle_status status = ISTLE_OK;
    while (edited == linenoiseEditMore && status == ISTLE_OK &&
           istle_type_of(*failure) != ISTLE_ERROR) {
        if (wait_for(context, session, &key)) {
            errno = 0;
            edited = linenoiseEditFeed(&state);
        } else {
            linenoiseHide(&state);
            status = report_faults(context, session, failure);
            linenoiseShow(&state);
        }
    }
    bool cancelled = edited == NULL && errno == EAGAIN; /* Ctrl-C */
    completion_stop();
    line_editor_stop(&state);
    if (edited == NULL) {
        *outcome = cancelled ? LINE_CANCELLED : LINE_NONE;
    } else if (edited != linenoiseEditMore) {
        *outcome = LINE_READ;
        remember(session, edited);
        repl_add(line, edited, strlen(edited));
        linenoiseFree(edited);
        status = report_faults(context, session, failure);
    }
    return status;
}

/* Moves the first line out of what was read. The last one may have no line break. */
static bool take_line(struct session *session, struct text *line) {
    struct text *unread = &session->unread;
    const char *end = unread->length == 0 ? NULL : memchr(unread->bytes, '\n', unread->length);
    if (end == NULL && (!session->ended || unread->length == 0)) {
        return false;
    }
    size_t length = end == NULL ? unread->length : (size_t)(end - unread->bytes);
    size_t taken = end == NULL ? length : length + 1;
    repl_add(line, unread->bytes, length);
    unread->length -= taken;
    memmove(unread->bytes, unread->bytes + taken, unread->length);
    return true;
}

static istle_status read_line(istle_context *context, struct session *session, struct text *line,
                              enum outcome *outcome, istle_value *failure) {
    while (!take_line(session, line)) {
        if (session->ended) {
            *outcome = LINE_NONE;
            return ISTLE_OK;
        }
        char bytes[4096];
        istle_value stream;
        istle_stream_answer answer;
        if (istle_global_get(context, "standard-input", &stream) != ISTLE_OK ||
            istle_stream_read(context, stream, bytes, sizeof bytes, &answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer.state == ISTLE_STREAM_READY) {
            repl_add(&session->unread, bytes, answer.count);
        } else if (answer.state == ISTLE_STREAM_END) {
            session->ended = true;
        } else if (answer.state == ISTLE_STREAM_ERROR) {
            *failure = answer.error;
            *outcome = LINE_NONE;
            return ISTLE_OK;
        } else if (!wait_for(context, session, &answer.wait)) {
            istle_status status = report_faults(context, session, failure);
            if (status != ISTLE_OK || istle_type_of(*failure) == ISTLE_ERROR) {
                *outcome = LINE_NONE;
                return status;
            }
        }
    }
    *outcome = LINE_READ;
    return ISTLE_OK;
}

static istle_status next_line(istle_context *context, struct session *session, struct text *line,
                              enum outcome *outcome, istle_value *failure) {
    const char *prompt = session->input.length == 0 ? "> " : ". ";
    if (line_editor_is_supported()) {
        return edit_line(context, session, prompt, line, outcome, failure);
    }
    if (isatty(STDIN_FILENO)) { /* one too simple for editing */
        struct text text = {.bytes = (char *)prompt, .length = strlen(prompt)};
        istle_status status = write_text(context, session, "standard-output", &text, failure);
        if (status != ISTLE_OK || istle_type_of(*failure) == ISTLE_ERROR) {
            *outcome = LINE_NONE;
            return status;
        }
    }
    return read_line(context, session, line, outcome, failure);
}

/* --- Evaluation --- */

static bool is_blank_byte(char byte) {
    return byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n';
}

/* Whether the line has only blanks and a comment. */
static bool is_blank(const struct text *line) {
    size_t i = 0;
    while (i < line->length && is_blank_byte(line->bytes[i])) {
        i++;
    }
    return i == line->length || line->bytes[i] == ';';
}

/*
 * Evaluates the input and forgets it, unless more lines could complete it. Faults, or sets
 * *failure, only if the outcome cannot be written.
 */
static istle_status evaluate(istle_context *context, struct session *session,
                             istle_value *failure) {
    struct text *input = &session->input;
    istle_value value;
    istle_status status = istle_evaluate(context, "repl", input->bytes, input->length, &value);
    if (status == ISTLE_INCOMPLETE) {
        session->incomplete.length = 0;
        add_fault(context, &session->incomplete);
        return ISTLE_OK;
    }
    input->length = 0;
    if (status != ISTLE_OK) {
        add_fault(context, &session->faults);
        return report_faults(context, session, failure);
    }
    const char *bytes;
    size_t length;
    struct text line = {0};
    istle_get_string(context, istle_to_text(context, value), &bytes, &length);
    repl_add(&line, bytes, length);
    repl_add(&line, "\n", 1);
    status = write_text(context, session, "standard-output", &line, failure);
    istle_free(line.bytes);
    if (status != ISTLE_OK || istle_type_of(*failure) == ISTLE_ERROR) {
        return status;
    }
    return report_faults(context, session, failure);
}

/* Reads a line and evaluates the input if that completes it. Sets *over when there are no more. */
static istle_status take_turn(istle_context *context, struct session *session, bool *over,
                              istle_value *failure) {
    struct text line = {0};
    enum outcome outcome = LINE_NONE;
    istle_status status = next_line(context, session, &line, &outcome, failure);
    if (status == ISTLE_OK && outcome == LINE_READ &&
        (session->input.length > 0 || !is_blank(&line))) {
        repl_add(&session->input, line.bytes, line.length);
        repl_add(&session->input, "\n", 1);
        status = evaluate(context, session, failure);
    } else if (outcome == LINE_CANCELLED) {
        session->input.length = 0;
    } else if (outcome == LINE_NONE) {
        *over = true;
    }
    istle_free(line.bytes);
    return status;
}

/* Copies the path that the options give for the history, if any. *result receives an error. */
static istle_status read_options(istle_context *context, istle_value options, char **history,
                                 istle_value *result) {
    if (istle_type_of(options) != ISTLE_TABLE) {
        return istle_fault(context, "repl: expected the options in a table");
    }
    istle_value key;
    istle_value value;
    if (istle_keyword(context, "history", &key) != ISTLE_OK ||
        istle_table_get(context, options, key, &value) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_type_of(value) == ISTLE_NIL) {
        return ISTLE_OK;
    }
    if (istle_type_of(value) != ISTLE_STRING) {
        return istle_fault(context, "repl: expected the path of :history as a string");
    }
    const char *path;
    size_t length;
    if (istle_get_string(context, value, &path, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (strlen(path) != length) {
        istle_value pair[2] = {NULL, value};
        if (istle_keyword(context, "path", &pair[0]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        return istle_error(context, "invalid-path", "a path cannot have a null byte",
                           istle_table(context, 1, pair), result);
    }
    *history = istle_allocate(length + 1);
    memcpy(*history, path, length + 1);
    return ISTLE_OK;
}

static istle_status repl(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    if (count > 1) {
        return istle_fault(context, "repl: expected at most a table of options");
    }
    struct session session = {0};
    istle_status status = ISTLE_OK;
    if (count == 1) {
        status = read_options(context, arguments[0], &session.history, result);
    }
    linenoiseSetMultiLine(1); /* wraps long lines instead of scrolling them */
    linenoiseHistorySetMaxLen(HISTORY_LIMIT);
    if (session.history != NULL && line_editor_is_supported()) {
        int error = history_open(session.history);
        if (error != 0) {
            leave_history(&session, error);
            status = report_faults(context, &session, result);
        }
    }
    bool over = false;
    /* Without a way to write, the session ends. Its last scope closes when this returns. */
    while (status == ISTLE_OK && !over && istle_type_of(*result) != ISTLE_ERROR) {
        istle_scope scope = istle_scope_open(context);
        status = take_turn(context, &session, &over, result);
        if (status == ISTLE_OK && istle_type_of(*result) != ISTLE_ERROR) {
            istle_scope_close(context, scope);
        }
    }
    if (status == ISTLE_OK && istle_type_of(*result) != ISTLE_ERROR && session.input.length > 0) {
        repl_add(&session.faults, session.incomplete.bytes, session.incomplete.length);
        status = report_faults(context, &session, result);
    }
    istle_free(session.input.bytes);
    istle_free(session.incomplete.bytes);
    istle_free(session.unread.bytes);
    istle_free(session.faults.bytes);
    istle_free(session.history);
    return status;
}

static const unsigned char source[] = {
#include "repl_source.inc"
};

istle_init istle_repl_init;

istle_status istle_repl_init(istle_context *context) {
    if (istle_plugin_declare(context, "repl", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "repl", repl) != ISTLE_OK ||
        istle_function_register(context, "name-description", name_description) != ISTLE_OK ||
        istle_evaluate(context, NULL, (const char *)source, sizeof source, NULL) != ISTLE_OK ||
        istle_documentation_set(context, "repl",
                                "`(repl options)`: reads expressions from `standard-input` and "
                                "prints their values, until the input ends. The options, a table, "
                                "are optional: `:history` is the path of a file that keeps the "
                                "lines typed in a terminal.") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_documentation_set(context, "name-description",
                                   "`(name-description symbol documentation)`: how the name is "
                                   "called and its documentation, or `nil`, as `describe` writes "
                                   "them.");
}
