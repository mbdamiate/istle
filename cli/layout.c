#include "layout.h"

#include "istle.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

/*
 * The layout of a source, in one pass over its bytes. The reader of the core cannot serve here,
 * since it drops the comments, the lines and how each atom was written. What this accepts holds
 * every source that the reader accepts; atoms that only the reader refuses pass through unchanged.
 */

enum {
    MAX_DEPTH = 1000,    /* as the reader has it */
    MAX_LINE_BREAKS = 2, /* so at most one empty line */
    INDENTATION = 2,
};

/* Where the elements of a list or a vector go when they start a line. */
enum style {
    STYLE_UNKNOWN,  /* a list with no elements yet */
    STYLE_ELEMENTS, /* under the first element: vectors, names and lists that call nothing */
    STYLE_CALL,     /* under the first argument, if it is on the line of what is called */
    STYLE_BODY,     /* two columns inside the list */
};

struct level {
    char closing;
    enum style style;
    size_t line; /* where it opens, to say when it is never closed */
    size_t source_column;
    size_t column;     /* of the opening character, in the result, from 0 */
    size_t count;      /* of the elements so far */
    size_t first_line; /* of the first element, in the result */
    size_t argument;   /* the column of the first argument, or 0 when it starts a line */
    size_t names;      /* which element is a list of names, as the second one in let, or 0 */
};

enum previous { PREVIOUS_NONE, PREVIOUS_OPENING, PREVIOUS_FORM, PREVIOUS_COMMENT };

struct layout {
    const char *source;
    size_t length;
    size_t offset;
    size_t line; /* of the byte at offset, as the column */
    size_t column;
    char *result;
    size_t result_length;
    size_t capacity;
    size_t result_line;
    size_t result_column; /* from 0 */
    enum previous previous;
    struct level *levels;
    size_t depth;
    struct layout_problem *problem;
};

/* --- Characters --- */

static bool at_end(const struct layout *layout) { return layout->offset == layout->length; }

static char peek(const struct layout *layout) { return layout->source[layout->offset]; }

static bool continues_character(char byte) { return ((unsigned char)byte & 0xC0) == 0x80; }

static bool is_space(char byte) {
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
}

static bool is_digit(char byte) { return byte >= '0' && byte <= '9'; }

static bool is_name_byte(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || is_digit(byte) ||
           (unsigned char)byte >= 0x80 || (byte != '\0' && strchr("+-*/=<>!?_%&", byte) != NULL);
}

static bool starts_number(const char *bytes, size_t length) {
    if (length > 1 && (bytes[0] == '-' || bytes[0] == '+')) {
        return is_digit(bytes[1]);
    }
    return length > 0 && is_digit(bytes[0]);
}

static void advance(struct layout *layout) {
    char byte = layout->source[layout->offset++];
    if (byte == '\n') {
        layout->line++;
        layout->column = 1;
    } else if (!continues_character(byte)) {
        layout->column++;
    }
}

/* How many bytes the character at the start takes, or 0 if it is not valid UTF-8. */
static size_t character_size(const unsigned char *bytes, size_t length) {
    if (bytes[0] < 0x80) {
        return 1;
    }
    size_t size = bytes[0] >= 0xF0 ? 4 : bytes[0] >= 0xE0 ? 3 : 2;
    if (bytes[0] < 0xC2 || bytes[0] > 0xF4 || length < size) {
        return 0;
    }
    for (size_t i = 1; i < size; i++) {
        if (!continues_character((char)bytes[i])) {
            return 0;
        }
    }
    /* Longer than needed, half of a pair of UTF-16, or beyond the last character. */
    if ((bytes[0] == 0xE0 && bytes[1] < 0xA0) || (bytes[0] == 0xED && bytes[1] > 0x9F) ||
        (bytes[0] == 0xF0 && bytes[1] < 0x90) || (bytes[0] == 0xF4 && bytes[1] > 0x8F)) {
        return 0;
    }
    return size;
}

/* --- Problems --- */

static bool fail(struct layout *layout, size_t line, size_t column, const char *message) {
    snprintf(layout->problem->message, sizeof layout->problem->message, "%s", message);
    layout->problem->line = line;
    layout->problem->column = column;
    return false;
}

static bool fail_on_character(struct layout *layout) {
    char message[sizeof layout->problem->message];
    char byte = peek(layout);
    if (byte == ')' || byte == ']') {
        snprintf(message, sizeof message, "unexpected %c", byte);
    } else if (byte < ' ' || byte > '~') {
        snprintf(message, sizeof message, "unexpected character with code %d", (unsigned char)byte);
    } else {
        snprintf(message, sizeof message, "unexpected character: %c", byte);
    }
    return fail(layout, layout->line, layout->column, message);
}

static bool check_characters(struct layout *layout) {
    size_t line = 1;
    size_t column = 1;
    for (size_t offset = 0; offset < layout->length;) {
        size_t size =
            character_size((const unsigned char *)layout->source + offset, layout->length - offset);
        if (size == 0) {
            return fail(layout, line, column, "source is not valid UTF-8");
        }
        if (layout->source[offset] == '\n') {
            line++;
            column = 1;
        } else {
            column++;
        }
        offset += size;
    }
    return true;
}

