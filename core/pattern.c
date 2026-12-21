#include "internal.h"

#include <string.h>

/*
 * Patterns (ADR-044): vectors and tables written where a name would be, which give names to the
 * parts of a value. During expansion, a form that has any becomes the same form with only names,
 * where a let calls the functions below for each part, so the rest of the core knows no patterns.
 */

/* The reader accepts no name with a dot, so no program can hide or replace these functions. */
#define TAKE_ELEMENT "take.element"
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
    const struct value *value = core_table_get(arguments[0].as.table, arguments[1]);
    if (value != NULL) {
        *result = core_retain(*value);
    }
    return ISTLE_OK;
}

void core_register_patterns(istle_context *context) {
    core_define_core(context, TAKE_ELEMENT, take_element);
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

bool core_is_rest_pattern(struct value form) {
    return starts_with(form, "rest") && core_list_length(form.as.list) == 2;
}

static istle_status check_pattern(istle_context *context, struct value pattern);

static istle_status check_vector_pattern(istle_context *context, const struct vector *vector) {
    if (vector->length == 0) {
        return core_fault(context, "pattern: expected at least one name");
    }
    for (size_t i = 0; i < vector->length; i++) {
        struct value element = core_vector_get(vector, i);
        bool rest = core_is_rest_pattern(element);
        if (rest && i + 1 < vector->length) {
            return core_fault(context, "pattern: (rest name) must be the last element");
        }
        istle_status status = rest ? core_check_name(context, element.as.list->rest->first)
                                   : check_pattern(context, element);
        if (status != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

static istle_status check_table_pattern(istle_context *context, const struct node *parts) {
    if (parts == NULL) {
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
            return core_fault(context, "pattern: expected a name after each key");
        }
        if (check_pattern(context, parts->rest->first) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* Checks a name or a pattern, except for repeated names. */
static istle_status check_pattern(istle_context *context, struct value pattern) {
    bool is_table = core_is_table_pattern(pattern);
    if (!is_table && pattern.type != ISTLE_VECTOR) {
        return core_check_name(context, pattern);
    }
    if (core_enter(context, "pattern") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = is_table ? check_table_pattern(context, pattern.as.list->rest)
                                   : check_vector_pattern(context, pattern.as.vector);
    context->depth--;
    return status;
}

/* Adds the names of a pattern that was checked to a list. */
static void add_names(struct value pattern, struct node **names) {
    if (pattern.type == ISTLE_VECTOR) {
        for (size_t i = 0; i < pattern.as.vector->length; i++) {
            add_names(core_vector_get(pattern.as.vector, i), names);
        }
    } else if (core_is_rest_pattern(pattern)) {
        add_names(pattern.as.list->rest->first, names);
    } else if (core_is_table_pattern(pattern)) {
        for (const struct node *part = pattern.as.list->rest; part != NULL;
             part = part->rest->rest) {
            add_names(part->rest->first, names);
        }
    } else {
        *names = core_node_new(NULL, pattern, *names);
    }
}

/* Takes over the names. The one that appears twice, or NULL. */
static const struct symbol *find_repeated(struct node *names) {
    const struct symbol *repeated = NULL;
    for (const struct node *name = names; name != NULL && repeated == NULL; name = name->rest) {
        for (const struct node *other = name->rest; other != NULL; other = other->rest) {
            if (other->first.as.symbol == name->first.as.symbol) {
                repeated = name->first.as.symbol;
            }
        }
    }
    core_release_object(NULL, names);
    return repeated;
}

istle_status core_check_pattern(istle_context *context, struct value pattern) {
    if (check_pattern(context, pattern) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct node *names = NULL;
    add_names(pattern, &names);
    const struct symbol *repeated = find_repeated(names);
    if (repeated != NULL) {
        return core_fault(context, "pattern: repeated name: %.*s", core_shown_length(repeated),
                          repeated->name);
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
            core_release_object(NULL, names);
            return ISTLE_FAULT;
        }
        add_names(name, &names);
    }
    const struct symbol *repeated = find_repeated(names);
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
static void add(struct code_list *list, struct value value, struct position position) {
    *list->tail = core_node_new(NULL, value, NULL);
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

/* Binds a name or a pattern to a part of the whole, which the function finds by its key. */
static void add_part(istle_context *context, struct code_list *bindings, struct value target,
                     struct position position, const char *function, struct value whole,
                     struct value key) {
    struct value name = core_is_pattern(target) ? new_name(context) : target;
    struct code_list call = {.tail = &call.first};
    add(&call, word(context, function), position);
    add(&call, whole, position);
    add(&call, core_retain(key), position);
    add(bindings, name, position);
    add(bindings, core_list(call.first), position);
    if (core_is_pattern(target)) {
        add_parts(context, bindings, target, name);
    }
}

/* Adds the names of a pattern that was checked, with the calls that give their values. */
static void add_parts(istle_context *context, struct code_list *bindings, struct value pattern,
                      struct value whole) {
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
        add_part(context, bindings, rest ? element.as.list->rest->first : element, position,
                 rest ? TAKE_REST : TAKE_ELEMENT, whole, core_integer((int64_t)i));
    }
}

/* (let (bindings) body), which takes over both. */
static struct value make_let(istle_context *context, struct node *bindings, struct node *body,
                             struct position position) {
    struct node *names = core_node_new(NULL, core_list(bindings), body);
    names->position = position;
    struct node *let = core_node_new(NULL, word(context, "let"), names);
    let->position = position;
    return core_list(let);
}

/* The form with other names, which this takes over, and another body, also taken over. */
static struct node *replace_operands(const struct node *call, struct node *names,
                                     struct node *body) {
    struct node *operands = core_node_new(NULL, core_list(names), body);
    operands->position = call->rest->position;
    struct node *copy = core_node_new(NULL, core_retain(call->first), operands);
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
        add(&bindings, whole, name->position);
        add(&bindings, core_retain(name->rest->first), name->rest->position);
        if (is_pattern) {
            add_parts(context, &bindings, name->first, whole);
        }
    }
    return replace_operands(call, bindings.first, retain_list(call->rest->rest));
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
            struct node *body = core_node_new(NULL, value, NULL);
            body->position = at->position;
            value = make_let(context, core_list_copy(NULL, parts.first), body, at->position);
        }
        bool is_pattern = core_is_pattern(name->first);
        bool again = !is_pattern && binds(parts.first, name->first.as.symbol);
        struct value whole = is_pattern || again ? new_name(context) : name->first;
        add(&bindings, whole, name->position);
        add(&bindings, value, at->position);
        if (is_pattern) {
            add_parts(context, &parts, name->first, whole);
        } else if (again) {
            add(&parts, name->first, name->position);
            add(&parts, whole, name->position);
        }
    }
    struct value body =
        make_let(context, parts.first, retain_list(call->rest->rest), call->rest->position);
    struct node *single = core_node_new(NULL, body, NULL);
    single->position = call->rest->position;
    return replace_operands(call, bindings.first, single);
}

static struct node *simplify_function(istle_context *context, const struct node *call) {
    struct code_list parameters = {.tail = &parameters.first};
    struct code_list parts = {.tail = &parts.first};
    for (const struct node *node = call->rest->first.as.list; node != NULL; node = node->rest) {
        if (core_is_pattern(node->first)) {
            struct value whole = new_name(context);
            add(&parameters, whole, node->position);
            add_parts(context, &parts, node->first, whole);
        } else {
            add(&parameters, core_retain(node->first), node->position);
        }
    }
    struct value body =
        make_let(context, parts.first, retain_list(call->rest->rest), call->rest->position);
    struct node *single = core_node_new(NULL, body, NULL);
    single->position = call->rest->position;
    return replace_operands(call, parameters.first, single);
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
