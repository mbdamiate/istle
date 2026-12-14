#include "internal.h"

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
    bool top_level;           /* outside any fn or let */
};

enum step {
    STEP_FAILED,
    STEP_DONE, /* the result is set */
    STEP_AGAIN /* the activation moved on to another expression */
};

static istle_status evaluate(istle_context *context, const struct node *at, struct frame *scope,
                             bool top_level, struct value *result);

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

static istle_status look_up(istle_context *context, const struct symbol *name,
                            const struct frame *scope, struct value *result) {
    for (; scope != NULL; scope = scope->parent) {
        if (scope->name == name) {
            *result = core_retain(scope->value);
            return ISTLE_OK;
        }
    }
    if (name->special != NOT_SPECIAL) {
        return core_fail(context, "%s is a special form, not a value", name->name);
    }
    if (!name->defined) {
        return core_fail(context, "undefined name: %s", name->name);
    }
    *result = core_retain(name->global);
    return ISTLE_OK;
}

static istle_status check_name(istle_context *context, struct value name) {
    if (name.type != ISTLE_SYMBOL) {
        return core_fail(context, "expected a name, got %s", core_type_name(name.type));
    }
    if (name.as.symbol->special != NOT_SPECIAL) {
        return core_fail(context, "%s is a special form and cannot be redefined",
                         name.as.symbol->name);
    }
    return ISTLE_OK;
}

/* Evaluates all but the last expression, which is left to the activation. */
static enum step step_body(istle_context *context, struct activation *activation,
                           const struct node *body, struct value *result) {
    if (body == NULL) {
        *result = core_nil();
        return STEP_DONE;
    }
    /* Moves on before anything can fail: after a call, the previous expression may be gone. */
    for (activation->at = body; body->rest != NULL; body = body->rest, activation->at = body) {
        struct value ignored;
        if (evaluate(context, body, activation->scope, activation->top_level, &ignored) !=
            ISTLE_OK) {
            return STEP_FAILED;
        }
        core_release(ignored);
    }
    return STEP_AGAIN;
}

static enum step step_define(istle_context *context, struct activation *activation,
                             const struct node *operands, struct value *result) {
    if (list_length(operands) != 2) {
        core_fail(context, "define: expected a name and a value");
        return STEP_FAILED;
    }
    if (!activation->top_level) {
        core_fail(context, "define: only allowed outside fn and let");
        return STEP_FAILED;
    }
    if (check_name(context, operands->first) != ISTLE_OK ||
        evaluate(context, operands->rest, activation->scope, activation->top_level, result) !=
            ISTLE_OK) {
        return STEP_FAILED;
    }
    core_define(operands->first.as.symbol, core_retain(*result));
    return STEP_DONE;
}

static enum step step_fn(istle_context *context, struct activation *activation,
                         const struct node *operands, struct value *result) {
    if (operands == NULL || operands->first.type != ISTLE_LIST) {
        core_fail(context, "fn: expected a list of parameters");
        return STEP_FAILED;
    }
    struct node *parameters = operands->first.as.list;
    for (const struct node *node = parameters; node != NULL; node = node->rest) {
        if (check_name(context, node->first) != ISTLE_OK) {
            return STEP_FAILED;
        }
        for (const struct node *other = parameters; other != node; other = other->rest) {
            if (other->first.as.symbol == node->first.as.symbol) {
                core_fail(context, "fn: repeated parameter: %s", node->first.as.symbol->name);
                return STEP_FAILED;
            }
        }
    }
    core_retain_object(parameters);
    core_retain_object(operands->rest);
    core_retain_object(activation->scope);
    *result = (struct value){
        .type = ISTLE_FUNCTION,
        .as.function = core_function_new(NULL, parameters, operands->rest, activation->scope)};
    return STEP_DONE;
}

static enum step step_let(istle_context *context, struct activation *activation,
                          const struct node *operands, struct value *result) {
    if (operands == NULL || operands->first.type != ISTLE_LIST ||
        list_length(operands->first.as.list) % 2 != 0) {
        core_fail(context, "let: expected a list of names and values");
        return STEP_FAILED;
    }
    activation->top_level = false;
    for (const struct node *name = operands->first.as.list; name != NULL; name = name->rest->rest) {
        struct value value;
        if (check_name(context, name->first) != ISTLE_OK ||
            evaluate(context, name->rest, activation->scope, false, &value) != ISTLE_OK) {
            return STEP_FAILED;
        }
        activation->scope = core_frame_new(activation->scope, name->first.as.symbol, value);
    }
    return step_body(context, activation, operands->rest, result);
}

static enum step step_if(istle_context *context, struct activation *activation,
                         const struct node *operands, struct value *result) {
    size_t count = list_length(operands);
    if (count != 2 && count != 3) {
        core_fail(context, "if: expected a condition and one or two expressions");
        return STEP_FAILED;
    }
    struct value condition;
    if (evaluate(context, operands, activation->scope, activation->top_level, &condition) !=
        ISTLE_OK) {
        return STEP_FAILED;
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
        core_fail(context, "quote: expected one form");
        return STEP_FAILED;
    }
    *result = core_retain(operands->first);
    return STEP_DONE;
}

