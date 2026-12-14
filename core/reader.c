#include "internal.h"

#include <string.h>

struct reader {
    istle_context *context;
    const char *bytes;
    size_t length;
    size_t offset;
    size_t depth;
    struct position position; /* of the byte at offset */
};

static istle_status read_form(struct reader *reader, struct value *result);

/* --- Characters --- */

static bool at_end(const struct reader *reader) { return reader->offset == reader->length; }

static char peek(const struct reader *reader) { return reader->bytes[reader->offset]; }

/* Columns count characters, so the continuation bytes of UTF-8 do not move them. */
static void advance(struct reader *reader) {
    char byte = reader->bytes[reader->offset++];
    if (byte == '\n') {
        reader->position.line++;
        reader->position.column = 1;
    } else if (((unsigned char)byte & 0xC0) != 0x80) {
        reader->position.column++;
    }
}

static bool is_space(char byte) {
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
}

static bool is_digit(char byte) { return byte >= '0' && byte <= '9'; }

/* Everything left out is reserved for later syntax. */
static bool is_symbol_byte(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || is_digit(byte) ||
           (unsigned char)byte >= 0x80 || (byte != '\0' && strchr("+-*/=<>!?_%&", byte) != NULL);
}

static bool starts_number(const char *bytes, size_t length) {
    if (length > 1 && (bytes[0] == '-' || bytes[0] == '+')) {
        return is_digit(bytes[1]);
    }
    return length > 0 && is_digit(bytes[0]);
}

static void skip_blanks(struct reader *reader) {
    while (!at_end(reader)) {
        if (peek(reader) == ';') {
            while (!at_end(reader) && peek(reader) != '\n') {
                advance(reader);
            }
        } else if (is_space(peek(reader))) {
            advance(reader);
        } else {
            return;
        }
    }
}

/* --- Errors --- */

static istle_status fail_at(struct reader *reader, struct position position, const char *message) {
    core_fail(reader->context, "%s", message);
    core_locate_error(reader->context, position);
    return ISTLE_ERROR;
}

static istle_status fail_on_character(struct reader *reader) {
    char byte = peek(reader);
    if (byte < ' ' || byte > '~') {
        core_fail(reader->context, "unexpected character with code %d", (unsigned char)byte);
    } else {
        core_fail(reader->context, "unexpected character: %c", byte);
    }
    core_locate_error(reader->context, reader->position);
    return ISTLE_ERROR;
}

/* Atoms end at a blank, a comment or a parenthesis, so that a"b" or x'y are not two forms. */
static istle_status expect_delimiter(struct reader *reader) {
    if (at_end(reader)) {
        return ISTLE_OK;
    }
    char byte = peek(reader);
    bool delimiter = is_space(byte) || byte == '(' || byte == ')' || byte == ';';
    return delimiter ? ISTLE_OK : fail_on_character(reader);
}

/* --- Forms --- */

static istle_status read_number(struct reader *reader, const char *bytes, size_t length,
                                struct position start, struct value *result) {
    bool negative = bytes[0] == '-';
    /* Accumulates below zero, where the range reaches one further. */
    int64_t number = 0;
    for (size_t i = negative ? 1 : 0; i < length; i++) {
        if (!is_digit(bytes[i])) {
            core_fail(reader->context, "invalid number: %.*s", (int)(length > 100 ? 100 : length),
                      bytes);
            core_locate_error(reader->context, start);
            return ISTLE_ERROR;
        }
        int digit = bytes[i] - '0';
        if (number < (INT64_MIN + digit) / 10) {
            return fail_at(reader, start, "number does not fit in 64 bits");
        }
        number = number * 10 - digit;
    }
    if (!negative && number == INT64_MIN) {
        return fail_at(reader, start, "number does not fit in 64 bits");
    }
    *result = core_integer(negative ? number : -number);
    return expect_delimiter(reader);
}

static bool is_word(const char *bytes, size_t length, const char *word) {
    return length == strlen(word) && memcmp(bytes, word, length) == 0;
}

static istle_status read_atom(struct reader *reader, struct value *result) {
    struct position start = reader->position;
    const char *bytes = reader->bytes + reader->offset;
    size_t remaining = reader->length - reader->offset;
    bool number = starts_number(bytes, remaining);
    size_t length = 0;
    /* A number takes in the dots, so that the message for 1.5 shows all of it. */
    while (length < remaining &&
           (is_symbol_byte(bytes[length]) || (number && bytes[length] == '.'))) {
        length++;
        advance(reader);
    }
    if (length == 0) {
        return fail_on_character(reader);
    }
    if (number) {
        return read_number(reader, bytes, length, start, result);
    }
    if (is_word(bytes, length, "nil")) {
        *result = core_nil();
    } else if (is_word(bytes, length, "true")) {
        *result = core_boolean(true);
    } else if (is_word(bytes, length, "false")) {
        *result = core_boolean(false);
    } else {
        *result = core_symbol_value(core_intern(reader->context, bytes, length));
    }
    return expect_delimiter(reader);
}

