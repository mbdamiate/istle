#include "internal.h"

/*
 * Macro expansion (ADR-009). An expression is copied with its macros replaced by what they give,
 * before any of it is evaluated.
 *
 * The copy of every element has a position, which locates faults. Code that a macro made has none,
 * so it gets that of the call, along with the name of the macro.
 */

/* What the copied text is. */
enum text {
    CODE,
    DATA,    /* quoted: copied as it is, without positions, which would be those of a macro */
    TEMPLATE /* only the expressions in its gaps are code */
};

/* A name that the source writes in the operands of a macro call. */
struct operand {
    const struct symbol *name;
    struct position place;
    bool nested;  /* whether in a list or a vector among the operands */
    size_t taken; /* how many names of the code that the macro gave got this place */
};

struct operands {
    struct operand *items;
    size_t count;
    size_t capacity;
};

struct expander {
    istle_context *context;
    bool resolve;                 /* whether local names become their places (ADR-032) */
    struct position origin;       /* the macro call that the current code comes from, if any */
    const struct symbol **locals; /* names around the current code, which hide macros */
    size_t count;                 /* NULL for one that is not a name, which faults when it runs */
    size_t capacity;
    size_t *frames; /* where the names of each form around the current code start in locals */
    size_t frame_count;
    size_t frame_capacity;
    struct operands operands; /* of the latest macro call, only under istle_check_names */
};

static istle_status expand(struct expander *expander, enum text text, struct value form,
                           struct position *position, struct value *result);

/* Starts the names of a form, which the evaluator keeps in a frame of its own. */
static istle_status open_frame(struct expander *expander) {
    if (expander->frame_count == CORE_MAX_SLOTS - 1) { /* the depth of a name, plus one, fits */
        return core_fault(expander->context, "local names are nested more than %d deep",
                          CORE_MAX_SLOTS - 1);
    }
    expander->frames = core_make_room(expander->frames, expander->frame_count,
                                      &expander->frame_capacity, sizeof expander->frames[0]);
    expander->frames[expander->frame_count++] = expander->count;
    return ISTLE_OK;
}

static void close_frame(struct expander *expander) {
    expander->count = expander->frames[--expander->frame_count];
}

/* Every name takes a slot, so that the slots follow the order of the names. */
static istle_status add_local(struct expander *expander, struct value name) {
    size_t start = expander->frame_count == 0 ? 0 : expander->frames[expander->frame_count - 1];
    if (expander->count - start == CORE_MAX_SLOTS) {
        return core_fault(expander->context, "a form binds more than %d names", CORE_MAX_SLOTS);
    }
    expander->locals = core_make_room(expander->locals, expander->count, &expander->capacity,
                                      sizeof expander->locals[0]);
    expander->locals[expander->count++] = name.type == ISTLE_SYMBOL ? name.as.symbol : NULL;
    return ISTLE_OK;
}

/* Where the innermost local name is among those around the current code, plus one, or 0. */
static size_t find_local(const struct expander *expander, const struct symbol *name) {
    size_t i = expander->count;
    while (i > 0 && expander->locals[i - 1] != name) {
        i--;
    }
    return i;
}

/*
 * The place of a local name, or the name itself, which is global. One that a library defines at its
 * first use gets its value here, before the code runs (ADR-062).
 */
static istle_status resolve_name(const struct expander *expander, struct value name,
                                 struct value *result) {
    *result = name;
    if (!expander->resolve || name.as.symbol->special != NOT_SPECIAL) {
        return ISTLE_OK;
    }
    size_t i = find_local(expander, name.as.symbol);
    if (i == 0) {
        return core_define_pending(expander->context, name.as.symbol);
    }
    size_t frame = expander->frame_count;
    while (expander->frames[frame - 1] > i - 1) {
        frame--;
    }
    *result = (struct value){.type = ISTLE_SYMBOL,
                             .depth = (uint16_t)(expander->frame_count - frame + 1),
                             .slot = (uint16_t)(i - 1 - expander->frames[frame - 1]),
                             .as.symbol = name.as.symbol};
    return ISTLE_OK;
}

