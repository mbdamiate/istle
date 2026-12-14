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

/* --- Faults --- */

static istle_status fault_at(struct reader *reader, struct position position, const char *message) {
    core_fault(reader->context, "%s", message);
    core_locate_fault(reader->context, position);
    return ISTLE_FAULT;
}

/* For faults that more text could solve. */
static istle_status fault_incomplete(struct reader *reader, struct position position,
                                     const char *message) {
    fault_at(reader, position, message);
    return ISTLE_INCOMPLETE;
}

static istle_status fault_on_character(struct reader *reader) {
    char byte = peek(reader);
    if (byte == ')' || byte == ']') {
        core_fault(reader->context, "unexpected %c", byte);
    } else if (byte < ' ' || byte > '~') {
        core_fault(reader->context, "unexpected character with code %d", (unsigned char)byte);
    } else {
        core_fault(reader->context, "unexpected character: %c", byte);
    }
    core_locate_fault(reader->context, reader->position);
    return ISTLE_FAULT;
}

/* Atoms end at a blank, a comment, a parenthesis or a bracket, so that a"b" or x'y are not two
 * forms. */
static istle_status expect_delimiter(struct reader *reader) {
    if (at_end(reader)) {
        return ISTLE_OK;
    }
    char byte = peek(reader);
    bool delimiter = is_space(byte) || (byte != '\0' && strchr("()[];", byte) != NULL);
    return delimiter ? ISTLE_OK : fault_on_character(reader);
}

/* --- Forms --- */

static size_t skip_digits(const char *bytes, size_t length, size_t offset) {
    while (offset < length && is_digit(bytes[offset])) {
        offset++;
    }
    return offset;
}

/* Tells an integer from a float, such as -1.5e-3. Returns false if the token is neither. */
static bool check_number(const char *bytes, size_t length, bool *is_float) {
    size_t start = bytes[0] == '-' ? 1 : 0;
    size_t end = skip_digits(bytes, length, start);
    bool valid = end > start;
    *is_float = false;
    if (end < length && bytes[end] == '.') {
        *is_float = true;
        start = end + 1;
        end = skip_digits(bytes, length, start);
        valid = valid && end > start;
    }
    if (end < length && bytes[end] == 'e') {
        *is_float = true;
        start = end + 1;
        if (start < length && bytes[start] == '-') {
            start++;
        }
        end = skip_digits(bytes, length, start);
        valid = valid && end > start;
    }
    return valid && end == length;
}

static bool parse_integer(const char *bytes, size_t length, int64_t *result) {
    bool negative = bytes[0] == '-';
    /* Accumulates below zero, where the range reaches one further. */
    int64_t number = 0;
    for (size_t i = negative ? 1 : 0; i < length; i++) {
        int digit = bytes[i] - '0';
        if (number < (INT64_MIN + digit) / 10) {
            return false;
        }
        number = number * 10 - digit;
    }
    if (!negative && number == INT64_MIN) {
        return false;
    }
    *result = negative ? number : -number;
    return true;
}

static istle_status fault_on_token(struct reader *reader, struct position start,
                                   const char *problem, const char *bytes, size_t length) {
    core_fault(reader->context, "%s: %.*s", problem, (int)(length > 100 ? 100 : length), bytes);
    core_locate_fault(reader->context, start);
    return ISTLE_FAULT;
}