bool core_is_symbol_name(const char *name) {
    size_t length = strlen(name);
    if (length == 0 || starts_number(name, length) || core_utf8_prefix(name, length) != length) {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        if (!is_symbol_byte(name[i])) {
            return false;
        }
    }
    return !is_word(name, length, "nil") && !is_word(name, length, "true") &&
           !is_word(name, length, "false");
}

/* Returns 0 for an unknown escape. */
static char unescape(char byte) {
    switch (byte) {
    case 'n':
        return '\n';
    case 't':
        return '\t';
    case 'r':
        return '\r';
    case '"':
    case '\\':
        return byte;
    default:
        return 0;
    }
}

static istle_status read_string(struct reader *reader, struct value *result) {
    struct position start = reader->position;
    advance(reader);
    size_t end = reader->offset;
    while (end < reader->length && reader->bytes[end] != '"') {
        end += reader->bytes[end] == '\\' ? 2 : 1;
    }
    if (end >= reader->length) {
        return fail_at(reader, start, "string is never closed");
    }
    /* Escapes only shrink the text, so this is enough room. */
    struct string *string = core_string_new(end - reader->offset);
    size_t length = 0;
    while (reader->offset < end) {
        char byte = peek(reader);
        if (byte == '\\') {
            struct position escape = reader->position;
            advance(reader);
            byte = unescape(peek(reader));
            if (byte == 0) {
                core_release_object(string);
                return fail_at(reader, escape, "unknown escape in string");
            }
        }
        string->bytes[length++] = byte;
        advance(reader);
    }
    string->bytes[length] = '\0';
    string->length = length;
    advance(reader);
    if (expect_delimiter(reader) != ISTLE_OK) {
        core_release_object(string);
        return ISTLE_ERROR;
    }
    *result = (struct value){.type = ISTLE_STRING, .as.string = string};
    return ISTLE_OK;
}

/* Reads forms up to a closing parenthesis or the end, whichever comes first. */
static istle_status read_sequence(struct reader *reader, struct node **result) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (;;) {
        skip_blanks(reader);
        if (at_end(reader) || peek(reader) == ')') {
            *result = first;
            return ISTLE_OK;
        }
        struct position position = reader->position;
        struct value form;
        if (read_form(reader, &form) != ISTLE_OK) {
            core_release_object(first);
            return ISTLE_ERROR;
        }
        *tail = core_node_new(form, NULL);
        (*tail)->position = position;
        tail = &(*tail)->rest;
    }
}

static istle_status read_list(struct reader *reader, struct value *result) {
    struct position start = reader->position;
    advance(reader);
    struct node *list;
    if (read_sequence(reader, &list) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    if (at_end(reader)) {
        core_release_object(list);
        return fail_at(reader, start, "list is never closed");
    }
    advance(reader);
    *result = core_list(list);
    return ISTLE_OK;
}

/* Reads 'form as (quote form). */
static istle_status read_quoted(struct reader *reader, struct value *result) {
    struct position start = reader->position;
    advance(reader);
    skip_blanks(reader);
    struct position position = reader->position;
    if (at_end(reader) || peek(reader) == ')') {
        return fail_at(reader, start, "nothing to quote");
    }
    struct value form;
    if (read_form(reader, &form) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    struct node *quoted = core_node_new(form, NULL);
    quoted->position = position;
    struct node *list = core_node_new(core_symbol_value(reader->context->quote), quoted);
    list->position = start;
    *result = core_list(list);
    return ISTLE_OK;
}

static istle_status read_form(struct reader *reader, struct value *result) {
    if (reader->depth == CORE_MAX_READ_DEPTH) {
        return fail_at(reader, reader->position, "code is nested too deeply");
    }
    reader->depth++;
    istle_status status;
    switch (peek(reader)) {
    case '(':
        status = read_list(reader, result);
        break;
    case '\'':
        status = read_quoted(reader, result);
        break;
    case '"':
        status = read_string(reader, result);
        break;
    default:
        status = read_atom(reader, result);
    }
    reader->depth--;
    return status;
}

istle_status core_read(istle_context *context, const struct symbol *source, const char *bytes,
                       size_t length, struct node **program) {
    struct reader reader = {.context = context,
                            .bytes = bytes,
                            .length = length,
                            .position = {.source = source, .line = 1, .column = 1}};
    size_t valid = core_utf8_prefix(bytes, length);
    if (valid < length) {
        while (reader.offset < valid) {
            advance(&reader);
        }
        return fail_at(&reader, reader.position, "source is not valid UTF-8");
    }
    if (read_sequence(&reader, program) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    if (!at_end(&reader)) {
        core_release_object(*program);
        return fail_at(&reader, reader.position, "unexpected )");
    }
    return ISTLE_OK;
}
