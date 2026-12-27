#include "internal.h"

#include <string.h>

/*
 * What the machine (ADR-033) and the tree walker that is its oracle share: the stacks of a fiber,
 * the checks of special forms, names, calls and the trace of a fault.
 */

size_t core_list_length(const struct node *list) {
    size_t length = 0;
    for (; list != NULL; list = list->rest) {
        length++;
    }
    return length;
}

int core_shown_length(const struct symbol *name) { return (int)strcspn(name->name, "."); }

istle_status core_look_up(istle_context *context, struct value name, const struct frame *scope,
                          struct value *result) {
    if (name.depth != 0) {
        for (uint16_t depth = name.depth; depth > 1; depth--) {
            scope = scope->parent;
        }
        *result = core_retain(scope->slots[name.slot]);
        return ISTLE_OK;
    }
    const struct symbol *symbol = name.as.symbol;
    if (symbol->special != NOT_SPECIAL) {
        return core_fault(context, "%s is a special form, not a value", symbol->name);
    }
    if (core_define_pending(context, symbol) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!symbol->defined && symbol->known && context->checker != NULL) {
        return core_fault_unknown_value(context, symbol);
    }
    if (!symbol->defined) {
        return core_fault(context, "undefined name: %.*s", core_shown_length(symbol), symbol->name);
    }
    if (symbol->macro) {
        return core_fault(context, "%.*s is a macro, not a value", core_shown_length(symbol),
                          symbol->name);
    }
    *result = core_retain(symbol->global);
    return ISTLE_OK;
}