/* Whether the first element of a list names a macro, which a library may define only now. */
static istle_status find_macro(const struct expander *expander, struct value name, bool *found) {
    *found = false;
    if (name.type != ISTLE_SYMBOL || (!name.as.symbol->macro && !core_is_pending(name.as.symbol)) ||
        find_local(expander, name.as.symbol) != 0) {
        return ISTLE_OK;
    }
    istle_status status = core_define_pending(expander->context, name.as.symbol);
    *found = name.as.symbol->macro;
    return status;
}

/* --- The places of names that go through macros (ADR-067) --- */

static bool is_written(struct position place) {
    return place.source != NULL && place.macro == NULL;
}

/*
 * The place of a name in the code that a macro gave. A name alone does not keep its place through
 * the macro, as a list does, so it takes that of the same name in the operands of the call. The
 * operands themselves come before what is inside them, and one written twice gives each place in
 * turn.
 */
static struct position place_name(struct expander *expander, struct value name,
                                  struct position position) {
    if (expander->operands.count == 0 || name.type != ISTLE_SYMBOL || is_written(position)) {
        return position;
    }
    struct operand *found = NULL;
    for (size_t i = 0; i < expander->operands.count; i++) {
        struct operand *operand = &expander->operands.items[i];
        if (operand->name == name.as.symbol &&
            (found == NULL ||
             (operand->nested == found->nested && operand->taken < found->taken))) {
            found = operand;
        }
    }
    if (found == NULL) {
        return position;
    }
    found->taken++;
    return found->place;
}

static void add_operand(struct expander *expander, struct operands *operands, struct value name,
                        struct position position, bool nested) {
    struct position place = place_name(expander, name, position);
    if (name.type != ISTLE_SYMBOL || !is_written(place)) {
        return;
    }
    operands->items = core_make_room(operands->items, operands->count, &operands->capacity,
                                     sizeof operands->items[0]);
    operands->items[operands->count++] =
        (struct operand){.name = name.as.symbol, .place = place, .nested = nested};
}

/*
 * The names in the operands of a macro call, and in the lists and vectors among them, which a macro
 * such as assert takes apart. Records the name of the macro as a use.
 */
static struct operands find_operands(struct expander *expander, const struct node *call) {
    istle_context *context = expander->context;
    struct operands operands = {0};
    const struct checker *checker = context->checker;
    if (checker == NULL || checker->names == NULL || checker->lint != NULL) {
        return operands;
    }
    core_record_use(context, call->first, place_name(expander, call->first, call->position), 0);
    for (const struct node *node = call->rest; node != NULL; node = node->rest) {
        add_operand(expander, &operands, node->first, node->position, false);
    }
    for (const struct node *node = call->rest; node != NULL; node = node->rest) {
        if (node->first.type == ISTLE_VECTOR) {
            const struct vector *vector = node->first.as.vector;
            for (size_t i = 0; vector->positions != NULL && i < vector->length; i++) {
                add_operand(expander, &operands, core_vector_get(vector, i), vector->positions[i],
                            true);
            }
        } else if (node->first.type == ISTLE_LIST && core_special(node->first) != SPECIAL_QUOTE) {
            for (const struct node *part = node->first.as.list; part != NULL; part = part->rest) {
                add_operand(expander, &operands, part->first, part->position, true);
            }
        }
    }
    return operands;
}

/* The parameters of a function, with the places of names that went through a macro. */
static struct node *place_parameters(struct expander *expander, const struct node *parameters) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (; parameters != NULL; parameters = parameters->rest) {
        *tail = core_node_new(expander->context, core_retain(parameters->first), NULL);
        (*tail)->position = place_name(expander, parameters->first, parameters->position);
        tail = &(*tail)->rest;
    }
    return first;
}

