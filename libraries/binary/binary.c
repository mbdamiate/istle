#include "istle.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "checksum.h"
#include "encoding.h"

/*
 * The binary library: tables read from bytes and written as bytes, as a format describes them, and
 * checksums (ADR-038), and bytes as text in hexadecimal and base64 (ADR-057). Bytes that stand for
 * no value are an error, because they come from outside the program; a format or a table that does
 * not fit is a fault, because the program built it.
 */

/* How deep the types of a format can nest. */
#define MAXIMUM_DEPTH 512

#define NO_FIELD SIZE_MAX

/* --- Formats --- */

typedef enum { INTEGER, UNSIGNED, FLOAT, BUFFER, STRING, REPEAT, RECORD } type_kind;

struct number_type {
    const char *name;
    type_kind kind;
    unsigned width; /* in bytes */
    bool little;    /* whether the least significant byte comes first */
};

static const struct number_type number_types[] = {
    {"integer-8", INTEGER, 1, false},
    {"integer-16", INTEGER, 2, false},
    {"integer-32", INTEGER, 4, false},
    {"integer-64", INTEGER, 8, false},
    {"unsigned-8", UNSIGNED, 1, false},
    {"unsigned-16", UNSIGNED, 2, false},
    {"unsigned-32", UNSIGNED, 4, false},
    {"unsigned-64", UNSIGNED, 8, false},
    {"float-32", FLOAT, 4, false},
    {"float-64", FLOAT, 8, false},
    {"integer-16-little", INTEGER, 2, true},
    {"integer-32-little", INTEGER, 4, true},
    {"integer-64-little", INTEGER, 8, true},
    {"unsigned-16-little", UNSIGNED, 2, true},
    {"unsigned-32-little", UNSIGNED, 4, true},
    {"unsigned-64-little", UNSIGNED, 8, true},
    {"float-32-little", FLOAT, 4, true},
    {"float-64-little", FLOAT, 8, true},
};

struct type {
    type_kind kind;
    unsigned width; /* of a number, in bytes */
    bool little;
    size_t size_field;     /* the earlier field with the size or the count, or NO_FIELD */
    uint64_t size;         /* the size or the count, without that field */
    struct type *element;  /* of a repeat */
    struct format *record; /* of a record */
    uint64_t smallest;     /* the fewest bytes that a value takes; INT64_MAX stands for more too */
    bool fixed;            /* whether every value takes that many */
};

struct field {
    istle_value key;
    const char *name;
    struct type type;
    bool measures; /* whether a later field has its size or count here */
};

struct format {
    size_t count;
    struct field *fields;
    uint64_t smallest;
    bool fixed;
};

/* What every function needs to say what is wrong: its context and its name. */
struct caller {
    istle_context *context;
    const char *name;
};

static istle_status fault(const struct caller *caller, const char *problem) {
    char message[300];
    snprintf(message, sizeof message, "%s: %s", caller->name, problem);
    return istle_fault(caller->context, message);
}

/* A fault about a field, or about the whole when there is none. */
static istle_status field_fault(const struct caller *caller, const char *field,
                                const char *problem) {
    char message[240];
    snprintf(message, sizeof message, "the field :%.60s: %s", field, problem);
    return fault(caller, message);
}

/* Sums and products of sizes stop at INT64_MAX, which no buffer reaches. */
static uint64_t add_sizes(uint64_t a, uint64_t b) {
    return a > (uint64_t)INT64_MAX - b ? (uint64_t)INT64_MAX : a + b;
}

static uint64_t multiply_sizes(uint64_t a, uint64_t b) {
    return b != 0 && a > (uint64_t)INT64_MAX / b ? (uint64_t)INT64_MAX : a * b;
}

static void free_format(struct format *format);

static void free_type(struct type *type) {
    if (type->element != NULL) {
        free_type(type->element);
        istle_free(type->element);
    }
    if (type->record != NULL) {
        free_format(type->record);
        istle_free(type->record);
    }
}

static void free_format(struct format *format) {
    for (size_t i = 0; i < format->count; i++) {
        free_type(&format->fields[i].type);
    }
    istle_free(format->fields);
}

/*
 * These fill in a type or a format, which start as zeros, from its description. Even when they
 * fault, what they leave can be freed.
 */
static istle_status read_format(const struct caller *caller, istle_value description, size_t depth,
                                struct format *format);
static istle_status read_type(const struct caller *caller, istle_value description,
                              const struct format *format, const char *field, size_t depth,
                              struct type *type);