istle_status core_check_name(istle_context *context, struct value name) {
    if (name.type != ISTLE_SYMBOL) {
        /* Right patterns are gone by now, except where only a name is allowed. */
        if (core_is_pattern(name) && core_check_pattern(context, name) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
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

istle_status core_check_parameters(istle_context *context, const char *form,
                                   const struct node *parameters) {
    if (core_check_parameter_patterns(context, form, parameters) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (const struct node *node = parameters; node != NULL; node = node->rest) {
        struct value name = parameter_name(context, node->first);
        if (core_check_name(context, name) != ISTLE_OK) {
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

bool core_has_bindings(const struct node *operands) {
    return operands != NULL && operands->first.type == ISTLE_LIST &&
           core_list_length(operands->first.as.list) % 2 == 0;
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
istle_status core_check_loop(istle_context *context, const struct node *operands) {
    if (!core_has_bindings(operands)) {
        return core_fault(context, "loop: expected a list of names and values");
    }
    const struct node *bindings = operands->first.as.list;
    return check_again_in_bindings(context, bindings, SIZE_MAX) == ISTLE_OK
               ? check_again_in_body(context, operands->rest, true, core_list_length(bindings) / 2)
               : ISTLE_FAULT;
}

/*
 * Checks that again is only in tail position of the loop around it, outside any function, and with
 * a value for each name. The count is that of the names, or SIZE_MAX outside the body of a loop.
 */
static istle_status check_again(istle_context *context, const struct node *at, bool tail,
                                size_t count) {
    struct value form = at->first;
    if (form.type == ISTLE_VECTOR) {
        struct node *items = core_vector_to_list(context, form.as.vector);
        istle_status status = check_again_in_body(context, items, false, count);
        core_release_object(context, items);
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
    case SPECIAL_UNQUOTE:
    case SPECIAL_UNQUOTE_SPLICING:
    case SPECIAL_MACRO:
    case SPECIAL_MATCH: /* a wrong one, as expansion takes out the others */
        break;          /* not code that runs here */
    case SPECIAL_AGAIN:
        if (!tail || count == SIZE_MAX) {
            status = core_fault(context, "again: only allowed in tail position of loop");
        } else if (core_list_length(operands) != count) {
            status = core_fault(context, "again: expected %zu value%s, got %zu", count,
                                count == 1 ? "" : "s", core_list_length(operands));
        } else {
            status = check_again_in_body(context, operands, false, count);
        }
        break;
    case SPECIAL_LOOP:
        status = core_check_loop(context, operands);
        break;
    case SPECIAL_FUNCTION: /* its body runs in a call, which again cannot leave */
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
        if (core_has_bindings(operands)) {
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

/* --- Stacks --- */

void core_drop_values(struct fiber *fiber, size_t base) {
    while (fiber->value_count > base) {
        core_release(fiber->context, fiber->values[--fiber->value_count]);
    }
}

void core_push(struct fiber *fiber, enum work work, enum place place, const struct node *at,
               struct frame *scope) {
    if (fiber->activation_count == fiber->activation_capacity) {
        istle_context *context = fiber->context;
        fiber->activations =
            core_make_counted_room(context, fiber->activations, fiber->activation_count,
                                   &fiber->activation_capacity, sizeof fiber->activations[0]);
    }
    fiber->activations[fiber->activation_count++] = (struct activation){
        .work = work, .place = place, .at = at, .scope = scope, .base = fiber->value_count};
}

void core_pop(struct fiber *fiber) {
    struct activation activation = fiber->activations[--fiber->activation_count];
    bool stacked = activation.code != NULL && activation.code->stacked;
    if (activation.running == NULL) { /* a function keeps its code */
        core_release_object(fiber->context, activation.code);
    }
    if (!stacked) { /* otherwise the values of the fiber hold the function, and it its scope */
        core_release_object(fiber->context, activation.scope);
        core_release_object(fiber->context, activation.running);
    }
    core_release_object(fiber->context, activation.loop_scope);
}

void core_prepare_expression(struct fiber *fiber, const struct node *at) {
    core_push(fiber, WORK_START, TOP_LEVEL, at, NULL);
}

void core_prepare_call(struct fiber *fiber, struct value function) {
    if (fiber->activation_count == 0) {
        core_push(fiber, WORK_CALL, TOP_LEVEL, &fiber->origin, NULL);
    }
    core_keep_value(fiber, function);
}

void core_prepare_argument(struct fiber *fiber, struct value argument) {
    core_keep_value(fiber, argument);
}

/* --- Positions and traces --- */

struct position core_position_of(const struct activation *activation) {
    struct position position = activation->code != NULL
                                   ? activation->code->positions[activation->place_in_code]
                                   : activation->at->position;
    return position.source == NULL ? activation->caller : position;
}

struct position core_fiber_position(const struct fiber *fiber) {
    struct position position = {0};
    for (size_t i = fiber->activation_count; i > 0 && position.source == NULL; i--) {
        position = core_position_of(&fiber->activations[i - 1]);
    }
    return position;
}

/* While the call is where the one below is, that one still tells it. */
void core_replace_position(struct activation *activation, struct position call) {
    if (activation->running != NULL && !activation->called_below &&
        activation->call.source != NULL && activation->call.source != call.source) {
        activation->entry = activation->call;
    }
    activation->call = call;
}

/* Of the call of the function that an activation runs. */
static struct position call_of(const struct fiber *fiber, size_t index) {
    const struct activation *activation = &fiber->activations[index];
    struct position position = activation->call;
    for (size_t i = index; activation->called_below && i > 0 && position.source == NULL; i--) {
        position = core_position_of(&fiber->activations[i - 1]);
    }
    return position;
}

/* Whether a fault lists the call of the function that an activation runs. */
static bool is_traced(const struct fiber *fiber, size_t index) {
    const struct function *function = fiber->activations[index].running;
    return function != NULL && function->body != NULL && function->body->position.source != NULL &&
           call_of(fiber, index).source != NULL;
}

static void trace_caller(istle_context *context, const struct fiber *fiber, size_t index) {
    const struct symbol *name = fiber->activations[index].running->name;
    const char *shown = name == NULL ? "function" : name->name;
    struct position call = call_of(fiber, index);
    core_extend_fault(context, "%s\n  in %.*s, called at %s:%lu:%lu", context->fault,
                      (int)strcspn(shown, "."), /* without the number of a unique name */
                      shown, call.source->name, (unsigned long)call.line,
                      (unsigned long)call.column);
}

/*
 * Points a fault that a module gave on purpose to the call that came from outside the module, if
 * one is in progress (ADR-041). Returns how many activations are outside that call.
 */
static size_t locate_at_caller(istle_context *context, const struct fiber *fiber) {
    size_t count = fiber->activation_count;
    if (count == 0) {
        return count;
    }
    const struct activation *innermost = &fiber->activations[count - 1];
    const struct symbol *source =
        (innermost->code != NULL ? innermost->code->positions[innermost->place_in_code]
                                 : innermost->at->position)
            .source;
    /* Code of a library has no source, and its faults already point to who called it. */
    if (source == NULL || !core_is_module(context, source)) {
        return count;
    }
    for (size_t i = count; i > 0; i--) {
        const struct activation *activation = &fiber->activations[i - 1];
        if (activation->running == NULL) {
            continue;
        }
        /* A tail call inside the module leaves its caller only in the activation below. */
        const struct position calls[] = {
            call_of(fiber, i - 1),
            activation->entry,
            i > 1 ? core_position_of(&fiber->activations[i - 2]) : (struct position){0},
        };
        for (size_t j = 0; j < sizeof calls / sizeof calls[0]; j++) {
            if (calls[j].source != NULL && calls[j].source != source) {
                core_locate_fault(context, calls[j]);
                return i - 1;
            }
        }
    }
    return count;
}

/*
 * Adds to the message of the fault a line for each call of a function that is still in progress,
 * from the innermost one outwards, without those that a tail call replaced (ADR-012). A long list
 * keeps only its ends.
 */
void core_trace_callers(istle_context *context, const struct fiber *fiber) {
    if (context->fault == NULL) {
        return;
    }
    size_t activation_count = context->fault_at_caller && !context->fault_located
                                  ? locate_at_caller(context, fiber)
                                  : fiber->activation_count;
    core_locate_fault(context, core_fiber_position(fiber));
    if (context->fault_length == 0) { /* a macro may have added the calls inside it already */
        context->fault_length = strlen(context->fault);
    }
    size_t count = 0;
    for (size_t i = 0; i < activation_count; i++) {
        count += is_traced(fiber, i);
    }
    size_t seen = 0;
    for (size_t i = activation_count; i > 0; i--) {
        if (!is_traced(fiber, i - 1)) {
            continue;
        }
        seen++;
        if (count <= CORE_MAX_TRACED_CALLS || seen <= CORE_MAX_TRACED_CALLS / 2 ||
            seen > count - CORE_MAX_TRACED_CALLS / 2) {
            trace_caller(context, fiber, i - 1);
        } else if (seen == CORE_MAX_TRACED_CALLS / 2 + 1) {
            core_extend_fault(context, "%s\n  ... %zu more", context->fault,
                              count - CORE_MAX_TRACED_CALLS);
        }
    }
}

void core_unwind(istle_context *context, struct fiber *fiber) {
    if (context->debug != NULL) {
        core_debug_fiber_end(context, fiber);
    }
    core_locate_fault(context, core_fiber_position(fiber));
    while (fiber->activation_count > 0) {
        core_pop(fiber);
    }
    core_drop_values(fiber, 0); /* last, as they keep some of the code alive */
}

/* --- Calls --- */

istle_status core_check_argument_count(istle_context *context, const char *subject,
                                       const char *separator, const struct function *function,
                                       size_t count) {
    if (function->native != NULL || function->core != NULL) {
        return ISTLE_OK; /* those are checked when the call runs */
    }
    bool more = function->rest_parameter; /* whether a rest parameter takes any others */
    size_t expected = function->parameter_count - (more ? 1 : 0);
    if (count == expected || (more && count > expected)) {
        return ISTLE_OK;
    }
    return core_fault(context, "%.*s%sexpected %s%zu argument%s, got %zu",
                      (int)strcspn(subject, "."), subject, separator, more ? "at least " : "",
                      expected, expected == 1 ? "" : "s", count);
}

istle_status core_fault_count(istle_context *context, const struct function *function) {
    return core_fault(context, "%s", function->arguments->fault);
}

istle_status core_check_call(istle_context *context, struct value function,
                             const struct symbol *name, size_t count) {
    if (function.type != ISTLE_FUNCTION) {
        return core_fault(context, "cannot call %s", core_type_name(function.type));
    }
    if (function.as.function->native != NULL || function.as.function->core != NULL) {
        return ISTLE_OK; /* those are checked when the call runs */
    }
    return core_check_argument_count(context, name != NULL ? name->name : "",
                                     name != NULL ? ": " : "", function.as.function, count);
}

struct frame *core_bind_arguments(struct fiber *fiber, const struct function *function, size_t base,
                                  const struct node *code) {
    core_retain_object(function->scope);
    struct frame *scope =
        core_frame_new(fiber->context, function->scope, function->parameter_count);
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
            core_drop_values(fiber, next);
        } else {
            struct node *others = NULL;
            while (fiber->value_count > next) {
                others = core_node_new(fiber->context, fiber->values[--fiber->value_count], others);
            }
            argument = core_list(others);
        }
        scope->slots[slot++] = argument;
    }
    fiber->value_count = base;
    return scope;
}

void core_step(istle_context *context, struct fiber *fiber) {
#ifdef CORE_ORACLE
    if (context->tree_walker) {
        core_tree_step(context, fiber);
        return;
    }
#endif
    if (context->debug != NULL) {
        core_machine_debugged_step(context, fiber);
        if (fiber->state == FIBER_ENDED) {
            core_debug_fiber_end(context, fiber);
        }
        return;
    }
    if (context->profile != NULL) {
        core_machine_profiled_step(context, fiber);
        return;
    }
    core_machine_step(context, fiber);
}

istle_status core_apply_macro(istle_context *context, const struct node *call,
                              struct position position, struct value *result) {
    const struct symbol *name = call->first.as.symbol;
    if (core_check_argument_count(context, name->name, ": ", name->global.as.function,
                                  core_list_length(call->rest)) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct fiber *fiber = core_fiber_new(context);
    fiber->origin.position = position;
    fiber->expands = true;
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
        core_tell_fault(context);
    }
    core_release(context, value);
    return status;
}
