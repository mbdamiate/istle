#include "internal.h"

/*
 * Templates (ADR-009): copies a form, fills its gaps and gives unique names to the ones that it
 * binds itself. The copy has no positions, except in the elements that unquote-splicing brings.
 *
 * The evaluator asks for the expressions in the gaps, evaluates them and then fills the form with
 * their values. Both walks go through the gaps in the same order.
 */

enum text {
    CODE,
    QUOTED,    /* names stay as they are */
    PARAMETERS /* the elements are the parameters of a function */
};

struct renaming {
    const struct symbol *name;
    struct symbol *unique;
};

struct filling {
    istle_context *context;
    const struct value *next; /* the value of the next gap */
    struct renaming *renamings;
    size_t count;
    size_t capacity;
};

static istle_status fill(struct filling *filling, enum text text, struct value form,
                         struct value *result);

static bool is_gap(struct value form) {
    enum special_form special = core_special(form);
    return special == SPECIAL_UNQUOTE || special == SPECIAL_UNQUOTE_SPLICING;
}

/* --- Names --- */

static struct value rename_symbol(const struct filling *filling, struct value name) {
    for (size_t i = 0; i < filling->count; i++) {
        if (filling->renamings[i].name == name.as.symbol) {
            return core_symbol_value(filling->renamings[i].unique);
        }
    }
    return name;
}

static void add_name(struct filling *filling, struct value name) {
    if (name.type != ISTLE_SYMBOL || name.as.symbol->special != NOT_SPECIAL ||
        rename_symbol(filling, name).as.symbol != name.as.symbol) {
        return;
    }
    filling->renamings = core_make_room(filling->renamings, filling->count, &filling->capacity,
                                        sizeof filling->renamings[0]);
    filling->renamings[filling->count++] = (struct renaming){
        .name = name.as.symbol, .unique = core_unique_symbol(filling->context, name.as.symbol)};
}