static istle_status read_number(struct reader *reader, const char *bytes, size_t length,
                                struct position start, struct value *result) {
    bool is_float;
    if (!check_number(bytes, length, &is_float)) {
        return fault_on_token(reader, start, "invalid number", bytes, length);
    }
    if (is_float) {
        double number;
        if (!core_parse_float(bytes, length, &number)) {
            return fault_at(reader, start, "number does not fit in a float");
        }
        *result = core_float(number);
    } else {
        int64_t number;
        if (!parse_integer(bytes, length, &number)) {
            return fault_at(reader, start, "number does not fit in 64 bits");
        }
        *result = core_integer(number);
    }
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
    /* A number takes in the dots, which no name may have. */
    while (length < remaining &&
           (is_symbol_byte(bytes[length]) || (number && bytes[length] == '.'))) {
        length++;
        advance(reader);
    }
    if (length == 0) {
        return fault_on_character(reader);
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

bool core_is_name(const char *name) {
    size_t length = strlen(name);
    if (length == 0 || starts_number(name, length) || core_utf8_prefix(name, length) != length) {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        if (!is_symbol_byte(name[i])) {
            return false;
        }
    }
    return true;
}

bool core_is_symbol_name(const char *name) {
    size_t length = strlen(name);
    return core_is_name(name) && !is_word(name, length, "nil") && !is_word(name, length, "true") &&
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
        return fault_incomplete(reader, start, "string is never closed");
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
                return fault_at(reader, escape, "unknown escape in string");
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
        return ISTLE_FAULT;
    }
    *result = (struct value){.type = ISTLE_STRING, .as.string = string};
    return ISTLE_OK;
}

static istle_status read_keyword(struct reader *reader, struct value *result) {
    struct position start = reader->position;
    advance(reader);
    const char *bytes = reader->bytes + reader->offset;
    size_t remaining = reader->length - reader->offset;
    size_t length = 0;
    while (length < remaining && is_symbol_byte(bytes[length])) {
        length++;
        advance(reader);
    }
    if (length == 0) {
        return fault_at(reader, start, "keyword has no name");
    }
    if (starts_number(bytes, length)) {
        return fault_on_token(reader, start, "invalid keyword", bytes - 1, length + 1);
    }
    *result = core_keyword(core_intern(reader->context, bytes, length));
    return expect_delimiter(reader);
}

static bool at_closing(const struct reader *reader) {
    return !at_end(reader) && (peek(reader) == ')' || peek(reader) == ']');
}

/* Reads forms up to a closing parenthesis or bracket or the end, whichever comes first. */
static istle_status read_sequence(struct reader *reader, struct node **result) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (;;) {
        skip_blanks(reader);
        if (at_end(reader) || at_closing(reader)) {
            *result = first;
            return ISTLE_OK;
        }
        struct position position = reader->position;
        struct value form;
        istle_status status = read_form(reader, &form);
        if (status != ISTLE_OK) {
            core_release_object(first);
            return status;
        }
        *tail = core_node_new(form, NULL);
        (*tail)->position = position;
        tail = &(*tail)->rest;
    }
}

/* Reads a sequence between an opening character, which is next, and the closing one. */
static istle_status read_enclosed(struct reader *reader, char closing, const char *unclosed,
                                  struct node **result) {
    struct position start = reader->position;
    advance(reader);
    istle_status status = read_sequence(reader, result);
    if (status != ISTLE_OK) {
        return status;
    }
    if (at_end(reader)) {
        status = fault_incomplete(reader, start, unclosed);
    } else if (peek(reader) != closing) {
        status = fault_on_character(reader);
    }
    if (status != ISTLE_OK) {
        core_release_object(*result);
        return status;
    }
    advance(reader);
    return ISTLE_OK;
}

static istle_status read_list(struct reader *reader, struct value *result) {
    struct node *list;
    istle_status status = read_enclosed(reader, ')', "list is never closed", &list);
    if (status == ISTLE_OK) {
        *result = core_list(list);
    }
    return status;
}

static istle_status read_vector(struct reader *reader, struct value *result) {
    struct node *list;
    istle_status status = read_enclosed(reader, ']', "vector is never closed", &list);
    if (status != ISTLE_OK) {
        return status;
    }
    struct vector *vector = core_vector_new();
    for (const struct node *node = list; node != NULL; node = node->rest) {
        vector = core_vector_append(vector, core_retain(node->first));
    }
    vector->positions = istle_allocate(vector->length * sizeof *vector->positions);
    size_t index = 0;
    for (const struct node *node = list; node != NULL; node = node->rest) {
        vector->positions[index++] = node->position;
    }
    core_release_object(list);
    *result = core_vector(vector);
    return ISTLE_OK;
}

/* Reads 'form as (quote form). */
static istle_status read_quoted(struct reader *reader, struct value *result) {
    struct position start = reader->position;
    advance(reader);
    skip_blanks(reader);
    struct position position = reader->position;
    if (at_end(reader)) {
        return fault_incomplete(reader, start, "nothing to quote");
    }
    if (at_closing(reader)) {
        return fault_at(reader, start, "nothing to quote");
    }
    struct value form;
    istle_status status = read_form(reader, &form);
    if (status != ISTLE_OK) {
        return status;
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
        return fault_at(reader, reader->position, "code is nested too deeply");
    }
    reader->depth++;
    istle_status status;
    switch (peek(reader)) {
    case '(':
        status = read_list(reader, result);
        break;
    case '[':
        status = read_vector(reader, result);
        break;
    case ':':
        status = read_keyword(reader, result);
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
        return fault_at(&reader, reader.position, "source is not valid UTF-8");
    }
    istle_status status = read_sequence(&reader, program);
    if (status != ISTLE_OK) {
        return status;
    }
    if (!at_end(&reader)) {
        core_release_object(*program);
        return fault_on_character(&reader);
    }
    return ISTLE_OK;
}
