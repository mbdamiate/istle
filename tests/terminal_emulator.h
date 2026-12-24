#ifndef ISTLE_TERMINAL_EMULATOR_H
#define ISTLE_TERMINAL_EMULATOR_H

#include "../libraries/terminal/width.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * A terminal in memory, which understands only the sequences that the terminal library writes and
 * notes when it receives any other. Each cell has its text and the style that it was written with.
 */

enum { EMULATOR_COLUMNS = 40, EMULATOR_ROWS = 12, EMULATOR_STYLE = 64, EMULATOR_TEXT = 64 };

struct emulator_cell {
    char text[EMULATOR_TEXT]; /* empty in the second column of a wide character */
    char style[EMULATOR_STYLE];
};

struct emulator {
    struct emulator_cell cells[EMULATOR_ROWS][EMULATOR_COLUMNS];
    char style[EMULATOR_STYLE]; /* the numbers of the latest one, without the first 0 */
    int row;
    int column;
    bool shows_cursor;
    bool is_whole; /* whether a program has the whole screen */
    bool failed;   /* whether something came that is not understood */
};

static void emulator_clear(struct emulator *emulator, int row, int column) {
    for (; column < EMULATOR_COLUMNS; column++) {
        struct emulator_cell *cell = &emulator->cells[row][column];
        memset(cell, 0, sizeof *cell);
        cell->text[0] = ' ';
        /* Terminals erase with the current background, so there should be none. */
        snprintf(cell->style, sizeof cell->style, "%s", emulator->style);
    }
}

static void emulator_start(struct emulator *emulator) {
    memset(emulator, 0, sizeof *emulator);
    emulator->shows_cursor = true;
    for (int row = 0; row < EMULATOR_ROWS; row++) {
        emulator_clear(emulator, row, 0);
    }
}

static void emulator_sequence(struct emulator *emulator, const char *parameters, char last) {
    static const char *const ignored[] = {"?7l", "?7h", "?2026h", "?2026l"};
    char whole[80];
    snprintf(whole, sizeof whole, "%s%c", parameters, last);
    if (last == 'H') {
        int row = 1;
        int column = 1;
        if (parameters[0] != '\0' && sscanf(parameters, "%d;%d", &row, &column) != 2) {
            emulator->failed = true;
        }
        emulator->failed = emulator->failed || row < 1 || row > EMULATOR_ROWS || column < 1 ||
                           column > EMULATOR_COLUMNS;
        emulator->row = emulator->failed ? 0 : row - 1;
        emulator->column = emulator->failed ? 0 : column - 1;
        return;
    }
    if (last == 'm' && parameters[0] == '0') {
        snprintf(emulator->style, sizeof emulator->style, "%s", parameters + 1);
        return;
    }
    if (strcmp(whole, "K") == 0) {
        emulator_clear(emulator, emulator->row, emulator->column);
        return;
    }
    if (strcmp(whole, "2J") == 0) {
        for (int row = 0; row < EMULATOR_ROWS; row++) {
            emulator_clear(emulator, row, 0);
        }
        return;
    }
    if (strcmp(whole, "?25h") == 0 || strcmp(whole, "?25l") == 0) {
        emulator->shows_cursor = last == 'h';
        return;
    }
    if (strcmp(whole, "?1049h") == 0 || strcmp(whole, "?1049l") == 0) {
        emulator->is_whole = last == 'h';
        return;
    }
    for (size_t i = 0; i < sizeof ignored / sizeof ignored[0]; i++) {
        if (strcmp(whole, ignored[i]) == 0) {
            return;
        }
    }
    emulator->failed = true;
}

static void emulator_character(struct emulator *emulator, const char *bytes, size_t size) {
    uint32_t character = character_at(bytes, size);
    size_t width = width_of(character);
    if (is_control(character) || emulator->row >= EMULATOR_ROWS) {
        emulator->failed = true;
        return;
    }
    struct emulator_cell *row = emulator->cells[emulator->row];
    if (width == 0) {
        int column = emulator->column - 1;
        while (column > 0 && row[column].text[0] == '\0') {
            column--;
        }
        if (column < 0) {
            emulator->failed = true;
        } else if (strlen(row[column].text) + size < EMULATOR_TEXT) {
            strncat(row[column].text, bytes, size);
        }
        return;
    }
    if (emulator->column + (int)width > EMULATOR_COLUMNS) {
        emulator->failed = true;
        return;
    }
    /* Writing over half of a wide character erases the other half. */
    if (row[emulator->column].text[0] == '\0' && emulator->column > 0) {
        strcpy(row[emulator->column - 1].text, " ");
    }
    int after = emulator->column + (int)width;
    if (after < EMULATOR_COLUMNS && row[after].text[0] == '\0') {
        strcpy(row[after].text, " ");
    }
    for (size_t i = 0; i < width; i++) {
        struct emulator_cell *cell = &row[emulator->column + (int)i];
        memset(cell, 0, sizeof *cell);
        memcpy(cell->text, bytes, i == 0 ? size : 0);
        snprintf(cell->style, sizeof cell->style, "%s", emulator->style);
    }
    emulator->column = after;
}

/* Receives whole sequences and characters. */
static void emulator_write(struct emulator *emulator, const char *bytes, size_t length) {
    for (size_t i = 0; i < length && !emulator->failed;) {
        if (bytes[i] != '\x1b') {
            size_t size = character_size(bytes[i]);
            if (i + size > length) {
                emulator->failed = true;
                return;
            }
            emulator_character(emulator, bytes + i, size);
            i += size;
            continue;
        }
        char parameters[EMULATOR_STYLE] = "";
        size_t start = i + 2;
        size_t end = start;
        while (end < length && strchr("0123456789;?", bytes[end]) != NULL && bytes[end] != '\0') {
            end++;
        }
        if (end >= length || bytes[i + 1] != '[' || end - start >= sizeof parameters) {
            emulator->failed = true;
            return;
        }
        memcpy(parameters, bytes + start, end - start);
        emulator_sequence(emulator, parameters, bytes[end]);
        i = end + 1;
    }
}

static inline bool emulator_same(const struct emulator *a, const struct emulator *b) {
    return memcmp(a->cells, b->cells, sizeof a->cells) == 0;
}

/* The text of a row, without the blanks at its end. Valid until the next call. */
static inline const char *emulator_row(const struct emulator *emulator, int row) {
    static char text[EMULATOR_COLUMNS * EMULATOR_TEXT];
    text[0] = '\0';
    for (int column = 0; column < EMULATOR_COLUMNS; column++) {
        strcat(text, emulator->cells[row][column].text);
    }
    size_t length = strlen(text);
    while (length > 0 && text[length - 1] == ' ') {
        text[--length] = '\0';
    }
    return text;
}

#endif
