#include "internal.h"

#include <limits.h>
#include <string.h>

/*
 * Patterns (ADR-044): vectors and tables written where a name would be, which give names to the
 * parts of a value. During expansion, a form that has any becomes the same form with only names,
 * where a let calls the functions below for each part, so the rest of the core knows no patterns.
 *
 * A match (ADR-045) becomes a let with an if for each pattern, where one of the functions says
 * whether the value fits the whole pattern, which it receives quoted.
 */

/* The reader accepts no name with a dot, so no program can hide or replace these functions. */
#define FITS_PATTERN "fits.pattern"
#define NO_MATCH "no.match"
#define TAKE_ELEMENT "take.element"
#define TAKE_ERROR "take.error"
#define TAKE_REST "take.rest"
#define TAKE_VALUE "take.value"

/* --- Taking values apart, when the program runs --- */

/* A macro can find these functions in what expand gives, so their arguments are checked. */
static istle_status check_whole(istle_context *context, size_t count, const struct value *arguments,
                                bool is_table) {
    if (core_check_count(context, "pattern", count, 2) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value whole = arguments[0];
    if (!is_table &&
        core_check_value_type(context, "pattern", arguments[1], ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (is_table ? whole.type == ISTLE_TABLE : core_is_sequence(whole)) {
        return ISTLE_OK;
    }
    return core_fault(context, "pattern: expected %s, got %s",
                      is_table ? "a table" : "a list or a vector", core_type_name(whole.type));
}

static istle_status take_element(istle_context *context, size_t count, struct value *arguments,
                                 struct value *result) {
    if (check_whole(context, count, arguments, false) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t index = (size_t)arguments[1].as.integer;
    if (arguments[0].type == ISTLE_VECTOR) {
        const struct vector *vector = arguments[0].as.vector;
        if (index < vector->length) {
            *result = core_retain(core_vector_get(vector, index));
        }
        return ISTLE_OK;
    }
    const struct node *node = arguments[0].as.list;
    for (; node != NULL && index > 0; index--) {
        node = node->rest;
    }
    if (node != NULL) {
        *result = core_retain(node->first);
    }
    return ISTLE_OK;
}

/* The elements from an index on, in a sequence of the same type. */
static istle_status take_rest(istle_context *context, size_t count, struct value *arguments,
                              struct value *result) {
    if (check_whole(context, count, arguments, false) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t index = (size_t)arguments[1].as.integer;
    if (arguments[0].type == ISTLE_VECTOR) {
        const struct vector *vector = arguments[0].as.vector;
        struct vector *others = core_vector_new(context);
        for (; index < vector->length; index++) {
            struct value item = core_vector_get(vector, index);
            others = core_vector_append(context, others, core_retain(item));
        }
        *result = core_vector(others);
        return ISTLE_OK;
    }
    struct node *node = arguments[0].as.list;
    for (; node != NULL && index > 0; index--) {
        node = node->rest;
    }
    *result = core_retain(core_list(node));
    return ISTLE_OK;
}

static istle_status take_value(istle_context *context, size_t count, struct value *arguments,
                               struct value *result) {
    if (check_whole(context, count, arguments, true) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct value *value = core_table_get(context, arguments[0].as.table, arguments[1]);
    if (value != NULL) {
        *result = core_retain(*value);
    }
    return ISTLE_OK;
}

/* The kind of an error, its message or its context, by their order when it is created. */
static istle_status take_error(istle_context *context, size_t count, struct value *arguments,
                               struct value *result) {
    if (core_check_count(context, "pattern", count, 2) != ISTLE_OK ||
        core_check_value_type(context, "pattern", arguments[0], ISTLE_ERROR) != ISTLE_OK ||
        core_check_value_type(context, "pattern", arguments[1], ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct node *node = arguments[0].as.list;
    for (int64_t index = arguments[1].as.integer; node != NULL && index > 0; index--) {
        node = node->rest;
    }
    if (node != NULL) {
        *result = core_retain(node->first);
    }
    return ISTLE_OK;
}

static istle_status fits(istle_context *context, struct value value, struct value pattern,
                         bool *result);

static istle_status fits_vector(istle_context *context, struct value value,
                                const struct vector *pattern, bool *result) {
    *result = core_is_sequence(value);
    if (!*result) {
        return ISTLE_OK;
    }
    struct cursor cursor = core_cursor(value);
    struct value element;
    for (size_t i = 0; i < pattern->length; i++) {
        struct value part = core_vector_get(pattern, i);
        if (core_is_rest_pattern(part)) {
            return ISTLE_OK;
        }
        *result = core_cursor_next(&cursor, &element);
        if (*result && fits(context, element, part, result) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (!*result) {
            return ISTLE_OK;
        }
    }
    *result = !core_cursor_next(&cursor, &element);
    return ISTLE_OK;
}

static istle_status fits_table(istle_context *context, struct value value, const struct node *parts,
                               bool *result) {
    *result = value.type == ISTLE_TABLE;
    for (; *result && parts != NULL && parts->rest != NULL; parts = parts->rest->rest) {
        const struct value *part = core_table_get(context, value.as.table, parts->first);
        *result = part != NULL;
        if (part != NULL && fits(context, *part, parts->rest->first, result) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* An error without a context has nil there, as a name for it receives. */
static istle_status fits_error(istle_context *context, struct value value, const struct node *parts,
                               bool *result) {
    *result = value.type == ISTLE_ERROR;
    const struct node *node = *result ? value.as.list : NULL;
    for (; *result && parts != NULL; parts = parts->rest) {
        struct value part = node == NULL ? core_nil() : node->first;
        if (fits(context, part, parts->first, result) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        node = node == NULL ? NULL : node->rest;
    }
    return ISTLE_OK;
}

static bool names_type(struct value name, istle_type type) {
    const char *word = core_type_word(type);
    size_t length = strlen(word);
    return name.type == ISTLE_KEYWORD && name.as.symbol->length == length &&
           memcmp(name.as.symbol->name, word, length) == 0;
}

/* Whether the operands of a pattern by type start with the type of the value (ADR-075). */
static bool fits_type(struct value value, const struct node *parts) {
    if (parts == NULL || parts->first.type != ISTLE_LIST) {
        return parts != NULL && names_type(parts->first, value.type);
    }
    const struct node *choice = parts->first.as.list; /* (or type ...) */
    do {
        choice = choice == NULL ? NULL : choice->rest;
    } while (choice != NULL && !names_type(choice->first, value.type));
    return choice != NULL;
}

static istle_status fits(istle_context *context, struct value value, struct value pattern,
                         bool *result) {
    while (core_is_type_pattern(pattern)) {
        const struct node *parts = pattern.as.list->rest;
        *result = fits_type(value, parts);
        if (!*result || parts->rest == NULL) {
            return ISTLE_OK;
        }
        pattern = parts->rest->first;
    }
    if (pattern.type == ISTLE_SYMBOL) {
        *result = true;
        return ISTLE_OK;
    }
    if (pattern.type != ISTLE_VECTOR && pattern.type != ISTLE_LIST) {
        *result = core_equal(context, value, pattern);
        return ISTLE_OK;
    }
    if (core_enter(context, "pattern") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    if (pattern.type == ISTLE_VECTOR) {
        status = fits_vector(context, value, pattern.as.vector, result);
    } else if (core_is_table_pattern(pattern)) {
        status = fits_table(context, value, pattern.as.list->rest, result);
    } else if (core_is_error_pattern(pattern)) {
        status = fits_error(context, value, pattern.as.list->rest, result);
    } else { /* (or value ...) */
        const struct node *choice = pattern.as.list;
        do {
            choice = choice == NULL ? NULL : choice->rest;
        } while (choice != NULL && !core_equal(context, value, choice->first));
        *result = choice != NULL;
    }
    context->depth--;
    return status;
}

static istle_status fits_pattern(istle_context *context, size_t count, struct value *arguments,
                                 struct value *result) {
    bool answer = false;
    if (core_check_count(context, "pattern", count, 2) != ISTLE_OK ||
        fits(context, arguments[0], arguments[1], &answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_boolean(answer);
    return ISTLE_OK;
}

/* Shows the value as in source code, so that a string has its quotes, which a vector gives it. */
static istle_status no_match(istle_context *context, size_t count, struct value *arguments,
                             struct value *result) {
    (void)result;
    if (core_check_count(context, "match", count, 1) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value single = core_vector(
        core_vector_append(context, core_vector_new(context), core_retain(arguments[0])));
    struct value text = core_to_text(context, single);
    size_t length = text.as.string->length - 2;
    core_fault(context, "match: no pattern for %.*s", length < INT_MAX ? (int)length : INT_MAX,
               text.as.string->bytes + 1);
    core_release(context, text);
    core_release(context, single);
    return ISTLE_FAULT;
}

void core_register_patterns(istle_context *context) {
    core_define_core(context, FITS_PATTERN, fits_pattern);
    core_define_core(context, NO_MATCH, no_match);
    core_define_core(context, TAKE_ELEMENT, take_element);
    core_define_core(context, TAKE_ERROR, take_error);
    core_define_core(context, TAKE_REST, take_rest);
    core_define_core(context, TAKE_VALUE, take_value);
}

/* --- The shape of patterns --- */

/*
 * Whether a list starts with a word of patterns. A template and a module that give the same name to
 * something else make a unique name of the word, which still counts.
 */
static bool starts_with(struct value form, const char *word) {
    if (form.type != ISTLE_LIST || form.as.list == NULL ||
        form.as.list->first.type != ISTLE_SYMBOL) {
        return false;
    }
    const struct symbol *first = form.as.list->first.as.symbol;
    size_t length = strlen(word);
    return (size_t)core_shown_length(first) == length && memcmp(first->name, word, length) == 0;
}

bool core_is_table_pattern(struct value form) { return starts_with(form, "table"); }

bool core_is_error_pattern(struct value form) { return starts_with(form, "error"); }

bool core_is_type_pattern(struct value form) { return starts_with(form, "type"); }

/*
 * The node of what is inside a pattern by type, or the same node for any other pattern. Gives NULL
 * when nothing is inside. The pattern was checked.
 */
static const struct node *inside_type(const struct node *part) {
    while (part != NULL && core_is_type_pattern(part->first)) {
        part = part->first.as.list->rest->rest;
    }
    return part;
}

bool core_is_where_pattern(struct value form) {
    return starts_with(form, "where") && core_list_length(form.as.list) == 3;
}

bool core_is_rest_pattern(struct value form) {
    return starts_with(form, "rest") && core_list_length(form.as.list) == 2;
}

/* What patterns can be: those of match also say which values they accept (ADR-045). */
enum use { TO_NAME, TO_MATCH };

static istle_status check_pattern(istle_context *context, struct value pattern, enum use use);

static istle_status check_vector_pattern(istle_context *context, const struct vector *vector,
                                         enum use use) {
    if (vector->length == 0 && use == TO_NAME) {
        return core_fault(context, "pattern: expected at least one name");
    }
    for (size_t i = 0; i < vector->length; i++) {
        struct value element = core_vector_get(vector, i);
        bool rest = core_is_rest_pattern(element);
        if (rest && i + 1 < vector->length) {
            return core_fault(context, "pattern: (rest name) must be the last element");
        }
        istle_status status = rest ? core_check_name(context, element.as.list->rest->first)
                                   : check_pattern(context, element, use);
        if (status != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

static istle_status check_table_pattern(istle_context *context, const struct node *parts,
                                        enum use use) {
    if (parts == NULL && use == TO_NAME) {
        return core_fault(context, "pattern: expected at least one name");
    }
    for (; parts != NULL; parts = parts->rest->rest) {
        istle_type type = parts->first.type;
        if (type != ISTLE_KEYWORD && type != ISTLE_STRING && type != ISTLE_INTEGER &&
            type != ISTLE_BOOLEAN) {
            return core_fault(context,
                              "pattern: a key must be a keyword, a string, an integer or a "
                              "boolean, got %s",
                              core_type_name(type));
        }
        if (parts->rest == NULL) {
            return core_fault(context, "pattern: expected a %s after each key",
                              use == TO_NAME ? "name" : "pattern");
        }
        if (check_pattern(context, parts->rest->first, use) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

static istle_status check_error_pattern(istle_context *context, const struct node *parts) {
    size_t count = core_list_length(parts);
    if (count == 0 || count > 3) {
        return core_fault(context, "pattern: expected (error kind message data), where the last "
                                   "two are optional");
    }
    for (; parts != NULL; parts = parts->rest) {
        if (check_pattern(context, parts->first, TO_MATCH) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* A value that a pattern of match compares with, such as a keyword. */
static bool is_fixed(struct value form) {
    switch (form.type) {
    case ISTLE_NIL:
    case ISTLE_BOOLEAN:
    case ISTLE_INTEGER:
    case ISTLE_FLOAT:
    case ISTLE_STRING:
    case ISTLE_KEYWORD:
        return true;
    default:
        return false;
    }
}

static istle_status check_or_pattern(istle_context *context, const struct node *values) {
    if (values == NULL) {
        return core_fault(context, "pattern: or expected at least one value");
    }
    for (; values != NULL; values = values->rest) {
        if (!is_fixed(values->first)) {
            return core_fault(context,
                              "pattern: or expected only fixed values, such as numbers, strings "
                              "and keywords, got %s",
                              core_type_name(values->first.type));
        }
    }
    return ISTLE_OK;
}

static istle_status check_type_word(istle_context *context, struct value word) {
    if (word.type != ISTLE_KEYWORD) {
        return core_fault(context, "pattern: expected a type, such as :integer, got %s",
                          core_type_name(word.type));
    }
    for (int type = ISTLE_NIL; type <= ISTLE_CHANNEL; type++) {
        if (names_type(word, (istle_type)type)) {
            return ISTLE_OK;
        }
    }
    return core_fault(context, "pattern: no type is called :%s", word.as.symbol->name);
}

static istle_status check_type_pattern(istle_context *context, const struct node *parts) {
    size_t count = core_list_length(parts);
    if (count == 0 || count > 2) {
        return core_fault(context, "pattern: expected (type :integer pattern), where the last one "
                                   "is optional");
    }
    if (!starts_with(parts->first, "or")) {
        if (check_type_word(context, parts->first) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    } else {
        const struct node *word = parts->first.as.list->rest;
        if (word == NULL) {
            return core_fault(context, "pattern: or expected at least one type");
        }
        for (; word != NULL; word = word->rest) {
            if (check_type_word(context, word->first) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
        }
    }
    return parts->rest == NULL ? ISTLE_OK : check_pattern(context, parts->rest->first, TO_MATCH);
}

/* Whether other patterns can be inside, where the last two kinds are only for match. */
static bool holds_patterns(struct value pattern) {
    return core_is_pattern(pattern) || core_is_error_pattern(pattern) ||
           core_is_type_pattern(pattern);
}

/* Checks what match accepts besides names, vectors and tables. */
static istle_status check_other_pattern(istle_context *context, struct value pattern) {
    if (is_fixed(pattern)) {
        return ISTLE_OK;
    }
    if (starts_with(pattern, "or")) {
        return check_or_pattern(context, pattern.as.list->rest);
    }
    if (starts_with(pattern, "where")) {
        return core_fault(context, "pattern: expected (where pattern condition), which cannot be "
                                   "inside another pattern");
    }
    return core_fault(context, "pattern: expected a name, a fixed value or a pattern, got %s",
                      core_type_name(pattern.type));
}

/* Checks a name or a pattern, except for repeated names. */
static istle_status check_pattern(istle_context *context, struct value pattern, enum use use) {
    if (use == TO_NAME ? !core_is_pattern(pattern) : !holds_patterns(pattern)) {
        return use == TO_NAME || pattern.type == ISTLE_SYMBOL
                   ? core_check_name(context, pattern)
                   : check_other_pattern(context, pattern);
    }
    if (core_enter(context, "pattern") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status;
    if (pattern.type == ISTLE_VECTOR) {
        status = check_vector_pattern(context, pattern.as.vector, use);
    } else if (core_is_table_pattern(pattern)) {
        status = check_table_pattern(context, pattern.as.list->rest, use);
    } else if (core_is_type_pattern(pattern)) {
        status = check_type_pattern(context, pattern.as.list->rest);
    } else {
        status = check_error_pattern(context, pattern.as.list->rest);
    }
    context->depth--;
    return status;
}

/* Adds the names of a pattern that was checked to a list. */
static void add_names(istle_context *context, struct value pattern, struct node **names) {
    if (pattern.type == ISTLE_VECTOR) {
        for (size_t i = 0; i < pattern.as.vector->length; i++) {
            add_names(context, core_vector_get(pattern.as.vector, i), names);
        }
    } else if (core_is_rest_pattern(pattern)) {
        add_names(context, pattern.as.list->rest->first, names);
    } else if (core_is_table_pattern(pattern)) {
        for (const struct node *part = pattern.as.list->rest; part != NULL;
             part = part->rest->rest) {
            add_names(context, part->rest->first, names);
        }
    } else if (core_is_error_pattern(pattern)) {
        for (const struct node *part = pattern.as.list->rest; part != NULL; part = part->rest) {
            add_names(context, part->first, names);
        }
    } else if (core_is_type_pattern(pattern)) {
        const struct node *inside = pattern.as.list->rest->rest;
        if (inside != NULL) {
            add_names(context, inside->first, names);
        }
    } else if (pattern.type == ISTLE_SYMBOL) {
        *names = core_node_new(context, pattern, *names);
    }
}

/* Takes over the names. The one that appears twice, or NULL. */
static const struct symbol *find_repeated(istle_context *context, struct node *names) {
    const struct symbol *repeated = NULL;
    for (const struct node *name = names; name != NULL && repeated == NULL; name = name->rest) {
        for (const struct node *other = name->rest; other != NULL; other = other->rest) {
            if (other->first.as.symbol == name->first.as.symbol) {
                repeated = name->first.as.symbol;
            }
        }
    }
    core_release_object(context, names);
    return repeated;
}

static istle_status check_whole_pattern(istle_context *context, struct value pattern,
                                        enum use use) {
    if (check_pattern(context, pattern, use) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct node *names = NULL;
    add_names(context, pattern, &names);
    const struct symbol *repeated = find_repeated(context, names);
    if (repeated != NULL) {
        return core_fault(context, "pattern: repeated name: %.*s", core_shown_length(repeated),
                          repeated->name);
    }
    return ISTLE_OK;
}

istle_status core_check_pattern(istle_context *context, struct value pattern) {
    return check_whole_pattern(context, pattern, TO_NAME);
}

static istle_status check_branch(istle_context *context, const struct node *branch) {
    struct value pattern = branch->first;
    bool is_where = core_is_where_pattern(pattern);
    if (is_where) {
        pattern = pattern.as.list->rest->first;
    }
    if (check_whole_pattern(context, pattern, TO_MATCH) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (branch->rest == NULL) {
        return core_fault(context, "match: expected a result after each pattern");
    }
    if (!is_where && pattern.type == ISTLE_SYMBOL && branch->rest->rest != NULL) {
        return core_fault(context, "match: no value reaches the patterns after %.*s",
                          core_shown_length(pattern.as.symbol), pattern.as.symbol->name);
    }
    return ISTLE_OK;
}

istle_status core_check_match(istle_context *context, const struct node *operands) {
    if (operands == NULL || operands->rest == NULL) {
        return core_fault(context, "match: expected a value, then patterns and their results");
    }
    for (const struct node *branch = operands->rest; branch != NULL; branch = branch->rest->rest) {
        if (check_branch(context, branch) != ISTLE_OK) {
            core_locate_fault(context, branch->position);
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

bool core_is_pattern(struct value form) {
    return form.type == ISTLE_VECTOR || core_is_table_pattern(form);
}

static bool has_patterns(const struct node *parameters) {
    while (parameters != NULL && !core_is_pattern(parameters->first)) {
        parameters = parameters->rest;
    }
    return parameters != NULL;
}

istle_status core_check_parameter_patterns(istle_context *context, const char *form,
                                           const struct node *parameters) {
    if (!has_patterns(parameters)) {
        return ISTLE_OK;
    }
    struct node *names = NULL;
    for (const struct node *node = parameters; node != NULL; node = node->rest) {
        bool rest = core_is_rest_parameter(context, node->first);
        struct value name = rest ? node->first.as.list->rest->first : node->first;
        istle_status status =
            rest ? core_check_name(context, name) : core_check_pattern(context, name);
        if (status == ISTLE_OK && rest && node->rest != NULL) {
            status = core_fault(context, "%s: (rest %s) must be the last parameter", form,
                                name.as.symbol->name);
        }
        if (status != ISTLE_OK) {
            core_release_object(context, names);
            return ISTLE_FAULT;
        }
        add_names(context, name, &names);
    }
    const struct symbol *repeated = find_repeated(context, names);
    if (repeated != NULL) {
        return core_fault(context, "%s: repeated parameter: %.*s", form,
                          core_shown_length(repeated), repeated->name);
    }
    return ISTLE_OK;
}

/* --- Taking patterns out of code --- */

/* A list that grows at its end. */
struct code_list {
    struct node *first;
    struct node **tail;
};

/* Takes over the value. */
static void add(istle_context *context, struct code_list *list, struct value value,
                struct position position) {
    *list->tail = core_node_new(context, value, NULL);
    (*list->tail)->position = position;
    list->tail = &(*list->tail)->rest;
}

static struct value word(istle_context *context, const char *name) {
    return core_symbol_value(core_intern(context, name, strlen(name)));
}

static struct value new_name(istle_context *context) {
    static const char base[] = "whole";
    return core_symbol_value(
        core_unique_symbol(context, core_intern(context, base, sizeof base - 1)));
}

static void add_parts(istle_context *context, struct code_list *bindings, struct value pattern,
                      struct value whole);

static bool has_names(istle_context *context, struct value pattern) {
    struct node *names = NULL;
    add_names(context, pattern, &names);
    bool found = names != NULL;
    core_release_object(context, names);
    return found;
}

/* Binds a name or a pattern to a part of the whole, which the function finds by its key. */
static void add_part(istle_context *context, struct code_list *bindings, struct value target,
                     struct position position, const char *function, struct value whole,
                     struct value key) {
    if (!has_names(context, target)) { /* only in match, which has compared this part already */
        return;
    }
    if (core_is_type_pattern(target)) {
        const struct node *inside = inside_type(target.as.list->rest->rest);
        target = inside->first;
        position = inside->position;
    }
    struct value name = holds_patterns(target) ? new_name(context) : target;
    struct code_list call = {.tail = &call.first};
    add(context, &call, word(context, function), position);
    add(context, &call, whole, position);
    add(context, &call, core_retain(key), position);
    add(context, bindings, name, position);
    add(context, bindings, core_list(call.first), position);
    if (holds_patterns(target)) {
        add_parts(context, bindings, target, name);
    }
}

/* Adds the names of a pattern that was checked, with the calls that give their values. */
static void add_parts(istle_context *context, struct code_list *bindings, struct value pattern,
                      struct value whole) {
    if (core_is_error_pattern(pattern)) {
        int64_t index = 0;
        for (const struct node *part = pattern.as.list->rest; part != NULL; part = part->rest) {
            add_part(context, bindings, part->first, part->position, TAKE_ERROR, whole,
                     core_integer(index++));
        }
        return;
    }
    if (pattern.type != ISTLE_VECTOR) {
        for (const struct node *part = pattern.as.list->rest; part != NULL;
             part = part->rest->rest) {
            add_part(context, bindings, part->rest->first, part->rest->position, TAKE_VALUE, whole,
                     part->first);
        }
        return;
    }
    const struct vector *vector = pattern.as.vector;
    for (size_t i = 0; i < vector->length; i++) {
        struct value element = core_vector_get(vector, i);
        bool rest = core_is_rest_pattern(element);
        struct position position =
            vector->positions == NULL ? (struct position){0} : vector->positions[i];
        if (rest && element.as.list->rest->position.source != NULL) {
            position = element.as.list->rest->position;
        }
        add_part(context, bindings, rest ? element.as.list->rest->first : element, position,
                 rest ? TAKE_REST : TAKE_ELEMENT, whole, core_integer((int64_t)i));
    }
}

/* (let (bindings) body), which takes over both. */
static struct value make_let(istle_context *context, struct node *bindings, struct node *body,
                             struct position position) {
    struct node *names = core_node_new(context, core_list(bindings), body);
    names->position = position;
    struct node *let = core_node_new(context, word(context, "let"), names);
    let->position = position;
    return core_list(let);
}

/* The form with other names, which this takes over, and another body, also taken over. */
static struct node *replace_operands(istle_context *context, const struct node *call,
                                     struct node *names, struct node *body) {
    struct node *operands = core_node_new(context, core_list(names), body);
    operands->position = call->rest->position;
    struct node *copy = core_node_new(context, core_retain(call->first), operands);
    copy->position = call->position;
    return copy;
}

static struct node *retain_list(struct node *list) { return core_retain(core_list(list)).as.list; }

static struct node *simplify_let(istle_context *context, const struct node *call) {
    struct code_list bindings = {.tail = &bindings.first};
    for (const struct node *name = call->rest->first.as.list; name != NULL;
         name = name->rest->rest) {
        bool is_pattern = core_is_pattern(name->first);
        struct value whole = is_pattern ? new_name(context) : name->first;
        add(context, &bindings, whole, name->position);
        add(context, &bindings, core_retain(name->rest->first), name->rest->position);
        if (is_pattern) {
            add_parts(context, &bindings, name->first, whole);
        }
    }
    return replace_operands(context, call, bindings.first, retain_list(call->rest->rest));
}

static bool binds(const struct node *bindings, const struct symbol *name) {
    for (; bindings != NULL; bindings = bindings->rest->rest) {
        if (bindings->first.as.symbol == name) {
            return true;
        }
    }
    return false;
}

/*
 * The loop keeps one name for each value of again, and a let around the body takes them apart at
 * each turn. A value that comes after a pattern sees its names through the same let. A name that a
 * pattern before it also binds is bound again after it, as the last one is the one that counts.
 */
static struct node *simplify_loop(istle_context *context, const struct node *call) {
    struct code_list bindings = {.tail = &bindings.first};
    struct code_list parts = {.tail = &parts.first};
    for (const struct node *name = call->rest->first.as.list; name != NULL;
         name = name->rest->rest) {
        const struct node *at = name->rest;
        struct value value = core_retain(at->first);
        if (parts.first != NULL) {
            struct node *body = core_node_new(context, value, NULL);
            body->position = at->position;
            value = make_let(context, core_list_copy(context, parts.first), body, at->position);
        }
        bool is_pattern = core_is_pattern(name->first);
        bool again = !is_pattern && binds(parts.first, name->first.as.symbol);
        struct value whole = is_pattern || again ? new_name(context) : name->first;
        add(context, &bindings, whole, name->position);
        add(context, &bindings, value, at->position);
        if (is_pattern) {
            add_parts(context, &parts, name->first, whole);
        } else if (again) {
            add(context, &parts, name->first, name->position);
            add(context, &parts, whole, name->position);
        }
    }
    struct value body =
        make_let(context, parts.first, retain_list(call->rest->rest), call->rest->position);
    struct node *single = core_node_new(context, body, NULL);
    single->position = call->rest->position;
    return replace_operands(context, call, bindings.first, single);
}

static struct node *simplify_function(istle_context *context, const struct node *call) {
    struct code_list parameters = {.tail = &parameters.first};
    struct code_list parts = {.tail = &parts.first};
    for (const struct node *node = call->rest->first.as.list; node != NULL; node = node->rest) {
        if (core_is_pattern(node->first)) {
            struct value whole = new_name(context);
            add(context, &parameters, whole, node->position);
            add_parts(context, &parts, node->first, whole);
        } else {
            add(context, &parameters, core_retain(node->first), node->position);
        }
    }
    struct value body =
        make_let(context, parts.first, retain_list(call->rest->rest), call->rest->position);
    struct node *single = core_node_new(context, body, NULL);
    single->position = call->rest->position;
    return replace_operands(context, call, parameters.first, single);
}

/* Whether the names of a let or a loop have patterns, all of them right. */
static bool can_simplify_bindings(istle_context *context, const struct node *call) {
    if (!core_has_bindings(call->rest)) {
        return false;
    }
    bool found = false;
    for (const struct node *name = call->rest->first.as.list; name != NULL;
         name = name->rest->rest) {
        if (name->first.type == ISTLE_SYMBOL) {
            continue;
        }
        if (core_check_pattern(context, name->first) != ISTLE_OK) {
            core_clear_fault(context);
            return false;
        }
        found = true;
    }
    return found;
}

static bool can_simplify_parameters(istle_context *context, const struct node *call) {
    const struct node *parameters = call->rest->first.as.list;
    if (!has_patterns(parameters)) {
        return false;
    }
    if (core_check_parameter_patterns(context, "function", parameters) != ISTLE_OK) {
        core_clear_fault(context);
        return false;
    }
    return true;
}

struct node *core_simplify_patterns(istle_context *context, const struct node *call) {
    switch (core_special(core_list((struct node *)call))) {
    case SPECIAL_LET:
        return can_simplify_bindings(context, call) ? simplify_let(context, call) : NULL;
    case SPECIAL_LOOP:
        return can_simplify_bindings(context, call) ? simplify_loop(context, call) : NULL;
    default:
        return can_simplify_parameters(context, call) ? simplify_function(context, call) : NULL;
    }
}

/* --- Taking match out of code --- */

/*
 * The code, which this takes over, where the names of the pattern in a node stand for the parts of
 * the whole.
 */
static struct value with_names(istle_context *context, const struct node *pattern,
                               struct value whole, struct value code, struct position position) {
    if (!has_names(context, pattern->first)) {
        return code;
    }
    pattern = inside_type(pattern);
    struct code_list bindings = {.tail = &bindings.first};
    if (pattern->first.type == ISTLE_SYMBOL) {
        add(context, &bindings, pattern->first, pattern->position);
        add(context, &bindings, whole, pattern->position);
    } else {
        add_parts(context, &bindings, pattern->first, whole);
    }
    struct node *body = core_node_new(context, code, NULL);
    body->position = position;
    return make_let(context, bindings.first, body, position);
}

/* (fits.pattern whole (quote pattern)) */
static struct value make_test(istle_context *context, struct value pattern, struct value whole,
                              struct position position) {
    struct code_list quoted = {.tail = &quoted.first};
    add(context, &quoted, word(context, "quote"), position);
    add(context, &quoted, core_retain(pattern), position);
    struct code_list call = {.tail = &call.first};
    add(context, &call, word(context, FITS_PATTERN), position);
    add(context, &call, whole, position);
    add(context, &call, core_list(quoted.first), position);
    return core_list(call.first);
}

/* An if that still has no third operand, whose place is the tail of the list. */
static struct code_list make_if(istle_context *context, struct value condition,
                                struct position condition_position, struct value result,
                                struct position result_position) {
    struct code_list form = {.tail = &form.first};
    add(context, &form, word(context, "if"), condition_position);
    add(context, &form, condition, condition_position);
    add(context, &form, result, result_position);
    return form;
}

/*
 * (let (whole value) (if test (let (names) result) ...)), where the rest of the patterns go in the
 * place of the dots. The condition of a where runs only when the value fits, with the same names.
 */
struct node *core_simplify_match(istle_context *context, const struct node *call,
                                 struct position position) {
    if (core_check_match(context, call->rest) != ISTLE_OK) {
        core_clear_fault(context);
        return NULL;
    }
    struct value whole = new_name(context);
    struct code_list body = {.tail = &body.first};
    bool open = true; /* whether a value can still reach the end */
    for (const struct node *branch = call->rest->rest; branch != NULL;
         branch = branch->rest->rest) {
        const struct node *at = branch;
        bool is_where = core_is_where_pattern(branch->first);
        const struct node *condition = NULL;
        if (is_where) {
            at = branch->first.as.list->rest;
            condition = at->rest;
        }
        const struct node *result = branch->rest;
        struct value named =
            with_names(context, at, whole, core_retain(result->first), result->position);
        bool always = at->first.type == ISTLE_SYMBOL;
        if (always && !is_where) {
            add(context, &body, named, result->position);
            open = false;
            break;
        }
        struct value test = core_nil();
        if (is_where) {
            test =
                with_names(context, at, whole, core_retain(condition->first), condition->position);
        }
        if (!always) {
            struct value shape = make_test(context, at->first, whole, at->position);
            test = is_where
                       ? core_list(
                             make_if(context, shape, at->position, test, condition->position).first)
                       : shape;
        }
        struct code_list form = make_if(context, test, branch->position, named, result->position);
        add(context, &body, core_list(form.first), branch->position);
        body.tail = form.tail;
    }
    if (open) {
        struct code_list fault = {.tail = &fault.first};
        add(context, &fault, word(context, NO_MATCH), position);
        add(context, &fault, whole, position);
        add(context, &body, core_list(fault.first), position);
    }
    struct code_list bindings = {.tail = &bindings.first};
    add(context, &bindings, whole, call->rest->position);
    add(context, &bindings, core_retain(call->rest->first), call->rest->position);
    return make_let(context, bindings.first, body.first, call->position).as.list;
}
