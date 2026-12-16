#include "internal.h"

#include <string.h>

/*
 * The evaluator (ADR-016). It walks the code without recursion: what is in progress is in the
 * stacks of the fiber, so stopping between two steps is all that a pause takes.
 *
 * Each step works on the innermost activation and says what comes next.
 */

enum step {
    STEP_START,  /* the innermost expression has not started */
    STEP_VALUE,  /* there is a value for the innermost expression, which asked for it */
    STEP_RETURN, /* there is a value for the expression around the innermost one, which is done */
    STEP_CALL,   /* the innermost expression has a function and its arguments */
    STEP_PAUSE,
    STEP_FAULT
};

struct evaluator {
    istle_context *context;
    struct fiber *fiber;
    struct value value; /* after STEP_VALUE and STEP_RETURN */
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

/* How much of a name to show in a message: a unique one without its number. */
static int shown_length(const struct symbol *name) { return (int)strcspn(name->name, "."); }

/* Finds a local name by its place (ADR-032), or a global one by its symbol. */
static istle_status look_up(istle_context *context, struct value name, const struct frame *scope,
                            struct value *result) {
    if (name.type == CORE_LOCAL) {
        for (uint16_t depth = name.depth; depth > 0; depth--) {
            scope = scope->parent;
        }
        *result = core_retain(scope->slots[name.slot]);
        return ISTLE_OK;
    }
    const struct symbol *symbol = name.as.symbol;
    if (symbol->special != NOT_SPECIAL) {
        return core_fault(context, "%s is a special form, not a value", symbol->name);
    }
    if (!symbol->defined) {
        return core_fault(context, "undefined name: %.*s", shown_length(symbol), symbol->name);
    }
    if (symbol->macro) {
        return core_fault(context, "%.*s is a macro, not a value", shown_length(symbol),
                          symbol->name);
    }
    *result = core_retain(symbol->global);
    return ISTLE_OK;
}

static bool is_name(struct value form) {
    return form.type == ISTLE_SYMBOL || form.type == CORE_LOCAL;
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

/* --- Stacks --- */

static struct activation *innermost(const struct evaluator *evaluator) {
    return &evaluator->fiber->activations[evaluator->fiber->activation_count - 1];
}

static void keep_value(struct fiber *fiber, struct value value) {
    if (fiber->value_count == fiber->value_capacity) {
        fiber->values = core_make_room(fiber->values, fiber->value_count, &fiber->value_capacity,
                                       sizeof fiber->values[0]);
    }
    fiber->values[fiber->value_count++] = value;
}

static void drop_values(struct fiber *fiber, size_t base) {
    while (fiber->value_count > base) {
        core_release(fiber->values[--fiber->value_count]);
    }
}

/* Takes over the scope. Moves the activations, so pointers to them are lost. */
static void push(struct fiber *fiber, enum work work, enum place place, const struct node *at,
                 struct frame *scope) {
    if (fiber->activation_count == fiber->activation_capacity) {
        fiber->activations =
            core_make_room(fiber->activations, fiber->activation_count, &fiber->activation_capacity,
                           sizeof fiber->activations[0]);
    }
    fiber->activations[fiber->activation_count++] = (struct activation){
        .work = work, .place = place, .at = at, .scope = scope, .base = fiber->value_count};
}

static void pop(struct fiber *fiber) {
    struct activation activation = fiber->activations[--fiber->activation_count];
    core_release_object(activation.scope);
    core_release_object(activation.running);
    core_release_object(activation.loop_scope);
}

/* The activation no longer runs the body of a loop in tail position. */
static void leave_loop(struct activation *activation) {
    core_release_object(activation->loop_scope);
    activation->loop = NULL;
    activation->loop_scope = NULL;
}

void core_prepare_expression(struct fiber *fiber, const struct node *at) {
    push(fiber, WORK_START, TOP_LEVEL, at, NULL);
}

void core_prepare_call(struct fiber *fiber, struct value function) {
    if (fiber->activation_count == 0) {
        push(fiber, WORK_CALL, TOP_LEVEL, &fiber->origin, NULL);
    }
    keep_value(fiber, function);
}

void core_prepare_argument(struct fiber *fiber, struct value argument) {
    keep_value(fiber, argument);
}

static struct position position_of(const struct activation *activation) {
    struct position position = activation->at->position;
    return position.source == NULL ? activation->caller : position;
}

/* Puts another expression in the place of the current one, which still has to be alive. */
static void replace(struct activation *activation, const struct node *at) {
    activation->caller = position_of(activation);
    activation->at = at;
}

struct position core_fiber_position(const struct fiber *fiber) {
    struct position position = {0};
    for (size_t i = fiber->activation_count; i > 0 && position.source == NULL; i--) {
        position = position_of(&fiber->activations[i - 1]);
    }
    return position;
}

/* Whether a fault lists the call of the function that an activation runs. */
static bool is_traced(const struct activation *activation) {
    const struct function *function = activation->running;
    return function != NULL && function->body != NULL && function->body->position.source != NULL &&
           activation->call.source != NULL;
}

static void trace_caller(istle_context *context, const struct activation *activation) {
    const struct symbol *name = activation->running->name;
    const char *shown = name == NULL ? "fn" : name->name;
    struct position call = activation->call;
    core_fault(context, "%s\n  in %.*s, called at %s:%lu:%lu", context->fault,
               (int)strcspn(shown, "."), /* without the number of a unique name */
               shown, call.source->name, (unsigned long)call.line, (unsigned long)call.column);
}

/*
 * Adds to the message of the fault a line for each call of a function that is still in progress,
 * from the innermost one outwards, without those that a tail call replaced (ADR-012). A long list
 * keeps only its ends.
 */
static void trace_callers(istle_context *context, const struct fiber *fiber) {
    if (context->fault == NULL) {
        return;
    }
    core_locate_fault(context, core_fiber_position(fiber));
    bool located = context->fault_located;
    size_t count = 0;
    for (size_t i = 0; i < fiber->activation_count; i++) {
        count += is_traced(&fiber->activations[i]);
    }
    size_t seen = 0;
    for (size_t i = fiber->activation_count; i > 0; i--) {
        const struct activation *activation = &fiber->activations[i - 1];
        if (!is_traced(activation)) {
            continue;
        }
        seen++;
        if (count <= CORE_MAX_TRACED_CALLS || seen <= CORE_MAX_TRACED_CALLS / 2 ||
            seen > count - CORE_MAX_TRACED_CALLS / 2) {
            trace_caller(context, activation);
        } else if (seen == CORE_MAX_TRACED_CALLS / 2 + 1) {
            core_fault(context, "%s\n  ... %zu more", context->fault,
                       count - CORE_MAX_TRACED_CALLS);
        }
    }
    context->fault_located = located;
}

void core_unwind(istle_context *context, struct fiber *fiber) {
    core_locate_fault(context, core_fiber_position(fiber));
    while (fiber->activation_count > 0) {
        pop(fiber);
    }
    drop_values(fiber, 0); /* last, as they keep some of the code alive */
}

/* --- Steps --- */

static enum step give(struct evaluator *evaluator, struct value value) {
    evaluator->value = value;
    return STEP_RETURN;
}

/* Starts an inner expression. Those without any of their own are done right away. */
static enum step ask(struct evaluator *evaluator, const struct node *at) {
    struct value form = at->first;
    istle_status status = ISTLE_OK;
    const struct activation *activation = innermost(evaluator);
    if (is_name(form)) {
        status = look_up(evaluator->context, form, activation->scope, &evaluator->value);
    } else if (form.type != ISTLE_VECTOR && (form.type != ISTLE_LIST || form.as.list == NULL)) {
        evaluator->value = core_retain(form);
    } else if (evaluator->fiber->activation_count == CORE_MAX_EVALUATION_DEPTH) {
        status = core_fault(evaluator->context, "evaluation is nested too deeply");
    } else {
        core_retain_object(activation->scope);
        push(evaluator->fiber, WORK_START, activation->place, at, activation->scope);
        return STEP_START;
    }
    if (status != ISTLE_OK) {
        core_locate_fault(evaluator->context, at->position);
        return STEP_FAULT;
    }
    return STEP_VALUE;
}

/* The last expression of a body takes the place of the current one. */
static enum step start_body(struct evaluator *evaluator, const struct node *body) {
    if (body == NULL) {
        return give(evaluator, core_nil());
    }
    struct activation *activation = innermost(evaluator);
    replace(activation, body);
    if (body->rest == NULL) {
        return STEP_START;
    }
    activation->work = WORK_BODY;
    return ask(evaluator, body);
}

/* Makes the function of a fn or of a macro. */
static istle_status make_function(istle_context *context, const char *form,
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
    struct function *function = core_function_new(NULL, parameters, operands->rest, scope);
    for (const struct node *node = parameters; node != NULL; node = node->rest) {
        function->rest_parameter = core_is_rest_parameter(context, node->first);
    }
    *result = core_function(function);
    return ISTLE_OK;
}

static enum step start_define(struct evaluator *evaluator, const struct node *operands) {
    istle_context *context = evaluator->context;
    struct activation *activation = innermost(evaluator);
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
    if (context->module != NULL && operands->first.as.symbol->module != context->module) {
        const struct symbol *name = operands->first.as.symbol;
        core_fault(context, "define: a module can only define its own names, not %.*s",
                   shown_length(name), name->name);
        return STEP_FAULT;
    }
    if (context->declared != NULL) { /* in the init function of a plugin */
        operands->first.as.symbol->shared = true;
    }
    struct value value = operands->rest->first;
    if (core_special(value) == SPECIAL_MACRO) {
        struct value function = {0};
        if (make_function(context, "macro", value.as.list->rest, activation->scope, &function) !=
            ISTLE_OK) {
            return STEP_FAULT;
        }
        core_define_macro(operands->first.as.symbol, function);
        return give(evaluator, core_nil());
    }
    activation->work = WORK_DEFINE;
    return ask(evaluator, operands->rest);
}

/*
 * Gives the names of a loop, each in a frame of its own while they were bound, a single frame, as
 * again does for each turn (ADR-032).
 */
static void join_loop_names(struct activation *activation) {
    size_t count = list_length(activation->at->first.as.list->rest->first.as.list) / 2;
    core_retain_object(activation->loop_scope);
    struct frame *joined = core_frame_new(activation->loop_scope, count);
    const struct frame *bound = activation->scope;
    for (size_t i = count; i > 0; i--, bound = bound->parent) {
        joined->slots[i - 1] = core_retain(bound->slots[0]);
    }
    core_release_object(activation->scope);
    activation->scope = joined;
}

/* Goes on from the binding that comes next. */
static enum step bind_names(struct evaluator *evaluator) {
    struct activation *activation = innermost(evaluator);
    if (activation->next == NULL) {
        if (activation->loop == activation->at) {
            join_loop_names(activation);
        }
        return start_body(evaluator, activation->at->first.as.list->rest->rest);
    }
    if (check_name(evaluator->context, activation->next->first) != ISTLE_OK) {
        return STEP_FAULT;
    }
    return ask(evaluator, activation->next->rest);
}

static bool has_bindings(const struct node *operands) {
    return operands != NULL && operands->first.type == ISTLE_LIST &&
           list_length(operands->first.as.list) % 2 == 0;
}

static enum step start_let(struct evaluator *evaluator, const struct node *operands) {
    if (!has_bindings(operands)) {
        core_fault(evaluator->context, "let: expected a list of names and values");
        return STEP_FAULT;
    }
    struct activation *activation = innermost(evaluator);
    if (activation->place == TOP_LEVEL) {
        activation->place = INSIDE_LET;
    }
    activation->work = WORK_LET;
    activation->next = operands->first.as.list;
    return bind_names(evaluator);
}

/* --- Loops --- */

static istle_status check_again(istle_context *context, const struct node *at, bool tail,
                                size_t count);

/* Checks each expression of a body, of which only the last one may be in tail position. */
static istle_status check_again_in_body(istle_context *context, const struct node *body, bool tail,
                                        size_t count) {
    for (; body != NULL; body = body->rest) {
        if (check_again(context, body, tail && body->rest == NULL, count) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* Checks the values of bindings, which are never in tail position. */
static istle_status check_again_in_bindings(istle_context *context, const struct node *bindings,
                                            size_t count) {
    for (; bindings != NULL && bindings->rest != NULL; bindings = bindings->rest->rest) {
        if (check_again(context, bindings->rest, false, count) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* Checks the body of a loop with as many names as the count. */
static istle_status check_loop(istle_context *context, const struct node *operands) {
    if (!has_bindings(operands)) {
        return core_fault(context, "loop: expected a list of names and values");
    }
    const struct node *bindings = operands->first.as.list;
    return check_again_in_bindings(context, bindings, SIZE_MAX) == ISTLE_OK
               ? check_again_in_body(context, operands->rest, true, list_length(bindings) / 2)
               : ISTLE_FAULT;
}

/*
 * Checks that again is only in tail position of the loop around it, outside any fn, and with a
 * value for each name. The count is that of the names, or SIZE_MAX outside the body of a loop.
 */
static istle_status check_again(istle_context *context, const struct node *at, bool tail,
                                size_t count) {
    struct value form = at->first;
    if (form.type == ISTLE_VECTOR) {
        struct node *items = core_vector_to_list(form.as.vector);
        istle_status status = check_again_in_body(context, items, false, count);
        core_release_object(items);
        return status;
    }
    if (form.type != ISTLE_LIST || form.as.list == NULL) {
        return ISTLE_OK;
    }
    if (core_enter(context, "loop") != ISTLE_OK) {
        core_locate_fault(context, at->position);
        return ISTLE_FAULT;
    }
    const struct node *list = form.as.list;
    const struct node *operands = list->rest;
    istle_status status = ISTLE_OK;
    switch (core_special(form)) {
    case SPECIAL_QUOTE:
    case SPECIAL_TEMPLATE:
    case SPECIAL_FILL:
    case SPECIAL_FILL_ALL:
    case SPECIAL_MACRO:
        break; /* not code that runs here */
    case SPECIAL_AGAIN:
        if (!tail || count == SIZE_MAX) {
            status = core_fault(context, "again: only allowed in tail position of loop");
        } else if (list_length(operands) != count) {
            status = core_fault(context, "again: expected %zu value%s, got %zu", count,
                                count == 1 ? "" : "s", list_length(operands));
        } else {
            status = check_again_in_body(context, operands, false, count);
        }
        break;
    case SPECIAL_LOOP:
        status = check_loop(context, operands);
        break;
    case SPECIAL_FN: /* its body runs in a call, which again cannot leave */
        status = operands == NULL ? ISTLE_OK
                                  : check_again_in_body(context, operands->rest, false, count);
        break;
    case SPECIAL_IF:
        for (const struct node *node = operands; node != NULL && status == ISTLE_OK;
             node = node->rest) {
            status = check_again(context, node, tail && node != operands, count);
        }
        break;
    case SPECIAL_DO:
        status = check_again_in_body(context, operands, tail, count);
        break;
    case SPECIAL_LET:
        if (has_bindings(operands)) {
            status = check_again_in_bindings(context, operands->first.as.list, count);
            if (status == ISTLE_OK) {
                status = check_again_in_body(context, operands->rest, tail, count);
            }
        } else {
            status = check_again_in_body(context, operands, false, count);
        }
        break;
    default: /* calls, define and try */
        status = check_again_in_body(context, list, false, count);
        break;
    }
    context->depth--;
    if (status != ISTLE_OK) {
        core_locate_fault(context, at->position);
    }
    return status;
}

/* Binds the names as let does, and keeps the loop for again. */
static enum step start_loop(struct evaluator *evaluator, const struct node *operands) {
    if (check_loop(evaluator->context, operands) != ISTLE_OK) {
        return STEP_FAULT;
    }
    struct activation *activation = innermost(evaluator);
    leave_loop(activation);
    activation->loop = activation->at;
    activation->loop_scope = activation->scope;
    core_retain_object(activation->scope);
    return start_let(evaluator, operands);
}

static enum step start_all(struct evaluator *evaluator, enum work work,
                           const struct node *expressions);

/* Here the values are the new ones of the names of the loop. */
static enum step start_again(struct evaluator *evaluator, const struct node *operands) {
    if (innermost(evaluator)->loop == NULL) {
        core_fault(evaluator->context, "again: only allowed in tail position of loop");
        return STEP_FAULT;
    }
    return start_all(evaluator, WORK_AGAIN, operands);
}

static enum step start_if(struct evaluator *evaluator, const struct node *operands) {
    size_t count = list_length(operands);
    if (count != 2 && count != 3) {
        core_fault(evaluator->context, "if: expected a condition and one or two expressions");
        return STEP_FAULT;
    }
    innermost(evaluator)->work = WORK_IF;
    return ask(evaluator, operands);
}

static enum step start_quote(struct evaluator *evaluator, const struct node *operands) {
    if (list_length(operands) != 1) {
        core_fault(evaluator->context, "quote: expected one form");
        return STEP_FAULT;
    }
    return give(evaluator, core_retain(operands->first));
}

static enum step start_try(struct evaluator *evaluator, const struct node *operands) {
    if (list_length(operands) != 1) {
        core_fault(evaluator->context, "try: expected one expression");
        return STEP_FAULT;
    }
    innermost(evaluator)->work = WORK_TRY;
    return ask(evaluator, operands);
}

/* --- Expressions that keep several values --- */

static enum step finish_vector(struct evaluator *evaluator) {
    struct fiber *fiber = evaluator->fiber;
    size_t first = innermost(evaluator)->base + 1;
    struct vector *vector = core_vector_new();
    for (size_t i = first; i < fiber->value_count; i++) {
        vector = core_vector_append(vector, fiber->values[i]);
    }
    fiber->value_count = first;
    drop_values(fiber, first - 1);
    return give(evaluator, core_vector(vector));
}

static enum step finish_template(struct evaluator *evaluator) {
    const struct activation *activation = innermost(evaluator);
    struct value form = activation->at->first.as.list->rest->first;
    struct value result;
    istle_status status = core_fill_template(
        evaluator->context, form, evaluator->fiber->values + activation->base + 1, &result);
    drop_values(evaluator->fiber, activation->base);
    return status == ISTLE_OK ? give(evaluator, result) : STEP_FAULT;
}

/* Gives the names of the loop their new values, and starts its body again. */
static enum step finish_again(struct evaluator *evaluator) {
    struct fiber *fiber = evaluator->fiber;
    struct activation *activation = innermost(evaluator);
    const struct node *loop = activation->loop->first.as.list;
    core_retain_object(activation->loop_scope);
    size_t count = fiber->value_count - activation->base;
    struct frame *scope = core_frame_new(activation->loop_scope, count);
    memcpy(scope->slots, fiber->values + activation->base, count * sizeof scope->slots[0]);
    fiber->value_count = activation->base;
    core_release_object(activation->scope);
    activation->scope = scope;
    replace(activation, activation->loop);
    return start_body(evaluator, loop->rest->rest);
}

static enum step finish(struct evaluator *evaluator) {
    switch (innermost(evaluator)->work) {
    case WORK_AGAIN:
        return finish_again(evaluator);
    case WORK_VECTOR:
        return finish_vector(evaluator);
    case WORK_TEMPLATE:
        return finish_template(evaluator);
    default:
        return STEP_CALL;
    }
}

/* Evaluates the expressions one by one, then finishes. */
static enum step start_all(struct evaluator *evaluator, enum work work,
                           const struct node *expressions) {
    struct activation *activation = innermost(evaluator);
    activation->work = work;
    activation->next = expressions;
    return expressions == NULL ? finish(evaluator) : ask(evaluator, expressions);
}

/* The items of a vector become a list, which gives them positions and is the first value. */
static enum step start_vector(struct evaluator *evaluator, const struct vector *form) {
    struct node *items = core_vector_to_list(form);
    keep_value(evaluator->fiber, core_list(items));
    return start_all(evaluator, WORK_VECTOR, items);
}

/* Here the first value is the list of expressions in the gaps. */
static enum step start_template(struct evaluator *evaluator, const struct node *operands) {
    if (list_length(operands) != 1) {
        core_fault(evaluator->context, "template: expected one form");
        return STEP_FAULT;
    }
    struct node *gaps;
    if (core_template_gaps(evaluator->context, operands->first, &gaps) != ISTLE_OK) {
        return STEP_FAULT;
    }
    keep_value(evaluator->fiber, core_list(gaps));
    return start_all(evaluator, WORK_TEMPLATE, gaps);
}

/* Here the first value is the function. */
static enum step start_call(struct evaluator *evaluator, const struct node *call) {
    if (call->first.type == ISTLE_SYMBOL && call->first.as.symbol->macro) {
        core_fault(evaluator->context,
                   "%s is a macro, and was not defined before the whole expression",
                   call->first.as.symbol->name);
        return STEP_FAULT;
    }
    return start_all(evaluator, WORK_CALL, call);
}

/* --- Calls --- */

istle_status core_check_argument_count(istle_context *context, const char *subject,
                                       const char *separator, const struct function *function,
                                       size_t count) {
    bool more = function->rest_parameter; /* whether a rest parameter takes any others */
    size_t expected = function->parameter_count - (more ? 1 : 0);
    if (function->native != NULL || function->core != NULL || count == expected ||
        (more && count > expected)) {
        return ISTLE_OK;
    }
    return core_fault(context, "%s%sexpected %s%zu argument%s, got %zu", subject, separator,
                      more ? "at least " : "", expected, expected == 1 ? "" : "s", count);
}

/* Checks the function before its arguments are evaluated. */
static istle_status check_call(istle_context *context, struct value function,
                               const struct node *call) {
    if (function.type != ISTLE_FUNCTION) {
        return core_fault(context, "cannot call %s", core_type_name(function.type));
    }
    if (function.as.function->native != NULL || function.as.function->core != NULL) {
        return ISTLE_OK; /* they check their own arguments */
    }
    bool named = is_name(call->first);
    return core_check_argument_count(context, named ? call->first.as.symbol->name : "",
                                     named ? ": " : "", function.as.function,
                                     list_length(call->rest));
}

/*
 * Gives names to the arguments, which are the last values, and takes them over. Those of a macro
 * also come as the list of them in the code, which has their positions.
 */
static struct frame *bind_arguments(struct fiber *fiber, const struct function *function,
                                    size_t base, const struct node *code) {
    core_retain_object(function->scope);
    struct frame *scope = core_frame_new(function->scope, function->parameter_count);
    size_t next = base;
    size_t slot = 0;
    size_t last = function->parameter_count - 1;
    for (const struct node *node = function->parameters; node != NULL; node = node->rest) {
        struct value argument;
        if (slot != last || !function->rest_parameter) {
            argument = fiber->values[next++];
            code = code == NULL ? NULL : code->rest;
        } else if (code != NULL) {
            argument = core_retain(core_list((struct node *)code));
            drop_values(fiber, next);
        } else {
            struct node *others = NULL;
            while (fiber->value_count > next) {
                others = core_node_new(fiber->values[--fiber->value_count], others);
            }
            argument = core_list(others);
        }
        scope->slots[slot++] = argument;
    }
    fiber->value_count = base;
    return scope;
}

/*
 * Calls a function of the core or of a plugin, in a scope of its own (ADR-010). If it pauses the
 * fiber, it leaves other values for the next call.
 */
static enum step call_native(struct evaluator *evaluator, istle_function *native, size_t base) {
    istle_context *context = evaluator->context;
    struct fiber *fiber = evaluator->fiber;
    istle_value few[4];
    size_t count = fiber->value_count - base - 1;
    istle_value *arguments =
        count <= sizeof few / sizeof few[0] ? few : istle_allocate(count * sizeof *arguments);
    istle_scope scope = istle_scope_open(context);
    for (size_t i = 0; i < count; i++) {
        arguments[i] = core_handle(context, fiber->values[base + 1 + i]);
    }
    core_release(fiber->values[base]);
    fiber->value_count = base;
    istle_value handle = istle_nil(context);
    core_clear_fault(context);
    enum step step = STEP_PAUSE;
    if (native(context, count, arguments, &handle) != ISTLE_OK) {
        step = STEP_FAULT;
        if (context->fault == NULL) {
            core_fault(context, "function faulted without a message");
        }
        if (fiber->state != FIBER_RUNNING) {
            core_cancel_pause(context, fiber);
        }
    } else if (fiber->state == FIBER_RUNNING) {
        step = give(evaluator, core_retain(handle->value));
    }
    istle_scope_close(context, scope);
    if (arguments != few) {
        istle_free(arguments);
    }
    return step;
}

/*
 * Calls a function of the core on the values themselves. They leave the stack first, so that a
 * function that pauses the fiber can leave there the call that goes on.
 */
static enum step call_core(struct evaluator *evaluator, core_native *function, size_t base) {
    istle_context *context = evaluator->context;
    struct fiber *fiber = evaluator->fiber;
    size_t count = fiber->value_count - base - 1;
    struct value few[4];
    struct value *arguments =
        count <= sizeof few / sizeof few[0] ? few : istle_allocate(count * sizeof *arguments);
    for (size_t i = 0; i < count; i++) { /* few, so a loop is cheaper than memcpy */
        arguments[i] = fiber->values[base + 1 + i];
    }
    core_release(fiber->values[base]);
    fiber->value_count = base;
    struct value result = core_nil();
    istle_status status = function(context, count, arguments, &result);
    for (size_t i = 0; i < count; i++) {
        core_release(arguments[i]);
    }
    if (arguments != few) {
        istle_free(arguments);
    }
    if (status != ISTLE_OK) {
        core_release(result);
        if (context->fault == NULL) {
            core_fault(context, "function faulted without a message");
        }
        if (fiber->state != FIBER_RUNNING) {
            core_cancel_pause(context, fiber);
        }
        return STEP_FAULT;
    }
    if (fiber->state != FIBER_RUNNING) {
        core_release(result);
        return STEP_PAUSE;
    }
    return give(evaluator, result);
}

/* The values are the function and its arguments. One written in Istle replaces the expression. */
static enum step call(struct evaluator *evaluator) {
    struct fiber *fiber = evaluator->fiber;
    struct activation *activation = innermost(evaluator);
    size_t base = activation->base;
    struct function *function = fiber->values[base].as.function;
    if (function->core != NULL) {
        return call_core(evaluator, function->core, base);
    }
    if (function->native != NULL) {
        return call_native(evaluator, function->native, base);
    }
    struct frame *scope = bind_arguments(fiber, function, base + 1, activation->next);
    fiber->value_count = base;
    leave_loop(activation);
    struct frame *previous_scope = activation->scope;
    struct function *previous_running = activation->running;
    activation->call = core_fiber_position(fiber);
    activation->scope = scope;
    activation->running = function;
    activation->place = INSIDE_FUNCTION;
    enum step step = start_body(evaluator, function->body);
    core_release_object(previous_scope);
    core_release_object(previous_running);
    return step;
}

/* --- Values --- */

/* Leaves the function being run with an error. */
static enum step leave_function(struct evaluator *evaluator, struct value error) {
    struct fiber *fiber = evaluator->fiber;
    while (innermost(evaluator)->running == NULL) {
        pop(fiber);
    }
    drop_values(fiber, innermost(evaluator)->base);
    return give(evaluator, error);
}

static enum step finish_try(struct evaluator *evaluator, struct value value) {
    if (value.type != ISTLE_ERROR) {
        return give(evaluator, value);
    }
    if (innermost(evaluator)->place == INSIDE_FUNCTION) {
        return leave_function(evaluator, value);
    }
    core_fault_uncaught(evaluator->context, value);
    core_release(value);
    return STEP_FAULT;
}

static enum step choose(struct evaluator *evaluator, struct value condition) {
    struct activation *activation = innermost(evaluator);
    const struct node *branches = activation->at->first.as.list->rest->rest;
    const struct node *branch = is_true(condition) ? branches : branches->rest;
    core_release(condition);
    if (branch == NULL) {
        return give(evaluator, core_nil());
    }
    replace(activation, branch);
    return STEP_START;
}

/* Keeps the value and goes on to the next expression. */
static enum step keep(struct evaluator *evaluator, struct value value) {
    struct activation *activation = innermost(evaluator);
    keep_value(evaluator->fiber, value);
    if (activation->work == WORK_CALL && evaluator->fiber->value_count == activation->base + 1 &&
        check_call(evaluator->context, value, activation->next) != ISTLE_OK) {
        return STEP_FAULT;
    }
    activation->next = activation->next->rest;
    return activation->next == NULL ? finish(evaluator) : ask(evaluator, activation->next);
}

/* Hands the value to the innermost expression. */
static enum step receive(struct evaluator *evaluator) {
    struct activation *activation = innermost(evaluator);
    struct value value = evaluator->value;
    switch (activation->work) {
    case WORK_START: /* it asks for no value */
        break;
    case WORK_BODY:
        if (core_discard(evaluator->context, activation->at, value) != ISTLE_OK) {
            return STEP_FAULT;
        }
        return start_body(evaluator, activation->at->rest);
    case WORK_DEFINE:
        if (value.type == ISTLE_FUNCTION && value.as.function->name == NULL) {
            value.as.function->name = activation->at->first.as.list->rest->first.as.symbol;
        }
        core_define(activation->at->first.as.list->rest->first.as.symbol, core_retain(value));
        return give(evaluator, value);
    case WORK_LET:
        /* Each name has a frame of its own, made after its value, which cannot keep it. */
        activation->scope = core_frame_new(activation->scope, 1);
        activation->scope->slots[0] = value;
        activation->next = activation->next->rest->rest;
        return bind_names(evaluator);
    case WORK_IF:
        return choose(evaluator, value);
    case WORK_TRY:
        return finish_try(evaluator, value);
    case WORK_CALL:
    case WORK_AGAIN:
    case WORK_VECTOR:
    case WORK_TEMPLATE:
        return keep(evaluator, value);
    }
    return STEP_FAULT;
}

static enum step start_list(struct evaluator *evaluator, const struct node *list) {
    istle_context *context = evaluator->context;
    enum special_form special =
        list->first.type == ISTLE_SYMBOL ? list->first.as.symbol->special : NOT_SPECIAL;
    switch (special) {
    case SPECIAL_DEFINE:
        return start_define(evaluator, list->rest);
    case SPECIAL_FN: {
        struct value function;
        if (make_function(context, "fn", list->rest, innermost(evaluator)->scope, &function) !=
            ISTLE_OK) {
            return STEP_FAULT;
        }
        return give(evaluator, function);
    }
    case SPECIAL_LET:
        return start_let(evaluator, list->rest);
    case SPECIAL_LOOP:
        return start_loop(evaluator, list->rest);
    case SPECIAL_AGAIN:
        return start_again(evaluator, list->rest);
    case SPECIAL_IF:
        return start_if(evaluator, list->rest);
    case SPECIAL_DO:
        return start_body(evaluator, list->rest);
    case SPECIAL_QUOTE:
        return start_quote(evaluator, list->rest);
    case SPECIAL_TRY:
        return start_try(evaluator, list->rest);
    case SPECIAL_MACRO:
        core_fault(context, "macro: only allowed as the value of define");
        return STEP_FAULT;
    case SPECIAL_TEMPLATE:
        return start_template(evaluator, list->rest);
    case SPECIAL_FILL:
    case SPECIAL_FILL_ALL:
        core_fault(context, "%s: only allowed inside template", list->first.as.symbol->name);
        return STEP_FAULT;
    case SPECIAL_USE:
    case SPECIAL_EXPORT:
        core_fault(context, "%s: only allowed at the top level", list->first.as.symbol->name);
        return STEP_FAULT;
    case NOT_SPECIAL:
        break;
    }
    return start_call(evaluator, list);
}

static enum step start(struct evaluator *evaluator) {
    const struct activation *activation = innermost(evaluator);
    struct value form = activation->at->first;
    if (is_name(form)) {
        struct value value;
        if (look_up(evaluator->context, form, activation->scope, &value) != ISTLE_OK) {
            return STEP_FAULT;
        }
        return give(evaluator, value);
    }
    if (form.type == ISTLE_VECTOR) {
        return start_vector(evaluator, form.as.vector);
    }
    if (form.type != ISTLE_LIST || form.as.list == NULL) {
        return give(evaluator, core_retain(form));
    }
    return start_list(evaluator, form.as.list);
}

void core_step(istle_context *context, struct fiber *fiber) {
    struct evaluator evaluator = {.context = context, .fiber = fiber, .value = core_nil()};
    enum step step = STEP_RETURN; /* a fiber with nothing to do gives nil */
    if (fiber->activation_count > 0) {
        /* It is either new or paused in a call. */
        step = innermost(&evaluator)->work == WORK_START ? STEP_START : STEP_CALL;
    }
    for (;;) {
        switch (step) {
        case STEP_START:
            step = start(&evaluator);
            break;
        case STEP_VALUE:
            step = receive(&evaluator);
            break;
        case STEP_CALL:
            step = call(&evaluator);
            break;
        case STEP_RETURN:
            if (fiber->activation_count > 0) {
                pop(fiber);
            }
            if (fiber->activation_count == 0) {
                fiber->result = evaluator.value;
                fiber->state = FIBER_ENDED;
                return;
            }
            step = STEP_VALUE;
            break;
        case STEP_PAUSE:
            return;
        case STEP_FAULT:
            trace_callers(context, fiber);
            core_unwind(context, fiber);
            fiber->state = FIBER_FAULTED;
            return;
        }
    }
}

istle_status core_apply_macro(istle_context *context, const struct node *call,
                              struct position position, struct value *result) {
    const struct symbol *name = call->first.as.symbol;
    if (core_check_argument_count(context, name->name, ": ", name->global.as.function,
                                  list_length(call->rest)) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct fiber *fiber = core_fiber_new(context);
    fiber->origin.position = position;
    core_prepare_call(fiber, core_retain(name->global));
    fiber->activations[0].next = call->rest;
    for (const struct node *node = call->rest; node != NULL; node = node->rest) {
        core_prepare_argument(fiber, core_retain(node->first));
    }
    return core_fiber_run(context, fiber, "macro expansion", result);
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
