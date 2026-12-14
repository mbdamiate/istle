#include "internal.h"

/*
 * Every nested evaluation takes the stack of the functions in its path. Merging functions that
 * evaluate into one would add up the variables of all of them.
 */
#if defined(__GNUC__)
#define SEPARATE_FRAME __attribute__((noinline))
#else
#define SEPARATE_FRAME
#endif

/*
 * An expression is always the first element of some node: an element of a list, of a function body
 * or of the program. Passing that node around gives every expression a position. The items of a
 * vector have no node, so they get a temporary one.
 */

/* What an evaluation is working on. A tail call replaces it instead of recursing. */
struct activation {
    const struct node *at;
    struct frame *scope;      /* owned */
    struct function *running; /* owned; keeps the code under evaluation alive */
    enum place place;
};

enum step {
    STEP_FAULT, /* or an error is propagating */
    STEP_DONE,  /* the result is set */
    STEP_AGAIN  /* the activation moved on to another expression */
};

static size_t list_length(const struct node *list) {
    size_t length = 0;
    for (; list != NULL; list = list->rest) {
        length++;
    }
    return length;
}

static bool is_true(struct value value) {
    return value.type != ISTLE_NIL && !(value.type == ISTLE_BOOLEAN && !value.as.boolean);
}

/* NULL when the name is not local. */
static const struct frame *find_local(const struct symbol *name, const struct frame *scope) {
    while (scope != NULL && scope->name != name) {
        scope = scope->parent;
    }
    return scope;
}

static istle_status look_up(istle_context *context, const struct symbol *name,
                            const struct frame *scope, struct value *result) {
    const struct frame *local = find_local(name, scope);
    if (local != NULL) {
        *result = core_retain(local->value);
        return ISTLE_OK;
    }
    if (name->special != NOT_SPECIAL) {
        return core_fault(context, "%s is a special form, not a value", name->name);
    }
    if (!name->defined) {
        return core_fault(context, "undefined name: %s", name->name);
    }
    if (name->macro) {
        return core_fault(context, "%s is a macro, not a value", name->name);
    }
    *result = core_retain(name->global);
    return ISTLE_OK;
}

static istle_status check_name(istle_context *context, struct value name) {
    if (name.type != ISTLE_SYMBOL) {
        return core_fault(context, "expected a name, got %s", core_type_name(name.type));
    }
    if (name.as.symbol->special != NOT_SPECIAL) {
        return core_fault(context, "%s is a special form and cannot be redefined",
                          name.as.symbol->name);
    }
    return ISTLE_OK;
}

/* The name in a parameter, which (rest name) has inside. */
static struct value parameter_name(const istle_context *context, struct value parameter) {
    return core_is_rest_parameter(context, parameter) ? parameter.as.list->rest->first : parameter;
}

/* Evaluates all but the last expression, which is left to the activation. */
static enum step step_body(istle_context *context, struct activation *activation,
                           const struct node *body, struct value *result) {
    if (body == NULL) {
        *result = core_nil();
        return STEP_DONE;
    }
    /* Moves on before anything can fault: after a call, the previous expression may be gone. */
    for (activation->at = body; body->rest != NULL; body = body->rest, activation->at = body) {
        struct value ignored;
        if (core_evaluate(context, body, activation->scope, activation->place, &ignored) !=
                ISTLE_OK ||
            core_discard(context, body, ignored) != ISTLE_OK) {
            return STEP_FAULT;
        }
    }
    return STEP_AGAIN;
}

