#include "pattern.h"

#include <stdio.h>
#include <string.h>

/* How deep the pieces of a pattern can nest. */
#define MAXIMUM_DEPTH 512

istle_status pattern_fault(const struct pattern *pattern, const char *problem) {
    char message[240];
    snprintf(message, sizeof message, "%s: %s", pattern->caller, problem);
    istle_fault(pattern->context, message);
    return ISTLE_FAULT; /* as istle_fault does, but visible to static analysis */
}

uint32_t pattern_character(const struct pattern *pattern, const char *text, size_t length,
                           size_t position, size_t *next) {
    if (position >= length) {
        *next = position;
        return PATTERN_NO_CHARACTER;
    }
    const unsigned char *bytes = (const unsigned char *)text + position;
    if (pattern->bytes || bytes[0] < 0x80) {
        *next = position + 1;
        return bytes[0];
    }
    if (bytes[0] < 0xE0) {
        *next = position + 2;
        return (bytes[0] & 0x1FU) << 6 | (bytes[1] & 0x3FU);
    }
    if (bytes[0] < 0xF0) {
        *next = position + 3;
        return (bytes[0] & 0x0FU) << 12 | (bytes[1] & 0x3FU) << 6 | (bytes[2] & 0x3FU);
    }
    *next = position + 4;
    return (bytes[0] & 0x07U) << 18 | (bytes[1] & 0x3FU) << 12 | (bytes[2] & 0x3FU) << 6 |
           (bytes[3] & 0x3FU);
}

/* --- Building --- */

/* An array with room for one more. */
static void *make_room(void *items, size_t count, size_t *capacity, size_t size) {
    if (count < *capacity) {
        return items;
    }
    *capacity = *capacity == 0 ? 16 : *capacity * 2;
    return istle_reallocate(items, *capacity * size);
}

/* Counts one more instruction, piece or member of a set. */
static istle_status grow(struct pattern *pattern) {
    if (pattern->size == PATTERN_MAXIMUM_SIZE) {
        return pattern_fault(pattern, "the pattern is too large, with its repetitions");
    }
    pattern->size++;
    return ISTLE_OK;
}