/* A list or a vector without a position of its own takes that of its first element. */
static struct position find_position(const struct expander *expander, struct value form,
                                     struct position position) {
    if (position.source == NULL && form.type == ISTLE_LIST && form.as.list != NULL) {
        position = form.as.list->position;
    } else if (position.source == NULL && form.type == ISTLE_VECTOR &&
               form.as.vector->positions != NULL && form.as.vector->length > 0) {
        position = form.as.vector->positions[0];
    }
    return position.source == NULL ? expander->origin : position;
}

static istle_status expand_elements(struct expander *expander, enum text text,
                                    const struct node *elements, struct node **result) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (; elements != NULL; elements = elements->rest) {
        struct position position = elements->position;
        struct value element = {0};
        if (expand(expander, text, elements->first, &position, &element) != ISTLE_OK) {
            core_release_object(expander->context, first);
            return ISTLE_FAULT;
        }
        *tail = core_node_new(expander->context, element, NULL);
        (*tail)->position = position;
        tail = &(*tail)->rest;
    }
    *result = first;
    return ISTLE_OK;
}

/* The same element, followed by others, which this takes over. */
static struct node *copy_element(istle_context *context, const struct node *element,
                                 struct node *rest) {
    struct node *copy = core_node_new(context, core_retain(element->first), rest);
    copy->position = element->position;
    return copy;
}