/* Checks a list of parameters, which only the last one may follow with (rest name). */
static istle_status check_parameters(istle_context *context, const char *form,
                                     const struct node *parameters) {
    for (const struct node *node = parameters; node != NULL; node = node->rest) {
        struct value name = parameter_name(context, node->first);
        if (check_name(context, name) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (core_is_rest_parameter(context, node->first) && node->rest != NULL) {
            return core_fault(context, "%s: (rest %s) must be the last parameter", form,
                              name.as.symbol->name);
        }
        for (const struct node *other = parameters; other != node; other = other->rest) {
            if (other->first.as.symbol == name.as.symbol) {
                return core_fault(context, "%s: repeated parameter: %s", form,
                                  name.as.symbol->name);
            }
        }
    }
    return ISTLE_OK;
}

/* Makes the function of a fn or of a macro. */
SEPARATE_FRAME static istle_status make_function(istle_context *context, const char *form,
                                                 const struct node *operands, struct frame *scope,
                                                 struct value *result) {
    if (operands == NULL || operands->first.type != ISTLE_LIST) {
        return core_fault(context, "%s: expected a list of parameters", form);
    }
    struct node *parameters = operands->first.as.list;
    if (check_parameters(context, form, parameters) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    core_retain_object(parameters);
    core_retain_object(operands->rest);
    core_retain_object(scope);
    *result =
        (struct value){.type = ISTLE_FUNCTION,
                       .as.function = core_function_new(NULL, parameters, operands->rest, scope)};
    return ISTLE_OK;
}

SEPARATE_FRAME static enum step step_define(istle_context *context, struct activation *activation,
                                            const struct node *operands, struct value *result) {
    if (list_length(operands) != 2) {
        core_fault(context, "define: expected a name and a value");
        return STEP_FAULT;
    }
    if (activation->place != TOP_LEVEL) {
        core_fault(context, "define: only allowed outside fn and let");
        return STEP_FAULT;
    }
    if (check_name(context, operands->first) != ISTLE_OK) {
        return STEP_FAULT;
    }
    struct symbol *name = operands->first.as.symbol;
    struct value value = operands->rest->first;
    if (core_special(value) == SPECIAL_MACRO) {
        struct value function;
        if (make_function(context, "macro", value.as.list->rest, activation->scope, &function) !=
            ISTLE_OK) {
            return STEP_FAULT;
        }
        core_define_macro(name, function);
        *result = core_nil();
        return STEP_DONE;
    }
    if (core_evaluate(context, operands->rest, activation->scope, activation->place, result) !=
        ISTLE_OK) {
        return STEP_FAULT;
    }
    core_define(name, core_retain(*result));
    return STEP_DONE;
}

SEPARATE_FRAME static enum step step_let(istle_context *context, struct activation *activation,
                                         const struct node *operands, struct value *result) {
    if (operands == NULL || operands->first.type != ISTLE_LIST ||
        list_length(operands->first.as.list) % 2 != 0) {
        core_fault(context, "let: expected a list of names and values");
        return STEP_FAULT;
    }
    if (activation->place == TOP_LEVEL) {
        activation->place = INSIDE_LET;
    }
    for (const struct node *name = operands->first.as.list; name != NULL; name = name->rest->rest) {
        struct value value;
        if (check_name(context, name->first) != ISTLE_OK ||
            core_evaluate(context, name->rest, activation->scope, activation->place, &value) !=
                ISTLE_OK) {
            return STEP_FAULT;
        }
        activation->scope = core_frame_new(activation->scope, name->first.as.symbol, value);
    }
    return step_body(context, activation, operands->rest, result);
}

static enum step step_if(istle_context *context, struct activation *activation,
                         const struct node *operands, struct value *result) {
    size_t count = list_length(operands);
    if (count != 2 && count != 3) {
        core_fault(context, "if: expected a condition and one or two expressions");
        return STEP_FAULT;
    }
    struct value condition;
    if (core_evaluate(context, operands, activation->scope, activation->place, &condition) !=
        ISTLE_OK) {
        return STEP_FAULT;
    }
    const struct node *branch = is_true(condition) ? operands->rest : operands->rest->rest;
    core_release(condition);
    if (branch == NULL) {
        *result = core_nil();
        return STEP_DONE;
    }
    activation->at = branch;
    return STEP_AGAIN;
}

static enum step step_quote(istle_context *context, const struct node *operands,
                            struct value *result) {
    if (list_length(operands) != 1) {
        core_fault(context, "quote: expected one form");
        return STEP_FAULT;
    }
    *result = core_retain(operands->first);
    return STEP_DONE;
}

SEPARATE_FRAME static enum step step_template(istle_context *context,
                                              const struct activation *activation,
                                              const struct node *operands, struct value *result) {
    if (list_length(operands) != 1) {
        core_fault(context, "template: expected one form");
        return STEP_FAULT;
    }
    istle_status status =
        core_fill_template(context, operands->first, activation->scope, activation->place, result);
    return status == ISTLE_OK ? STEP_DONE : STEP_FAULT;
}

static enum step step_try(istle_context *context, const struct activation *activation,
                          const struct node *operands, struct value *result) {
    if (list_length(operands) != 1) {
        core_fault(context, "try: expected one expression");
        return STEP_FAULT;
    }
    if (core_evaluate(context, operands, activation->scope, activation->place, result) !=
        ISTLE_OK) {
        return STEP_FAULT;
    }
    if (result->type != ISTLE_ERROR) {
        return STEP_DONE;
    }
    if (activation->place == INSIDE_FUNCTION) {
        context->propagating = true;
        context->propagated = *result;
    } else {
        core_fault_uncaught(context, *result);
        core_release(*result);
    }
    return STEP_FAULT;
}

/* Calls a function of the core or of a plugin, in a scope of its own (ADR-010). */
SEPARATE_FRAME static istle_status call_native(istle_context *context,
                                               const struct activation *activation,
                                               istle_function *native, const struct node *operands,
                                               struct value *result) {
    istle_value few[4];
    size_t count = list_length(operands);
    istle_value *arguments =
        count <= sizeof few / sizeof few[0] ? few : istle_allocate(count * sizeof *arguments);
    istle_scope scope = istle_scope_open(context);
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && status == ISTLE_OK; i++, operands = operands->rest) {
        struct value argument;
        status = core_evaluate(context, operands, activation->scope, activation->place, &argument);
        if (status == ISTLE_OK) {
            arguments[i] = core_handle(context, argument);
        }
    }
    if (status == ISTLE_OK) {
        istle_value handle = istle_nil(context);
        core_clear_fault(context);
        status = native(context, count, arguments, &handle);
        if (status == ISTLE_OK) {
            *result = core_retain(handle->value);
        } else if (context->fault == NULL) {
            core_fault(context, "function faulted without a message");
        }
    }
    istle_scope_close(context, scope);
    if (arguments != few) {
        istle_free(arguments);
    }
    return status == ISTLE_OK ? ISTLE_OK : ISTLE_FAULT;
}

static istle_status check_argument_count(istle_context *context, const struct function *function,
                                         const struct node *call) {
    size_t expected = 0;
    bool more = false; /* whether a rest parameter takes any others */
    for (const struct node *node = function->parameters; node != NULL; node = node->rest) {
        more = core_is_rest_parameter(context, node->first);
        expected += more ? 0 : 1;
    }
    size_t count = list_length(call->rest);
    if (count == expected || (more && count > expected)) {
        return ISTLE_OK;
    }
    bool named = call->first.type == ISTLE_SYMBOL;
    return core_fault(context, "%s%sexpected %s%zu argument%s, got %zu",
                      named ? call->first.as.symbol->name : "", named ? ": " : "",
                      more ? "at least " : "", expected, expected == 1 ? "" : "s", count);
}

static istle_status evaluate_list(istle_context *context, const struct activation *activation,
                                  const struct node *expressions, struct node **result) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (; expressions != NULL; expressions = expressions->rest) {
        struct value value;
        if (core_evaluate(context, expressions, activation->scope, activation->place, &value) !=
            ISTLE_OK) {
            core_release_object(first);
            return ISTLE_FAULT;
        }
        *tail = core_node_new(value, NULL);
        tail = &(*tail)->rest;
    }
    *result = first;
    return ISTLE_OK;
}