static istle_status read_number_type(const struct caller *caller, istle_value description,
                                     const char *field, struct type *type) {
    const char *name;
    if (istle_get_keyword(caller->context, description, &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < sizeof number_types / sizeof number_types[0]; i++) {
        if (strcmp(number_types[i].name, name) == 0) {
            type->kind = number_types[i].kind;
            type->width = number_types[i].width;
            type->little = number_types[i].little;
            type->smallest = type->width;
            type->fixed = true;
            return ISTLE_OK;
        }
    }
    char problem[120];
    snprintf(problem, sizeof problem, "there is no type :%.60s", name);
    return field_fault(caller, field, problem);
}

/* Reads a size or a count: an integer, or the name of one of the fields read so far. */
static istle_status read_size(const struct caller *caller, istle_value size,
                              const struct format *format, const char *field, struct type *type) {
    type->size_field = NO_FIELD;
    if (istle_type_of(size) == ISTLE_INTEGER) {
        int64_t number;
        if (istle_get_integer(caller->context, size, &number) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (number < 0) {
            return field_fault(caller, field, "a size cannot be negative");
        }
        type->size = (uint64_t)number;
        return ISTLE_OK;
    }
    const char *name;
    if (istle_type_of(size) != ISTLE_KEYWORD) {
        return field_fault(caller, field, "a size is an integer or the name of an earlier field");
    }
    if (istle_get_keyword(caller->context, size, &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < format->count; i++) {
        struct field *measure = &format->fields[i];
        if (strcmp(measure->name, name) == 0) {
            if (measure->type.kind != INTEGER && measure->type.kind != UNSIGNED) {
                return field_fault(caller, field, "its size is in a field that has no integer");
            }
            measure->measures = true;
            type->size_field = i;
            return ISTLE_OK;
        }
    }
    char problem[120];
    snprintf(problem, sizeof problem, "its size is in :%.60s, which is no earlier field", name);
    return field_fault(caller, field, problem);
}

static istle_status read_repeat(const struct caller *caller, istle_value element,
                                const struct format *format, const char *field, size_t depth,
                                struct type *type) {
    type->element = istle_allocate(sizeof *type->element);
    *type->element = (struct type){0};
    if (read_type(caller, element, format, field, depth + 1, type->element) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (type->element->smallest == 0) {
        return field_fault(caller, field, "cannot repeat a type that can take no bytes");
    }
    type->fixed = type->size_field == NO_FIELD && (type->element->fixed || type->size == 0);
    type->smallest =
        type->size_field == NO_FIELD ? multiply_sizes(type->size, type->element->smallest) : 0;
    return ISTLE_OK;
}

/* Reads a type such as [:buffer 16], whose parts these are. */
static istle_status read_compound_type(const struct caller *caller, size_t count,
                                       const istle_value *parts, const struct format *format,
                                       const char *field, size_t depth, struct type *type) {
    const char *name = "";
    if (count > 0 && istle_type_of(parts[0]) == ISTLE_KEYWORD &&
        istle_get_keyword(caller->context, parts[0], &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    bool is_buffer = strcmp(name, "buffer") == 0;
    if ((is_buffer || strcmp(name, "string") == 0) && count == 2) {
        type->kind = is_buffer ? BUFFER : STRING;
        if (read_size(caller, parts[1], format, field, type) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        type->fixed = type->size_field == NO_FIELD;
        type->smallest = type->size;
        return ISTLE_OK;
    }
    if (strcmp(name, "repeat") == 0 && count == 3) {
        type->kind = REPEAT;
        if (read_size(caller, parts[1], format, field, type) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        return read_repeat(caller, parts[2], format, field, depth, type);
    }
    if (strcmp(name, "record") == 0 && count == 2) {
        type->kind = RECORD;
        type->record = istle_allocate(sizeof *type->record);
        *type->record = (struct format){0};
        if (read_format(caller, parts[1], depth + 1, type->record) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        type->fixed = type->record->fixed;
        type->smallest = type->record->smallest;
        return ISTLE_OK;
    }
    return field_fault(caller, field,
                       "expected [:buffer size], [:string size], [:repeat count type] or "
                       "[:record format]");
}

static bool is_sequence(istle_value value) {
    return istle_type_of(value) == ISTLE_VECTOR || istle_type_of(value) == ISTLE_LIST;
}

static istle_status read_type(const struct caller *caller, istle_value description,
                              const struct format *format, const char *field, size_t depth,
                              struct type *type) {
    if (depth == MAXIMUM_DEPTH) {
        return fault(caller, "the types of the format nest deeper than 512 levels");
    }
    if (istle_type_of(description) == ISTLE_KEYWORD) {
        return read_number_type(caller, description, field, type);
    }
    if (!is_sequence(description)) {
        return field_fault(caller, field, "a type is a keyword or a vector");
    }
    size_t count;
    istle_value *parts;
    if (istle_get_elements(caller->context, description, &count, &parts) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = read_compound_type(caller, count, parts, format, field, depth, type);
    istle_free(parts);
    return status;
}

static istle_status read_field(const struct caller *caller, istle_value key,
                               istle_value description, size_t depth, struct format *format) {
    const char *name;
    if (istle_type_of(key) != ISTLE_KEYWORD) {
        return fault(caller, "the name of a field must be a keyword");
    }
    if (istle_get_keyword(caller->context, key, &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < format->count; i++) {
        if (strcmp(format->fields[i].name, name) == 0) {
            return field_fault(caller, name, "its name appears twice");
        }
    }
    struct type type = {0};
    istle_status status = read_type(caller, description, format, name, depth, &type);
    /* It only counts as a field now, so that a size cannot be in the field that it measures. */
    format->fields[format->count++] = (struct field){.key = key, .name = name, .type = type};
    format->smallest = add_sizes(format->smallest, type.smallest);
    format->fixed = format->fixed && type.fixed;
    return status;
}

static istle_status read_format(const struct caller *caller, istle_value description, size_t depth,
                                struct format *format) {
    size_t count;
    istle_value *parts;
    if (!is_sequence(description)) {
        return fault(caller, "a format is a vector of names, each followed by its type");
    }
    if (istle_get_elements(caller->context, description, &count, &parts) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    if (count % 2 != 0) {
        status = fault(caller, "the last name of the format has no type");
    }
    format->fixed = true;
    format->fields = istle_allocate((count / 2 + 1) * sizeof *format->fields); /* never empty */
    for (size_t i = 0; i + 1 < count && status == ISTLE_OK; i += 2) {
        status = read_field(caller, parts[i], parts[i + 1], depth, format);
    }
    istle_free(parts);
    return status;
}

/* --- Reading --- */

typedef enum { PARSED, INVALID, FAILED } outcome;

struct reader {
    istle_context *context;
    const unsigned char *bytes;
    size_t length;
    size_t offset;
    const char *kind;    /* of the error, if the bytes stand for no value */
    const char *problem; /* what is wrong with them */
    size_t position;     /* and where */
};

static outcome invalid(struct reader *reader, size_t position, const char *problem) {
    reader->kind = "invalid-binary";
    reader->problem = problem;
    reader->position = position;
    return INVALID;
}

/* Whether as many bytes are left; if not, the value is incomplete. */
static bool has_left(struct reader *reader, uint64_t size) {
    if (size <= reader->length - reader->offset) {
        return true;
    }
    reader->kind = "incomplete-binary";
    reader->problem = "the bytes end before the value does";
    reader->position = reader->offset;
    return false;
}

static outcome parse_number(struct reader *reader, const struct type *type, istle_value *result) {
    size_t start = reader->offset;
    if (!has_left(reader, type->width)) {
        return INVALID;
    }
    uint64_t bits = 0;
    uint64_t sign = 0; /* the most significant bit */
    for (unsigned i = 0; i < type->width; i++) {
        sign = i == 0 ? 0x80 : sign << 8;
        bits = bits << 8 | reader->bytes[start + (type->little ? type->width - 1 - i : i)];
    }
    reader->offset += type->width;
    if (type->kind == FLOAT) {
        double number;
        if (type->width == 4) {
            uint32_t half = (uint32_t)bits;
            float single;
            memcpy(&single, &half, sizeof single);
            number = single;
        } else {
            memcpy(&number, &bits, sizeof number);
        }
        if (!isfinite(number)) {
            return invalid(reader, start, "the float is infinite or not a number");
        }
        return istle_float(reader->context, number, result) == ISTLE_OK ? PARSED : FAILED;
    }
    int64_t number;
    if (type->kind == INTEGER && (bits & sign) != 0) {
        /* The distance to -1, which always fits, instead of a conversion that C leaves open. */
        number = -(int64_t)(~bits & (sign - 1)) - 1;
    } else if (bits > (uint64_t)INT64_MAX) {
        return invalid(reader, start, "the unsigned integer does not fit in 64 bits with sign");
    } else {
        number = (int64_t)bits;
    }
    *result = istle_integer(reader->context, number);
    return PARSED;
}

static outcome parse_format(struct reader *reader, const struct format *format,
                            istle_value *result);
static outcome parse_type(struct reader *reader, const struct type *type, uint64_t size,
                          istle_value *result);

static outcome parse_repeat(struct reader *reader, const struct type *type, uint64_t count,
                            istle_value *result) {
    /* Nothing is allocated for elements that the bytes cannot hold. */
    if (!has_left(reader, multiply_sizes(count, type->element->smallest))) {
        return INVALID;
    }
    if (istle_limit_spend(reader->context, 0, (size_t)count * sizeof(istle_value)) != ISTLE_OK) {
        return FAILED;
    }
    istle_value *elements = istle_allocate(((size_t)count + 1) * sizeof *elements);
    outcome state = PARSED;
    for (size_t i = 0; i < count && state == PARSED; i++) {
        state = parse_type(reader, type->element, type->element->size, &elements[i]);
    }
    if (state == PARSED) {
        *result = istle_vector(reader->context, (size_t)count, elements);
    }
    istle_free(elements);
    return state;
}

static outcome parse_type(struct reader *reader, const struct type *type, uint64_t size,
                          istle_value *result) {
    size_t start = reader->offset;
    const char *bytes = (const char *)reader->bytes + start;
    if (istle_limit_spend(reader->context, 1, 0) != ISTLE_OK) {
        return FAILED;
    }
    switch (type->kind) {
    case BUFFER:
    case STRING:
        if (!has_left(reader, size)) {
            return INVALID;
        }
        reader->offset += (size_t)size;
        if (type->kind == BUFFER) {
            *result = istle_buffer(reader->context, bytes, (size_t)size);
        } else if (istle_string(reader->context, bytes, (size_t)size, result) != ISTLE_OK) {
            return invalid(reader, start, "the text is not valid UTF-8");
        }
        return PARSED;
    case REPEAT:
        return parse_repeat(reader, type, size, result);
    case RECORD:
        return parse_format(reader, type->record, result);
    default:
        return parse_number(reader, type, result);
    }
}

/* Reads the field into the pairs, which already have the fields before it. */
static outcome parse_field(struct reader *reader, const struct format *format, size_t index,
                           istle_value *pairs) {
    const struct field *field = &format->fields[index];
    const struct type *type = &field->type;
    uint64_t size = type->size;
    int64_t number;
    bool is_number = type->kind == INTEGER || type->kind == UNSIGNED || type->kind == FLOAT;
    if (!is_number && type->kind != RECORD && type->size_field != NO_FIELD) {
        if (istle_get_integer(reader->context, pairs[2 * type->size_field + 1], &number) !=
            ISTLE_OK) {
            return FAILED;
        }
        size = (uint64_t)number; /* not negative, as checked below when it was read */
    }
    size_t start = reader->offset;
    pairs[2 * index] = field->key;
    outcome state = parse_type(reader, type, size, &pairs[2 * index + 1]);
    if (state == PARSED && field->measures) {
        if (istle_get_integer(reader->context, pairs[2 * index + 1], &number) != ISTLE_OK) {
            return FAILED;
        }
        if (number < 0) {
            return invalid(reader, start, "the size is negative");
        }
    }
    return state;
}

static outcome parse_format(struct reader *reader, const struct format *format,
                            istle_value *result) {
    istle_value *pairs = istle_allocate((2 * format->count + 1) * sizeof *pairs);
    outcome state = PARSED;
    for (size_t i = 0; i < format->count && state == PARSED; i++) {
        state = parse_field(reader, format, i, pairs);
    }
    if (state == PARSED) {
        *result = istle_table(reader->context, format->count, pairs);
    }
    istle_free(pairs);
    return state;
}

static istle_status parsing_error(const struct reader *reader, istle_value *result) {
    istle_value pair[2];
    if (istle_keyword(reader->context, "position", &pair[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pair[1] = istle_integer(reader->context, (int64_t)reader->position);
    return istle_error(reader->context, reader->kind, reader->problem,
                       istle_table(reader->context, 1, pair), result);
}

static istle_status parse_binary(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    struct caller caller = {context, "binary/parse"};
    struct reader reader = {.context = context};
    const char *bytes;
    int64_t start = 0;
    if (istle_type_of(arguments[1]) != ISTLE_BUFFER ||
        (count == 3 && istle_type_of(arguments[2]) != ISTLE_INTEGER)) {
        return fault(&caller, "expected a format, a buffer and maybe the position to start at");
    }
    if (istle_get_buffer(context, arguments[1], &bytes, &reader.length) != ISTLE_OK ||
        (count == 3 && istle_get_integer(context, arguments[2], &start) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    if (start < 0 || (uint64_t)start > reader.length) {
        return fault(&caller, "the position is outside the buffer");
    }
    reader.bytes = (const unsigned char *)bytes;
    reader.offset = (size_t)start;
    struct format format = {0};
    outcome state = FAILED;
    if (read_format(&caller, arguments[0], 0, &format) == ISTLE_OK) {
        state = parse_format(&reader, &format, result);
    }
    free_format(&format);
    if (state == INVALID) {
        return parsing_error(&reader, result);
    }
    return state == PARSED ? ISTLE_OK : ISTLE_FAULT;
}

/* --- Writing --- */

/* Bytes that grow at the end, or only their count. */
struct writer {
    struct caller caller;
    bool counting;
    char *bytes; /* NULL when counting */
    size_t length;
    size_t capacity;
};

static void add_bytes(struct writer *writer, const char *more, size_t length) {
    if (!writer->counting && length > 0) {
        if (writer->capacity - writer->length < length) {
            size_t capacity = writer->capacity == 0 ? 64 : writer->capacity;
            while (capacity - writer->length < length) {
                capacity *= 2;
            }
            writer->bytes = istle_reallocate(writer->bytes, capacity);
            writer->capacity = capacity;
        }
        memcpy(writer->bytes + writer->length, more, length);
    }
    writer->length += length;
}

/* Puts the bytes of a number in their order. */
static void order_bytes(const struct type *type, uint64_t bits, char *bytes) {
    for (unsigned i = 0; i < type->width; i++) {
        bytes[type->little ? i : type->width - 1 - i] = (char)(unsigned char)(bits >> (8 * i));
    }
}

static bool integer_fits(const struct type *type, int64_t number) {
    if (type->kind == UNSIGNED) {
        return number >= 0 && (type->width == 8 || number >> (type->width * 8) == 0);
    }
    int64_t largest = INT64_MAX >> (64 - type->width * 8);
    return number >= -largest - 1 && number <= largest;
}

static istle_status write_integer(struct writer *writer, const struct type *type, istle_value value,
                                  const char *field) {
    int64_t number;
    char bytes[8];
    if (istle_type_of(value) != ISTLE_INTEGER) {
        return field_fault(&writer->caller, field, "expected an integer");
    }
    if (istle_get_integer(writer->caller.context, value, &number) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!integer_fits(type, number)) {
        return field_fault(&writer->caller, field, "the integer does not fit in its type");
    }
    order_bytes(type, (uint64_t)number, bytes);
    add_bytes(writer, bytes, type->width);
    return ISTLE_OK;
}

static istle_status write_float(struct writer *writer, const struct type *type, istle_value value,
                                const char *field) {
    double number;
    uint64_t bits;
    char bytes[8];
    if (istle_type_of(value) != ISTLE_FLOAT) {
        return field_fault(&writer->caller, field, "expected a float");
    }
    if (istle_get_float(writer->caller.context, value, &number) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (type->width == 4) {
        if (fabs(number) > FLT_MAX) {
            return field_fault(&writer->caller, field, "the float does not fit in its type");
        }
        float single = (float)number;
        uint32_t half;
        memcpy(&half, &single, sizeof half);
        bits = half;
    } else {
        memcpy(&bits, &number, sizeof bits);
    }
    order_bytes(type, bits, bytes);
    add_bytes(writer, bytes, type->width);
    return ISTLE_OK;
}

static istle_status write_format(struct writer *writer, const struct format *format,
                                 istle_value table);

/* Writes a value and gives its size, or its count of elements, for the types that have one. */
static istle_status write_type(struct writer *writer, const struct type *type, istle_value value,
                               const char *field, size_t *size) {
    istle_context *context = writer->caller.context;
    const char *bytes;
    istle_value *elements;
    istle_status status;
    if (istle_limit_spend(context, 1, writer->capacity) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    switch (type->kind) {
    case BUFFER:
    case STRING:
        if (istle_type_of(value) != (type->kind == BUFFER ? ISTLE_BUFFER : ISTLE_STRING)) {
            return field_fault(&writer->caller, field,
                               type->kind == BUFFER ? "expected a buffer" : "expected a string");
        }
        status = type->kind == BUFFER ? istle_get_buffer(context, value, &bytes, size)
                                      : istle_get_string(context, value, &bytes, size);
        if (status == ISTLE_OK) {
            add_bytes(writer, bytes, *size);
        }
        return status;
    case REPEAT:
        if (!is_sequence(value)) {
            return field_fault(&writer->caller, field, "expected a vector or a list");
        }
        if (istle_get_elements(context, value, size, &elements) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        status = ISTLE_OK;
        for (size_t i = 0; i < *size && status == ISTLE_OK; i++) {
            size_t element_size = 0;
            status = write_type(writer, type->element, elements[i], field, &element_size);
            if (status == ISTLE_OK && type->element->kind != RECORD && type->element->width == 0 &&
                element_size != type->element->size) {
                status = field_fault(&writer->caller, field, "an element has another size");
            }
        }
        istle_free(elements);
        return status;
    case RECORD:
        if (istle_type_of(value) != ISTLE_TABLE) {
            return field_fault(&writer->caller, field, "expected a table");
        }
        return write_format(writer, type->record, value);
    case FLOAT:
        return write_float(writer, type, value, field);
    default:
        return write_integer(writer, type, value, field);
    }
}

/* What is known about a field that has the size of others. */
struct measure {
    size_t offset; /* where it is in the bytes written */
    bool known;
    uint64_t size;
};

/*
 * Writes a field that has the size of others: the one in the table, or zeros until the first of
 * the others says it.
 */
static istle_status write_measure(struct writer *writer, const struct field *field,
                                  istle_value value, struct measure *measure) {
    static const char zeros[8] = {0};
    *measure = (struct measure){.offset = writer->length};
    if (istle_type_of(value) == ISTLE_NIL) {
        add_bytes(writer, zeros, field->type.width);
        return ISTLE_OK;
    }
    int64_t number;
    if (write_integer(writer, &field->type, value, field->name) != ISTLE_OK ||
        istle_get_integer(writer->caller.context, value, &number) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (number < 0) {
        return field_fault(&writer->caller, field->name, "a size cannot be negative");
    }
    measure->known = true;
    measure->size = (uint64_t)number;
    return ISTLE_OK;
}

/* Checks the real size of a field against the one it should have, or writes that one down. */
static istle_status check_size(struct writer *writer, const struct format *format,
                               const struct field *field, size_t size, struct measure *measures) {
    char problem[160];
    uint64_t expected = field->type.size;
    if (field->type.size_field != NO_FIELD) {
        const struct field *size_field = &format->fields[field->type.size_field];
        struct measure *measure = &measures[field->type.size_field];
        if (!measure->known) {
            if (!integer_fits(&size_field->type, (int64_t)size)) {
                snprintf(problem, sizeof problem, "its size, %zu, does not fit in :%.60s", size,
                         size_field->name);
                return field_fault(&writer->caller, field->name, problem);
            }
            measure->known = true;
            measure->size = size;
            if (!writer->counting) {
                order_bytes(&size_field->type, size, writer->bytes + measure->offset);
            }
        }
        expected = measure->size;
    }
    if (size != expected) {
        snprintf(problem, sizeof problem, "its size is %zu instead of %llu", size,
                 (unsigned long long)expected);
        return field_fault(&writer->caller, field->name, problem);
    }
    return ISTLE_OK;
}

static istle_status write_field(struct writer *writer, const struct format *format, size_t index,
                                istle_value table, struct measure *measures) {
    const struct field *field = &format->fields[index];
    istle_value value;
    if (istle_table_get(writer->caller.context, table, field->key, &value) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (field->measures) {
        return write_measure(writer, field, value, &measures[index]);
    }
    if (istle_type_of(value) == ISTLE_NIL) {
        return field_fault(&writer->caller, field->name, "the table does not have it");
    }
    size_t size = 0;
    if (write_type(writer, &field->type, value, field->name, &size) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    type_kind kind = field->type.kind;
    if (kind == BUFFER || kind == STRING || kind == REPEAT) {
        return check_size(writer, format, field, size, measures);
    }
    return ISTLE_OK;
}

static istle_status write_format(struct writer *writer, const struct format *format,
                                 istle_value table) {
    struct measure *measures = istle_allocate((format->count + 1) * sizeof *measures);
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < format->count && status == ISTLE_OK; i++) {
        status = write_field(writer, format, i, table, measures);
    }
    istle_free(measures);
    return status;
}

static istle_status binary_of(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    (void)count;
    struct writer writer = {.caller = {context, "binary/of"}};
    if (istle_type_of(arguments[1]) != ISTLE_TABLE) {
        return fault(&writer.caller, "expected a format and a table");
    }
    struct format format = {0};
    istle_status status = read_format(&writer.caller, arguments[0], 0, &format);
    if (status == ISTLE_OK) {
        status = write_format(&writer, &format, arguments[1]);
    }
    if (status == ISTLE_OK) {
        *result = istle_buffer(context, writer.length == 0 ? "" : writer.bytes, writer.length);
    }
    free_format(&format);
    istle_free(writer.bytes);
    return status;
}

static istle_status binary_size(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    struct writer writer = {.caller = {context, "binary/size"}, .counting = true};
    if (count == 2 && istle_type_of(arguments[1]) != ISTLE_TABLE) {
        return fault(&writer.caller, "expected a format and maybe a table");
    }
    struct format format = {0};
    istle_status status = read_format(&writer.caller, arguments[0], 0, &format);
    uint64_t size = format.smallest;
    if (status == ISTLE_OK && count == 2) {
        status = write_format(&writer, &format, arguments[1]);
        size = writer.length;
    } else if (status == ISTLE_OK && !format.fixed) {
        status = fault(&writer.caller, "the size depends on the value, so it needs the table");
    } else if (status == ISTLE_OK && size == (uint64_t)INT64_MAX) { /* or more; see add_sizes */
        status = fault(&writer.caller, "the size does not fit in 64 bits");
    }
    if (status == ISTLE_OK) {
        *result = istle_integer(context, (int64_t)size);
    }
    free_format(&format);
    return status;
}

/* --- Checksums --- */

static istle_status checksum(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    struct caller caller = {context, "binary/checksum"};
    const char *bytes;
    size_t length;
    int64_t previous = 0;
    if (istle_type_of(arguments[0]) != ISTLE_BUFFER ||
        (count == 2 && istle_type_of(arguments[1]) != ISTLE_INTEGER)) {
        return fault(&caller, "expected a buffer and maybe the checksum of what comes before it");
    }
    if (istle_get_buffer(context, arguments[0], &bytes, &length) != ISTLE_OK ||
        (count == 2 && istle_get_integer(context, arguments[1], &previous) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    if (previous < 0 || previous > UINT32_MAX) {
        return fault(&caller, "a checksum is an integer from 0 to 4294967295");
    }
    *result = istle_integer(context, binary_checksum(bytes, length, (uint32_t)previous));
    return ISTLE_OK;
}

/* --- Bytes as text --- */

/* The only argument, a string or a buffer. */
static istle_status get_bytes(struct caller *caller, const istle_value *arguments,
                              const char **bytes, size_t *length) {
    istle_type type = istle_type_of(arguments[0]);
    if (type == ISTLE_STRING) {
        return istle_get_string(caller->context, arguments[0], bytes, length);
    }
    if (type == ISTLE_BUFFER) {
        return istle_get_buffer(caller->context, arguments[0], bytes, length);
    }
    return fault(caller, "expected a string or a buffer");
}

/* One step for each block of bytes, since copying them is fast. */
static uint64_t steps_of(size_t length) { return length / 64 + 1; }

static istle_status encode(istle_context *context, const char *function, encoding encoding,
                           const istle_value *arguments, istle_value *result) {
    struct caller caller = {context, function};
    const char *bytes = "";
    size_t length = 0;
    if (get_bytes(&caller, arguments, &bytes, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t text_length = encoding_text_length(encoding, length);
    if (istle_limit_spend(context, steps_of(length), text_length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    char *text = istle_allocate(text_length + 1); /* never of size zero */
    encoding_write(encoding, (const unsigned char *)bytes, length, text);
    istle_status status = istle_string(context, text, text_length, result);
    istle_free(text);
    return status;
}

static istle_status decode(istle_context *context, const char *function, encoding encoding,
                           const istle_value *arguments, istle_value *result) {
    struct caller caller = {context, function};
    struct reader reader = {.context = context};
    const char *text = "";
    if (get_bytes(&caller, arguments, &text, &reader.length) != ISTLE_OK ||
        istle_limit_spend(context, steps_of(reader.length), reader.length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    unsigned char *bytes = istle_allocate(reader.length + 1);
    size_t byte_count;
    reader.problem =
        encoding_read(encoding, text, reader.length, bytes, &byte_count, &reader.position);
    istle_status status = ISTLE_OK;
    if (reader.problem == NULL) {
        *result = istle_buffer(context, (const char *)bytes, byte_count);
    } else {
        reader.kind = encoding == ENCODING_HEXADECIMAL ? "invalid-hexadecimal" : "invalid-base64";
        status = parsing_error(&reader, result);
    }
    istle_free(bytes);
    return status;
}

static istle_status hexadecimal_of(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    (void)count;
    return encode(context, "binary/hexadecimal-of", ENCODING_HEXADECIMAL, arguments, result);
}

static istle_status base64_of(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    (void)count;
    return encode(context, "binary/base64-of", ENCODING_BASE64, arguments, result);
}

static istle_status base64_url_of(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    (void)count;
    return encode(context, "binary/base64-url-of", ENCODING_BASE64_URL, arguments, result);
}

static istle_status parse_hexadecimal(istle_context *context, size_t count,
                                      const istle_value *arguments, istle_value *result) {
    (void)count;
    return decode(context, "binary/parse-hexadecimal", ENCODING_HEXADECIMAL, arguments, result);
}

static istle_status parse_base64(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    (void)count;
    return decode(context, "binary/parse-base64", ENCODING_BASE64, arguments, result);
}

static istle_status parse_base64_url(istle_context *context, size_t count,
                                     const istle_value *arguments, istle_value *result) {
    (void)count;
    return decode(context, "binary/parse-base64-url", ENCODING_BASE64_URL, arguments, result);
}

istle_init istle_binary_init;

istle_status istle_binary_init(istle_context *context) {
    static const istle_definition functions[] = {
        {"parse",
         parse_binary,
         {2, 3, "binary/parse: expected a format, a buffer and maybe the position to start at"},
         "`(binary/parse format buffer start)`: the table that the bytes stand for, from a "
         "position on. The start is optional and defaults to 0."},
        {"of",
         binary_of,
         {2, 2, "binary/of: expected a format and a table"},
         "`(binary/of format table)`: a buffer with the table written as bytes."},
        {"size",
         binary_size,
         {1, 2, "binary/size: expected a format and maybe a table"},
         "`(binary/size format table)`: how many bytes the table takes. The table is optional when "
         "the format has a fixed size."},
        {"checksum",
         checksum,
         {1, 2,
          "binary/checksum: expected a buffer and maybe the checksum of what comes before it"},
         "`(binary/checksum buffer previous)`: the CRC-32C of the bytes. The previous one, "
         "optional, is "
         "that of the bytes that come before them."},
        {"hexadecimal-of",
         hexadecimal_of,
         {1, 1, "binary/hexadecimal-of: expected a string or a buffer"},
         "`(binary/hexadecimal-of data)`: the bytes of a buffer or a string as text, two lowercase "
         "hexadecimal digits for each."},
        {"parse-hexadecimal",
         parse_hexadecimal,
         {1, 1, "binary/parse-hexadecimal: expected a string or a buffer"},
         "`(binary/parse-hexadecimal text)`: a buffer with the bytes that hexadecimal digits stand "
         "for."},
        {"base64-of",
         base64_of,
         {1, 1, "binary/base64-of: expected a string or a buffer"},
         "`(binary/base64-of data)`: the bytes of a buffer or a string as text in base64, "
         "completed with "
         "`=`."},
        {"parse-base64",
         parse_base64,
         {1, 1, "binary/parse-base64: expected a string or a buffer"},
         "`(binary/parse-base64 text)`: a buffer with the bytes that a text in base64 stands for."},
        {"base64-url-of",
         base64_url_of,
         {1, 1, "binary/base64-url-of: expected a string or a buffer"},
         "`(binary/base64-url-of data)`: the bytes of a buffer or a string as text in the base64 "
         "of URLs, "
         "with `-` and `_` and without `=`."},
        {"parse-base64-url",
         parse_base64_url,
         {1, 1, "binary/parse-base64-url: expected a string or a buffer"},
         "`(binary/parse-base64-url text)`: a buffer with the bytes that a text in the base64 of "
         "URLs "
         "stands for."},
    };
    if (istle_library_declare(context, "binary") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_functions_register(context, sizeof functions / sizeof functions[0], functions);
}