/* Calls a function of the core or of a plugin, in a scope of its own (ADR-010). */
static istle_status call_native(istle_context *context, const struct activation *activation,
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
        status = evaluate(context, operands, activation->scope, activation->top_level, &argument);
        if (status == ISTLE_OK) {
            arguments[i] = core_handle(context, argument);
        }
    }
    if (status == ISTLE_OK) {
        istle_value handle = istle_nil(context);
        core_clear_error(context);
        status = native(context, count, arguments, &handle);
        if (status == ISTLE_OK) {
            *result = core_retain(handle->value);
        } else if (context->error == NULL) {
            core_fail(context, "function failed without a message");
        }
    }
    istle_scope_close(context, scope);
    if (arguments != few) {
        istle_free(arguments);
    }
    return status == ISTLE_OK ? ISTLE_OK : ISTLE_ERROR;
}

/* Binds the arguments and moves the activation into the function, which it takes over. */
static enum step enter_function(istle_context *context, struct activation *activation,
                                struct function *function, const struct node *call,
                                struct value *result) {
    size_t expected = list_length(function->parameters);
    size_t count = list_length(call->rest);
    if (count != expected) {
        bool named = call->first.type == ISTLE_SYMBOL;
        core_fail(context, "%s%sexpected %zu argument%s, got %zu",
                  named ? call->first.as.symbol->name : "", named ? ": " : "", expected,
                  expected == 1 ? "" : "s", count);
        core_release_object(function);
        return STEP_FAILED;
    }
    struct frame *scope = function->scope;
    core_retain_object(scope);
    const struct node *parameter = function->parameters;
    for (const struct node *operand = call->rest; operand != NULL; operand = operand->rest) {
        struct value argument;
        if (evaluate(context, operand, activation->scope, activation->top_level, &argument) !=
            ISTLE_OK) {
            core_release_object(scope);
            core_release_object(function);
            return STEP_FAILED;
        }
        scope = core_frame_new(scope, parameter->first.as.symbol, argument);
        parameter = parameter->rest;
    }
    core_release_object(activation->scope);
    core_release_object(activation->running);
    activation->scope = scope;
    activation->running = function;
    activation->top_level = false;
    return step_body(context, activation, function->body, result);
}

static enum step step_call(istle_context *context, struct activation *activation,
                           const struct node *call, struct value *result) {
    struct value callee;
    if (evaluate(context, call, activation->scope, activation->top_level, &callee) != ISTLE_OK) {
        return STEP_FAILED;
    }
    if (callee.type != ISTLE_FUNCTION) {
        core_fail(context, "cannot call %s", core_type_name(callee.type));
        core_release(callee);
        return STEP_FAILED;
    }
    struct function *function = callee.as.function;
    if (function->native == NULL) {
        return enter_function(context, activation, function, call, result);
    }
    istle_status status = call_native(context, activation, function->native, call->rest, result);
    core_release(callee);
    return status == ISTLE_OK ? STEP_DONE : STEP_FAILED;
}

static enum step step_vector(istle_context *context, const struct activation *activation,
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
        if (evaluate(context, &item, activation->scope, activation->top_level, &value) !=
            ISTLE_OK) {
            core_release_object(vector);
            return STEP_FAILED;
        }
        vector = core_vector_append(vector, value);
    }
    *result = core_vector(vector);
    return STEP_DONE;
}

static enum step step(istle_context *context, struct activation *activation, struct value *result) {
    struct value form = activation->at->first;
    if (form.type == ISTLE_SYMBOL) {
        return look_up(context, form.as.symbol, activation->scope, result) == ISTLE_OK
                   ? STEP_DONE
                   : STEP_FAILED;
    }
    if (form.type == ISTLE_VECTOR) {
        return step_vector(context, activation, form.as.vector, result);
    }
    if (form.type != ISTLE_LIST || form.as.list == NULL) {
        *result = core_retain(form);
        return STEP_DONE;
    }
    const struct node *call = form.as.list;
    switch (call->first.type == ISTLE_SYMBOL ? call->first.as.symbol->special : NOT_SPECIAL) {
    case SPECIAL_DEFINE:
        return step_define(context, activation, call->rest, result);
    case SPECIAL_FN:
        return step_fn(context, activation, call->rest, result);
    case SPECIAL_LET:
        return step_let(context, activation, call->rest, result);
    case SPECIAL_IF:
        return step_if(context, activation, call->rest, result);
    case SPECIAL_DO:
        return step_body(context, activation, call->rest, result);
    case SPECIAL_QUOTE:
        return step_quote(context, call->rest, result);
    case NOT_SPECIAL:
        break;
    }
    return step_call(context, activation, call, result);
}

static istle_status evaluate(istle_context *context, const struct node *at, struct frame *scope,
                             bool top_level, struct value *result) {
    if (context->depth == CORE_MAX_EVALUATION_DEPTH) {
        core_fail(context, "evaluation is nested too deeply");
        core_locate_error(context, at->position);
        return ISTLE_ERROR;
    }
    context->depth++;
    core_retain_object(scope);
    struct activation activation = {.at = at, .scope = scope, .top_level = top_level};
    enum step outcome;
    do {
        outcome = step(context, &activation, result);
    } while (outcome == STEP_AGAIN);
    if (outcome == STEP_FAILED) {
        core_locate_error(context, activation.at->position);
    }
    core_release_object(activation.scope);
    core_release_object(activation.running);
    context->depth--;
    return outcome == STEP_DONE ? ISTLE_OK : ISTLE_ERROR;
}

istle_status core_evaluate(istle_context *context, const struct node *at, struct value *result) {
    return evaluate(context, at, NULL, true, result);
}
