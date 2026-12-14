#ifndef ISTLE_REPL_LINE_EDITOR_H
#define ISTLE_REPL_LINE_EDITOR_H

#include "linenoise/linenoise.h"

#include <stdbool.h>

/* What the REPL needs from linenoise besides its own header. */

/* Whether standard input is a terminal where lines can be edited. */
bool line_editor_is_supported(void);

/* Shows the prompt and starts editing a line of any length. False if it is not possible. */
bool line_editor_start(struct linenoiseState *state, const char *prompt);

/* Gives the terminal back. */
void line_editor_stop(struct linenoiseState *state);

#endif
