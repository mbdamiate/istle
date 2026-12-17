#include "internal.h"

#include <string.h>

/*
 * The compiler (ADR-033). It turns a top-level form, expanded and resolved (ADR-032), into the
 * bytecode that the machine runs, with every fn and macro inside it, once.
 *
 * The functions named after the special forms look at a form and decide what it does; those named
 * emit write the instructions. A form that the tree walker would fault on when it ran becomes an
 * instruction that faults with the same message, so that code that never runs never faults.
 *
 * Each instruction has the position of its form, or else that of the nearest form around it with
 * one, which is where the tree walker locates its faults. The code of a function starts without
 * one, as its call gives it at run time.
 */

/* Where a form is, which decides what its instructions do. */
struct where {
    enum place place;
    bool tail;              /* whether its value ends the call, so that a call can take its place */
    bool loop;              /* whether it is in tail position of a loop, where again can be */
    uint32_t loop_start;    /* the first instruction of the body of that loop */
    uint32_t loop_frames;   /* the frames of names between it and the frame of that loop */
    struct position around; /* of the nearest form around it with a position */
};

struct compiler {
    istle_context *context;
    struct code *code;
    int64_t depth; /* of the values kept at this point, which instructions change */
    size_t instruction_capacity;
    size_t constant_capacity;
    size_t function_capacity;
};

static struct code *code_new(void) {
    struct code *code = istle_allocate(sizeof *code);
    *code = (struct code){.object = core_object(OBJECT_CODE)};
    return code;
}

/* --- Writing --- */

/* How many values an instruction leaves on the stack, less those it takes. */
static int64_t effect(enum instruction_operation operation, uint32_t a, uint16_t b, uint32_t c) {
    switch (operation) {
    case OPERATION_CONSTANT:
    case OPERATION_LOCAL:
    case OPERATION_GLOBAL:
    case OPERATION_CALLEE:
    case OPERATION_FUNCTION:
    case OPERATION_MACRO:
    case OPERATION_FAULT: /* in place of the value of the form */
        return 1;
    case OPERATION_CALL:
    case OPERATION_TAIL_CALL:
        return -(int64_t)a;
    case OPERATION_RETURN:
    case OPERATION_JUMP_IF_FALSE:
    case OPERATION_DISCARD:
    case OPERATION_BIND:
        return -1;
    case OPERATION_AGAIN: /* in place of the value of the form */
        return 1 - (int64_t)b;
    case OPERATION_VECTOR:
        return 1 - (int64_t)a;
    case OPERATION_FILL:
        return 1 - (int64_t)c;
    case OPERATION_POSITION:
    case OPERATION_CHECK_CALL:
    case OPERATION_JUMP:
    case OPERATION_UNSCOPE:
    case OPERATION_JOIN:
    case OPERATION_DEFINE_START:
    case OPERATION_DEFINE:
    case OPERATION_TRY:
        break;
    }
    return 0;
}

static uint32_t emit(struct compiler *compiler, enum instruction_operation operation, uint32_t a,
                     uint16_t b, uint32_t c, struct position position) {
    struct code *code = compiler->code;
    if (code->count == compiler->instruction_capacity) {
        size_t capacity = compiler->instruction_capacity;
        code->instructions = core_make_room(code->instructions, code->count, &capacity,
                                            sizeof code->instructions[0]);
        code->positions =
            core_make_room(code->positions, code->count, &compiler->instruction_capacity,
                           sizeof code->positions[0]);
    }
    code->instructions[code->count] =
        (struct instruction){.operation = (uint8_t)operation, .a = a, .b = b, .c = c};
    code->positions[code->count] = position;
    compiler->depth += effect(operation, a, b, c);
    if (compiler->depth > (int64_t)code->stack_size) {
        code->stack_size = (uint32_t)compiler->depth;
    }
    return code->count++;
}

/* Makes a jump that was written before go to the next instruction. */
static void land(struct compiler *compiler, uint32_t jump) {
    compiler->code->instructions[jump].a = compiler->code->count;
}

/* Takes over the value. */
static uint32_t add_constant(struct compiler *compiler, struct value value) {
    struct code *code = compiler->code;
    if (code->constant_count == compiler->constant_capacity) {
        code->constants = core_make_room(code->constants, code->constant_count,
                                         &compiler->constant_capacity, sizeof code->constants[0]);
    }
    code->constants[code->constant_count] = value;
    return code->constant_count++;
}

/* A symbol, which is not counted. */
static uint32_t add_symbol(struct compiler *compiler, struct value name) {
    name.depth = 0;
    name.slot = 0;
    return add_constant(compiler, name);
}