/* Copies a list whose first element stays as it is. */
static istle_status expand_operands(struct expander *expander, enum text text,
                                    const struct node *call, struct node **result) {
    struct node *operands;
    if (expand_elements(expander, text, call->rest, &operands) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = copy_element(expander->context, call, operands);
    return ISTLE_OK;
}

static istle_status expand_function(struct expander *expander, const struct node *call,
                                    struct node **result) {
    const struct node *parameters = call->rest;
    if (open_frame(expander) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (const struct node *node = parameters->first.as.list; node != NULL && status == ISTLE_OK;
         node = node->rest) {
        bool rest = core_is_rest_parameter(expander->context, node->first);
        status = add_local(expander, rest ? node->first.as.list->rest->first : node->first);
    }
    struct node *body = NULL;
    if (status == ISTLE_OK) {
        status = expand_elements(expander, CODE, parameters->rest, &body);
    }
    close_frame(expander);
    if (status == ISTLE_OK) {
        struct node *named;
        if (expander->operands.count == 0) {
            named = copy_element(expander->context, parameters, body);
        } else {
            struct node *placed = place_parameters(expander, parameters->first.as.list);
            named = core_node_new(expander->context, core_list(placed), body);
            named->position = parameters->position;
        }
        *result = copy_element(expander->context, call, named);
    }
    return status;
}

/* Each value sees the names before it, and each name has a frame of its own. */
static istle_status expand_bindings(struct expander *expander, const struct node *bindings,
                                    struct node **result) {
    struct node *first = NULL;
    struct node **tail = &first;
    while (bindings != NULL) {
        const struct node *name = bindings;
        *tail = copy_element(expander->context, name, NULL);
        (*tail)->position = place_name(expander, name->first, name->position);
        tail = &(*tail)->rest;
        bindings = name->rest;
        if (bindings != NULL) {
            struct node value = {.first = bindings->first, .position = bindings->position};
            if (expand_elements(expander, CODE, &value, tail) != ISTLE_OK) {
                core_release_object(expander->context, first);
                return ISTLE_FAULT;
            }
            tail = &(*tail)->rest;
            bindings = bindings->rest;
        }
        if (open_frame(expander) != ISTLE_OK || add_local(expander, name->first) != ISTLE_OK) {
            core_release_object(expander->context, first);
            return ISTLE_FAULT;
        }
    }
    *result = first;
    return ISTLE_OK;
}

/*
 * The names of a let keep a frame each in its body. Those of a loop share one there, from where
 * they started, as each turn gives them their values at once; it exists even without names.
 */
static void join_frames(struct expander *expander, size_t outer_frames, size_t outer_count) {
    expander->frame_count = outer_frames;
    expander->frames = core_make_room(expander->frames, expander->frame_count,
                                      &expander->frame_capacity, sizeof expander->frames[0]);
    expander->frames[expander->frame_count++] = outer_count;
}

static istle_status expand_let(struct expander *expander, const struct node *call,
                               struct node **result) {
    size_t outer_frames = expander->frame_count;
    size_t outer_count = expander->count;
    struct node *bindings;
    istle_status status = expand_bindings(expander, call->rest->first.as.list, &bindings);
    if (status == ISTLE_OK && core_special(core_list((struct node *)call)) == SPECIAL_LOOP) {
        join_frames(expander, outer_frames, outer_count);
    }
    if (status == ISTLE_OK) {
        struct node *body;
        status = expand_elements(expander, CODE, call->rest->rest, &body);
        if (status == ISTLE_OK) {
            struct node *names = core_node_new(expander->context, core_list(bindings), body);
            names->position = call->rest->position;
            *result = copy_element(expander->context, call, names);
        } else {
            core_release_object(expander->context, bindings);
        }
    }
    expander->frame_count = outer_frames;
    expander->count = outer_count;
    return status;
}

/* What the macro gives is expanded in turn, so a macro can use others. */
static istle_status expand_macro(struct expander *expander, const struct node *call,
                                 struct position *position, struct value *result) {
    istle_context *context = expander->context;
    core_lint_read(context, call->first, 0);
    struct operands operands = find_operands(expander, call);
    struct value form;
    if (core_apply_macro(context, call, *position, &form) != ISTLE_OK) {
        istle_free(operands.items);
        return ISTLE_FAULT;
    }
    struct position outer = expander->origin;
    struct operands outer_operands = expander->operands;
    expander->operands = operands;
    expander->origin = *position;
    if (expander->origin.macro == NULL) { /* otherwise another macro wrote this call */
        expander->origin.macro = call->first.as.symbol;
    }
    istle_status status;
    if (form.type == ISTLE_ERROR) {
        status = core_fault_uncaught(context, form);
        core_locate_fault(context, expander->origin);
    } else {
        *position = (struct position){0};
        status = expand(expander, CODE, form, position, result);
    }
    expander->origin = outer;
    istle_free(expander->operands.items);
    expander->operands = outer_operands;
    core_release(context, form);
    return status;
}

/* Expands a form that binds a list of names, after taking out its patterns (ADR-044). */
static istle_status expand_binding_form(struct expander *expander, const struct node *call,
                                        struct node **result) {
    struct node *simplified = core_simplify_patterns(expander->context, call);
    if (simplified != NULL) {
        istle_status status = expand_binding_form(expander, simplified, result);
        core_release_object(expander->context, simplified);
        return status;
    }
    enum special_form special = core_special(core_list((struct node *)call));
    return special == SPECIAL_LET || special == SPECIAL_LOOP
               ? expand_let(expander, call, result)
               : expand_function(expander, call, result);
}

/* A wrong match stays as it is, so that the fault where it runs is about what the source has. */
static istle_status expand_match(struct expander *expander, const struct node *call,
                                 struct position position, struct node **result) {
    struct node *simplified = core_simplify_match(expander->context, call, position);
    if (simplified == NULL) {
        core_retain_object((struct node *)call);
        *result = (struct node *)call;
        return ISTLE_OK;
    }
    istle_status status = expand_binding_form(expander, simplified, result);
    core_release_object(expander->context, simplified);
    return status;
}

static istle_status expand_code(struct expander *expander, const struct node *call,
                                struct position position, struct node **result) {
    bool has_list = call->rest != NULL && call->rest->first.type == ISTLE_LIST;
    switch (core_special(core_list((struct node *)call))) {
    case SPECIAL_QUOTE:
        return expand_operands(expander, DATA, call, result);
    case SPECIAL_TEMPLATE:
        return expand_operands(expander, TEMPLATE, call, result);
    case SPECIAL_FUNCTION:
    case SPECIAL_MACRO:
    case SPECIAL_LET:
    case SPECIAL_LOOP:
        if (has_list) {
            return expand_binding_form(expander, call, result);
        }
        break;
    case SPECIAL_MATCH:
        return expand_match(expander, call, position, result);
    case SPECIAL_DEFINE: /* the name is global, as no function or let can hold a define */
        if (call->rest != NULL) {
            struct node *value;
            struct value name = call->rest->first;
            if (name.type == ISTLE_SYMBOL &&
                core_prepare_definition(expander->context, name.as.symbol) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            if (expand_elements(expander, CODE, call->rest->rest, &value) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            *result = copy_element(expander->context, call,
                                   copy_element(expander->context, call->rest, value));
            return ISTLE_OK;
        }
        break;
    default:
        break;
    }
    return expand_elements(expander, CODE, call, result);
}

static istle_status expand_list(struct expander *expander, enum text text, const struct node *list,
                                struct position position, struct node **result) {
    if (text == CODE) {
        return expand_code(expander, list, position, result);
    }
    enum special_form special = core_special(core_list((struct node *)list));
    bool gap =
        text == TEMPLATE && (special == SPECIAL_UNQUOTE || special == SPECIAL_UNQUOTE_SPLICING);
    return gap ? expand_operands(expander, CODE, list, result)
               : expand_elements(expander, text, list, result);
}

static istle_status expand_vector(struct expander *expander, enum text text,
                                  const struct vector *vector, struct value *result) {
    struct node *items = core_vector_to_list(expander->context, vector);
    struct node *expanded;
    istle_status status = expand_elements(expander, text, items, &expanded);
    core_release_object(expander->context, items);
    if (status == ISTLE_OK) {
        *result = core_vector(core_vector_from_list(expander->context, expanded));
        core_release_object(expander->context, expanded);
    }
    return status;
}

/* Copies a form. The position is that of the form, and becomes that of the copy. */
static istle_status expand(struct expander *expander, enum text text, struct value form,
                           struct position *position, struct value *result) {
    istle_context *context = expander->context;
    *position = text == DATA ? (struct position){0} : find_position(expander, form, *position);
    bool is_list = form.type == ISTLE_LIST && form.as.list != NULL;
    if (text == CODE && form.type == ISTLE_SYMBOL) {
        *position = place_name(expander, form, *position);
        istle_status status = resolve_name(expander, form, result);
        if (status != ISTLE_OK) {
            core_locate_fault(context, *position);
        }
        return status;
    }
    if (!is_list && form.type != ISTLE_VECTOR) {
        *result = core_retain(form);
        return ISTLE_OK;
    }
    istle_status status = core_enter(context, "macro expansion");
    if (status == ISTLE_OK) {
        bool macro = false;
        /* A macro can give code whose parts are shared, far longer than the memory it takes. */
        status = core_spend(context, expander->origin.macro != NULL ? 1 : 0, 0);
        if (status == ISTLE_OK && text == CODE && is_list) {
            status = find_macro(expander, form.as.list->first, &macro);
        }
        if (status != ISTLE_OK) {
            /* A limit was reached. */
        } else if (!is_list) {
            status = expand_vector(expander, text, form.as.vector, result);
        } else if (macro) {
            status = expand_macro(expander, form.as.list, position, result);
        } else {
            struct node *list;
            status = expand_list(expander, text, form.as.list, *position, &list);
            if (status == ISTLE_OK) {
                *result = core_list(list);
            }
        }
        context->depth--;
    }
    if (status != ISTLE_OK) {
        core_locate_fault(context, *position);
    }
    return status;
}

istle_status core_expand(istle_context *context, const struct node *at, bool resolve,
                         struct node **result) {
    if (core_enter(context, "macro expansion") != ISTLE_OK) {
        core_locate_fault(context, at->position);
        return ISTLE_FAULT;
    }
    struct expander expander = {.context = context, .resolve = resolve};
    struct node single = {.first = at->first, .position = at->position};
    istle_status status = expand_elements(&expander, CODE, &single, result);
    istle_free(expander.locals);
    istle_free(expander.frames);
    context->depth--;
    return status;
}
