#include "istle.h"

#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * The json plugin: values read from JSON and written as JSON, as ADR-026 describes. Invalid JSON
 * is an error, because it comes from outside the program; a value that JSON cannot represent is a
 * fault, because the program built it.
 */

/* How deep arrays and objects can nest, when reading and when writing. */
#define MAXIMUM_DEPTH 512

static istle_status fault(istle_context *context, const char *name, const char *problem) {
    char message[200];
    snprintf(message, sizeof message, "%s: %s", name, problem);
    return istle_fault(context, message);
}

/* Bytes that grow at the end. */
struct bytes {
    char *bytes;
    size_t length;
    size_t capacity;
};

static void add_bytes(struct bytes *bytes, const char *more, size_t length) {
    if (length == 0) { /* memcpy needs pointers that are not null, even for no bytes */
        return;
    }
    if (bytes->capacity - bytes->length < length) {
        size_t capacity = bytes->capacity == 0 ? 64 : bytes->capacity;
        while (capacity - bytes->length < length) {
            capacity *= 2;
        }
        bytes->bytes = istle_reallocate(bytes->bytes, capacity);
        bytes->capacity = capacity;
    }
    memcpy(bytes->bytes + bytes->length, more, length);
    bytes->length += length;
}

static void add_byte(struct bytes *bytes, char byte) { add_bytes(bytes, &byte, 1); }

/* Values that grow at the end. */
struct values {
    istle_value *items;
    size_t count;
    size_t capacity;
};

static void add_value(struct values *values, istle_value value) {
    if (values->count == values->capacity) {
        values->capacity = values->capacity == 0 ? 8 : values->capacity * 2;
        values->items = istle_reallocate(values->items, values->capacity * sizeof *values->items);
    }
    values->items[values->count++] = value;
}

/* --- Reading --- */

typedef enum { PARSED, INVALID, FAILED } outcome;

struct parser {
    istle_context *context;
    const char *bytes;
    size_t length;
    size_t offset;
    size_t depth;
    struct bytes scratch; /* the bytes of the string being read */
    const char *problem;  /* what makes the JSON invalid */
    size_t position;      /* and where */
};

static outcome invalid(struct parser *parser, size_t position, const char *problem) {
    parser->problem = problem;
    parser->position = position;
    return INVALID;
}

/* The length of the character of UTF-8 that starts at the offset, or 0 if it is not valid. */
static size_t character_length(const unsigned char *bytes, size_t length, size_t offset) {
    unsigned char first = bytes[offset];
    size_t count;
    unsigned char low = 0x80;
    unsigned char high = 0xBF;
    if (first < 0x80) {
        return 1;
    } else if (first >= 0xC2 && first <= 0xDF) {
        count = 2;
    } else if (first >= 0xE0 && first <= 0xEF) {
        count = 3;
        low = first == 0xE0 ? 0xA0 : 0x80;  /* no overlong forms */
        high = first == 0xED ? 0x9F : 0xBF; /* no surrogates */
    } else if (first >= 0xF0 && first <= 0xF4) {
        count = 4;
        low = first == 0xF0 ? 0x90 : 0x80;
        high = first == 0xF4 ? 0x8F : 0xBF; /* nothing beyond U+10FFFF */
    } else {
        return 0;
    }
    if (length - offset < count || bytes[offset + 1] < low || bytes[offset + 1] > high) {
        return 0;
    }
    for (size_t i = 2; i < count; i++) {
        if ((bytes[offset + i] & 0xC0) != 0x80) {
            return 0;
        }
    }
    return count;
}

/* The position of the first byte that is not valid UTF-8, or the length if there is none. */
static size_t invalid_utf8(const char *bytes, size_t length) {
    const unsigned char *data = (const unsigned char *)bytes;
    for (size_t offset = 0; offset < length;) {
        size_t count = character_length(data, length, offset);
        if (count == 0) {
            return offset;
        }
        offset += count;
    }
    return length;
}

static void skip_spaces(struct parser *parser) {
    while (parser->offset < parser->length) {
        char byte = parser->bytes[parser->offset];
        if (byte != ' ' && byte != '\t' && byte != '\n' && byte != '\r') {
            return;
        }
        parser->offset++;
    }
}