static void emit_constant(struct compiler *compiler, struct value value, struct position position) {
    emit(compiler, OPERATION_CONSTANT, add_constant(compiler, core_retain(value)), 0, 0, position);
}

/* Faults where the form is, with the message of the fault that a check just made. */
static void emit_fault(struct compiler *compiler, struct position position) {
    istle_context *context = compiler->context;
    size_t length = strlen(context->fault);
    struct string *message = core_string_new(context, length);
    memcpy(message->bytes, context->fault, length);
    bool located = context->fault_located;
    core_clear_fault(context);
    emit(compiler, OPERATION_FAULT, add_constant(compiler, core_string(message)), located, 0,
         position);
}

/* --- Forms --- */

static void compile(struct compiler *compiler, const struct node *at, struct where where);

/* A form whose value goes to another one, which goes on after it. */
static struct where inner(struct where where) {
    where.tail = false;
    where.loop = false;
    return where;
}

/* Each value but the last is dropped, and faults if an error, unless define gave it a name. */
static void compile_body(struct compiler *compiler, const struct node *body, struct where where) {
    if (body == NULL) {
        emit_constant(compiler, core_nil(), where.around);
        return;
    }
    for (; body->rest != NULL; body = body->rest) {
        compile(compiler, body, inner(where));
        struct position position = body->position.source != NULL ? body->position : where.around;
        emit(compiler, OPERATION_DISCARD, 0, core_special(body->first) == SPECIAL_DEFINE, 0,
             position);
    }
    compile(compiler, body, where);
}

/* Compiles the body of a fn or a macro, whose parameters have been checked, as a code of its own.
 */
static uint32_t compile_function(struct compiler *compiler, const struct node *operands) {
    struct code *function = code_new();
    function->parameters = operands->first.as.list;
    function->body = operands->rest;
    core_retain_object(function->parameters);
    core_retain_object(function->body);
    for (const struct node *node = function->parameters; node != NULL; node = node->rest) {
        function->rest_parameter = core_is_rest_parameter(compiler->context, node->first);
    }
    struct compiler body = {.context = compiler->context, .code = function};
    struct where where = {.place = INSIDE_FUNCTION, .tail = true};
    compile_body(&body, function->body, where);
    emit(&body, OPERATION_RETURN, 0, 0, 0, where.around);

    struct code *code = compiler->code;
    if (code->function_count == compiler->function_capacity) {
        code->functions = core_make_room(code->functions, code->function_count,
                                         &compiler->function_capacity, sizeof code->functions[0]);
    }
    code->functions[code->function_count] = function;
    return code->function_count++;
}

/* Checks the parameters of a fn or a macro as it is made, and faults there if they are wrong. */
static bool check_function(struct compiler *compiler, const char *form, const struct node *operands,
                           struct position position) {
    istle_context *context = compiler->context;
    if (operands == NULL || operands->first.type != ISTLE_LIST) {
        core_fault(context, "%s: expected a list of parameters", form);
    } else if (core_check_parameters(context, form, operands->first.as.list) == ISTLE_OK) {
        return true;
    }
    emit_fault(compiler, position);
    return false;
}

static void compile_define(struct compiler *compiler, const struct node *operands,
                           struct where where) {
    istle_context *context = compiler->context;
    if (core_list_length(operands) != 2) {
        core_fault(context, "define: expected a name and a value");
    } else if (where.place != TOP_LEVEL) {
        core_fault(context, "define: only allowed outside fn and let");
    } else if (core_check_name(context, operands->first) == ISTLE_OK) {
        uint32_t name = add_symbol(compiler, operands->first);
        emit(compiler, OPERATION_DEFINE_START, name, 0, 0, where.around);
        struct value value = operands->rest->first;
        if (core_special(value) == SPECIAL_MACRO) {
            if (check_function(compiler, "macro", value.as.list->rest, where.around)) {
                emit(compiler, OPERATION_MACRO, name, 0,
                     compile_function(compiler, value.as.list->rest), where.around);
            }
            return;
        }
        compile(compiler, operands->rest, inner(where));
        emit(compiler, OPERATION_DEFINE, name, 0, 0, where.around);
        return;
    }
    emit_fault(compiler, where.around);
}

/*
 * Binds the names of a let or a loop, a frame each, after its value. Gives the number of names, or
 * SIZE_MAX after a fault.
 */
static size_t compile_bindings(struct compiler *compiler, const struct node *bindings,
                               struct where where) {
    size_t count = 0;
    for (; bindings != NULL; bindings = bindings->rest->rest, count++) {
        if (core_check_name(compiler->context, bindings->first) != ISTLE_OK) {
            emit_fault(compiler, where.around);
            return SIZE_MAX;
        }
        compile(compiler, bindings->rest, inner(where));
        emit(compiler, OPERATION_BIND, 0, 0, 0, where.around);
    }
    return count;
}

