#include "istle_values.h"

#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * The json library: values read from JSON and written as JSON, as ADR-026 describes. Invalid JSON
 * is an error, because it comes from outside the program; a value that JSON cannot represent is a
 * fault, because the program built it. It works on values directly (ADR-083).
 */

/* How deep arrays and objects can nest, when reading and when writing. */
#define MAXIMUM_DEPTH 512

static istle_status fault(istle_context *context, const char *name, const char *problem) {
    char message[200];
    snprintf(message, sizeof message, "%s: %s", name, problem);
    return istle_fault(context, message);
}

/*
 * What grows at the end while a document is read or written starts in memory on the C stack, so
 * that a small document allocates nothing for it.
 */
enum { FIRST_BYTES = 1024, FIRST_VALUES = 64, FIRST_ENTRIES = 32 };

/* Makes room for more items after the ones in use, and gives where the items are now. */
static void *grow(void *items, bool *allocated, size_t count, size_t more, size_t *capacity,
                  size_t item_size) {
    while (*capacity - count < more) {
        *capacity *= 2;
    }
    void *grown = istle_reallocate(*allocated ? items : NULL, *capacity * item_size);
    if (!*allocated && count > 0) {
        memcpy(grown, items, count * item_size);
    }
    *allocated = true;
    return grown;
}

/* Bytes that grow at the end. */
struct bytes {
    char *bytes;
    size_t length;
    size_t capacity;
    bool allocated;
};

static inline void make_room(struct bytes *bytes, size_t more) {
    if (bytes->capacity - bytes->length < more) {
        bytes->bytes =
            grow(bytes->bytes, &bytes->allocated, bytes->length, more, &bytes->capacity, 1);
    }
}

static inline void add_bytes(struct bytes *bytes, const char *more, size_t length) {
    if (length == 0) { /* memcpy needs pointers that are not null, even for no bytes */
        return;
    }
    make_room(bytes, length);
    memcpy(bytes->bytes + bytes->length, more, length);
    bytes->length += length;
}

static inline void add_byte(struct bytes *bytes, char byte) {
    make_room(bytes, 1);
    bytes->bytes[bytes->length++] = byte;
}

/* Values that grow at the end. */
struct values {
    struct value *items;
    size_t count;
    size_t capacity;
    bool allocated;
};

static void add_value(struct values *values, struct value value) {
    if (values->count == values->capacity) {
        values->items = grow(values->items, &values->allocated, values->count, 1, &values->capacity,
                             sizeof *values->items);
    }
    values->items[values->count++] = value;
}

/* Eight bytes, the first one being the lowest. Compilers make it a single load. */
static inline uint64_t load_word(const char *bytes) {
    const unsigned char *data = (const unsigned char *)bytes;
    return (uint64_t)data[0] | (uint64_t)data[1] << 8 | (uint64_t)data[2] << 16 |
           (uint64_t)data[3] << 24 | (uint64_t)data[4] << 32 | (uint64_t)data[5] << 40 |
           (uint64_t)data[6] << 48 | (uint64_t)data[7] << 56;
}

/*
 * How many bytes come before the first quote, backslash or control character, or all of them.
 *
 * It looks at eight at a time. Taking one from a byte that is zero borrows, which sets its highest
 * bit, and so does taking 0x20 from a control character. A borrow can also mark the bytes above the
 * first one found, but never those below it.
 */
static inline size_t plain_length(const char *bytes, size_t length) {
    const uint64_t ones = UINT64_C(0x0101010101010101);
    size_t i = 0;
    for (; length - i >= 8; i += 8) {
        uint64_t word = load_word(bytes + i);
        uint64_t quote = word ^ ones * '"';
        uint64_t backslash = word ^ ones * '\\';
        uint64_t found = ((word - ones * 0x20) & ~word) | ((quote - ones) & ~quote) |
                         ((backslash - ones) & ~backslash);
        found &= ones << 7;
        if (found != 0) {
            return i + (size_t)__builtin_ctzll(found) / 8;
        }
    }
    while (i < length && bytes[i] != '"' && bytes[i] != '\\' && (unsigned char)bytes[i] >= 0x20) {
        i++;
    }
    return i;
}

/* --- Reading --- */

typedef enum { PARSED, INVALID, FAILED } outcome;