/* --- The result --- */

static void reserve(struct layout *layout, size_t length) {
    if (layout->capacity - layout->result_length < length) {
        layout->capacity = (layout->capacity + length) * 2;
        layout->result = istle_reallocate(layout->result, layout->capacity);
    }
}

static void write_repeated(struct layout *layout, char byte, size_t count) {
    if (count == 0) {
        return;
    }
    reserve(layout, count);
    memset(layout->result + layout->result_length, byte, count);
    layout->result_length += count;
    if (byte == '\n') {
        layout->result_line += count;
        layout->result_column = 0;
    } else {
        layout->result_column += count;
    }
}

/* Writes the bytes of the source from an offset up to another. */
static void write_source(struct layout *layout, size_t start, size_t end) {
    reserve(layout, end - start);
    for (size_t i = start; i < end; i++) {
        char byte = layout->source[i];
        layout->result[layout->result_length++] = byte;
        if (byte == '\n') {
            layout->result_line++;
            layout->result_column = 0;
        } else if (!continues_character(byte)) {
            layout->result_column++;
        }
    }
}

/* The column of an element that starts a line, or of a comment before one. */
static size_t indentation(const struct layout *layout) {
    if (layout->depth == 0) {
        return 0;
    }
    const struct level *level = &layout->levels[layout->depth - 1];
    switch (level->style) {
    case STYLE_UNKNOWN:
    case STYLE_ELEMENTS:
        return level->column + 1;
    case STYLE_CALL:
        if (level->argument > 0) {
            return level->argument;
        }
        break;
    case STYLE_BODY:
        break;
    }
    return level->column + INDENTATION;
}

/* Writes the space before a form or a comment that has this many line breaks before it. */
static void separate(struct layout *layout, size_t line_breaks) {
    if (layout->previous == PREVIOUS_NONE || layout->previous == PREVIOUS_OPENING) {
        return;
    }
    if (line_breaks == 0) {
        write_repeated(layout, ' ', 1);
        return;
    }
    write_repeated(layout, '\n', line_breaks < MAX_LINE_BREAKS ? line_breaks : MAX_LINE_BREAKS);
    write_repeated(layout, ' ', indentation(layout));
}

/* --- Forms --- */

static bool is_word(const char *bytes, size_t length, const char *word) {
    return length == strlen(word) && memcmp(bytes, word, length) == 0;
}

/* Which element of a form with this name is a list of names, counted from 1, or 0 without one. */
static size_t names_position(const char *name, size_t length) {
    if (is_word(name, length, "property")) {
        return 3;
    }
    return is_word(name, length, "let") || is_word(name, length, "loop") ||
                   is_word(name, length, "function") || is_word(name, length, "macro")
               ? 2
               : 0;
}

/* Whether what follows the name is a body, or reads as one. */
static bool has_body(const char *name, size_t length) {
    static const char *const names[] = {"define", "if",     "match", "when",      "unless",
                                        "use",    "export", "test",  "test-fault"};
    static const char prefix[] = "with-"; /* of functions that give something to another */
    if (names_position(name, length) > 0 ||
        (length > sizeof prefix - 1 && memcmp(name, prefix, sizeof prefix - 1) == 0)) {
        return true;
    }
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (is_word(name, length, names[i])) {
            return true;
        }
    }
    return false;
}

/* The first element of a list, which says how the others go. */
enum first { FIRST_NAME, FIRST_LIST, FIRST_OTHER };

/*
 * Counts an element that is about to be written in the list or vector around it, and returns the
 * style that it has if it is a list. The bytes are those of the element when it is a name.
 */
static enum style count_element(struct layout *layout, enum first kind, const char *name,
                                size_t length) {
    if (layout->depth == 0) {
        return STYLE_UNKNOWN;
    }
    struct level *level = &layout->levels[layout->depth - 1];
    level->count++;
    if (level->count == 1) {
        level->first_line = layout->result_line;
        if (level->style == STYLE_UNKNOWN) {
            level->style = kind == FIRST_OTHER ? STYLE_ELEMENTS : STYLE_CALL;
            if (kind == FIRST_NAME) {
                level->style = has_body(name, length) ? STYLE_BODY : STYLE_CALL;
                level->names = names_position(name, length);
            }
        }
    } else if (level->count == 2 && level->first_line == layout->result_line) {
        level->argument = layout->result_column;
    }
    return level->count == level->names ? STYLE_ELEMENTS : STYLE_UNKNOWN;
}

static void open_level(struct layout *layout) {
    bool vector = peek(layout) == '[';
    enum style style = count_element(layout, vector ? FIRST_OTHER : FIRST_LIST, NULL, 0);
    layout->levels[layout->depth++] = (struct level){
        .closing = vector ? ']' : ')',
        .style = vector ? STYLE_ELEMENTS : style,
        .line = layout->line,
        .source_column = layout->column,
        .column = layout->result_column,
    };
    write_source(layout, layout->offset, layout->offset + 1);
    advance(layout);
    layout->previous = PREVIOUS_OPENING;
}