/* A gap that takes several elements stands for keys along with their names. */
static istle_status add_pattern(struct filling *filling, struct value pattern) {
    bool is_table = core_is_table_pattern(pattern);
    if (core_is_rest_pattern(pattern)) {
        add_name(filling, pattern.as.list->rest->first);
        return ISTLE_OK;
    }
    if (core_is_where_pattern(pattern)) {
        pattern = pattern.as.list->rest->first;
        is_table = core_is_table_pattern(pattern);
    }
    if (core_is_type_pattern(pattern)) {
        const struct node *types = pattern.as.list->rest;
        bool has_pattern = types != NULL && types->rest != NULL;
        return has_pattern ? add_pattern(filling, types->rest->first) : ISTLE_OK;
    }
    bool has_word = is_table || core_is_error_pattern(pattern);
    if (!has_word && pattern.type != ISTLE_VECTOR) {
        add_name(filling, pattern);
        return ISTLE_OK;
    }
    if (core_enter(filling->context, "template") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct cursor cursor = core_cursor(has_word ? core_list(pattern.as.list->rest) : pattern);
    struct value part;
    istle_status status = ISTLE_OK;
    while (status == ISTLE_OK && core_cursor_next(&cursor, &part)) {
        bool has_name = core_special(part) != SPECIAL_UNQUOTE_SPLICING &&
                        (!is_table || core_cursor_next(&cursor, &part));
        status = has_name ? add_pattern(filling, part) : ISTLE_OK;
    }
    filling->context->depth--;
    return status;
}

/*
 * A gap that takes several elements stands for names along with their values, or for the patterns
 * of a match along with their results.
 */
static istle_status add_bindings(struct filling *filling, const struct node *bindings) {
    while (bindings != NULL) {
        if (core_special(bindings->first) != SPECIAL_UNQUOTE_SPLICING) {
            if (add_pattern(filling, bindings->first) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            bindings = bindings->rest;
        }
        bindings = bindings == NULL ? NULL : bindings->rest;
    }
    return ISTLE_OK;
}

static istle_status add_parameters(struct filling *filling, const struct node *parameters) {
    for (; parameters != NULL; parameters = parameters->rest) {
        if (add_pattern(filling, parameters->first) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* Finds the names that let, loop, match and function bind in the form, outside gaps and quotes. */
static istle_status find_names(struct filling *filling, struct value form) {
    if (!core_is_sequence(form)) {
        return ISTLE_OK;
    }
    enum special_form special = core_special(form);
    if (special == SPECIAL_QUOTE || is_gap(form)) {
        return ISTLE_OK;
    }
    if (special == SPECIAL_MATCH && form.as.list->rest != NULL &&
        add_bindings(filling, form.as.list->rest->rest) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (special != NOT_SPECIAL && form.as.list->rest != NULL &&
        form.as.list->rest->first.type == ISTLE_LIST) {
        struct value names = form.as.list->rest->first;
        istle_status status = ISTLE_OK;
        if ((special == SPECIAL_LET || special == SPECIAL_LOOP) && !is_gap(names)) {
            status = add_bindings(filling, names.as.list);
        } else if ((special == SPECIAL_FUNCTION || special == SPECIAL_MACRO) && !is_gap(names)) {
            status = add_parameters(filling, names.as.list);
        }
        if (status != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    if (core_enter(filling->context, "template") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct cursor cursor = core_cursor(form);
    struct value element;
    istle_status status = ISTLE_OK;
    while (status == ISTLE_OK && core_cursor_next(&cursor, &element)) {
        status = find_names(filling, element);
    }
    filling->context->depth--;
    return status;
}

/* --- Gaps --- */

static istle_status find_gaps(istle_context *context, struct value form, struct node ***tail);

static istle_status find_gaps_in_elements(istle_context *context, const struct node *elements,
                                          struct node ***tail) {
    for (; elements != NULL; elements = elements->rest) {
        if (find_gaps(context, elements->first, tail) != ISTLE_OK) {
            core_locate_fault(context, elements->position);
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* Adds the expressions at the tail, which moves to the new end. */
static istle_status find_gaps(istle_context *context, struct value form, struct node ***tail) {
    if (core_special(form) == SPECIAL_TEMPLATE) {
        return core_fault(context, "template: cannot be inside another template");
    }
    if (is_gap(form)) {
        const struct node *gap = form.as.list;
        if (gap->rest == NULL || gap->rest->rest != NULL) {
            return core_fault(context, "%s: expected one expression", gap->first.as.symbol->name);
        }
        **tail = core_node_new(context, core_retain(gap->rest->first), NULL);
        (**tail)->position = gap->rest->position;
        *tail = &(**tail)->rest;
        return ISTLE_OK;
    }
    if (!core_is_sequence(form)) {
        return ISTLE_OK;
    }
    if (core_enter(context, "template") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status;
    if (form.type == ISTLE_LIST) {
        status = find_gaps_in_elements(context, form.as.list, tail);
    } else {
        struct node *items = core_vector_to_list(context, form.as.vector);
        status = find_gaps_in_elements(context, items, tail);
        core_release_object(context, items);
    }
    context->depth--;
    return status;
}

istle_status core_template_gaps(istle_context *context, struct value form, struct node **result) {
    struct node *first = NULL;
    struct node **tail = &first;
    if (find_gaps(context, form, &tail) != ISTLE_OK) {
        core_release_object(context, first);
        return ISTLE_FAULT;
    }
    *result = first;
    return ISTLE_OK;
}

/* Gives the elements for a gap that takes several, with their positions. */
static istle_status fill_several(struct filling *filling, struct node **result) {
    struct value sequence = *filling->next++;
    if (sequence.type == ISTLE_LIST) {
        *result = core_list_copy(filling->context, sequence.as.list);
    } else if (sequence.type == ISTLE_VECTOR) {
        *result = core_vector_to_list(filling->context, sequence.as.vector);
    } else {
        return core_fault(filling->context, "unquote-splicing: expected a list or a vector, got %s",
                          core_type_name(sequence.type));
    }
    return ISTLE_OK;
}

/* --- Copying --- */

static istle_status fill_elements(struct filling *filling, enum text text,
                                  const struct node *elements, struct node **result) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (; elements != NULL; elements = elements->rest) {
        istle_status status;
        if (core_special(elements->first) == SPECIAL_UNQUOTE_SPLICING) {
            status = fill_several(filling, tail);
        } else {
            struct value element = {0};
            status = fill(filling, text, elements->first, &element);
            if (status == ISTLE_OK) {
                *tail = core_node_new(filling->context, element, NULL);
            }
        }
        if (status != ISTLE_OK) {
            core_locate_fault(filling->context, elements->position);
            core_release_object(filling->context, first);
            return ISTLE_FAULT;
        }
        while (*tail != NULL) {
            tail = &(*tail)->rest;
        }
    }
    *result = first;
    return ISTLE_OK;
}

/* Copies a list whose first element stays as it is. */
static istle_status fill_operands(struct filling *filling, enum text text, const struct node *list,
                                  struct node **result) {
    struct node *operands;
    if (fill_elements(filling, text, list->rest, &operands) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_node_new(filling->context, core_retain(list->first), operands);
    return ISTLE_OK;
}

static istle_status fill_function(struct filling *filling, const struct node *list,
                                  struct node **result) {
    struct node *parameters;
    struct node *body;
    if (fill_elements(filling, PARAMETERS, list->rest->first.as.list, &parameters) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (fill_elements(filling, CODE, list->rest->rest, &body) != ISTLE_OK) {
        core_release_object(filling->context, parameters);
        return ISTLE_FAULT;
    }
    *result = core_node_new(filling->context, list->first,
                            core_node_new(filling->context, core_list(parameters), body));
    return ISTLE_OK;
}

static istle_status fill_list(struct filling *filling, enum text text, const struct node *list,
                              struct node **result) {
    struct value form = core_list((struct node *)list);
    if (text == PARAMETERS && core_is_rest_parameter(filling->context, form)) {
        return fill_operands(filling, CODE, list, result); /* rest is not a name here */
    }
    if (text == QUOTED) {
        return fill_elements(filling, QUOTED, list, result);
    }
    enum special_form special = core_special(form);
    if (special == SPECIAL_QUOTE) {
        return fill_operands(filling, QUOTED, list, result);
    }
    if ((special == SPECIAL_FUNCTION || special == SPECIAL_MACRO) && list->rest != NULL &&
        list->rest->first.type == ISTLE_LIST && !is_gap(list->rest->first)) {
        return fill_function(filling, list, result);
    }
    return fill_elements(filling, CODE, list, result);
}

static istle_status fill_sequence(struct filling *filling, enum text text, struct value form,
                                  struct value *result) {
    struct node *filled;
    if (form.type == ISTLE_LIST) {
        istle_status status = fill_list(filling, text, form.as.list, &filled);
        if (status == ISTLE_OK) {
            *result = core_list(filled);
        }
        return status;
    }
    struct node *items = core_vector_to_list(filling->context, form.as.vector);
    istle_status status = fill_elements(filling, text, items, &filled);
    core_release_object(filling->context, items);
    if (status == ISTLE_OK) {
        *result = core_vector(core_vector_from_list(filling->context, filled));
        core_release_object(filling->context, filled);
    }
    return status;
}

static istle_status fill(struct filling *filling, enum text text, struct value form,
                         struct value *result) {
    istle_context *context = filling->context;
    switch (core_special(form)) {
    case SPECIAL_UNQUOTE:
        *result = core_retain(*filling->next++);
        return ISTLE_OK;
    case SPECIAL_UNQUOTE_SPLICING:
        return core_fault(context, "unquote-splicing: only allowed inside a list or a vector");
    default:
        break;
    }
    if (!core_is_sequence(form)) {
        bool renamed = form.type == ISTLE_SYMBOL && text != QUOTED;
        *result = renamed ? rename_symbol(filling, form) : core_retain(form);
        return ISTLE_OK;
    }
    if (form.type == ISTLE_LIST && form.as.list == NULL) {
        *result = form;
        return ISTLE_OK;
    }
    if (core_enter(context, "template") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = fill_sequence(filling, text, form, result);
    context->depth--;
    return status;
}

istle_status core_fill_template(istle_context *context, struct value form,
                                const struct value *values, struct value *result) {
    struct filling filling = {.context = context, .next = values};
    istle_status status = find_names(&filling, form);
    if (status == ISTLE_OK) {
        status = fill(&filling, CODE, form, result);
    }
    istle_free(filling.renamings);
    return status;
}
