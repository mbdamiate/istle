#include "screen.h"
#include "width.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What programs give to draw, and the sequences of ANSI that show it. */

void bytes_add(struct bytes *bytes, const char *more, size_t length) {
    if (bytes->capacity - bytes->length < length) {
        bytes->capacity = (bytes->length + length) * 2;
        bytes->bytes = istle_reallocate(bytes->bytes, bytes->capacity);
    }
    if (length > 0) {
        memcpy(bytes->bytes + bytes->length, more, length);
        bytes->length += length;
    }
}

static void add_text(struct bytes *bytes, const char *text) {
    bytes_add(bytes, text, strlen(text));
}

/* --- Styles --- */

enum color_kind { COLOR_NONE, COLOR_INDEX, COLOR_EXACT };

struct color {
    enum color_kind kind;
    uint32_t value; /* from 0 to 255, or three bytes for red, green and blue */
};

enum { BOLD = 1, DIM = 2, ITALIC = 4, UNDERLINE = 8, REVERSE = 16 };

struct style {
    struct color color;
    struct color background;
    unsigned attributes;
};

static bool same_color(struct color a, struct color b) {
    return a.kind == b.kind && a.value == b.value;
}

static bool same_style(const struct style *a, const struct style *b) {
    return same_color(a->color, b->color) && same_color(a->background, b->background) &&
           a->attributes == b->attributes;
}

struct palette palette_of_environment(void) {
    const char *refusal = getenv("NO_COLOR");
    const char *colors = getenv("COLORTERM");
    return (struct palette){.has_colors = refusal == NULL || refusal[0] == '\0',
                            .has_all = colors != NULL && (strcmp(colors, "truecolor") == 0 ||
                                                          strcmp(colors, "24bit") == 0)};
}

static uint32_t distance(const int *a, const int *b) {
    uint32_t sum = 0;
    for (int i = 0; i < 3; i++) {
        sum += (uint32_t)((a[i] - b[i]) * (a[i] - b[i]));
    }
    return sum;
}

/* The closest of the colors from 16 to 255: a cube of six levels for each part, and 24 grays. */
static uint32_t closest_index(uint32_t value) {
    static const int levels[] = {0, 95, 135, 175, 215, 255};
    const int parts[] = {(int)(value >> 16 & 255), (int)(value >> 8 & 255), (int)(value & 255)};
    int in_cube[3];
    uint32_t index = 0;
    for (int i = 0; i < 3; i++) {
        uint32_t level = 0;
        while (level < 5 && parts[i] * 2 > levels[level] + levels[level + 1]) {
            level++;
        }
        in_cube[i] = levels[level];
        index = index * 6 + level;
    }
    int gray = ((parts[0] + parts[1] + parts[2]) / 3 - 3) / 10;
    gray = gray < 0 ? 0 : gray > 23 ? 23 : gray;
    const int in_grays[] = {gray * 10 + 8, gray * 10 + 8, gray * 10 + 8};
    return distance(parts, in_grays) < distance(parts, in_cube) ? 232 + (uint32_t)gray : 16 + index;
}

/* The first is the number that starts the colors of the text, 30, or of the background, 40. */
static void add_color(struct bytes *output, struct color color, unsigned first, bool has_all) {
    char text[32];
    if (color.kind == COLOR_EXACT && has_all) {
        snprintf(text, sizeof text, ";%u;2;%u;%u;%u", first + 8, (unsigned)(color.value >> 16),
                 (unsigned)(color.value >> 8 & 255), (unsigned)(color.value & 255));
    } else {
        unsigned index =
            (unsigned)(color.kind == COLOR_EXACT ? closest_index(color.value) : color.value);
        if (index < 16) {
            snprintf(text, sizeof text, ";%u", index < 8 ? first + index : first + 52 + index);
        } else {
            snprintf(text, sizeof text, ";%u;5;%u", first + 8, index);
        }
    }
    add_text(output, text);
}