static bool close_level(struct layout *layout) {
    if (layout->depth == 0 || layout->levels[layout->depth - 1].closing != peek(layout)) {
        return fail_on_character(layout);
    }
    if (layout->previous == PREVIOUS_COMMENT) { /* which would take it in */
        separate(layout, 1);
    }
    layout->depth--;
    write_source(layout, layout->offset, layout->offset + 1);
    advance(layout);
    layout->previous = PREVIOUS_FORM;
    return true;
}

/* As the reader has it, so that spaces never make two forms of what it refuses as one. */
static bool expect_delimiter(struct layout *layout) {
    layout->previous = PREVIOUS_FORM;
    if (at_end(layout) || is_space(peek(layout)) ||
        (peek(layout) != '\0' && strchr("()[];", peek(layout)) != NULL)) {
        return true;
    }
    return fail_on_character(layout);
}

static bool copy_string(struct layout *layout) {
    size_t end = layout->offset + 1;
    while (end < layout->length && layout->source[end] != '"') {
        end += layout->source[end] == '\\' ? 2 : 1;
    }
    if (end >= layout->length) {
        return fail(layout, layout->line, layout->column, "string is never closed");
    }
    count_element(layout, FIRST_OTHER, NULL, 0);
    write_source(layout, layout->offset, end + 1);
    while (layout->offset <= end) {
        advance(layout);
    }
    return expect_delimiter(layout);
}

/* Copies a name, a number or a keyword. */
static bool copy_atom(struct layout *layout) {
    const char *bytes = layout->source + layout->offset;
    size_t remaining = layout->length - layout->offset;
    bool keyword = bytes[0] == ':';
    bool number = starts_number(bytes, remaining);
    size_t length = keyword ? 1 : 0;
    while (length < remaining &&
           (is_name_byte(bytes[length]) || (number && bytes[length] == '.'))) {
        length++;
    }
    if (length == 0) {
        return fail_on_character(layout);
    }
    count_element(layout, keyword || number ? FIRST_OTHER : FIRST_NAME, bytes, length);
    write_source(layout, layout->offset, layout->offset + length);
    for (size_t i = 0; i < length; i++) {
        advance(layout);
    }
    return expect_delimiter(layout);
}

static void copy_comment(struct layout *layout) {
    size_t start = layout->offset;
    while (!at_end(layout) && peek(layout) != '\n') {
        advance(layout);
    }
    size_t end = layout->offset;
    while (is_space(layout->source[end - 1])) {
        end--;
    }
    write_source(layout, start, end);
    layout->previous = PREVIOUS_COMMENT;
}

/* Skips spaces and returns how many line breaks they have. */
static size_t skip_spaces(struct layout *layout) {
    size_t line_breaks = 0;
    while (!at_end(layout) && is_space(peek(layout))) {
        line_breaks += peek(layout) == '\n';
        advance(layout);
    }
    return line_breaks;
}

static bool write_forms(struct layout *layout) {
    for (;;) {
        size_t line_breaks = skip_spaces(layout);
        if (at_end(layout)) {
            break;
        }
        char byte = peek(layout);
        if (byte == ')' || byte == ']') {
            if (!close_level(layout)) {
                return false;
            }
            continue;
        }
        if (byte == ';') {
            separate(layout, line_breaks);
            copy_comment(layout);
            continue;
        }
        if (layout->depth == MAX_DEPTH) {
            return fail(layout, layout->line, layout->column, "code is nested too deeply");
        }
        separate(layout, line_breaks);
        if (byte == '(' || byte == '[') {
            open_level(layout);
        } else if (!(byte == '"' ? copy_string(layout) : copy_atom(layout))) {
            return false;
        }
    }
    if (layout->depth > 0) {
        const struct level *level = &layout->levels[layout->depth - 1];
        return fail(layout, level->line, level->source_column,
                    level->closing == ')' ? "list is never closed" : "vector is never closed");
    }
    if (layout->previous != PREVIOUS_NONE) {
        write_repeated(layout, '\n', 1);
    }
    return true;
}

char *cli_layout(const char *source, size_t length, size_t *result_length,
                 struct layout_problem *problem) {
    struct layout layout = {
        .source = source,
        .length = length,
        .line = 1,
        .column = 1,
        .capacity = length + 1,
        .problem = problem,
    };
    if (!check_characters(&layout)) {
        return NULL;
    }
    layout.result = istle_allocate(layout.capacity);
    layout.levels = istle_allocate(MAX_DEPTH * sizeof *layout.levels);
    bool written = write_forms(&layout);
    istle_free(layout.levels);
    if (!written) {
        istle_free(layout.result);
        return NULL;
    }
    *result_length = layout.result_length;
    return layout.result;
}
