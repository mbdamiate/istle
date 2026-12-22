#ifndef LAYOUT_H
#define LAYOUT_H

#include <stddef.h>

/* The one layout of Istle code (ADR-053), which istle format, format-source and the tests share. */

/* Why a source has no layout. The line and the column, in characters, start at 1. */
struct layout_problem {
    char message[64];
    size_t line;
    size_t column;
};

/*
 * Returns the source with the spaces between its forms written in the layout, to free with
 * istle_free, or NULL with the problem when the forms cannot be told apart. The text of comments
 * and strings, and which forms start a line, stay as they are.
 */
char *cli_layout(const char *source, size_t length, size_t *result_length,
                 struct layout_problem *problem);

#endif