/* Starts from no style at all, whatever there was before. */
static void add_style(struct bytes *output, const struct style *style,
                      const struct palette *palette) {
    static const char *const attributes[] = {";1", ";2", ";3", ";4", ";7"};
    add_text(output, "\x1b[0");
    for (size_t i = 0; i < sizeof attributes / sizeof attributes[0]; i++) {
        if ((style->attributes & 1U << i) != 0) {
            add_text(output, attributes[i]);
        }
    }
    if (palette->has_colors && style->color.kind != COLOR_NONE) {
        add_color(output, style->color, 30, palette->has_all);
    }
    if (palette->has_colors && style->background.kind != COLOR_NONE) {
        add_color(output, style->background, 40, palette->has_all);
    }
    add_text(output, "m");
}

/* --- Reading what a program gives --- */

static bool read_color_name(const char *name, struct color *color) {
    static const char *const names[] = {"black", "red",     "green", "yellow",
                                        "blue",  "magenta", "cyan",  "white"};
    static const char bright[] = "bright-";
    uint32_t first = 0;
    if (strncmp(name, bright, sizeof bright - 1) == 0) {
        name += sizeof bright - 1;
        first = 8;
    }
    for (uint32_t i = 0; i < 8; i++) {
        if (strcmp(name, names[i]) == 0) {
            *color = (struct color){COLOR_INDEX, first + i};
            return true;
        }
    }
    return false;
}

static bool read_color_digits(const char *text, size_t length, struct color *color) {
    static const char digits[] = "0123456789abcdefABCDEF";
    if (length != 7 || text[0] != '#' || strspn(text + 1, digits) != 6) {
        return false;
    }
    *color = (struct color){COLOR_EXACT, (uint32_t)strtoul(text + 1, NULL, 16)};
    return true;
}

