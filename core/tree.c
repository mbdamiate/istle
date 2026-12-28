#include "internal.h"

#ifdef CORE_ORACLE

#include <string.h>

/*
 * The tree walker (ADR-016), which the machine replaced and which stays as its oracle, only in the
 * builds of the tests (ADR-033). It walks the code without recursion: what is in progress is in the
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

/* --- Stacks --- */

static struct activation *innermost(const struct evaluator *evaluator) {
    return &evaluator->fiber->activations[evaluator->fiber->activation_count - 1];
}

/* The activation no longer runs the body of a loop in tail position. */
static void leave_loop(istle_context *context, struct activation *activation) {
    core_release_object(context, activation->loop_scope);
    activation->loop = NULL;
    activation->loop_scope = NULL;
}

/* Puts another expression in the place of the current one, which still has to be alive. */
static void replace(struct activation *activation, const struct node *at) {
    activation->caller = core_position_of(activation);
    activation->at = at;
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
    if (form.type == ISTLE_SYMBOL) {
        status = core_look_up(evaluator->context, form, activation->scope, &evaluator->value);
    } else if (form.type != ISTLE_VECTOR && (form.type != ISTLE_LIST || form.as.list == NULL)) {
        evaluator->value = core_retain(form);
    } else if (evaluator->fiber->activation_count >= evaluator->context->nesting_limit) {
        status = core_fault_limit(evaluator->context, ISTLE_LIMIT_NESTING);
    } else {
        core_retain_object(activation->scope);
        core_push(evaluator->fiber, WORK_START, activation->place, at, activation->scope);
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

/* Makes the function of a function form or of a macro. */
static istle_status make_function(istle_context *context, const char *form,
                                  const struct node *operands, struct frame *scope,
                                  struct value *result) {
    if (operands == NULL || operands->first.type != ISTLE_LIST) {
        return core_fault(context, "%s: expected a list of parameters", form);
    }
    struct node *parameters = operands->first.as.list;
    if (core_check_parameters(context, form, parameters) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    core_retain_object(parameters);
    core_retain_object(operands->rest);
    core_retain_object(scope);
    struct function *function = core_function_new(context, NULL, parameters, operands->rest, scope);
    for (const struct node *node = parameters; node != NULL; node = node->rest) {
        function->rest_parameter = core_is_rest_parameter(context, node->first);
    }
    *result = core_function(function);
    return ISTLE_OK;
}

static enum step start_define(struct evaluator *evaluator, const struct node *operands) {
    istle_context *context = evaluator->context;
    struct activation *activation = innermost(evaluator);
    size_t count = core_list_length(operands);
    if (count != 2 && count != 3) {
        core_fault(context, "define: expected a name and a value");
        return STEP_FAULT;
    }
    if (activation->place != TOP_LEVEL) {
        core_fault(context, "define: only allowed outside function and let");
        return STEP_FAULT;
    }
    if (core_check_define(context, operands) != ISTLE_OK) {
        return STEP_FAULT;
    }
    if (core_check_definition(context, operands->first.as.symbol) != ISTLE_OK) {
        return STEP_FAULT;
    }
    if (context->declared != NULL) { /* in the init function of a library */
        core_share(context, operands->first.as.symbol);
    }
    const struct node *given = core_defined_value(operands);
    struct value value = given->first;
    if (core_special(value) == SPECIAL_MACRO) {
        struct value function = {0};
        if (make_function(context, "macro", value.as.list->rest, activation->scope, &function) !=
            ISTLE_OK) {
            return STEP_FAULT;
        }
        core_define_macro(context, operands->first.as.symbol, function);
        core_document(context, operands->first.as.symbol,
                      core_defined_documentation(context, operands));
        return give(evaluator, core_nil());
    }
    activation->work = WORK_DEFINE;
    return ask(evaluator, given);
}

/*
 * Gives the names of a loop, each in a frame of its own while they were bound, a single frame, as
 * again does for each turn (ADR-032).
 */
static void join_loop_names(istle_context *context, struct activation *activation) {
    size_t count = core_list_length(activation->at->first.as.list->rest->first.as.list) / 2;
    core_retain_object(activation->loop_scope);
    struct frame *joined = core_frame_new(context, activation->loop_scope, count);
    const struct frame *bound = activation->scope;
    for (size_t i = count; i > 0; i--, bound = bound->parent) {
        joined->slots[i - 1] = core_retain(bound->slots[0]);
    }
    core_release_object(context, activation->scope);
    activation->scope = joined;
}

/* Goes on from the binding that comes next. */
static enum step bind_names(struct evaluator *evaluator) {
    struct activation *activation = innermost(evaluator);
    if (activation->next == NULL) {
        if (activation->loop == activation->at) {
            join_loop_names(evaluator->context, activation);
        }
        return start_body(evaluator, activation->at->first.as.list->rest->rest);
    }
    if (core_check_name(evaluator->context, activation->next->first) != ISTLE_OK) {
        return STEP_FAULT;
    }
    return ask(evaluator, activation->next->rest);
}

static enum step start_let(struct evaluator *evaluator, const struct node *operands) {
    if (!core_has_bindings(operands)) {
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

/* Binds the names as let does, and keeps the loop for again. */
static enum step start_loop(struct evaluator *evaluator, const struct node *operands) {
    if (core_check_loop(evaluator->context, operands) != ISTLE_OK) {
        return STEP_FAULT;
    }
    struct activation *activation = innermost(evaluator);
    leave_loop(evaluator->context, activation);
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
    size_t count = core_list_length(operands);
    if (count != 2 && count != 3) {
        core_fault(evaluator->context, "if: expected a condition and one or two expressions");
        return STEP_FAULT;
    }
    innermost(evaluator)->work = WORK_IF;
    return ask(evaluator, operands);
}

static enum step start_quote(struct evaluator *evaluator, const struct node *operands) {
    if (core_list_length(operands) != 1) {
        core_fault(evaluator->context, "quote: expected one form");
        return STEP_FAULT;
    }
    return give(evaluator, core_retain(operands->first));
}

static enum step start_try(struct evaluator *evaluator, const struct node *operands) {
    if (core_list_length(operands) != 1) {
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
    struct vector *vector = core_vector_new(fiber->context);
    for (size_t i = first; i < fiber->value_count; i++) {
        vector = core_vector_append(fiber->context, vector, fiber->values[i]);
    }
    fiber->value_count = first;
    core_drop_values(fiber, first - 1);
    return give(evaluator, core_vector(vector));
}

static enum step finish_template(struct evaluator *evaluator) {
    const struct activation *activation = innermost(evaluator);
    struct value form = activation->at->first.as.list->rest->first;
    struct value result;
    istle_status status = core_fill_template(
        evaluator->context, form, evaluator->fiber->values + activation->base + 1, &result);
    core_drop_values(evaluator->fiber, activation->base);
    return status == ISTLE_OK ? give(evaluator, result) : STEP_FAULT;
}

/* Gives the names of the loop their new values, and starts its body again. */
static enum step finish_again(struct evaluator *evaluator) {
    if (core_spend(evaluator->context, 1, 0) != ISTLE_OK) {
        return STEP_FAULT;
    }
    struct fiber *fiber = evaluator->fiber;
    struct activation *activation = innermost(evaluator);
    const struct node *loop = activation->loop->first.as.list;
    core_retain_object(activation->loop_scope);
    size_t count = fiber->value_count - activation->base;
    struct frame *scope = core_frame_new(fiber->context, activation->loop_scope, count);
    if (count > 0) { /* the fiber may have no room for values yet, which memcpy never accepts */
        memcpy(scope->slots, fiber->values + activation->base, count * sizeof scope->slots[0]);
    }
    fiber->value_count = activation->base;
    core_release_object(fiber->context, activation->scope);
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
    struct node *items = core_vector_to_list(evaluator->context, form);
    core_keep_value(evaluator->fiber, core_list(items));
    return start_all(evaluator, WORK_VECTOR, items);
}

/* Here the first value is the list of expressions in the gaps. */
static enum step start_template(struct evaluator *evaluator, const struct node *operands) {
    if (core_list_length(operands) != 1) {
        core_fault(evaluator->context, "template: expected one form");
        return STEP_FAULT;
    }
    struct node *gaps;
    if (core_template_gaps(evaluator->context, operands->first, &gaps) != ISTLE_OK) {
        return STEP_FAULT;
    }
    core_keep_value(evaluator->fiber, core_list(gaps));
    return start_all(evaluator, WORK_TEMPLATE, gaps);
}

/* Here the first value is the function. */
static enum step start_call(struct evaluator *evaluator, const struct node *call) {
    if (call->first.type == ISTLE_SYMBOL && call->first.depth == 0 &&
        core_define_pending(evaluator->context, call->first.as.symbol) != ISTLE_OK) {
        core_locate_fault(evaluator->context, call->position);
        return STEP_FAULT;
    }
    if (call->first.type == ISTLE_SYMBOL && call->first.depth == 0 &&
        call->first.as.symbol->macro) {
        core_fault(evaluator->context,
                   "%s is a macro, and was not defined before the whole expression",
                   call->first.as.symbol->name);
        return STEP_FAULT;
    }
    return start_all(evaluator, WORK_CALL, call);
}

/*
 * Calls a function of the core or of a library, in a scope of its own (ADR-010). If it pauses the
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
    core_release(context, fiber->values[base]);
    fiber->value_count = base;
    istle_value handle = istle_nil(context);
    core_clear_fault(context);
    enum step step = STEP_PAUSE;
    istle_status status = native(context, count, arguments, &handle);
    core_count_steps(context, 1);
    if (status == ISTLE_OK && fiber->state == FIBER_RUNNING) {
        status = core_spend(context, 0, 0);
    }
    if (status != ISTLE_OK) {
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
    core_release(context, fiber->values[base]);
    fiber->value_count = base;
    struct value result = core_nil();
    istle_status status = function(context, count, arguments, &result);
    core_count_steps(context, 1);
    for (size_t i = 0; i < count; i++) {
        core_release(context, arguments[i]);
    }
    if (arguments != few) {
        istle_free(arguments);
    }
    if (status == ISTLE_OK && fiber->state == FIBER_RUNNING) {
        status = core_spend(context, 0, 0);
    }
    if (status != ISTLE_OK) {
        core_release(context, result);
        if (context->fault == NULL) {
            core_fault(context, "function faulted without a message");
        }
        if (fiber->state != FIBER_RUNNING) {
            core_cancel_pause(context, fiber);
        }
        return STEP_FAULT;
    }
    if (fiber->state != FIBER_RUNNING) {
        core_release(context, result);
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
    if ((function->core != NULL || function->native != NULL) &&
        !core_accepts(function, fiber->value_count - base - 1)) {
        core_fault_count(evaluator->context, function);
        return STEP_FAULT;
    }
    if (function->core != NULL) {
        return call_core(evaluator, function->core, base);
    }
    if (function->native != NULL) {
        return call_native(evaluator, function->native, base);
    }
    if (core_spend(evaluator->context, 1, 0) != ISTLE_OK) {
        return STEP_FAULT;
    }
    struct frame *scope = core_bind_arguments(fiber, function, base + 1, activation->next);
    fiber->value_count = base;
    leave_loop(evaluator->context, activation);
    struct frame *previous_scope = activation->scope;
    struct function *previous_running = activation->running;
    core_replace_position(activation, core_fiber_position(fiber));
    activation->scope = scope;
    activation->running = function;
    activation->place = INSIDE_FUNCTION;
    enum step step = start_body(evaluator, function->body);
    core_release_object(fiber->context, previous_scope);
    core_release_object(fiber->context, previous_running);
    return step;
}

/* --- Values --- */

/* Leaves the function being run with an error. */
static enum step leave_function(struct evaluator *evaluator, struct value error) {
    struct fiber *fiber = evaluator->fiber;
    while (innermost(evaluator)->running == NULL) {
        core_pop(fiber);
    }
    core_drop_values(fiber, innermost(evaluator)->base);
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
    core_release(evaluator->context, value);
    return STEP_FAULT;
}

static enum step choose(struct evaluator *evaluator, struct value condition) {
    struct activation *activation = innermost(evaluator);
    const struct node *branches = activation->at->first.as.list->rest->rest;
    const struct node *branch = core_is_true(condition) ? branches : branches->rest;
    core_release(evaluator->context, condition);
    if (branch == NULL) {
        return give(evaluator, core_nil());
    }
    replace(activation, branch);
    return STEP_START;
}

/* Keeps the value and goes on to the next expression. */
static enum step keep(struct evaluator *evaluator, struct value value) {
    struct activation *activation = innermost(evaluator);
    core_keep_value(evaluator->fiber, value);
    if (activation->work == WORK_CALL && evaluator->fiber->value_count == activation->base + 1) {
        const struct node *call = activation->next;
        const struct symbol *name = call->first.type == ISTLE_SYMBOL ? call->first.as.symbol : NULL;
        if (core_check_call(evaluator->context, value, name, core_list_length(call->rest)) !=
            ISTLE_OK) {
            return STEP_FAULT;
        }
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
    case WORK_DEFINE: {
        const struct node *operands = activation->at->first.as.list->rest;
        struct symbol *symbol = operands->first.as.symbol;
        if (value.type == ISTLE_FUNCTION && value.as.function->name == NULL) {
            value.as.function->name = symbol;
        }
        core_define(evaluator->context, symbol, core_retain(value));
        core_document(evaluator->context, symbol,
                      core_defined_documentation(evaluator->context, operands));
        return give(evaluator, value);
    }
    case WORK_LET:
        /* Each name has a frame of its own, made after its value, which cannot keep it. */
        activation->scope = core_frame_new(evaluator->context, activation->scope, 1);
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
    case SPECIAL_FUNCTION: {
        struct value function;
        if (make_function(context, "function", list->rest, innermost(evaluator)->scope,
                          &function) != ISTLE_OK) {
            return STEP_FAULT;
        }
        return give(evaluator, function);
    }
    case SPECIAL_LET:
        return start_let(evaluator, list->rest);
    case SPECIAL_LOOP:
        return start_loop(evaluator, list->rest);
    case SPECIAL_MATCH: /* a wrong one, as expansion takes out the others */
        core_check_match(context, list->rest);
        return STEP_FAULT;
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
    case SPECIAL_UNQUOTE:
    case SPECIAL_UNQUOTE_SPLICING:
        core_fault(context, "%s: only allowed inside template", list->first.as.symbol->name);
        return STEP_FAULT;
    case SPECIAL_USE:
    case SPECIAL_EXPORT:
        core_fault(context, "%s: only allowed at the top level", list->first.as.symbol->name);
        return STEP_FAULT;
    case SPECIAL_DOCUMENTATION: {
        struct value text;
        if (core_check_documentation(context, list->rest) != ISTLE_OK ||
            core_documentation(context, list->rest->first.as.symbol, &text) != ISTLE_OK) {
            return STEP_FAULT;
        }
        return give(evaluator, text);
    }
    case SPECIAL_SOURCE_PATH:
        core_fault_source_path(context, list->rest);
        return STEP_FAULT;
    case NOT_SPECIAL:
        break;
    }
    return start_call(evaluator, list);
}

static enum step start(struct evaluator *evaluator) {
    const struct activation *activation = innermost(evaluator);
    struct value form = activation->at->first;
    if (form.type == ISTLE_SYMBOL) {
        struct value value;
        if (core_look_up(evaluator->context, form, activation->scope, &value) != ISTLE_OK) {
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

void core_tree_step(istle_context *context, struct fiber *fiber) {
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
                core_pop(fiber);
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
            core_trace_callers(context, fiber);
            core_unwind(context, fiber);
            fiber->state = FIBER_FAULTED;
            return;
        }
    }
}

#endif