/*
 * A key read before, whose string is used again when the same bytes come as a key. Arrays of
 * objects repeat theirs. Each key has one place where it can be, and the last one there stays. It
 * has a reference of its own, as a table lets go of a key that repeats.
 */
struct known_key {
    const char *bytes; /* in the document */
    size_t length;     /* 0 when there is none */
    struct value string;
};

enum { KNOWN_KEYS = 32 };

struct parser {
    istle_context *context;
    const char *bytes;
    size_t length;
    size_t offset;
    size_t depth;
    struct bytes scratch; /* the bytes of the string being read, when it has escapes */
    struct values values; /* of the arrays and objects being read, the outermost first */
    struct known_key keys[KNOWN_KEYS];
    bool knows_keys;     /* whether any is there */
    const char *problem; /* what makes the JSON invalid */
    size_t position;     /* and where */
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

static outcome parse_value(struct parser *parser, struct value *result);

static outcome parse_word(struct parser *parser, const char *word, struct value value,
                          struct value *result) {
    size_t length = strlen(word);
    if (parser->length - parser->offset < length ||
        memcmp(parser->bytes + parser->offset, word, length) != 0) {
        return invalid(parser, parser->offset, "expected a value");
    }
    parser->offset += length;
    *result = value;
    return PARSED;
}

/* However many digits, a number with these always fits in 64 bits. */
enum { MOST_DIGITS = 18 };

static bool is_digit(char byte) { return byte >= '0' && byte <= '9'; }

/* Moves past digits, which it adds at the end of a number. With too many, the number is wrong. */
static size_t read_digits(const struct parser *parser, size_t offset, uint64_t *number) {
    while (offset < parser->length && is_digit(parser->bytes[offset])) {
        *number = *number * 10 + (uint64_t)(parser->bytes[offset++] - '0');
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
    /* strtod expects the decimal point of the locale of the process. */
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

/*
 * The usual float: up to 18 digits that make an integer below 2^53, without an exponent. The
 * integer and the power of ten are exact, so dividing them rounds as reading the text does.
 */
static bool to_short_float(uint64_t digits, size_t count, size_t decimals, double *result) {
    static const double powers_of_ten[] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8, 1e9,
                                           1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18};
    if (count > MOST_DIGITS || digits > UINT64_C(1) << 53) {
        return false;
    }
    *result = (double)digits / powers_of_ten[decimals];
    return true;
}

static outcome parse_number(struct parser *parser, struct value *result) {
    size_t start = parser->offset;
    size_t offset = start;
    bool negative = parser->bytes[offset] == '-';
    offset += negative ? 1 : 0;
    size_t first = offset;
    uint64_t digits = 0; /* without the point */
    size_t decimals = 0;
    bool has_exponent = false;
    if (offset == parser->length || !is_digit(parser->bytes[offset])) {
        return invalid(parser, offset, "expected a digit");
    }
    if (parser->bytes[offset] == '0') {
        offset++;
        if (offset < parser->length && is_digit(parser->bytes[offset])) {
            return invalid(parser, offset, "a number cannot start with 0");
        }
    } else {
        offset = read_digits(parser, offset, &digits);
    }
    size_t count = offset - first;
    if (offset < parser->length && parser->bytes[offset] == '.') {
        size_t start_of_decimals = offset + 1;
        offset = read_digits(parser, start_of_decimals, &digits);
        decimals = offset - start_of_decimals;
        if (decimals == 0) {
            return invalid(parser, offset, "expected a digit");
        }
    }
    if (offset < parser->length && (parser->bytes[offset] == 'e' || parser->bytes[offset] == 'E')) {
        has_exponent = true;
        offset++;
        if (offset < parser->length &&
            (parser->bytes[offset] == '+' || parser->bytes[offset] == '-')) {
            offset++;
        }
        size_t start_of_exponent = offset;
        uint64_t exponent = 0; /* only the text is read */
        offset = read_digits(parser, start_of_exponent, &exponent);
        if (offset == start_of_exponent) {
            return invalid(parser, offset, "expected a digit");
        }
    }
    parser->offset = offset;
    if (decimals > 0 || has_exponent) {
        double number;
        if (!has_exponent && to_short_float(digits, count + decimals, decimals, &number)) {
            number = negative ? -number : number;
        } else if (!to_float(parser->bytes + start, offset - start, &number)) {
            return invalid(parser, start, "the number does not fit in a float");
        }
        *result = core_float(number); /* finite, as both made sure */
        return PARSED;
    }
    int64_t number;
    if (count <= MOST_DIGITS) {
        number = negative ? -(int64_t)digits : (int64_t)digits;
    } else if (!to_integer(parser->bytes + start, offset - start, &number)) {
        return invalid(parser, start, "the number does not fit in 64 bits");
    }
    *result = core_integer(number);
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
        size_t run = parser->offset +
                     plain_length(parser->bytes + parser->offset, parser->length - parser->offset);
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

/* The length of a string without escapes whose first byte is at the offset. */
static bool find_plain_text(const struct parser *parser, size_t offset, size_t *length) {
    *length = plain_length(parser->bytes + offset, parser->length - offset);
    return offset + *length < parser->length && parser->bytes[offset + *length] == '"';
}

static outcome make_string(const struct parser *parser, const char *bytes, size_t length,
                           struct value *result) {
    return core_copy_text(parser->context, ISTLE_STRING, bytes, length, result) == ISTLE_OK
               ? PARSED
               : FAILED;
}

/* Reads a string whose quote is at the offset. */
static outcome parse_string(struct parser *parser, struct value *result) {
    size_t start = parser->offset + 1;
    size_t length;
    if (find_plain_text(parser, start, &length)) { /* straight from the document */
        parser->offset = start + length + 1;
        return make_string(parser, parser->bytes + start, length, result);
    }
    outcome text = parse_text(parser);
    if (text != PARSED) {
        return text;
    }
    return make_string(parser, parser->scratch.bytes, parser->scratch.length, result);
}

static bool same_bytes(const char *a, const char *b, size_t length) {
    size_t i = 0;
    for (; length - i >= 8; i += 8) {
        if (load_word(a + i) != load_word(b + i)) {
            return false;
        }
    }
    while (i < length && a[i] == b[i]) {
        i++;
    }
    return i == length;
}

static outcome parse_key(struct parser *parser, struct value *result) {
    size_t start = parser->offset + 1;
    size_t length;
    if (!find_plain_text(parser, start, &length) || length == 0) {
        return parse_string(parser, result);
    }
    const char *bytes = parser->bytes + start;
    size_t place =
        length * 7 + (unsigned char)bytes[0] + 3 * (size_t)(unsigned char)bytes[length - 1];
    struct known_key *known = &parser->keys[place % KNOWN_KEYS];
    parser->offset = start + length + 1;
    if (known->length == length && same_bytes(known->bytes, bytes, length)) {
        *result = core_retain(known->string);
        return PARSED;
    }
    outcome state = make_string(parser, bytes, length, result);
    if (state == PARSED) {
        core_release(parser->context, known->string);
        *known =
            (struct known_key){.bytes = bytes, .length = length, .string = core_retain(*result)};
        parser->knows_keys = true;
    }
    return state;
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

static outcome parse_array(struct parser *parser, struct value *result) {
    outcome state = enter(parser);
    struct values *values = &parser->values;
    size_t first = values->count;
    if (state == PARSED && !next_is(parser, ']')) {
        do {
            struct value element;
            state = parse_value(parser, &element);
            if (state == PARSED) {
                add_value(values, element);
            }
        } while (state == PARSED && next_is(parser, ','));
        if (state == PARSED && !next_is(parser, ']')) {
            state = invalid(parser, parser->offset, "expected , or ] in an array");
        }
    }
    if (state == PARSED) {
        *result = core_vector(
            core_vector_of(parser->context, values->count - first, values->items + first));
        values->count = first;
        parser->depth--;
    }
    return state;
}

/* Reads a key and its value, and adds both to the values. */
static outcome parse_pair(struct parser *parser) {
    skip_spaces(parser);
    if (parser->offset == parser->length || parser->bytes[parser->offset] != '"') {
        return invalid(parser, parser->offset, "expected a string as the key");
    }
    struct value key;
    struct value value;
    outcome state = parse_key(parser, &key);
    if (state != PARSED) {
        return state;
    }
    if (!next_is(parser, ':')) {
        core_release(parser->context, key);
        return invalid(parser, parser->offset, "expected : after the key");
    }
    add_value(&parser->values, key); /* before those that the value has inside */
    state = parse_value(parser, &value);
    if (state == PARSED) {
        add_value(&parser->values, value);
    }
    return state;
}

static outcome parse_object(struct parser *parser, struct value *result) {
    outcome state = enter(parser);
    struct values *values = &parser->values;
    size_t first = values->count;
    if (state == PARSED && !next_is(parser, '}')) {
        do {
            state = parse_pair(parser);
        } while (state == PARSED && next_is(parser, ','));
        if (state == PARSED && !next_is(parser, '}')) {
            state = invalid(parser, parser->offset, "expected , or } in an object");
        }
    }
    if (state == PARSED) {
        *result = core_table(
            core_table_of(parser->context, (values->count - first) / 2, values->items + first));
        values->count = first;
        parser->depth--;
    }
    return state;
}

static outcome parse_value(struct parser *parser, struct value *result) {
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
        return parse_word(parser, "true", core_boolean(true), result);
    case 'f':
        return parse_word(parser, "false", core_boolean(false), result);
    case 'n':
        return parse_word(parser, "null", core_nil(), result);
    default:
        if (parser->bytes[parser->offset] == '-' || is_digit(parser->bytes[parser->offset])) {
            return parse_number(parser, result);
        }
        return invalid(parser, parser->offset, "expected a value");
    }
}

static istle_status invalid_json(istle_context *context, const char *problem, size_t position,
                                 struct value *result) {
    struct value pair[2] = {core_keyword_named(context, "position"),
                            core_integer((int64_t)position)};
    return core_error_with(context, "invalid-json", problem, core_table_of(context, 1, pair),
                           result);
}

/* Gives back what the parser still holds, which is only the keys when it read a whole value. */
static void release_parser(struct parser *parser) {
    for (size_t i = 0; i < parser->values.count; i++) {
        core_release(parser->context, parser->values.items[i]);
    }
    for (size_t i = 0; parser->knows_keys && i < KNOWN_KEYS; i++) {
        core_release(parser->context, parser->keys[i].string);
    }
    if (parser->scratch.allocated) {
        istle_free(parser->scratch.bytes);
    }
    if (parser->values.allocated) {
        istle_free(parser->values.items);
    }
}

static istle_status parse_json(istle_context *context, size_t count, struct value *arguments,
                               struct value *result) {
    (void)count; /* always one */
    istle_type type = arguments[0].type;
    if (type != ISTLE_STRING && type != ISTLE_BUFFER) {
        return istle_fault(context, "json/parse: expected a string or a buffer");
    }
    char first_bytes[FIRST_BYTES];
    struct value first_values[FIRST_VALUES];
    struct parser parser = {.context = context,
                            .bytes = arguments[0].as.string->bytes,
                            .length = arguments[0].as.string->length,
                            .scratch = {.bytes = first_bytes, .capacity = FIRST_BYTES},
                            .values = {.items = first_values, .capacity = FIRST_VALUES}};
    if (type == ISTLE_BUFFER) {
        size_t position = invalid_utf8(parser.bytes, parser.length);
        if (position < parser.length) {
            return invalid_json(context, "the text is not valid UTF-8", position, result);
        }
    }
    struct value value = core_nil();
    outcome state = parse_value(&parser, &value);
    skip_spaces(&parser);
    if (state == PARSED && parser.offset < parser.length) {
        state = invalid(&parser, parser.offset, "expected nothing after the value");
    }
    release_parser(&parser);
    if (state == PARSED) {
        *result = value;
        return ISTLE_OK;
    }
    core_release(context, value); /* which can be whole, but followed by something else */
    return state == FAILED ? ISTLE_FAULT
                           : invalid_json(context, parser.problem, parser.position, result);
}

/* --- Writing --- */

static void write_text(struct bytes *output, const char *bytes, size_t length) {
    static const char hexadecimal_digits[] = "0123456789abcdef";
    add_byte(output, '"');
    size_t start = 0;
    for (size_t i = plain_length(bytes, length); i < length;
         i = start + plain_length(bytes + start, length - start)) {
        unsigned char byte = (unsigned char)bytes[i];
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
    return fault(context, "json/of", problem);
}

/* The bytes of a string or a keyword, or false if the value is neither. */
static bool get_name(struct value value, const char **bytes, size_t *length) {
    if (value.type == ISTLE_STRING) {
        *bytes = value.as.string->bytes;
        *length = value.as.string->length;
        return true;
    }
    if (value.type == ISTLE_KEYWORD) {
        *bytes = core_keyword_name(value, length);
        return true;
    }
    return false;
}

/* A pair of a table being written. */
struct entry {
    const char *bytes; /* of the key */
    size_t length;
    uint64_t prefix;
    struct value value;
};

struct writer {
    istle_context *context;
    struct bytes output;
    struct entry *entries; /* of the tables being written, the outermost first */
    size_t entry_count;
    size_t entry_capacity;
    bool entries_allocated;
};

/* The first eight bytes as a number, which has their order. Missing ones count as zero. */
static uint64_t prefix_of(const char *bytes, size_t length) {
    uint64_t prefix = 0;
    for (size_t i = 0; i < 8; i++) {
        prefix = prefix << 8 | (i < length ? (unsigned char)bytes[i] : 0);
    }
    return prefix;
}

static int compare_entries(const void *a, const void *b) {
    const struct entry *first = a;
    const struct entry *second = b;
    /* NOLINTNEXTLINE(clang-analyzer-core.UndefinedBinaryOperatorResult): add_entries set them */
    if (first->prefix != second->prefix) {
        return first->prefix < second->prefix ? -1 : 1;
    }
    size_t shorter = first->length < second->length ? first->length : second->length;
    int order = memcmp(first->bytes, second->bytes, shorter);
    if (order != 0) {
        return order;
    }
    return (first->length > second->length) - (first->length < second->length);
}

static void sort_entries(struct entry *entries, size_t count) {
    enum { FEW = 16 };
    if (count > FEW) {
        qsort(entries, count, sizeof *entries, compare_entries);
        return;
    }
    for (size_t i = 1; i < count; i++) {
        struct entry entry = entries[i];
        size_t place = i;
        for (; place > 0 && compare_entries(&entry, &entries[place - 1]) < 0; place--) {
            entries[place] = entries[place - 1];
        }
        entries[place] = entry;
    }
}

static istle_status write_value(struct writer *writer, struct value value, size_t depth);

static istle_status write_elements(struct writer *writer, struct value sequence, size_t depth) {
    istle_status status = ISTLE_OK;
    struct cursor cursor = core_cursor(sequence);
    struct value element;
    add_byte(&writer->output, '[');
    for (bool first = true; status == ISTLE_OK && core_cursor_next(&cursor, &element);
         first = false) {
        if (!first) {
            add_byte(&writer->output, ',');
        }
        status = write_value(writer, element, depth + 1);
    }
    add_byte(&writer->output, ']');
    return status;
}

/* Adds the pairs of a table to the entries of the writer, sorted by their keys. */
static istle_status add_entries(struct writer *writer, const struct table *table, size_t count) {
    if (writer->entry_capacity - writer->entry_count < count) {
        writer->entries = grow(writer->entries, &writer->entries_allocated, writer->entry_count,
                               count, &writer->entry_capacity, sizeof *writer->entries);
    }
    struct entry *entries = writer->entries + writer->entry_count;
    struct table_cursor cursor = core_table_cursor(table);
    struct pair pair;
    for (struct entry *entry = entries; core_table_next(&cursor, &pair); entry++) {
        entry->value = *pair.value;
        if (!get_name(*pair.key, &entry->bytes, &entry->length)) {
            return cannot_write(writer->context, "as a key; keys must be strings or keywords",
                                pair.key->type);
        }
        entry->prefix = prefix_of(entry->bytes, entry->length);
    }
    sort_entries(entries, count);
    writer->entry_count += count;
    return ISTLE_OK;
}

static istle_status write_pairs(struct writer *writer, const struct table *table, size_t depth) {
    size_t count = core_table_length(table);
    size_t first = writer->entry_count;
    istle_status status = add_entries(writer, table, count);
    add_byte(&writer->output, '{');
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        /* A copy, since writing the value can move the entries. */
        struct entry entry = writer->entries[first + i];
        if (i > 0 && compare_entries(&writer->entries[first + i - 1], &entry) == 0) {
            char problem[120];
            snprintf(problem, sizeof problem, "the key \"%.*s\" is both a keyword and a string",
                     entry.length > 60 ? 60 : (int)entry.length, entry.bytes);
            status = fault(writer->context, "json/of", problem);
            break;
        }
        if (i > 0) {
            add_byte(&writer->output, ',');
        }
        write_text(&writer->output, entry.bytes, entry.length);
        add_byte(&writer->output, ':');
        status = write_value(writer, entry.value, depth + 1);
    }
    add_byte(&writer->output, '}');
    writer->entry_count = first;
    return status;
}

static void write_integer(struct bytes *output, int64_t integer) {
    char text[20]; /* the most negative one takes all of it */
    size_t first = sizeof text;
    /* The magnitude, without overflow for the most negative integer. */
    uint64_t magnitude = integer < 0 ? 0 - (uint64_t)integer : (uint64_t)integer;
    do {
        text[--first] = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude != 0);
    if (integer < 0) {
        text[--first] = '-';
    }
    add_bytes(output, text + first, sizeof text - first);
}

static istle_status write_value(struct writer *writer, struct value value, size_t depth) {
    istle_context *context = writer->context;
    struct bytes *output = &writer->output;
    istle_type type = value.type;
    const char *bytes;
    size_t length;
    /* A small value can be long as JSON, when it has the same parts many times. */
    if (istle_limit_spend(context, 1, output->allocated ? output->capacity : 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    switch (type) {
    case ISTLE_NIL:
        add_bytes(output, "null", 4);
        return ISTLE_OK;
    case ISTLE_BOOLEAN:
        add_bytes(output, value.as.boolean ? "true" : "false", value.as.boolean ? 4 : 5);
        return ISTLE_OK;
    case ISTLE_INTEGER:
        write_integer(output, value.as.integer);
        return ISTLE_OK;
    case ISTLE_FLOAT: {
        /* In its shortest form, always with . or e, as in source code. */
        struct value text = core_to_text(context, value);
        add_bytes(output, text.as.string->bytes, text.as.string->length);
        core_release(context, text);
        return ISTLE_OK;
    }
    case ISTLE_STRING:
    case ISTLE_KEYWORD:
        if (!get_name(value, &bytes, &length)) {
            return ISTLE_FAULT;
        }
        write_text(output, bytes, length);
        return ISTLE_OK;
    case ISTLE_LIST:
    case ISTLE_VECTOR:
    case ISTLE_TABLE:
        if (depth == MAXIMUM_DEPTH) {
            return fault(context, "json/of", "arrays and objects nest deeper than 512 levels");
        }
        return type == ISTLE_TABLE ? write_pairs(writer, value.as.table, depth)
                                   : write_elements(writer, value, depth);
    default:
        return cannot_write(context, "as JSON", type);
    }
}

static istle_status json_of(istle_context *context, size_t count, struct value *arguments,
                            struct value *result) {
    (void)count; /* always one */
    char first_bytes[FIRST_BYTES];
    struct entry first_entries[FIRST_ENTRIES];
    struct writer writer = {.context = context,
                            .output = {.bytes = first_bytes, .capacity = FIRST_BYTES},
                            .entries = first_entries,
                            .entry_capacity = FIRST_ENTRIES};
    istle_status status = write_value(&writer, arguments[0], 0);
    if (status == ISTLE_OK) {
        status = core_copy_text(context, ISTLE_STRING, writer.output.bytes, writer.output.length,
                                result);
    }
    if (writer.output.allocated) {
        istle_free(writer.output.bytes);
    }
    if (writer.entries_allocated) {
        istle_free(writer.entries);
    }
    return status;
}

istle_init istle_json_init;

istle_status istle_json_init(istle_context *context) {
    static const struct core_definition functions[] = {
        {"parse",
         parse_json,
         {1, 1, "json/parse: expected a string or a buffer"},
         "`(json/parse text)`: the value that a string or a buffer of JSON writes, or an error."},
        {"of",
         json_of,
         {1, 1, "json/of: expected one value"},
         "`(json/of value)`: a string with the value written as JSON."},
    };
    if (istle_library_declare(context, "json") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return core_functions_register(context, sizeof functions / sizeof functions[0], functions);
}