static istle_status add(struct pattern *pattern, pattern_operation operation, size_t first,
                        size_t second) {
    if (grow(pattern) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pattern->instructions =
        make_room(pattern->instructions, pattern->instruction_count, &pattern->instruction_capacity,
                  sizeof *pattern->instructions);
    pattern->instructions[pattern->instruction_count++] =
        (struct pattern_instruction){operation, (uint32_t)first, (uint32_t)second};
    return ISTLE_OK;
}

static istle_status add_range(struct pattern *pattern, uint32_t low, uint32_t high) {
    if (grow(pattern) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pattern->ranges = make_room(pattern->ranges, pattern->range_count, &pattern->range_capacity,
                                sizeof *pattern->ranges);
    pattern->ranges[pattern->range_count++] = (struct pattern_range){low, high};
    return ISTLE_OK;
}

/* --- Sets --- */

/* Adds the instruction for a set with the ranges that were added since start. */
static istle_status add_set(struct pattern *pattern, size_t start, bool negated) {
    struct pattern_set set = {.start = start, .end = pattern->range_count, .negated = negated};
    for (uint32_t character = 0; character < 128; character++) {
        bool inside = false;
        for (size_t i = set.start; i < set.end && !inside; i++) {
            inside = character >= pattern->ranges[i].low && character <= pattern->ranges[i].high;
        }
        set.ascii[character] = inside != negated;
    }
    pattern->sets =
        make_room(pattern->sets, pattern->set_count, &pattern->set_capacity, sizeof *pattern->sets);
    pattern->sets[pattern->set_count] = set;
    return add(pattern, PATTERN_SET, pattern->set_count++, 0);
}

/* Adds the ranges of a class, in ASCII, and says in *known whether there is one with this name. */
static istle_status add_class(struct pattern *pattern, const char *name, bool *known) {
    static const struct {
        const char *name;
        struct pattern_range ranges[2];
        size_t count;
    } classes[] = {
        {"digit", {{'0', '9'}}, 1},
        {"letter", {{'A', 'Z'}, {'a', 'z'}}, 2},
        {"space", {{'\t', '\r'}, {' ', ' '}}, 2},
    };
    *known = false;
    for (size_t i = 0; i < sizeof classes / sizeof classes[0]; i++) {
        if (strcmp(classes[i].name, name) != 0) {
            continue;
        }
        *known = true;
        for (size_t j = 0; j < classes[i].count; j++) {
            if (add_range(pattern, classes[i].ranges[j].low, classes[i].ranges[j].high) !=
                ISTLE_OK) {
                return ISTLE_FAULT;
            }
        }
    }
    return ISTLE_OK;
}

static bool is_sequence(istle_value value) {
    return istle_type_of(value) == ISTLE_VECTOR || istle_type_of(value) == ISTLE_LIST;
}

/* Adds a range for each character of a string. */
static istle_status add_characters(struct pattern *pattern, istle_value string) {
    const char *bytes;
    size_t length;
    if (istle_get_string(pattern->context, string, &bytes, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t position = 0; position < length;) {
        uint32_t character = pattern_character(pattern, bytes, length, position, &position);
        if (pattern->bytes && character >= 0x80) {
            return pattern_fault(pattern, "a set for a buffer can only have ASCII characters");
        }
        if (add_range(pattern, character, character) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* The parts of a list or a vector, and in *word the keyword that it starts with, or "". */
static istle_status get_parts(const struct pattern *pattern, istle_value sequence, size_t *count,
                              istle_value **parts, const char **word) {
    *word = "";
    if (istle_get_elements(pattern->context, sequence, count, parts) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (*count > 0 && istle_type_of((*parts)[0]) == ISTLE_KEYWORD) {
        return istle_get_keyword(pattern->context, (*parts)[0], word);
    }
    return ISTLE_OK;
}

/* Adds the range of [:range first last]. */
static istle_status add_member_range(struct pattern *pattern, istle_value member) {
    static const char expected[] = "expected [:range first last], with two characters in order";
    size_t count;
    istle_value *parts = NULL;
    const char *word;
    size_t start = pattern->range_count;
    istle_status status = get_parts(pattern, member, &count, &parts, &word);
    if (status == ISTLE_OK &&
        (strcmp(word, "range") != 0 || count != 3 || istle_type_of(parts[1]) != ISTLE_STRING ||
         istle_type_of(parts[2]) != ISTLE_STRING)) {
        status = pattern_fault(pattern, expected);
    }
    for (size_t i = 1; i < 3 && status == ISTLE_OK; i++) {
        status = add_characters(pattern, parts[i]);
        if (status == ISTLE_OK && pattern->range_count != start + i) {
            status = pattern_fault(pattern, expected);
        }
    }
    istle_free(parts);
    if (status != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct pattern_range *ranges = &pattern->ranges[start];
    if (ranges[0].low > ranges[1].low) {
        return pattern_fault(pattern, expected);
    }
    ranges[0].high = ranges[1].high;
    pattern->range_count--;
    return ISTLE_OK;
}

static istle_status add_member(struct pattern *pattern, istle_value member) {
    if (istle_type_of(member) == ISTLE_STRING) {
        return add_characters(pattern, member);
    }
    if (is_sequence(member)) {
        return add_member_range(pattern, member);
    }
    const char *name;
    bool known = false;
    if (istle_type_of(member) == ISTLE_KEYWORD &&
        (istle_get_keyword(pattern->context, member, &name) != ISTLE_OK ||
         add_class(pattern, name, &known) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    return known ? ISTLE_OK
                 : pattern_fault(pattern, "a set has strings, :digit, :letter, :space and "
                                          "[:range first last]");
}

static istle_status prepare_set(struct pattern *pattern, size_t count, const istle_value *members,
                                bool negated) {
    size_t start = pattern->range_count;
    for (size_t i = 0; i < count; i++) {
        if (add_member(pattern, members[i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    if (pattern->range_count == start) {
        return pattern_fault(pattern, "a set needs at least one character");
    }
    return add_set(pattern, start, negated);
}

/* --- Pieces --- */

/* Adds the instructions of a piece, and says whether it can accept nothing. */
static istle_status prepare(struct pattern *pattern, istle_value piece, size_t depth, bool *empty);

/* A string or a buffer, whose characters come one after the other. */
static istle_status prepare_text(struct pattern *pattern, istle_value piece, bool *empty) {
    const char *bytes;
    size_t length;
    istle_status status = istle_type_of(piece) == ISTLE_STRING
                              ? istle_get_string(pattern->context, piece, &bytes, &length)
                              : istle_get_buffer(pattern->context, piece, &bytes, &length);
    *empty = status == ISTLE_OK && length == 0;
    for (size_t position = 0; status == ISTLE_OK && position < length;) {
        uint32_t character = pattern_character(pattern, bytes, length, position, &position);
        status = add(pattern, PATTERN_CHARACTER, character, 0);
    }
    return status;
}

static istle_status prepare_keyword(struct pattern *pattern, istle_value piece, bool *empty) {
    const char *name;
    if (istle_get_keyword(pattern->context, piece, &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *empty = false;
    if (strcmp(name, "any") == 0) {
        return add(pattern, PATTERN_ANY, 0, 0);
    }
    if (strcmp(name, "start") == 0 || strcmp(name, "end") == 0) {
        *empty = true;
        return add(pattern, name[0] == 's' ? PATTERN_AT_START : PATTERN_AT_END, 0, 0);
    }
    size_t start = pattern->range_count;
    bool known;
    if (add_class(pattern, name, &known) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!known) {
        char problem[120];
        snprintf(problem, sizeof problem, "no piece of a pattern is called :%.60s", name);
        return pattern_fault(pattern, problem);
    }
    return add_set(pattern, start, false);
}

static istle_status prepare_sequence(struct pattern *pattern, size_t count,
                                     const istle_value *pieces, size_t depth, bool *empty) {
    *empty = true;
    for (size_t i = 0; i < count; i++) {
        bool piece_empty;
        if (prepare(pattern, pieces[i], depth, &piece_empty) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        *empty = *empty && piece_empty;
    }
    return ISTLE_OK;
}

/*
 * Each piece but the last starts with a split, to itself and to the next. The jumps to the end form
 * a chain through first, until the end is known.
 */
static istle_status prepare_or(struct pattern *pattern, size_t count, const istle_value *pieces,
                               size_t depth, bool *empty) {
    if (count == 0) {
        return pattern_fault(pattern, "[:or piece ...] needs at least one piece");
    }
    size_t jumps = SIZE_MAX;
    *empty = false;
    for (size_t i = 0; i < count; i++) {
        size_t split = pattern->instruction_count;
        bool last = i + 1 == count;
        bool piece_empty;
        if ((!last && add(pattern, PATTERN_SPLIT, split + 1, 0) != ISTLE_OK) ||
            prepare(pattern, pieces[i], depth, &piece_empty) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        *empty = *empty || piece_empty;
        if (!last) {
            size_t jump = pattern->instruction_count;
            if (add(pattern, PATTERN_JUMP, jumps == SIZE_MAX ? jump : jumps, 0) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            jumps = jump;
            pattern->instructions[split].second = (uint32_t)pattern->instruction_count;
        }
    }
    while (jumps != SIZE_MAX) {
        size_t previous = pattern->instructions[jumps].first;
        pattern->instructions[jumps].first = (uint32_t)pattern->instruction_count;
        jumps = previous == jumps ? SIZE_MAX : previous;
    }
    return ISTLE_OK;
}

/*
 * A turn that accepts nothing comes back to the split at the same position, where the search has
 * already been, so it ends there and does not count.
 */
static istle_status prepare_zero_or_more(struct pattern *pattern, istle_value piece, size_t depth) {
    size_t split = pattern->instruction_count;
    bool piece_empty;
    if (add(pattern, PATTERN_SPLIT, split + 1, 0) != ISTLE_OK ||
        prepare(pattern, piece, depth, &piece_empty) != ISTLE_OK ||
        add(pattern, PATTERN_JUMP, split, 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pattern->instructions[split].second = (uint32_t)pattern->instruction_count;
    return ISTLE_OK;
}

static istle_status prepare_one_or_more(struct pattern *pattern, istle_value piece, size_t depth,
                                        bool *empty) {
    size_t start = pattern->instruction_count;
    if (prepare(pattern, piece, depth, empty) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!*empty) {
        return add(pattern, PATTERN_SPLIT, start, pattern->instruction_count + 1);
    }
    /* The first turn can accept nothing and the others cannot, so they are apart. */
    return prepare_zero_or_more(pattern, piece, depth);
}

/* The piece as often as the least, then as many optional ones inside each other as are left. */
static istle_status prepare_times(struct pattern *pattern, istle_value piece, uint64_t least,
                                  uint64_t most, size_t depth, bool *empty) {
    size_t splits = SIZE_MAX; /* a chain through second, as the jumps of prepare_or */
    *empty = least == 0;
    for (uint64_t i = 0; i < most; i++) {
        bool piece_empty;
        size_t split = pattern->instruction_count;
        if (i >= least) {
            if (add(pattern, PATTERN_SPLIT, split + 1, splits == SIZE_MAX ? split : splits) !=
                ISTLE_OK) {
                return ISTLE_FAULT;
            }
            splits = split;
        }
        /* Every turn counts for the size, even one without instructions, so this always ends. */
        if (prepare(pattern, piece, depth, &piece_empty) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        *empty = *empty || piece_empty;
    }
    while (splits != SIZE_MAX) {
        size_t previous = pattern->instructions[splits].second;
        pattern->instructions[splits].second = (uint32_t)pattern->instruction_count;
        splits = previous == splits ? SIZE_MAX : previous;
    }
    return ISTLE_OK;
}

/* [:repeat times piece] or [:repeat least most piece], without the word. */
static istle_status prepare_repeat(struct pattern *pattern, size_t count, const istle_value *parts,
                                   size_t depth, bool *empty) {
    int64_t times[2] = {0, 0};
    bool valid = count == 2 || count == 3;
    for (size_t i = 0; valid && i + 1 < count; i++) {
        valid = istle_type_of(parts[i]) == ISTLE_INTEGER;
        if (valid && istle_get_integer(pattern->context, parts[i], &times[i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    if (count == 2) {
        times[1] = times[0];
    }
    if (!valid || times[0] < 0 || times[1] < times[0]) {
        return pattern_fault(pattern, "expected [:repeat times piece] or [:repeat least most "
                                      "piece], with integers in order");
    }
    return prepare_times(pattern, parts[count - 1], (uint64_t)times[0], (uint64_t)times[1], depth,
                         empty);
}

static istle_status prepare_name(struct pattern *pattern, size_t count, const istle_value *parts,
                                 size_t depth, bool *empty) {
    const char *name;
    if (count != 2 || istle_type_of(parts[0]) != ISTLE_KEYWORD) {
        return pattern_fault(pattern, "expected [:name keyword piece]");
    }
    if (istle_get_keyword(pattern->context, parts[0], &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t index = 0;
    while (index < pattern->name_count && strcmp(pattern->names[index].name, name) != 0) {
        index++;
    }
    if (index == PATTERN_MAXIMUM_NAMES) {
        return pattern_fault(pattern, "a pattern can have at most 64 names");
    }
    if (index == pattern->name_count) {
        pattern->names[pattern->name_count++] = (struct pattern_name){parts[0], name, false};
    }
    if (pattern->names[index].open) {
        char problem[120];
        snprintf(problem, sizeof problem, "the name :%.60s is inside itself", name);
        return pattern_fault(pattern, problem);
    }
    pattern->names[index].open = true;
    if (add(pattern, PATTERN_SAVE, 2 * index, 0) != ISTLE_OK ||
        prepare(pattern, parts[1], depth, empty) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pattern->names[index].open = false;
    return add(pattern, PATTERN_SAVE, 2 * index + 1, 0);
}

/* A vector that starts with a word, which is not in the parts, or in *known that it is none. */
static istle_status prepare_operator(struct pattern *pattern, const char *word, size_t count,
                                     const istle_value *parts, size_t depth, bool *empty,
                                     bool *known) {
    *known = true;
    *empty = false;
    if (strcmp(word, "or") == 0) {
        return prepare_or(pattern, count, parts, depth, empty);
    }
    if (strcmp(word, "one-of") == 0 || strcmp(word, "none-of") == 0) {
        return prepare_set(pattern, count, parts, word[0] == 'n');
    }
    if (strcmp(word, "repeat") == 0) {
        return prepare_repeat(pattern, count, parts, depth, empty);
    }
    if (strcmp(word, "name") == 0) {
        return prepare_name(pattern, count, parts, depth, empty);
    }
    bool optional = strcmp(word, "optional") == 0;
    bool zero_or_more = strcmp(word, "zero-or-more") == 0;
    if (!optional && !zero_or_more && strcmp(word, "one-or-more") != 0) {
        *known = false;
        return ISTLE_OK;
    }
    if (count != 1) {
        char problem[120];
        snprintf(problem, sizeof problem, "expected [:%s piece]", word);
        return pattern_fault(pattern, problem);
    }
    if (optional) {
        return prepare_times(pattern, parts[0], 0, 1, depth, empty);
    }
    if (zero_or_more) {
        *empty = true;
        return prepare_zero_or_more(pattern, parts[0], depth);
    }
    return prepare_one_or_more(pattern, parts[0], depth, empty);
}

static istle_status prepare(struct pattern *pattern, istle_value piece, size_t depth, bool *empty) {
    istle_type type = istle_type_of(piece);
    if (depth == MAXIMUM_DEPTH) {
        return pattern_fault(pattern, "the pieces of the pattern nest deeper than 512 levels");
    }
    if (grow(pattern) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (type == ISTLE_STRING || (type == ISTLE_BUFFER && pattern->bytes)) {
        return prepare_text(pattern, piece, empty);
    }
    if (type == ISTLE_BUFFER) {
        return pattern_fault(pattern, "a pattern for a string cannot have buffers");
    }
    if (type == ISTLE_KEYWORD) {
        return prepare_keyword(pattern, piece, empty);
    }
    if (!is_sequence(piece)) {
        return pattern_fault(pattern, "a pattern has strings, keywords and vectors");
    }
    size_t count;
    istle_value *parts = NULL;
    const char *word;
    bool known = false;
    istle_status status = get_parts(pattern, piece, &count, &parts, &word);
    if (status == ISTLE_OK && word[0] != '\0') {
        status = prepare_operator(pattern, word, count - 1, parts + 1, depth + 1, empty, &known);
    }
    if (status == ISTLE_OK && !known) {
        status = prepare_sequence(pattern, count, parts, depth + 1, empty);
    }
    istle_free(parts);
    return status;
}

istle_status pattern_prepare(istle_context *context, const char *caller, istle_value description,
                             bool bytes, struct pattern *pattern) {
    *pattern = (struct pattern){.context = context, .caller = caller, .bytes = bytes};
    if (prepare(pattern, description, 0, &pattern->may_be_empty) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return add(pattern, PATTERN_ACCEPT, 0, 0);
}

void pattern_free(struct pattern *pattern) {
    istle_free(pattern->instructions);
    istle_free(pattern->sets);
    istle_free(pattern->ranges);
}
