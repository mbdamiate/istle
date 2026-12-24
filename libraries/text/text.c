#include "istle.h"

#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * The text library: numbers written as text and values as text, parts of strings and buffers, case,
 * trimming and replacing. Positions count bytes, in strings too, as ADR-023 describes, and case and
 * white space cover ASCII only, as ADR-031 does.
 */

/* The bytes of a string or a buffer. */
struct text {
    const char *bytes;
    size_t length;
    istle_type type; /* ISTLE_STRING or ISTLE_BUFFER */
};

static istle_status fault(istle_context *context, const char *name, const char *problem) {
    char message[160];
    snprintf(message, sizeof message, "%s: %s", name, problem);
    istle_fault(context, message);
    return ISTLE_FAULT; /* as istle_fault does, but visible to static analysis */
}

/* Reads a string or a buffer. With a type other than ISTLE_NIL, only that one is accepted. */
static istle_status get_text(istle_context *context, const char *name, istle_value value,
                             istle_type type, struct text *text) {
    text->type = istle_type_of(value);
    if (text->type == ISTLE_STRING && (type == ISTLE_NIL || type == ISTLE_STRING)) {
        return istle_get_string(context, value, &text->bytes, &text->length);
    }
    if (text->type == ISTLE_BUFFER && (type == ISTLE_NIL || type == ISTLE_BUFFER)) {
        return istle_get_buffer(context, value, &text->bytes, &text->length);
    }
    if (type == ISTLE_STRING) {
        return fault(context, name, "expected a string, as the text is one");
    }
    if (type == ISTLE_BUFFER) {
        return fault(context, name, "expected a buffer, as the text is one");
    }
    return fault(context, name, "expected a string or a buffer");
}

static istle_status make_text(istle_context *context, istle_type type, const char *bytes,
                              size_t length, istle_value *result) {
    if (type == ISTLE_STRING) {
        return istle_string(context, bytes, length, result);
    }
    *result = istle_buffer(context, bytes, length);
    return ISTLE_OK;
}

/* Whether the byte continues a character of UTF-8 instead of starting one. */
static bool continues_character(char byte) { return ((unsigned char)byte & 0xC0) == 0x80; }

