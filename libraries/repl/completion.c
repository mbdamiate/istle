#include "repl.h"

#include <string.h>

/* Completes the name at the end of the line with the global names of the context (ADR-051). */

/* linenoise gives its callback nothing else to know them by. */
static istle_context *edited_context;
static struct linenoiseState *edited_line;
static const struct text *text_before;

enum place { IN_CODE, IN_STRING, AFTER_BACKSLASH, IN_COMMENT };

static bool ends_name(char byte) { return byte != '\0' && strchr(" \t\r\n()[]", byte) != NULL; }

/* Goes through the text from a place, and gives where it ends and where its last name starts. */
static enum place walk(enum place place, const char *bytes, size_t length, size_t *name) {
    *name = 0;
    for (size_t i = 0; i < length; i++) {
        char byte = bytes[i];
        if (place == AFTER_BACKSLASH) {
            place = IN_STRING;
        } else if (place == IN_STRING) {
            place = byte == '\\' ? AFTER_BACKSLASH : byte == '"' ? IN_CODE : IN_STRING;
            *name = i + 1;
        } else if (place == IN_COMMENT) {
            place = byte == '\n' ? IN_CODE : IN_COMMENT;
            *name = i + 1;
        } else if (byte == '"' || byte == ';') {
            place = byte == '"' ? IN_STRING : IN_COMMENT;
        } else if (ends_name(byte)) {
            *name = i + 1;
        }
    }
    return place;
}

struct candidates {
    const char *line; /* up to the end of the start of the name */
    size_t name;      /* where the name starts in it */
    size_t length;
    linenoiseCompletions *completions;
};

/* Adds the line with this name in place of its start, if the name is longer than that. */
static void add_candidate(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    const struct candidates *candidates = data;
    size_t start_length = candidates->length - candidates->name;
    size_t name_length = strlen(name->name);
    if (name_length <= start_length ||
        memcmp(name->name, candidates->line + candidates->name, start_length) != 0) {
        return;
    }
    size_t length = candidates->name + name_length;
    /* linenoise copies the candidate into the line without making room for it. */
    if (!line_editor_make_room(edited_line, length)) {
        return;
    }
    char *line = istle_allocate(length + 1);
    memcpy(line, candidates->line, candidates->name);
    memcpy(line + candidates->name, name->name, name_length + 1);
    linenoiseAddCompletion(candidates->completions, line);
    istle_free(line);
}

static void complete(const char *line, linenoiseCompletions *completions) {
    size_t name;
    enum place place = walk(IN_CODE, text_before->bytes, text_before->length, &name);
    size_t length = strlen(line);
    place = walk(place, line, length, &name);
    if (place != IN_CODE || name == length) {
        return;
    }
    struct text copy = {0}; /* making room may move the line */
    repl_add(&copy, line, length);
    struct candidates candidates = {
        .line = copy.bytes, .name = name, .length = length, .completions = completions};
    istle_global_names(edited_context, add_candidate, &candidates);
    istle_free(copy.bytes);
}

void completion_start(istle_context *context, struct linenoiseState *line,
                      const struct text *before) {
    edited_context = context;
    edited_line = line;
    text_before = before;
    linenoiseSetCompletionCallback(complete);
}

void completion_stop(void) {
    linenoiseSetCompletionCallback(NULL);
    edited_context = NULL;
    edited_line = NULL;
    text_before = NULL;
}
