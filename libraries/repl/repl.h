#ifndef ISTLE_REPL_H
#define ISTLE_REPL_H

#include "istle.h"

#include "line_editor.h"

#include <stdbool.h>
#include <stddef.h>

/* What the files of the repl library share. */

struct text {
    char *bytes;
    size_t length;
    size_t capacity;
};

void repl_add(struct text *text, const char *bytes, size_t length);

/*
 * Lets Tab complete the names of the context while the line is edited, until completion_stop. The
 * text before it is what earlier lines left open, and says whether the line starts in a string.
 */
void completion_start(istle_context *context, struct linenoiseState *line,
                      const struct text *before);
void completion_stop(void);

/* The entries that the history keeps, in a session and when a file is opened. */
enum { HISTORY_LIMIT = 1000 };

/*
 * Starts the history with that of the file, which it cuts to the latest entries when there are
 * more. A file that does not exist is an empty history. Gives 0, or what errno said.
 */
int history_open(const char *path);

/* Adds an entry to the file, which only its owner can read. Gives 0, or what errno said. */
int history_write(const char *path, const char *entry);

/* repl/name-description: how a name is called and its documentation, as text. */
istle_status name_description(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result);

#endif
