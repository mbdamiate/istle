#ifndef ISTLE_TERMINAL_SCREEN_H
#define ISTLE_TERMINAL_SCREEN_H

#include "istle.h"

/* Bytes that grow. */
struct bytes {
    char *bytes;
    size_t length;
    size_t capacity;
};

void bytes_add(struct bytes *bytes, const char *more, size_t length);

/* How a program sets colors apart: not every terminal has them all, and not everyone wants any. */
struct palette {
    bool has_colors;
    bool has_all; /* those of 24 bits; otherwise the closest of the 256 */
};

struct palette palette_of_environment(void);

struct cell;

/* What each cell of a screen shows. */
struct screen {
    size_t columns;
    size_t rows;
    struct cell *cells;
    struct bytes text; /* of the cells */
};

/*
 * Lays out the lines, a list or a vector, each a string or a sequence of strings and tables. What
 * does not fit is cut. Faults if they are not such lines.
 */
istle_status screen_create(istle_context *context, istle_value lines, size_t columns, size_t rows,
                           struct screen *screen);
void screen_free(struct screen *screen);

/* Adds what turns one screen into another of the same size, or into it from nothing. */
void screen_change(const struct screen *before, const struct screen *after,
                   const struct palette *palette, struct bytes *output);

/* Adds a line as text, with sequences for its styles if the palette is not NULL. */
istle_status screen_style_line(istle_context *context, istle_value line,
                               const struct palette *palette, struct bytes *output);

#endif
