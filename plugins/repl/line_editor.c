/*
 * Builds linenoise, kept unchanged in linenoise/, with the allocator of the core in place of the
 * one in the C library. The version is recorded in docs/tech-stack.md.
 */

#define _DEFAULT_SOURCE /* glibc hides the terminal functions from -std=c11 */

#include "istle.h"

/* Everything linenoise includes comes first, so that the macros below reach only its own code. */
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>

static char *duplicate(const char *text) {
    size_t size = strlen(text) + 1;
    return memcpy(istle_allocate(size), text, size);
}

#undef strdup /* a macro in some C libraries */
#define malloc istle_allocate
#define realloc istle_reallocate
#define free istle_free
#define strdup duplicate

#include "line_editor.h"
/* NOLINTNEXTLINE(bugprone-suspicious-include): with the allocator above */
#include "linenoise/linenoise.c"

bool line_editor_is_supported(void) { return isatty(STDIN_FILENO) && !isUnsupportedTerm(); }

bool line_editor_start(struct linenoiseState *state, const char *prompt) {
    char *buffer = istle_allocate(LINENOISE_INITIAL_BUFLEN);
    if (linenoiseEditStart(state, STDIN_FILENO, STDOUT_FILENO, buffer, LINENOISE_INITIAL_BUFLEN,
                           prompt) != 0) {
        istle_free(buffer);
        return false;
    }
    /* NOLINTNEXTLINE(bugprone-implicit-widening-of-multiplication-result): of linenoise */
    state->buflen_max = LINENOISE_MAX_LINE;
    /* Other fibers may write meanwhile, and their line breaks must still return to the margin. */
    struct termios mode;
    if (tcgetattr(STDIN_FILENO, &mode) == 0) {
        mode.c_oflag |= OPOST;
        tcsetattr(STDIN_FILENO, TCSANOW, &mode);
    }
    return true;
}

bool line_editor_make_room(struct linenoiseState *state, size_t length) {
    return linenoiseEditGrow(state, length + 1) == 0;
}

void line_editor_forget_history(void) {
    freeHistory();
    history = NULL;
    history_len = 0;
}

void line_editor_stop(struct linenoiseState *state) {
    linenoiseEditStop(state);
    istle_free(state->buf);
}