static void compile_let(struct compiler *compiler, const struct node *operands,
                        struct where where) {
    if (!core_has_bindings(operands)) {
        core_fault(compiler->context, "let: expected a list of names and values");
        emit_fault(compiler, where.around);
        return;
    }
    if (where.place == TOP_LEVEL) {
        where.place = INSIDE_LET;
    }
    size_t count = compile_bindings(compiler, operands->first.as.list, where);
    if (count == SIZE_MAX) {
        return;
    }
    struct where body = where;
    body.loop_frames += (uint32_t)count;
    compile_body(compiler, operands->rest, body);
    if (!where.tail && count > 0) {
        emit(compiler, OPERATION_UNSCOPE, (uint32_t)count, 0, 0, where.around);
    }
}

/* The names of a loop share one frame in its body, which again replaces (ADR-032). */
static void compile_loop(struct compiler *compiler, const struct node *operands,
                         struct where where) {
    if (core_check_loop(compiler->context, operands) != ISTLE_OK) {
        emit_fault(compiler, where.around);
        return;
    }
    if (where.place == TOP_LEVEL) {
        where.place = INSIDE_LET;
    }
    size_t count = compile_bindings(compiler, operands->first.as.list, where);
    if (count == SIZE_MAX) {
        return;
    }
    emit(compiler, OPERATION_JOIN, (uint32_t)count, 0, 0, where.around);
    struct where body = where;
    body.loop = true;
    body.loop_start = compiler->code->count;
    body.loop_frames = 0;
    compile_body(compiler, operands->rest, body);
    if (!where.tail) {
        emit(compiler, OPERATION_UNSCOPE, 1, 0, 0, where.around);
    }
}

/* The loop has checked that again is in tail position and has a value for each name. */
static void compile_again(struct compiler *compiler, const struct node *operands,
                          struct where where) {
    if (!where.loop) {
        core_fault(compiler->context, "again: only allowed in tail position of loop");
        emit_fault(compiler, where.around);
        return;
    }
    size_t count = 0;
    for (const struct node *node = operands; node != NULL; node = node->rest, count++) {
        compile(compiler, node, inner(where));
    }
    emit(compiler, OPERATION_AGAIN, where.loop_start, (uint16_t)count, where.loop_frames + 1,
         where.around);
}

static void compile_if(struct compiler *compiler, const struct node *operands, struct where where) {
    size_t count = core_list_length(operands);
    if (count != 2 && count != 3) {
        core_fault(compiler->context, "if: expected a condition and one or two expressions");
        emit_fault(compiler, where.around);
        return;
    }
    compile(compiler, operands, inner(where));
    uint32_t otherwise = emit(compiler, OPERATION_JUMP_IF_FALSE, 0, 0, 0, where.around);
    int64_t depth = compiler->depth; /* where each branch starts */
    compile(compiler, operands->rest, where);
    /* In tail position, nothing comes after the if but the end of the call. */
    uint32_t end =
        emit(compiler, where.tail ? OPERATION_RETURN : OPERATION_JUMP, 0, 0, 0, where.around);
    land(compiler, otherwise);
    compiler->depth = depth;
    if (operands->rest->rest != NULL) {
        compile(compiler, operands->rest->rest, where);
    } else {
        emit_constant(compiler, core_nil(), where.around);
    }
    if (!where.tail) {
        land(compiler, end);
    }
}

/* Faults unless a form has a single operand. */
static bool check_single(struct compiler *compiler, const struct node *operands,
                         const char *message, struct where where) {
    if (core_list_length(operands) == 1) {
        return true;
    }
    core_fault(compiler->context, "%s", message);
    emit_fault(compiler, where.around);
    return false;
}

static void compile_template(struct compiler *compiler, const struct node *operands,
                             struct where where) {
    if (!check_single(compiler, operands, "template: expected one form", where)) {
        return;
    }
    struct node *gaps;
    if (core_template_gaps(compiler->context, operands->first, &gaps) != ISTLE_OK) {
        emit_fault(compiler, where.around);
        return;
    }
    size_t count = 0;
    for (const struct node *gap = gaps; gap != NULL; gap = gap->rest, count++) {
        compile(compiler, gap, inner(where));
    }
    core_release_object(NULL, gaps);
    emit(compiler, OPERATION_FILL, add_constant(compiler, core_retain(operands->first)), 0,
         (uint32_t)count, where.around);
}