/* Whether the next byte, after any spaces, is this one; if so, skips it. */
static bool next_is(struct parser *parser, char byte) {
    skip_spaces(parser);
    if (parser->offset < parser->length && parser->bytes[parser->offset] == byte) {
        parser->offset++;
        return true;
    }
    return false;
}

static outcome parse_value(struct parser *parser, istle_value *result);

static outcome parse_word(struct parser *parser, const char *word, istle_value value,
                          istle_value *result) {
    size_t length = strlen(word);
    if (parser->length - parser->offset < length ||
        memcmp(parser->bytes + parser->offset, word, length) != 0) {
        return invalid(parser, parser->offset, "expected a value");
    }
    parser->offset += length;
    *result = value;
    return PARSED;
}

static bool is_digit(char byte) { return byte >= '0' && byte <= '9'; }

static size_t skip_digits(const struct parser *parser, size_t offset) {
    while (offset < parser->length && is_digit(parser->bytes[offset])) {
        offset++;
    }
    return offset;
}

/* Reads the digits of an integer, with its sign. Returns false if it does not fit in 64 bits. */
static bool to_integer(const char *bytes, size_t length, int64_t *result) {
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

/* Reads a float of JSON. Returns false if it does not fit in one. */
static bool to_float(const char *bytes, size_t length, double *result) {
    /* strtod expects the decimal point of the embedder's locale. */
    const char *point = localeconv()->decimal_point;
    size_t point_length = strlen(point);
    char *text = istle_allocate(length + point_length + 1);
    size_t used = 0;
    for (size_t i = 0; i < length; i++) {
        if (bytes[i] == '.') { /* there is at most one */
            memcpy(text + used, point, point_length);
            used += point_length;
        } else {
            text[used++] = bytes[i];
        }
    }
    text[used] = '\0';
    *result = strtod(text, NULL);
    istle_free(text);
    return isfinite(*result);
}

static outcome parse_number(struct parser *parser, istle_value *result) {
    size_t start = parser->offset;
    size_t offset = start;
    bool is_float = false;
    if (parser->bytes[offset] == '-') {
        offset++;
    }
    if (offset == parser->length || !is_digit(parser->bytes[offset])) {
        return invalid(parser, offset, "expected a digit");
    }
    if (parser->bytes[offset] == '0') {
        offset++;
        if (offset < parser->length && is_digit(parser->bytes[offset])) {
            return invalid(parser, offset, "a number cannot start with 0");
        }
    } else {
        offset = skip_digits(parser, offset);
    }
    if (offset < parser->length && parser->bytes[offset] == '.') {
        is_float = true;
        size_t digits = offset + 1;
        offset = skip_digits(parser, digits);
        if (offset == digits) {
            return invalid(parser, offset, "expected a digit");
        }
    }
    if (offset < parser->length && (parser->bytes[offset] == 'e' || parser->bytes[offset] == 'E')) {
        is_float = true;
        offset++;
        if (offset < parser->length &&
            (parser->bytes[offset] == '+' || parser->bytes[offset] == '-')) {
            offset++;
        }
        size_t digits = offset;
        offset = skip_digits(parser, digits);
        if (offset == digits) {
            return invalid(parser, offset, "expected a digit");
        }
    }
    parser->offset = offset;
    if (is_float) {
        double number;
        if (!to_float(parser->bytes + start, offset - start, &number)) {
            return invalid(parser, start, "the number does not fit in a float");
        }
        return istle_float(parser->context, number, result) == ISTLE_OK ? PARSED : FAILED;
    }
    int64_t number;
    if (!to_integer(parser->bytes + start, offset - start, &number)) {
        return invalid(parser, start, "the number does not fit in 64 bits");
    }
    *result = istle_integer(parser->context, number);
    return PARSED;
}

/* Reads the four digits of an escape \u, at the offset. Returns -1 if they are not valid. */
static long hexadecimal(const struct parser *parser, size_t offset) {
    if (parser->length - offset < 4) {
        return -1;
    }
    long number = 0;
    for (size_t i = offset; i < offset + 4; i++) {
        char byte = parser->bytes[i];
        int digit = is_digit(byte)               ? byte - '0'
                    : byte >= 'a' && byte <= 'f' ? byte - 'a' + 10
                    : byte >= 'A' && byte <= 'F' ? byte - 'A' + 10
                                                 : -1;
        if (digit < 0) {
            return -1;
        }
        number = number * 16 + digit;
    }
    return number;
}

static void add_character(struct bytes *bytes, unsigned long code) {
    char encoded[4];
    size_t length;
    if (code < 0x80) {
        encoded[0] = (char)code;
        length = 1;
    } else if (code < 0x800) {
        encoded[0] = (char)(0xC0 | code >> 6);
        encoded[1] = (char)(0x80 | (code & 0x3F));
        length = 2;
    } else if (code < 0x10000) {
        encoded[0] = (char)(0xE0 | code >> 12);
        encoded[1] = (char)(0x80 | (code >> 6 & 0x3F));
        encoded[2] = (char)(0x80 | (code & 0x3F));
        length = 3;
    } else {
        encoded[0] = (char)(0xF0 | code >> 18);
        encoded[1] = (char)(0x80 | (code >> 12 & 0x3F));
        encoded[2] = (char)(0x80 | (code >> 6 & 0x3F));
        encoded[3] = (char)(0x80 | (code & 0x3F));
        length = 4;
    }
    add_bytes(bytes, encoded, length);
}

/* Reads the escape that starts with the backslash at the offset, and moves past it. */
static outcome parse_escape(struct parser *parser) {
    size_t start = parser->offset;
    if (parser->length - start < 2) {
        return invalid(parser, start, "the string has no end");
    }
    static const char escaped[] = "\"\\/bfnrt";
    static const char meant[] = "\"\\/\b\f\n\r\t";
    const char *found = memchr(escaped, parser->bytes[start + 1], sizeof escaped - 1);
    if (found != NULL) {
        add_byte(&parser->scratch, meant[found - escaped]);
        parser->offset = start + 2;
        return PARSED;
    }
    if (parser->bytes[start + 1] != 'u') {
        return invalid(parser, start, "expected an escape of JSON");
    }
    long code = hexadecimal(parser, start + 2);
    if (code < 0) {
        return invalid(parser, start, "expected four hexadecimal digits after \\u");
    }
    parser->offset = start + 6;
    if (code >= 0xDC00 && code <= 0xDFFF) {
        return invalid(parser, start, "the second half of a surrogate pair comes alone");
    }
    if (code >= 0xD800 && code <= 0xDBFF) {
        long low = -1;
        if (parser->length - parser->offset >= 2 && parser->bytes[parser->offset] == '\\' &&
            parser->bytes[parser->offset + 1] == 'u') {
            low = hexadecimal(parser, parser->offset + 2);
        }
        if (low < 0xDC00 || low > 0xDFFF) {
            return invalid(parser, start, "the first half of a surrogate pair comes alone");
        }
        parser->offset += 6;
        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
    }
    add_character(&parser->scratch, (unsigned long)code);
    return PARSED;
}

/* Reads a string whose quote is at the offset, into the scratch bytes. */
static outcome parse_text(struct parser *parser) {
    size_t start = parser->offset;
    parser->scratch.length = 0;
    parser->offset++;
    for (;;) {
        size_t run = parser->offset;
        while (run < parser->length && parser->bytes[run] != '"' && parser->bytes[run] != '\\' &&
               (unsigned char)parser->bytes[run] >= 0x20) {
            run++;
        }
        add_bytes(&parser->scratch, parser->bytes + parser->offset, run - parser->offset);
        parser->offset = run;
        if (run == parser->length) {
            return invalid(parser, start, "the string has no end");
        }
        if (parser->bytes[run] == '"') {
            parser->offset++;
            return PARSED;
        }
        if (parser->bytes[run] != '\\') {
            return invalid(parser, run, "a control character must be escaped in a string");
        }
        outcome escape = parse_escape(parser);
        if (escape != PARSED) {
            return escape;
        }
    }
}

static outcome parse_string(struct parser *parser, istle_value *result) {
    outcome text = parse_text(parser);
    if (text != PARSED) {
        return text;
    }
    const char *bytes = parser->scratch.length == 0 ? "" : parser->scratch.bytes;
    return istle_string(parser->context, bytes, parser->scratch.length, result) == ISTLE_OK
               ? PARSED
               : FAILED;
}

/* Enters an array or an object, whose bracket is at the offset. */
static outcome enter(struct parser *parser) {
    if (parser->depth == MAXIMUM_DEPTH) {
        return invalid(parser, parser->offset, "arrays and objects nest deeper than 512 levels");
    }
    parser->depth++;
    parser->offset++;
    return PARSED;
}

static outcome parse_array(struct parser *parser, istle_value *result) {
    outcome state = enter(parser);
    struct values elements = {0};
    if (state == PARSED && !next_is(parser, ']')) {
        do {
            istle_value element;
            state = parse_value(parser, &element);
            if (state == PARSED) {
                add_value(&elements, element);
            }
        } while (state == PARSED && next_is(parser, ','));
        if (state == PARSED && !next_is(parser, ']')) {
            state = invalid(parser, parser->offset, "expected , or ] in an array");
        }
    }
    if (state == PARSED) {
        *result = istle_vector(parser->context, elements.count, elements.items);
        parser->depth--;
    }
    istle_free(elements.items);
    return state;
}

static outcome parse_pair(struct parser *parser, struct values *pairs) {
    skip_spaces(parser);
    if (parser->offset == parser->length || parser->bytes[parser->offset] != '"') {
        return invalid(parser, parser->offset, "expected a string as the key");
    }
    istle_value key;
    istle_value value;
    outcome state = parse_string(parser, &key);
    if (state != PARSED) {
        return state;
    }
    if (!next_is(parser, ':')) {
        return invalid(parser, parser->offset, "expected : after the key");
    }
    state = parse_value(parser, &value);
    if (state == PARSED) {
        add_value(pairs, key);
        add_value(pairs, value);
    }
    return state;
}

static outcome parse_object(struct parser *parser, istle_value *result) {
    outcome state = enter(parser);
    struct values pairs = {0};
    if (state == PARSED && !next_is(parser, '}')) {
        do {
            state = parse_pair(parser, &pairs);
        } while (state == PARSED && next_is(parser, ','));
        if (state == PARSED && !next_is(parser, '}')) {
            state = invalid(parser, parser->offset, "expected , or } in an object");
        }
    }
    if (state == PARSED) {
        *result = istle_table(parser->context, pairs.count / 2, pairs.items);
        parser->depth--;
    }
    istle_free(pairs.items);
    return state;
}

static outcome parse_value(struct parser *parser, istle_value *result) {
    skip_spaces(parser);
    if (parser->offset == parser->length) {
        return invalid(parser, parser->offset, "expected a value");
    }
    istle_context *context = parser->context;
    if (istle_limit_spend(context, 1, 0) != ISTLE_OK) {
        return FAILED;
    }
    switch (parser->bytes[parser->offset]) {
    case '{':
        return parse_object(parser, result);
    case '[':
        return parse_array(parser, result);
    case '"':
        return parse_string(parser, result);
    case 't':
        return parse_word(parser, "true", istle_boolean(context, true), result);
    case 'f':
        return parse_word(parser, "false", istle_boolean(context, false), result);
    case 'n':
        return parse_word(parser, "null", istle_nil(context), result);
    default:
        if (parser->bytes[parser->offset] == '-' || is_digit(parser->bytes[parser->offset])) {
            return parse_number(parser, result);
        }
        return invalid(parser, parser->offset, "expected a value");
    }
}

static istle_status invalid_json(istle_context *context, const char *problem, size_t position,
                                 istle_value *result) {
    istle_value pair[2];
    if (istle_keyword(context, "position", &pair[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pair[1] = istle_integer(context, (int64_t)position);
    return istle_error(context, "invalid-json", problem, istle_table(context, 1, pair), result);
}

static istle_status parse_json(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    istle_type type = count == 1 ? istle_type_of(arguments[0]) : ISTLE_NIL;
    struct parser parser = {.context = context};
    if (type == ISTLE_STRING) {
        if (istle_get_string(context, arguments[0], &parser.bytes, &parser.length) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    } else if (type == ISTLE_BUFFER) {
        if (istle_get_buffer(context, arguments[0], &parser.bytes, &parser.length) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        size_t position = invalid_utf8(parser.bytes, parser.length);
        if (position < parser.length) {
            return invalid_json(context, "the text is not valid UTF-8", position, result);
        }
    } else {
        return fault(context, "parse-json", "expected a string or a buffer");
    }
    istle_value value = NULL;
    outcome state = parse_value(&parser, &value);
    skip_spaces(&parser);
    if (state == PARSED && parser.offset < parser.length) {
        state = invalid(&parser, parser.offset, "expected nothing after the value");
    }
    istle_free(parser.scratch.bytes);
    if (state == FAILED) {
        return ISTLE_FAULT;
    }
    if (state == INVALID) {
        return invalid_json(context, parser.problem, parser.position, result);
    }
    *result = value;
    return ISTLE_OK;
}

/* --- Writing --- */

static void write_text(struct bytes *output, const char *bytes, size_t length) {
    static const char hexadecimal_digits[] = "0123456789abcdef";
    add_byte(output, '"');
    size_t start = 0;
    for (size_t i = 0; i < length; i++) {
        unsigned char byte = (unsigned char)bytes[i];
        if (byte >= 0x20 && byte != '"' && byte != '\\') {
            continue;
        }
        add_bytes(output, bytes + start, i - start);
        start = i + 1;
        const char *short_form = byte == '"'    ? "\\\""
                                 : byte == '\\' ? "\\\\"
                                 : byte == '\b' ? "\\b"
                                 : byte == '\f' ? "\\f"
                                 : byte == '\n' ? "\\n"
                                 : byte == '\r' ? "\\r"
                                 : byte == '\t' ? "\\t"
                                                : NULL;
        if (short_form != NULL) {
            add_bytes(output, short_form, 2);
        } else {
            char escape[6] = {
                '\\', 'u', '0', '0', hexadecimal_digits[byte >> 4], hexadecimal_digits[byte & 0xF]};
            add_bytes(output, escape, sizeof escape);
        }
    }
    add_bytes(output, bytes + start, length - start);
    add_byte(output, '"');
}

static const char *type_name(istle_type type) {
    static const char *const names[] = {
        [ISTLE_NIL] = "nil",
        [ISTLE_BOOLEAN] = "a boolean",
        [ISTLE_INTEGER] = "an integer",
        [ISTLE_FLOAT] = "a float",
        [ISTLE_STRING] = "a string",
        [ISTLE_BUFFER] = "a buffer",
        [ISTLE_SYMBOL] = "a symbol",
        [ISTLE_KEYWORD] = "a keyword",
        [ISTLE_LIST] = "a list",
        [ISTLE_VECTOR] = "a vector",
        [ISTLE_TABLE] = "a table",
        [ISTLE_ERROR] = "an error",
        [ISTLE_FUNCTION] = "a function",
        [ISTLE_RESOURCE] = "a resource",
        [ISTLE_FIBER] = "a fiber",
        [ISTLE_CELL] = "a cell",
        [ISTLE_CHANNEL] = "a channel",
    };
    return (size_t)type < sizeof names / sizeof names[0] && names[type] != NULL ? names[type]
                                                                                : "a value";
}

static istle_status cannot_write(istle_context *context, const char *what, istle_type type) {
    char problem[120];
    snprintf(problem, sizeof problem, "cannot write %s %s", type_name(type), what);
    return fault(context, "json-of", problem);
}

/* The bytes of a string or a keyword, or false if the value is neither. */
static bool get_name(istle_context *context, istle_value value, const char **bytes,
                     size_t *length) {
    istle_type type = istle_type_of(value);
    if (type == ISTLE_STRING) {
        return istle_get_string(context, value, bytes, length) == ISTLE_OK;
    }
    if (type == ISTLE_KEYWORD && istle_get_keyword(context, value, bytes) == ISTLE_OK) {
        *length = strlen(*bytes);
        return true;
    }
    return false;
}

struct entry {
    const char *bytes;
    size_t length;
    istle_value value;
};

static int compare_entries(const void *a, const void *b) {
    const struct entry *first = a;
    const struct entry *second = b;
    size_t shorter = first->length < second->length ? first->length : second->length;
    int order = memcmp(first->bytes, second->bytes, shorter);
    if (order != 0) {
        return order;
    }
    return (first->length > second->length) - (first->length < second->length);
}

static istle_status write_value(istle_context *context, istle_value value, size_t depth,
                                struct bytes *output);

static istle_status write_elements(istle_context *context, istle_value sequence, size_t depth,
                                   struct bytes *output) {
    size_t count;
    istle_value *elements;
    if (istle_get_elements(context, sequence, &count, &elements) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    add_byte(output, '[');
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        if (i > 0) {
            add_byte(output, ',');
        }
        status = write_value(context, elements[i], depth + 1, output);
    }
    add_byte(output, ']');
    istle_free(elements);
    return status;
}

static istle_status write_pairs(istle_context *context, istle_value table, size_t depth,
                                struct bytes *output) {
    size_t count;
    istle_value *pairs;
    if (istle_get_pairs(context, table, &count, &pairs) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    struct entry *entries = istle_allocate((count + 1) * sizeof *entries); /* never of size zero */
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        entries[i].value = pairs[2 * i + 1];
        if (!get_name(context, pairs[2 * i], &entries[i].bytes, &entries[i].length)) {
            status = cannot_write(context, "as a key; keys must be strings or keywords",
                                  istle_type_of(pairs[2 * i]));
        }
    }
    if (status == ISTLE_OK) {
        qsort(entries, count, sizeof *entries, compare_entries);
        add_byte(output, '{');
    }
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        if (i > 0 && compare_entries(&entries[i - 1], &entries[i]) == 0) {
            char problem[120];
            snprintf(problem, sizeof problem, "the key \"%.*s\" is both a keyword and a string",
                     entries[i].length > 60 ? 60 : (int)entries[i].length, entries[i].bytes);
            status = fault(context, "json-of", problem);
            break;
        }
        if (i > 0) {
            add_byte(output, ',');
        }
        write_text(output, entries[i].bytes, entries[i].length);
        add_byte(output, ':');
        status = write_value(context, entries[i].value, depth + 1, output);
    }
    add_byte(output, '}');
    istle_free(entries);
    istle_free(pairs);
    return status;
}

static istle_status write_value(istle_context *context, istle_value value, size_t depth,
                                struct bytes *output) {
    istle_type type = istle_type_of(value);
    const char *bytes;
    size_t length;
    /* A small value can be long as JSON, when it has the same parts many times. */
    if (istle_limit_spend(context, 1, output->capacity) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    switch (type) {
    case ISTLE_NIL:
        add_bytes(output, "null", 4);
        return ISTLE_OK;
    case ISTLE_BOOLEAN: {
        bool truth;
        if (istle_get_boolean(context, value, &truth) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        add_bytes(output, truth ? "true" : "false", truth ? 4 : 5);
        return ISTLE_OK;
    }
    case ISTLE_INTEGER:
    case ISTLE_FLOAT:
        /* Floats are written in their shortest form, always with . or e, as in source code. */
        if (istle_get_string(context, istle_to_text(context, value), &bytes, &length) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        add_bytes(output, bytes, length);
        return ISTLE_OK;
    case ISTLE_STRING:
    case ISTLE_KEYWORD:
        if (!get_name(context, value, &bytes, &length)) {
            return ISTLE_FAULT;
        }
        write_text(output, bytes, length);
        return ISTLE_OK;
    case ISTLE_LIST:
    case ISTLE_VECTOR:
    case ISTLE_TABLE:
        if (depth == MAXIMUM_DEPTH) {
            return fault(context, "json-of", "arrays and objects nest deeper than 512 levels");
        }
        return type == ISTLE_TABLE ? write_pairs(context, value, depth, output)
                                   : write_elements(context, value, depth, output);
    default:
        return cannot_write(context, "as JSON", type);
    }
}

static istle_status json_of(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    if (count != 1) {
        return fault(context, "json-of", "expected one value");
    }
    struct bytes output = {0};
    istle_status status = write_value(context, arguments[0], 0, &output);
    if (status == ISTLE_OK) {
        status = istle_string(context, output.bytes, output.length, result);
    }
    istle_free(output.bytes);
    return status;
}

istle_init istle_json_init;

istle_status istle_json_init(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
        const char *documentation;
    } functions[] = {
        {"parse-json", parse_json,
         "`(parse-json text)`: the value that a string or a buffer of JSON writes, or an error."},
        {"json-of", json_of, "`(json-of value)`: a string with the value written as JSON."},
    };
    if (istle_plugin_declare(context, "json", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; i++) {
        if (istle_function_register(context, functions[i].name, functions[i].function) !=
                ISTLE_OK ||
            istle_documentation_set(context, functions[i].name, functions[i].documentation) !=
                ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}