static istle_status read_color(istle_context *context, istle_value value, struct color *color) {
    const char *text;
    size_t length;
    int64_t index;
    bool is_color = false;
    switch (istle_type_of(value)) {
    case ISTLE_NIL:
        return ISTLE_OK;
    case ISTLE_KEYWORD:
        if (istle_get_keyword(context, value, &text) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        is_color = read_color_name(text, color);
        break;
    case ISTLE_INTEGER:
        if (istle_get_integer(context, value, &index) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        is_color = index >= 0 && index <= 255;
        *color = (struct color){COLOR_INDEX, is_color ? (uint32_t)index : 0};
        break;
    case ISTLE_STRING:
        if (istle_get_string(context, value, &text, &length) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        is_color = read_color_digits(text, length, color);
        break;
    default:
        break;
    }
    return is_color ? ISTLE_OK
                    : istle_fault(context, "a color is a name such as :red, an integer from 0 to "
                                           "255 or a string such as \"#ff8000\"");
}

/* A piece of a line: its text and how it looks. */
struct piece {
    const char *text;
    size_t length;
    struct style style;
};

static istle_status read_pair(istle_context *context, const istle_value *pair,
                              struct piece *piece) {
    static const char *const attributes[] = {"bold", "dim", "italic", "underline", "reverse"};
    const char *name = "";
    if (istle_type_of(pair[0]) == ISTLE_KEYWORD &&
        istle_get_keyword(context, pair[0], &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (strcmp(name, "text") == 0 && istle_type_of(pair[1]) == ISTLE_STRING) {
        return istle_get_string(context, pair[1], &piece->text, &piece->length);
    }
    if (strcmp(name, "color") == 0) {
        return read_color(context, pair[1], &piece->style.color);
    }
    if (strcmp(name, "background") == 0) {
        return read_color(context, pair[1], &piece->style.background);
    }
    for (size_t i = 0; i < sizeof attributes / sizeof attributes[0]; i++) {
        if (strcmp(name, attributes[i]) == 0) {
            bool is_on = istle_type_of(pair[1]) != ISTLE_NIL;
            if (istle_type_of(pair[1]) == ISTLE_BOOLEAN &&
                istle_get_boolean(context, pair[1], &is_on) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            piece->style.attributes |= is_on ? 1U << i : 0;
            return ISTLE_OK;
        }
    }
    return istle_fault(context, "a piece of a line has a string as its :text and, if any, :color, "
                                ":background, :bold, :dim, :italic, :underline and :reverse");
}

static istle_status read_piece(istle_context *context, istle_value value, struct piece *piece) {
    *piece = (struct piece){0};
    if (istle_type_of(value) == ISTLE_STRING) {
        return istle_get_string(context, value, &piece->text, &piece->length);
    }
    if (istle_type_of(value) != ISTLE_TABLE) {
        return istle_fault(context, "a piece of a line is a string or a table with its :text");
    }
    size_t count;
    istle_value *pairs;
    if (istle_get_pairs(context, value, &count, &pairs) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        status = read_pair(context, pairs + 2 * i, piece);
    }
    istle_free(pairs);
    if (status == ISTLE_OK && piece->text == NULL) {
        return istle_fault(context, "a piece of a line needs its :text, a string");
    }
    return status;
}

/* Calls the action with each piece of a line. */
typedef void piece_action(void *data, const struct piece *piece);

static istle_status walk_line(istle_context *context, istle_value line, piece_action *action,
                              void *data) {
    struct piece piece;
    if (istle_type_of(line) == ISTLE_STRING) {
        if (read_piece(context, line, &piece) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        action(data, &piece);
        return istle_limit_spend(context, piece.length / 16, 0);
    }
    if (istle_type_of(line) != ISTLE_VECTOR && istle_type_of(line) != ISTLE_LIST) {
        return istle_fault(context, "a line is a string or a vector of its pieces");
    }
    size_t count;
    istle_value *pieces;
    if (istle_get_elements(context, line, &count, &pieces) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        status = read_piece(context, pieces[i], &piece);
        if (status == ISTLE_OK) {
            action(data, &piece);
            status = istle_limit_spend(context, 1 + piece.length / 16, 0);
        }
    }
    istle_free(pieces);
    return status;
}

/* --- Lines as text --- */

struct styling {
    const struct palette *palette;
    struct bytes *output;
};

static void style_piece(void *data, const struct piece *piece) {
    static const struct style plain = {0};
    const struct styling *styling = data;
    bool is_styled = styling->palette != NULL && !same_style(&piece->style, &plain);
    if (is_styled) {
        add_style(styling->output, &piece->style, styling->palette);
    }
    for (size_t i = 0; i < piece->length;) {
        size_t size = character_size(piece->text[i]);
        char byte = piece->text[i];
        if (byte == '\n' || byte == '\t' || !is_control(character_at(piece->text + i, size))) {
            bytes_add(styling->output, piece->text + i, size);
        }
        i += size;
    }
    if (is_styled) {
        add_text(styling->output, "\x1b[0m");
    }
}

istle_status screen_style_line(istle_context *context, istle_value line,
                               const struct palette *palette, struct bytes *output) {
    struct styling styling = {palette, output};
    return walk_line(context, line, style_piece, &styling);
}

/* --- Screens --- */

/* A character and the marks over it. A wide one leaves the next cell without text or width. */
struct cell {
    struct style style;
    size_t start; /* in the text of the screen */
    size_t length;
    size_t width;
    bool has_marks;
};

/* A row while it is filled in. */
struct row {
    struct screen *screen;
    struct cell *cells;
    size_t column;
    bool is_full;
};

static void place(struct row *row, const char *character, size_t size, const struct style *style) {
    size_t width = width_of(character_at(character, size));
    struct screen *screen = row->screen;
    if (width == 0) {
        size_t last = row->column;
        while (last > 0 && row->cells[last - 1].width == 0) {
            last--;
        }
        if (last > 0 && !row->is_full) { /* a mark needs something under it */
            struct cell *cell = &row->cells[last - 1];
            bytes_add(&screen->text, character, size);
            cell->length += size;
            cell->has_marks = true;
        }
        return;
    }
    if (row->is_full || row->column + width > screen->columns) {
        row->is_full = true;
        return;
    }
    row->cells[row->column] = (struct cell){
        .style = *style, .start = screen->text.length, .length = size, .width = width};
    bytes_add(&screen->text, character, size);
    if (width == 2) {
        row->cells[row->column + 1] = (struct cell){.style = *style, .start = screen->text.length};
    }
    row->column += width;
}

static void place_piece(void *data, const struct piece *piece) {
    struct row *row = data;
    for (size_t i = 0; i < piece->length && !row->is_full;) {
        size_t size = character_size(piece->text[i]);
        if (piece->text[i] == '\t') {
            place(row, " ", 1, &piece->style);
        } else if (!is_control(character_at(piece->text + i, size))) {
            place(row, piece->text + i, size, &piece->style);
        }
        i += size;
    }
}

istle_status screen_create(istle_context *context, istle_value lines, size_t columns, size_t rows,
                           struct screen *screen) {
    *screen = (struct screen){.columns = columns, .rows = rows};
    if (istle_type_of(lines) != ISTLE_VECTOR && istle_type_of(lines) != ISTLE_LIST) {
        return istle_fault(context, "expected the lines in a vector");
    }
    size_t area = columns * rows;
    size_t count;
    istle_value *elements;
    if (istle_limit_spend(context, area / 16, area * sizeof *screen->cells) != ISTLE_OK ||
        istle_get_elements(context, lines, &count, &elements) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    bytes_add(&screen->text, " ", 1); /* what an empty cell shows */
    screen->cells = istle_allocate(area * sizeof *screen->cells);
    for (size_t i = 0; i < area; i++) {
        screen->cells[i] = (struct cell){.length = 1, .width = 1};
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        /* Those that do not fit are checked too, or a defect would depend on the size. */
        struct row row = {.screen = screen, .is_full = i >= rows};
        row.cells = row.is_full ? NULL : screen->cells + i * columns;
        status = walk_line(context, elements[i], place_piece, &row);
    }
    istle_free(elements);
    if (status != ISTLE_OK) {
        screen_free(screen);
    }
    return status;
}

void screen_free(struct screen *screen) {
    istle_free(screen->cells);
    istle_free(screen->text.bytes);
    *screen = (struct screen){0};
}

static bool same_cell(const struct screen *before, const struct cell *a, const struct screen *after,
                      const struct cell *b) {
    return a->length == b->length && a->width == b->width && same_style(&a->style, &b->style) &&
           memcmp(before->text.bytes + a->start, after->text.bytes + b->start, a->length) == 0;
}

/* Whether a terminal may count the columns of the row in another way, as with joined emoji. */
static bool has_marks(const struct cell *cells, size_t columns) {
    for (size_t i = 0; i < columns; i++) {
        if (cells[i].has_marks) {
            return true;
        }
    }
    return false;
}

static void change_row(const struct screen *before, const struct screen *after, size_t row,
                       const struct palette *palette, struct bytes *output) {
    static const struct style plain = {0};
    size_t columns = after->columns;
    const struct cell *cells = after->cells + row * columns;
    const struct cell *old = before == NULL ? NULL : before->cells + row * columns;
    /* Blanks up to the end of the row are erased instead of written. */
    size_t blank = columns;
    while (blank > 0 && cells[blank - 1].start == 0 && cells[blank - 1].length == 1) {
        blank--;
    }
    size_t start = 0;
    size_t end = columns;
    if (old == NULL && blank == 0) {
        return;
    }
    if (old != NULL) {
        while (start < columns && same_cell(before, &old[start], after, &cells[start])) {
            start++;
        }
        if (start == columns) {
            return;
        }
        while (same_cell(before, &old[end - 1], after, &cells[end - 1])) {
            end--;
        }
        if (has_marks(old, columns) || has_marks(cells, columns)) {
            start = 0;
            end = columns;
        }
    }
    while (start > 0 && cells[start].width == 0) {
        start--;
    }
    char place[48];
    snprintf(place, sizeof place, "\x1b[%zu;%zuH", row + 1, start + 1);
    add_text(output, place);
    bool erases = end > blank && columns - blank > 3;
    size_t written_end = erases ? (blank > start ? blank : start) : end;
    struct style style = plain;
    for (size_t i = start; i < written_end; i++) {
        if (!same_style(&style, &cells[i].style)) {
            style = cells[i].style;
            add_style(output, &style, palette);
        }
        bytes_add(output, after->text.bytes + cells[i].start, cells[i].length);
    }
    if (!same_style(&style, &plain)) {
        add_text(output, "\x1b[0m");
    }
    if (erases) {
        add_text(output, "\x1b[K");
    }
}

void screen_change(const struct screen *before, const struct screen *after,
                   const struct palette *palette, struct bytes *output) {
    if (before == NULL) {
        add_text(output, "\x1b[0m\x1b[2J");
    }
    for (size_t row = 0; row < after->rows; row++) {
        change_row(before, after, row, palette, output);
    }
}