/* The function is checked before the arguments are evaluated. */
static void compile_call(struct compiler *compiler, const struct node *call, struct where where) {
    size_t count = core_list_length(call->rest);
    struct value function = call->first;
    if (function.type == ISTLE_SYMBOL && function.depth == 0) {
        emit(compiler, OPERATION_CALLEE, add_symbol(compiler, function), 0, (uint32_t)count,
             where.around);
        struct position name = call->position.source != NULL ? call->position : where.around;
        emit(compiler, OPERATION_POSITION, 0, 0, 0, name);
    } else {
        compile(compiler, call, inner(where));
        uint32_t name =
            function.type == ISTLE_SYMBOL ? add_symbol(compiler, function) : CORE_NO_NAME;
        emit(compiler, OPERATION_CHECK_CALL, name, 0, (uint32_t)count, where.around);
    }
    for (const struct node *argument = call->rest; argument != NULL; argument = argument->rest) {
        compile(compiler, argument, inner(where));
    }
    emit(compiler, where.tail ? OPERATION_TAIL_CALL : OPERATION_CALL, (uint32_t)count, 0, 0,
         where.around);
}

static void compile_list(struct compiler *compiler, const struct node *list, struct where where) {
    istle_context *context = compiler->context;
    const struct node *operands = list->rest;
    enum special_form special =
        list->first.type == ISTLE_SYMBOL ? list->first.as.symbol->special : NOT_SPECIAL;
    switch (special) {
    case SPECIAL_DEFINE:
        compile_define(compiler, operands, where);
        return;
    case SPECIAL_FN:
        if (check_function(compiler, "fn", operands, where.around)) {
            emit(compiler, OPERATION_FUNCTION, compile_function(compiler, operands), 0, 0,
                 where.around);
        }
        return;
    case SPECIAL_LET:
        compile_let(compiler, operands, where);
        return;
    case SPECIAL_LOOP:
        compile_loop(compiler, operands, where);
        return;
    case SPECIAL_AGAIN:
        compile_again(compiler, operands, where);
        return;
    case SPECIAL_IF:
        compile_if(compiler, operands, where);
        return;
    case SPECIAL_DO:
        compile_body(compiler, operands, where);
        return;
    case SPECIAL_QUOTE:
        if (check_single(compiler, operands, "quote: expected one form", where)) {
            emit_constant(compiler, operands->first, where.around);
        }
        return;
    case SPECIAL_TRY:
        if (check_single(compiler, operands, "try: expected one expression", where)) {
            compile(compiler, operands, inner(where));
            emit(compiler, OPERATION_TRY, 0, where.place == INSIDE_FUNCTION, 0, where.around);
        }
        return;
    case SPECIAL_MACRO:
        core_fault(context, "macro: only allowed as the value of define");
        break;
    case SPECIAL_TEMPLATE:
        compile_template(compiler, operands, where);
        return;
    case SPECIAL_FILL:
    case SPECIAL_FILL_ALL:
        core_fault(context, "%s: only allowed inside template", list->first.as.symbol->name);
        break;
    case SPECIAL_USE:
    case SPECIAL_EXPORT:
        core_fault(context, "%s: only allowed at the top level", list->first.as.symbol->name);
        break;
    case NOT_SPECIAL:
        compile_call(compiler, list, where);
        return;
    }
    emit_fault(compiler, where.around);
}

static void compile(struct compiler *compiler, const struct node *at, struct where where) {
    if (at->position.source != NULL) {
        where.around = at->position;
    }
    struct value form = at->first;
    if (form.type == ISTLE_SYMBOL && form.depth != 0) {
        emit(compiler, OPERATION_LOCAL, form.depth, form.slot, 0, where.around);
    } else if (form.type == ISTLE_SYMBOL) {
        emit(compiler, OPERATION_GLOBAL, add_symbol(compiler, form), 0, 0, where.around);
    } else if (form.type == ISTLE_VECTOR) {
        struct node *items = core_vector_to_list(NULL, form.as.vector);
        for (const struct node *item = items; item != NULL; item = item->rest) {
            compile(compiler, item, inner(where));
        }
        core_release_object(NULL, items);
        emit(compiler, OPERATION_VECTOR, (uint32_t)form.as.vector->length, 0, 0, where.around);
    } else if (form.type == ISTLE_LIST && form.as.list != NULL) {
        compile_list(compiler, form.as.list, where);
    } else {
        emit_constant(compiler, form, where.around);
    }
}

struct code *core_compile(istle_context *context, const struct node *at) {
    struct code *code = code_new();
    struct compiler compiler = {.context = context, .code = code};
    struct where where = {.place = TOP_LEVEL, .tail = true};
    compile(&compiler, at, where);
    emit(&compiler, OPERATION_RETURN, 0, 0, 0, where.around);
    return code;
}