/* Reads a position in the text, from 0 up to its length, which never splits a character. */
static istle_status get_position(istle_context *context, const char *name, istle_value value,
                                 const struct text *text, size_t *result) {
    int64_t position;
    if (istle_type_of(value) != ISTLE_INTEGER) {
        return fault(context, name, "expected an integer as the position");
    }
    if (istle_get_integer(context, value, &position) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (position < 0 || (uint64_t)position > text->length) {
        char problem[120];
        snprintf(problem, sizeof problem, "no position %lld in a text of length %zu",
                 (long long)position, text->length);
        return fault(context, name, problem);
    }
    if (text->type == ISTLE_STRING && (size_t)position < text->length &&
        continues_character(text->bytes[position])) {
        char problem[120];
        snprintf(problem, sizeof problem, "position %lld is in the middle of a character",
                 (long long)position);
        return fault(context, name, problem);
    }
    *result = (size_t)position;
    return ISTLE_OK;
}

/* --- number --- */

static size_t skip_digits(const char *bytes, size_t length, size_t offset) {
    while (offset < length && bytes[offset] >= '0' && bytes[offset] <= '9') {
        offset++;
    }
    return offset;
}

/* Whether the text is a number of source code, such as -1.5e-3, and whether it is a float. */
static bool check_number(const char *bytes, size_t length, bool *is_float) {
    size_t start = length > 0 && bytes[0] == '-' ? 1 : 0;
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

/* Reads the digits of an integer, with its sign. Returns false if it does not fit in 64 bits. */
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

/* Reads a float that check_number accepted. Returns false if it does not fit in one. */
static bool parse_float(const char *bytes, size_t length, double *result) {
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

static istle_status invalid_number(istle_context *context, istle_value text, const char *message,
                                   istle_value *result) {
    istle_value pair[2];
    if (istle_keyword(context, "text", &pair[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pair[1] = text;
    return istle_error(context, "invalid-number", message, istle_table(context, 1, pair), result);
}

static istle_status number(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    if (count != 1 || istle_type_of(arguments[0]) != ISTLE_STRING) {
        return fault(context, "text/number", "expected a string");
    }
    const char *bytes;
    size_t length;
    if (istle_get_string(context, arguments[0], &bytes, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    bool is_float;
    if (!check_number(bytes, length, &is_float)) {
        return invalid_number(context, arguments[0], "the text is not a number", result);
    }
    if (is_float) {
        double value;
        if (!parse_float(bytes, length, &value)) {
            return invalid_number(context, arguments[0], "the number does not fit in a float",
                                  result);
        }
        return istle_float(context, value, result);
    }
    int64_t value;
    if (!parse_integer(bytes, length, &value)) {
        return invalid_number(context, arguments[0], "the number does not fit in 64 bits", result);
    }
    *result = istle_integer(context, value);
    return ISTLE_OK;
}

/* --- Parts --- */

static istle_status slice(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    if (count != 2 && count != 3) {
        return fault(context, "text/slice", "expected a text, a start and perhaps an end");
    }
    struct text text = {0};
    size_t start = 0;
    size_t end = 0;
    if (get_text(context, "text/slice", arguments[0], ISTLE_NIL, &text) != ISTLE_OK ||
        get_position(context, "text/slice", arguments[1], &text, &start) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    end = text.length;
    if (count == 3 && get_position(context, "text/slice", arguments[2], &text, &end) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (end < start) {
        return fault(context, "text/slice", "expected an end at or after the start");
    }
    return make_text(context, text.type, text.bytes + start, end - start, result);
}

/* Finds the first piece at or after the start. */
static bool find(const struct text *text, size_t start, const struct text *piece, size_t *found) {
    if (piece->length == 0) {
        *found = start;
        return true;
    }
    for (size_t i = start; text->length - i >= piece->length;) {
        const char *next =
            memchr(text->bytes + i, piece->bytes[0], text->length - i - piece->length + 1);
        if (next == NULL) {
            return false;
        }
        i = (size_t)(next - text->bytes);
        if (memcmp(next, piece->bytes, piece->length) == 0) {
            *found = i;
            return true;
        }
        i++;
    }
    return false;
}

static istle_status position_of(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    if (count != 2 && count != 3) {
        return fault(context, "text/position-of", "expected a text, a piece and perhaps a start");
    }
    struct text text;
    struct text piece;
    size_t start = 0;
    if (get_text(context, "text/position-of", arguments[0], ISTLE_NIL, &text) != ISTLE_OK ||
        get_text(context, "text/position-of", arguments[1], text.type, &piece) != ISTLE_OK ||
        (count == 3 &&
         get_position(context, "text/position-of", arguments[2], &text, &start) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    size_t found;
    if (find(&text, start, &piece, &found)) {
        *result = istle_integer(context, (int64_t)found);
    }
    return ISTLE_OK;
}

static istle_status split(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    if (count != 2) {
        return fault(context, "text/split", "expected a text and a separator");
    }
    struct text text;
    struct text separator;
    if (get_text(context, "text/split", arguments[0], ISTLE_NIL, &text) != ISTLE_OK ||
        get_text(context, "text/split", arguments[1], text.type, &separator) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (separator.length == 0) {
        return fault(context, "text/split", "expected a separator that is not empty");
    }
    size_t capacity = 8;
    size_t parts = 0;
    istle_value *values = istle_allocate(capacity * sizeof *values);
    istle_status status = ISTLE_OK;
    for (size_t start = 0; status == ISTLE_OK;) {
        size_t end;
        bool more = find(&text, start, &separator, &end);
        if (!more) {
            end = text.length;
        }
        if (parts == capacity) {
            capacity *= 2;
            values = istle_reallocate(values, capacity * sizeof *values);
        }
        status = istle_limit_spend(context, 1, 0);
        if (status == ISTLE_OK) {
            status = make_text(context, text.type, text.bytes + start, end - start, &values[parts]);
            parts++;
        }
        if (!more) {
            break;
        }
        start = end + separator.length;
    }
    if (status == ISTLE_OK) {
        *result = istle_vector(context, parts, values);
    }
    istle_free(values);
    return status;
}

static istle_status join(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    if (count != 2) {
        return fault(context, "text/join", "expected a list or a vector of pieces and a separator");
    }
    istle_type type = istle_type_of(arguments[0]);
    if (type != ISTLE_LIST && type != ISTLE_VECTOR) {
        return fault(context, "text/join", "expected a list or a vector of pieces");
    }
    struct text separator;
    if (get_text(context, "text/join", arguments[1], ISTLE_NIL, &separator) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t piece_count;
    istle_value *pieces;
    if (istle_get_elements(context, arguments[0], &piece_count, &pieces) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const char *problem = separator.type == ISTLE_STRING
                              ? "expected pieces that are strings, as the separator is one"
                              : "expected pieces that are buffers, as the separator is one";
    struct text *texts = istle_allocate((piece_count + 1) * sizeof *texts); /* never of size zero */
    size_t length = 0;
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < piece_count && status == ISTLE_OK; i++) {
        if (istle_type_of(pieces[i]) != separator.type) {
            status = fault(context, "text/join", problem);
        } else {
            status = get_text(context, "text/join", pieces[i], separator.type, &texts[i]);
            length += texts[i].length + (i > 0 ? separator.length : 0);
        }
    }
    if (status == ISTLE_OK) { /* few pieces can be a long text, when most are the same one */
        status = istle_limit_spend(context, piece_count, length);
    }
    if (status == ISTLE_OK) {
        char *bytes = istle_allocate(length + 1); /* never of size zero */
        char *end = bytes;
        for (size_t i = 0; i < piece_count; i++) {
            if (i > 0) {
                memcpy(end, separator.bytes, separator.length);
                end += separator.length;
            }
            memcpy(end, texts[i].bytes, texts[i].length);
            end += texts[i].length;
        }
        status = make_text(context, separator.type, bytes, length, result);
        istle_free(bytes);
    }
    istle_free(texts);
    istle_free(pieces);
    return status;
}

/* --- Case, trimming and replacing --- */

/* Gives a copy of the text with each ASCII letter from the first to the last moved by the shift. */
static istle_status change_case(istle_context *context, const char *name, size_t count,
                                const istle_value *arguments, char first, char last, int shift,
                                istle_value *result) {
    if (count != 1) {
        return fault(context, name, "expected a string or a buffer");
    }
    struct text text = {0};
    if (get_text(context, name, arguments[0], ISTLE_NIL, &text) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    char *bytes = istle_allocate(text.length + 1); /* never of size zero */
    for (size_t i = 0; i < text.length; i++) {
        char byte = text.bytes[i];
        bytes[i] = byte >= first && byte <= last ? (char)(byte + shift) : byte;
    }
    istle_status status = make_text(context, text.type, bytes, text.length, result);
    istle_free(bytes);
    return status;
}

static istle_status upper_case(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    return change_case(context, "text/upper-case", count, arguments, 'a', 'z', 'A' - 'a', result);
}

static istle_status lower_case(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    return change_case(context, "text/lower-case", count, arguments, 'A', 'Z', 'a' - 'A', result);
}

static bool is_white_space(char byte) {
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r' || byte == '\f' ||
           byte == '\v';
}

static istle_status trim(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    if (count != 1) {
        return fault(context, "text/trim", "expected a string or a buffer");
    }
    struct text text = {0};
    if (get_text(context, "text/trim", arguments[0], ISTLE_NIL, &text) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t start = 0;
    size_t end = text.length;
    while (start < end && is_white_space(text.bytes[start])) {
        start++;
    }
    while (end > start && is_white_space(text.bytes[end - 1])) {
        end--;
    }
    if (start == 0 && end == text.length) {
        *result = arguments[0];
        return ISTLE_OK;
    }
    return make_text(context, text.type, text.bytes + start, end - start, result);
}

static istle_status replace(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    if (count != 3) {
        return fault(context, "text/replace", "expected a text, a piece and a replacement");
    }
    struct text text = {0};
    struct text piece = {0};
    struct text replacement = {0};
    if (get_text(context, "text/replace", arguments[0], ISTLE_NIL, &text) != ISTLE_OK ||
        get_text(context, "text/replace", arguments[1], text.type, &piece) != ISTLE_OK ||
        get_text(context, "text/replace", arguments[2], text.type, &replacement) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (piece.length == 0) {
        return fault(context, "text/replace", "expected a piece that is not empty");
    }
    size_t capacity = text.length + 1; /* never of size zero */
    size_t length = 0;
    char *bytes = istle_allocate(capacity);
    istle_status status = ISTLE_OK;
    for (size_t start = 0;;) {
        size_t found = 0;
        bool more = find(&text, start, &piece, &found);
        size_t end = more ? found : text.length;
        size_t needed = length + (end - start) + (more ? replacement.length : 0);
        if (needed >= capacity) {
            while (needed >= capacity) {
                capacity *= 2;
            }
            status = istle_limit_spend(context, 1, capacity);
            if (status != ISTLE_OK) {
                break;
            }
            bytes = istle_reallocate(bytes, capacity);
        }
        memcpy(bytes + length, text.bytes + start, end - start);
        length += end - start;
        if (!more) {
            break;
        }
        memcpy(bytes + length, replacement.bytes, replacement.length);
        length += replacement.length;
        start = found + piece.length;
    }
    if (status == ISTLE_OK) {
        status = make_text(context, text.type, bytes, length, result);
    }
    istle_free(bytes);
    return status;
}

/* --- text/of --- */

static istle_status text_of(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    if (count != 1) {
        return fault(context, "text/of", "expected one value");
    }
    *result = istle_type_of(arguments[0]) == ISTLE_STRING ? arguments[0]
                                                          : istle_to_text(context, arguments[0]);
    return ISTLE_OK;
}

istle_init istle_text_init;

istle_status istle_text_init(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
        const char *documentation;
    } functions[] = {
        {"number", number,
         "`(text/number text)`: the integer or the float that a string writes, or an error."},
        {"slice", slice,
         "`(text/slice text start end)`: the part of a string or a buffer from the start up to the "
         "end, "
         "without the end. The end is optional."},
        {"position-of", position_of,
         "`(text/position-of text piece start)`: the position in bytes of the first piece, from "
         "the "
         "start on, or `nil` if there is none. The start is optional."},
        {"split", split,
         "`(text/split text separator)`: a vector with the parts of a string or a buffer between "
         "the "
         "separators."},
        {"join", join,
         "`(text/join pieces separator)`: the strings or the buffers of a sequence, one after the "
         "other, with the separator between them."},
        {"of", text_of,
         "`(text/of value)`: a string with the value written as `print-to` writes it."},
        {"upper-case", upper_case,
         "`(text/upper-case text)`: a string or a buffer with its ASCII letters in upper case."},
        {"lower-case", lower_case,
         "`(text/lower-case text)`: a string or a buffer with its ASCII letters in lower case."},
        {"trim", trim,
         "`(text/trim text)`: a string or a buffer without the ASCII white space at its start and "
         "at "
         "its end."},
        {"replace", replace,
         "`(text/replace text piece replacement)`: a string or a buffer with every piece "
         "replaced."},
    };
    if (istle_library_declare(context, "text", ISTLE_ABI_VERSION) != ISTLE_OK) {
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