/*
 * Gives a scope with the arguments of a call, evaluated in an activation. Without one, the
 * arguments are the code itself, as a macro receives them.
 */
static istle_status bind_arguments(istle_context *context, const struct activation *activation,
                                   const struct function *function, const struct node *call,
                                   struct frame **result) {
    if (check_argument_count(context, function, call) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct frame *scope = function->scope;
    core_retain_object(scope);
    const struct node *operand = call->rest;
    for (const struct node *node = function->parameters; node != NULL; node = node->rest) {
        bool more = core_is_rest_parameter(context, node->first);
        struct value argument;
        istle_status status = ISTLE_OK;
        if (activation == NULL) {
            argument = core_retain(more ? core_list((struct node *)operand) : operand->first);
        } else if (more) {
            struct node *arguments;
            status = evaluate_list(context, activation, operand, &arguments);
            argument = core_list(status == ISTLE_OK ? arguments : NULL);
        } else {
            status =
                core_evaluate(context, operand, activation->scope, activation->place, &argument);
        }
        if (status != ISTLE_OK) {
            core_release_object(scope);
            return ISTLE_FAULT;
        }
        scope = core_frame_new(scope, parameter_name(context, node->first).as.symbol, argument);
        operand = more ? NULL : operand->rest;
    }
    *result = scope;
    return ISTLE_OK;
}

/* Binds the arguments and moves the activation into the function, which it takes over. */
static enum step enter_function(istle_context *context, struct activation *activation,
                                struct function *function, const struct node *call,
                                struct value *result) {
    struct frame *scope;
    if (bind_arguments(context, activation, function, call, &scope) != ISTLE_OK) {
        core_release_object(function);
        return STEP_FAULT;
    }
    core_release_object(activation->scope);
    core_release_object(activation->running);
    activation->scope = scope;
    activation->running = function;
    activation->place = INSIDE_FUNCTION;
    return step_body(context, activation, function->body, result);
}

static enum step step_call(istle_context *context, struct activation *activation,
                           const struct node *call, struct value *result) {
    struct value callee;
    if (call->first.type == ISTLE_SYMBOL && call->first.as.symbol->macro &&
        find_local(call->first.as.symbol, activation->scope) == NULL) {
        core_fault(context, "%s is a macro, and was not defined before the whole expression",
                   call->first.as.symbol->name);
        return STEP_FAULT;
    }
    if (core_evaluate(context, call, activation->scope, activation->place, &callee) != ISTLE_OK) {
        return STEP_FAULT;
    }
    if (callee.type != ISTLE_FUNCTION) {
        core_fault(context, "cannot call %s", core_type_name(callee.type));
        core_release(callee);
        return STEP_FAULT;
    }
    struct function *function = callee.as.function;
    if (function->native == NULL) {
        return enter_function(context, activation, function, call, result);
    }
    istle_status status = call_native(context, activation, function->native, call->rest, result);
    core_release(callee);
    return status == ISTLE_OK ? STEP_DONE : STEP_FAULT;
}

SEPARATE_FRAME static enum step step_vector(istle_context *context,
                                            const struct activation *activation,
                                            const struct vector *form, struct value *result) {
    struct vector *vector = core_vector_new();
    struct vector_cursor cursor = core_vector_cursor(form);
    const struct value *next;
    while ((next = core_vector_next(&cursor)) != NULL) {
        /* A temporary node, which nothing keeps, gives the item its position. */
        struct node item = {.first = *next};
        if (form->positions != NULL) {
            item.position = form->positions[vector->length];
        }
        struct value value;
        if (core_evaluate(context, &item, activation->scope, activation->place, &value) !=
            ISTLE_OK) {
            core_release_object(vector);
            return STEP_FAULT;
        }
        vector = core_vector_append(vector, value);
    }
    *result = core_vector(vector);
    return STEP_DONE;
}

static enum step step(istle_context *context, struct activation *activation, struct value *result) {
    struct value form = activation->at->first;
    if (form.type == ISTLE_SYMBOL) {
        return look_up(context, form.as.symbol, activation->scope, result) == ISTLE_OK ? STEP_DONE
                                                                                       : STEP_FAULT;
    }
    if (form.type == ISTLE_VECTOR) {
        return step_vector(context, activation, form.as.vector, result);
    }
    if (form.type != ISTLE_LIST || form.as.list == NULL) {
        *result = core_retain(form);
        return STEP_DONE;
    }
    const struct node *call = form.as.list;
    switch (core_special(form)) {
    case SPECIAL_DEFINE:
        return step_define(context, activation, call->rest, result);
    case SPECIAL_FN:
        return make_function(context, "fn", call->rest, activation->scope, result) == ISTLE_OK
                   ? STEP_DONE
                   : STEP_FAULT;
    case SPECIAL_LET:
        return step_let(context, activation, call->rest, result);
    case SPECIAL_IF:
        return step_if(context, activation, call->rest, result);
    case SPECIAL_DO:
        return step_body(context, activation, call->rest, result);
    case SPECIAL_QUOTE:
        return step_quote(context, call->rest, result);
    case SPECIAL_TRY:
        return step_try(context, activation, call->rest, result);
    case SPECIAL_MACRO:
        core_fault(context, "macro: only allowed as the value of define");
        return STEP_FAULT;
    case SPECIAL_TEMPLATE:
        return step_template(context, activation, call->rest, result);
    case SPECIAL_FILL:
    case SPECIAL_FILL_ALL:
        core_fault(context, "%s: only allowed inside template", call->first.as.symbol->name);
        return STEP_FAULT;
    case NOT_SPECIAL:
        break;
    }
    return step_call(context, activation, call, result);
}

/*
 * Runs a function whose arguments are in the scope, or evaluates an expression if there is none.
 * Takes over the scope and the function.
 */
static istle_status run(istle_context *context, const struct node *at, struct frame *scope,
                        struct function *function, enum place place, struct value *result) {
    struct activation activation = {.at = at, .scope = scope, .running = function, .place = place};
    enum step outcome = STEP_AGAIN;
    if (function != NULL) {
        outcome = step_body(context, &activation, function->body, result);
    }
    while (outcome == STEP_AGAIN) {
        outcome = step(context, &activation, result);
    }
    if (outcome == STEP_FAULT && !context->propagating) {
        core_locate_fault(context, activation.at->position);
    }
    if (context->propagating && activation.running != NULL) { /* the function that try leaves */
        *result = context->propagated;
        context->propagating = false;
        outcome = STEP_DONE;
    }
    core_release_object(activation.scope);
    core_release_object(activation.running);
    context->depth--;
    return outcome == STEP_DONE ? ISTLE_OK : ISTLE_FAULT;
}

istle_status core_evaluate(istle_context *context, const struct node *at, struct frame *scope,
                           enum place place, struct value *result) {
    if (core_enter(context, "evaluation") != ISTLE_OK) {
        core_locate_fault(context, at->position);
        return ISTLE_FAULT;
    }
    core_retain_object(scope);
    return run(context, at, scope, NULL, place, result);
}

istle_status core_apply_macro(istle_context *context, const struct node *call,
                              struct value *result) {
    struct function *function = call->first.as.symbol->global.as.function;
    struct frame *scope;
    if (bind_arguments(context, NULL, function, call, &scope) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (core_enter(context, "macro expansion") != ISTLE_OK) {
        core_release_object(scope);
        return ISTLE_FAULT;
    }
    core_retain_object(function);
    return run(context, call, scope, function, INSIDE_FUNCTION, result);
}

istle_status core_discard(istle_context *context, const struct node *at, struct value value) {
    istle_status status = ISTLE_OK;
    if (value.type == ISTLE_ERROR && core_special(at->first) != SPECIAL_DEFINE) {
        /* A value that define names is still within reach. */
        status = core_fault_uncaught(context, value);
        core_locate_fault(context, at->position);
    }
    core_release(value);
    return status;
}
