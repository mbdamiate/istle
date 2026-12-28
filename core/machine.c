#include "arithmetic.h"
#include "internal.h"

#include <string.h>

/*
 * The machine (ADR-033). It runs the bytecode of the compiler with a stack of operands, the values
 * of the fiber, and a frame for each call in progress, the activations of the fiber. Pausing a
 * fiber is not taking its next step, as with the tree walker (ADR-016).
 *
 * The instruction in progress is kept in the activation whenever something may need its position: a
 * call, a fault, or a function of a library that asks where the fiber is.
 */

/*
 * Where samples of a profile are taken (ADR-086): before and after each call of a function in C, so
 * that its time is told from that of its caller, and wherever a step is spent or a call ends. Only
 * the machine of machine_profiled.c has them; here these functions are empty.
 */

/* The place in progress is already in the activation. */
static inline void observe(istle_context *context, const struct fiber *fiber,
                           const struct symbol *name) {
#ifdef CORE_PROFILED
    if (core_must_sample(context)) {
        core_take_sample(context, fiber, name == NULL ? NULL : name->name);
    }
#else
    (void)context;
    (void)fiber;
    (void)name;
#endif
}

static inline void observe_at(istle_context *context, const struct fiber *fiber,
                              struct activation *frame, uint32_t place) {
#ifdef CORE_PROFILED
    if (core_must_sample(context)) {
        frame->place_in_code = place;
        core_take_sample(context, fiber, NULL);
    }
#else
    (void)context;
    (void)fiber;
    (void)frame;
    (void)place;
#endif
}

/* What was done outside any call. */
static inline void observe_between(istle_context *context, const char *name) {
#ifdef CORE_PROFILED
    if (core_must_sample(context)) {
        core_take_sample(context, NULL, name);
    }
#else
    (void)context;
    (void)name;
#endif
}

/*
 * Where the debugger can stop (ADR-089): at each instruction while it steps or somebody asked,
 * where lines start, and at a fault. Only the machine of machine_debugged.c has these places.
 */

static inline void watch(istle_context *context, const struct fiber *fiber,
                         struct activation *frame, uint32_t place) {
#ifdef CORE_DEBUGGED
    if (core_debug_watches(context->debug)) {
        frame->place_in_code = place;
        core_debug_instruction(
            context, fiber, (enum instruction_operation)frame->code->instructions[place].operation);
    }
#else
    (void)context;
    (void)fiber;
    (void)frame;
    (void)place;
#endif
}

/* At a position that marks the start of a line, which only code for the debugger reaches. */
static inline void start_line(istle_context *context, const struct fiber *fiber,
                              struct activation *frame, uint32_t place) {
#ifdef CORE_DEBUGGED
    frame->place_in_code = place;
    core_debug_line(context, fiber);
#else
    (void)context;
    (void)fiber;
    (void)frame;
    (void)place;
#endif
}

/* What stays in the slot of a name whose value was taken at its last use. */
static inline struct value left_by(struct value taken) {
#ifdef CORE_DEBUGGED
    /* A value without an object can stay, as nothing would use it again in place. */
    return core_counted_object(taken) == NULL
               ? taken
               : (struct value){.type = ISTLE_NIL, .as.integer = CORE_TAKEN};
#else
    (void)taken;
    return core_nil();
#endif
}

/* What a call of a function in C did. */
enum called { CALLED, PAUSED, FAULTED };

/* Whether a function takes this many arguments without a check that could fault. */
static bool takes(struct value function, size_t count) {
    if (function.type != ISTLE_FUNCTION) {
        return false;
    }
    const struct function *called = function.as.function;
    if (called->code != NULL && called->code->exact_count == count) {
        return true; /* the usual case, in one comparison */
    }
    return called->core != NULL || called->native != NULL ||
           (called->parameter_count == count && !called->rest_parameter);
}

/* Both stay out of the loop of the machine, where they would take registers. */
__attribute__((noinline)) static void grow_values(struct fiber *fiber, size_t count) {
    while (fiber->value_capacity - fiber->value_count < count) {
        fiber->values = core_make_counted_room(fiber->context, fiber->values, fiber->value_capacity,
                                               &fiber->value_capacity, sizeof fiber->values[0]);
    }
}

__attribute__((noinline)) static void grow_activations(struct fiber *fiber) {
    fiber->activations =
        core_make_counted_room(fiber->context, fiber->activations, fiber->activation_count,
                               &fiber->activation_capacity, sizeof fiber->activations[0]);
}

/* Makes room for this many more values, so that keeping them needs no check. */
static inline void reserve(struct fiber *fiber, size_t count) {
    if (fiber->value_capacity - fiber->value_count < count) {
        grow_values(fiber, count);
    }
}

/* Keeps a value where the code of the call made room for it. */
static inline void keep(struct fiber *fiber, struct value value) {
    fiber->values[fiber->value_count++] = value;
}

static struct activation *innermost(const struct fiber *fiber) {
    return &fiber->activations[fiber->activation_count - 1];
}

/* Whether the function in C at the base takes the arguments after it, or else faults. */
static bool accepts(istle_context *context, const struct fiber *fiber, size_t base) {
    const struct function *function = fiber->values[base].as.function;
    if (core_accepts(function, fiber->value_count - base - 1)) {
        return true;
    }
    core_fault_count(context, function);
    return false;
}

/*
 * Calls a function of a library, in a scope of its own (ADR-010), with the arguments after the
 * function. If it pauses the fiber, it leaves other values for the next call.
 */
static enum called call_native(istle_context *context, struct fiber *fiber, istle_function *native,
                               size_t base) {
    if (!accepts(context, fiber, base)) {
        return FAULTED;
    }
    const struct symbol *name = fiber->values[base].as.function->name;
    observe(context, fiber, NULL);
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
    enum called called = PAUSED;
    istle_status status = native(context, count, arguments, &handle);
    observe(context, fiber, name);
    core_count_steps(context, 1);
    if (status == ISTLE_OK && fiber->state == FIBER_RUNNING) {
        status = core_spend(context, 0, 0); /* a pause leaves the look to a later step */
    }
    if (status != ISTLE_OK) {
        called = FAULTED;
        if (context->fault == NULL) {
            core_fault(context, "function faulted without a message");
        }
        if (fiber->state != FIBER_RUNNING) {
            core_cancel_pause(context, fiber);
        }
    } else if (fiber->state == FIBER_RUNNING) {
        called = CALLED;
        core_keep_value(fiber, core_retain(handle->value));
    }
    istle_scope_close(context, scope);
    if (arguments != few) {
        istle_free(arguments);
    }
    return called;
}

/*
 * Calls a function of the core on the values themselves, where they are on the stack. A function
 * that pauses the fiber leaves the call that goes on after them, and it takes their place. Room is
 * made first, so that leaving it does not move the stack under the function.
 */
static enum called finish_core(istle_context *context, struct fiber *fiber, size_t base, size_t end,
                               istle_status status, struct value result) {
    for (size_t i = base; i < end; i++) {
        core_release(context, fiber->values[i]);
    }
    size_t left = fiber->value_count - end;
    if (left > 0) {
        memmove(fiber->values + base, fiber->values + end, left * sizeof fiber->values[0]);
    }
    fiber->value_count = base + left;
    if (status == ISTLE_OK && fiber->state == FIBER_RUNNING) {
        status = core_spend(context, 0, 0); /* the caller counted the step */
    }
    if (status != ISTLE_OK) {
        core_release(context, result);
        if (context->fault == NULL) {
            core_fault(context, "function faulted without a message");
        }
        if (fiber->state != FIBER_RUNNING) {
            core_cancel_pause(context, fiber);
        }
        return FAULTED;
    }
    if (fiber->state != FIBER_RUNNING) {
        core_release(context, result);
        return PAUSED;
    }
    core_keep_value(fiber, result);
    return CALLED;
}

/* Always inline: as a call, it takes registers from the loop of the machine (ADR-083). */
__attribute__((always_inline)) static inline enum called
call_core(istle_context *context, struct fiber *fiber, core_native *function, size_t base) {
    if (!accepts(context, fiber, base)) {
        return FAULTED;
    }
    const struct symbol *name = fiber->values[base].as.function->name;
    observe(context, fiber, NULL);
    reserve(fiber, 8); /* more than a pause leaves: a function and its arguments */
    size_t end = fiber->value_count;
    struct value result = core_nil();
    istle_status status = function(context, end - base - 1, fiber->values + base + 1, &result);
    observe(context, fiber, name);
    core_count_steps(context, 1);
    return finish_core(context, fiber, base, end, status, result);
}

/* Moves the arguments, which are the last values from the base, into a frame. */
__attribute__((noinline)) static struct frame *
bind(struct fiber *fiber, const struct function *function, size_t base, const struct node *code) {
    if (function->rest_parameter) {
        return core_bind_arguments(fiber, function, base, code);
    }
    core_retain_object(function->scope);
    return core_frame_from(fiber->context, function->scope, function->parameter_count,
                           fiber->values + base);
}

/*
 * Makes the list of a rest parameter, the last slot, from the values from there on. The arguments
 * of a macro come from its code, if given, whose list has their positions.
 */
__attribute__((noinline)) static void gather(struct fiber *fiber, const struct function *function,
                                             size_t base, const struct node *code) {
    size_t last = base + function->parameter_count - 1;
    struct node *others = NULL;
    for (size_t i = base; i < last && code != NULL; i++) {
        code = code->rest;
    }
    if (code != NULL) {
        others = core_retain(core_list((struct node *)code)).as.list;
        core_drop_values(fiber, last);
    }
    while (fiber->value_count > last) {
        others = core_node_new(fiber->context, fiber->values[--fiber->value_count], others);
    }
    core_keep_value(fiber, core_list(others));
}

/*
 * Gives the arguments of a call, the values after the function at the base, to its code: they stay
 * where they are, with the function, if the code has its names on the stack (ADR-078), or else go
 * into a frame. Returns the scope of the call.
 */
static inline struct frame *take_arguments(struct fiber *fiber, const struct function *function,
                                           size_t base, const struct node *code) {
    if (function->code->stacked) {
        if (function->rest_parameter) {
            gather(fiber, function, base + 1, code);
        }
        return function->scope;
    }
    struct frame *scope = bind(fiber, function, base + 1, code);
    fiber->value_count = base;
    return scope;
}

/*
 * Gives the place of the current call to a call of the function in Istle at the base, whose
 * arguments follow it (ADR-012).
 */
static void replace_call(struct fiber *fiber, size_t base, const struct node *arguments) {
    istle_context *context = fiber->context;
    struct activation *frame = innermost(fiber);
    struct function *function = fiber->values[base].as.function;
#ifdef CORE_DEBUGGED
    core_debug_tail_call(context, fiber, function);
#endif
    core_replace_position(frame, core_fiber_position(fiber));
    frame->caller = core_position_of(frame);
    frame->called_below = false;
    struct frame *scope = take_arguments(fiber, function, base, arguments);
    bool stacked = frame->code != NULL && frame->code->stacked;
    if (frame->running == NULL) { /* a function keeps its code */
        core_release_object(context, frame->code);
    }
    if (!stacked) {
        core_release_object(context, frame->scope);
        core_release_object(context, frame->running);
    }
    size_t to = frame->base;
    if (base != to) {
        /* The names and values of the call that ends, then the new ones in their place. */
        struct value *values = fiber->values;
        for (size_t i = to; i < base; i++) {
            core_release(context, values[i]);
        }
        size_t left = fiber->value_count - base;
        for (size_t i = 0; i < left; i++) {
            values[to + i] = values[base + i];
        }
        fiber->value_count = to + left;
    }
    frame->scope = scope;
    frame->running = function;
    frame->code = function->code;
    frame->place_in_code = 0;
    frame->work = WORK_BODY;
    reserve(fiber, function->code->stack_size);
}

/*
 * Starts a call of the function in Istle at the base, whose arguments follow it. The call below
 * stays at its instruction in progress, which is where this one was called, so the positions of the
 * call are only found when a fault asks for them.
 */
static inline void push_call(struct fiber *fiber, struct function *function, size_t base,
                             const struct node *arguments) {
    if (fiber->activation_count == fiber->activation_capacity) {
        grow_activations(fiber);
    }
    struct code *code = function->code; /* read once, as the stores below could change it */
    struct frame *scope = take_arguments(fiber, function, base, arguments);
    struct activation *frame = &fiber->activations[fiber->activation_count++];
    /* The fields left out are only read by the tree walker, or once they are set. */
    frame->work = WORK_BODY;
    frame->place = INSIDE_FUNCTION;
    frame->caller.source = NULL; /* a position without a source is none */
    frame->call.source = NULL;
    frame->entry.source = NULL;
    frame->next = NULL;
    frame->scope = scope;
    frame->running = function;
    frame->loop_scope = NULL;
    frame->base = base;
    frame->code = code;
    frame->called_below = true;
    reserve(fiber, code->stack_size);
}

static struct function *make_function(istle_context *context, const struct code *code,
                                      struct frame *scope) {
    core_retain_object(code->parameters);
    core_retain_object(code->body);
    core_retain_object(scope);
    struct function *function =
        core_function_new(context, NULL, code->parameters, code->body, scope);
    function->rest_parameter = code->rest_parameter;
    core_retain_object((void *)code);
    function->code = (struct code *)code;
    return function;
}

/*
 * Runs the instruction in progress, of a define or of a documentation (ADR-050). It stays out of
 * the loop of the machine, where more code leaves fewer registers for the instructions that run
 * often.
 */
__attribute__((noinline)) static istle_status run_rare(istle_context *context,
                                                       struct fiber *fiber) {
    const struct activation *frame = innermost(fiber);
    const struct code *code = frame->code;
    const struct instruction *instruction = &code->instructions[frame->place_in_code];
    struct symbol *symbol = code->constants[instruction->a].as.symbol;
    struct value text;
    switch ((enum instruction_operation)instruction->operation) {
    case OPERATION_DEFINE_START:
        if (core_check_definition(context, symbol) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (context->declared != NULL) { /* in the init function of a library */
            core_share(context, symbol);
        }
        return ISTLE_OK;
    case OPERATION_DOCUMENT:
        core_document(context, symbol, core_retain(code->constants[instruction->c]));
        return ISTLE_OK;
    default: /* gives the documentation */
        if (core_documentation(context, symbol, &text) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        keep(fiber, text);
        return ISTLE_OK;
    }
}

/* Faults with the fault of the context, at the instruction in progress of each call. */
static void fault(istle_context *context, struct fiber *fiber) {
    bool is_new = context->fault_length == 0; /* otherwise a fiber inside a call told it already */
    core_trace_callers(context, fiber);
#ifdef CORE_DEBUGGED
    if (is_new) {
        core_debug_fault(context);
    }
#else
    (void)is_new;
#endif
    core_unwind(context, fiber);
    fiber->state = FIBER_FAULTED;
}

/* Nothing else holds the names of the last turn of a loop, so their frame serves again. */
__attribute__((noinline)) static void fill_again(istle_context *context, struct fiber *fiber,
                                                 struct frame *frame) {
    fiber->value_count -= frame->count;
    for (size_t i = 0; i < frame->count; i++) {
        struct value previous = frame->slots[i];
        frame->slots[i] = fiber->values[fiber->value_count + i];
        core_release(context, previous);
    }
}

/* Where the value of a local name is, whose place an instruction has. */
static inline struct value *find_local(struct frame *scope, const struct instruction *instruction) {
    for (uint32_t depth = instruction->a; depth > 1; depth--) {
        scope = scope->parent;
    }
    return &scope->slots[instruction->b];
}

/* The slots of a call that has its names on the stack, after its function. */
static inline struct value *find_locals(const struct fiber *fiber, const struct activation *frame) {
    return fiber->values + frame->base + 1;
}

/*
 * The value of a simple argument, which stays where it is. A global name that would fault or that a
 * library has yet to define (ADR-062) has no number, so what it gives here is never calculated.
 */
static inline const struct value *see(struct frame *scope, const struct value *locals,
                                      const struct value *constants,
                                      const struct instruction *instruction, uint32_t operation) {
    switch (operation) {
    case OPERATION_CONSTANT:
        return &constants[instruction->a];
    case OPERATION_GLOBAL:
        return &constants[instruction->a].as.symbol->global;
    case OPERATION_STACK_LOCAL:
    case OPERATION_STACK_MOVE:
        return &locals[instruction->a];
    default: /* a number needs not be taken out of its frame at its last use */
        return find_local(scope, instruction);
    }
}

/* Whether the global name in a constant still holds the function of the core in the next one. */
static inline bool holds_core(const struct value *constants, uint32_t name) {
    const struct symbol *symbol = constants[name].as.symbol;
    return symbol->global.type == ISTLE_FUNCTION &&
           symbol->global.as.function == constants[name + 1].as.function && !symbol->macro;
}

/* Whether a core call is in tail position. */
static inline bool is_tail(const struct instruction *core_call) { return (core_call->b & 1) != 0; }

/* Whether a step can be counted without looking at the limits (ADR-055). */
static inline bool has_step(const istle_context *context) {
    return ((context->steps_until_look - 1) | context->memory_left) >= 0;
}

/* Leaves a call in frames, whose value was taken. Out of the loop, as few calls have any. */
__attribute__((noinline)) static void leave_framed(istle_context *context, struct fiber *fiber,
                                                   const struct activation *frame) {
    core_drop_values(fiber, frame->base);
    fiber->activation_count--; /* the machine leaves no loop_scope */
    core_release_object(context, frame->scope);
    core_release_object(context, frame->running);
}

/* Ends the fiber, whose outermost call gave the value. */
__attribute__((noinline)) static void end(istle_context *context, struct fiber *fiber,
                                          struct value value) {
    const struct activation *frame = &fiber->activations[0];
    if (frame->running == NULL) { /* a function keeps its code */
        core_release_object(context, frame->code);
    }
    fiber->result = value;
    fiber->state = FIBER_ENDED;
}

/*
 * Runs the innermost call from its instruction in progress until the fiber pauses, ends or faults.
 * The values of a call, below the base of its frame, belong to the calls around it.
 */
static void run(istle_context *context, struct fiber *fiber) {
    struct activation *frame = innermost(fiber);
    /* Kept apart, since stores to the stack could otherwise make the compiler read them again. */
    const struct instruction *instructions = frame->code->instructions;
    const struct value *constants = frame->code->constants;
    uint32_t place = frame->place_in_code;
    for (;;) {
        const struct instruction *instruction = &instructions[place];
        watch(context, fiber, frame, place);
        struct value outcome; /* of a combined instruction */
        switch ((enum instruction_operation)instruction->operation) {
        case OPERATION_CONSTANT:
        constant:
            keep(fiber, core_retain(constants[instruction->a]));
            place++;
            break;
        case OPERATION_LOCAL:
        local:
            keep(fiber, core_retain(*find_local(frame->scope, instruction)));
            place++;
            break;
        case OPERATION_MOVE:
        move: {
            struct value *slot = find_local(frame->scope, instruction);
            keep(fiber, *slot);
            *slot = left_by(*slot);
            place++;
            break;
        }
        case OPERATION_STACK_LOCAL:
        stack_local:
            keep(fiber, core_retain(find_locals(fiber, frame)[instruction->a]));
            place++;
            break;
        case OPERATION_STACK_MOVE:
        stack_move: {
            struct value *slot = &find_locals(fiber, frame)[instruction->a];
            keep(fiber, *slot);
            *slot = left_by(*slot);
            place++;
            break;
        }
        case OPERATION_STACK_UNSCOPE: {
            struct value *values = fiber->values;
            size_t top = fiber->value_count - 1;
            size_t first = top - instruction->a;
            for (size_t i = first; i < top; i++) {
                core_release(context, values[i]);
            }
            values[first] = values[top];
            fiber->value_count = first + 1;
            place++;
            break;
        }
        case OPERATION_STACK_AGAIN: {
            observe_at(context, fiber, frame, place);
            core_count_steps(context, 1);
            if (core_must_look(context, 0)) {
                goto limited;
            }
            struct value *values = fiber->values;
            size_t to = frame->base + 1 + instruction->c;
            size_t from = fiber->value_count - instruction->b;
            for (size_t i = to; i < from; i++) {
                core_release(context, values[i]);
            }
            for (size_t i = 0; i < instruction->b; i++) {
                values[to + i] = values[from + i];
            }
            fiber->value_count = to + instruction->b;
            place = instruction->a;
            break;
        }
        case OPERATION_GLOBAL: {
            const struct symbol *symbol = constants[instruction->a].as.symbol;
            struct value value = symbol->global;
            if (!symbol->defined || symbol->macro || symbol->special != NOT_SPECIAL) {
                if (core_look_up(context, constants[instruction->a], NULL, &value) == ISTLE_OK) {
                    keep(fiber, value); /* a library just defined it (ADR-062) */
                    place++;
                    break;
                }
                frame->place_in_code = place;
                fault(context, fiber);
                return;
            }
            keep(fiber, core_retain(value));
            place++;
            break;
        }
        case OPERATION_CALCULATE: {
            struct frame *scope = frame->scope;
            const struct value *locals = find_locals(fiber, frame);
            const struct instruction *first = instruction + 2;
            const struct instruction *second = instruction + 3;
            if (!holds_core(constants, instruction->a) || !has_step(context) ||
                !core_calculate((enum calculation)instruction->b,
                                *see(scope, locals, constants, first, first->operation),
                                *see(scope, locals, constants, second, second->operation),
                                &outcome)) {
                goto core_callee;
            }
            place += 4; /* the core call */
            goto calculated;
        }
        case OPERATION_CALCULATE_LAST: {
            struct value *values = &fiber->values[fiber->value_count - 2];
            uint32_t operation = instruction->c & 0xFF;
            if (values[0].type != ISTLE_NIL || !has_step(context) ||
                !core_calculate((enum calculation)(instruction->c >> 8), values[1],
                                *see(frame->scope, find_locals(fiber, frame), constants,
                                     instruction, operation),
                                &outcome)) {
                if (operation == OPERATION_CONSTANT) {
                    goto constant;
                }
                if (operation == OPERATION_LOCAL) {
                    goto local;
                }
                if (operation == OPERATION_STACK_LOCAL) {
                    goto stack_local;
                }
                if (operation == OPERATION_STACK_MOVE) {
                    goto stack_move;
                }
                goto move;
            }
            fiber->value_count -= 2; /* only a number, which has nothing to release */
            place++;
            goto calculated;
        }
        case OPERATION_CALCULATE_KEPT: {
            struct value *values = &fiber->values[fiber->value_count - 3];
            if (values[0].type != ISTLE_NIL || !has_step(context) ||
                !core_calculate((enum calculation)(instruction->b >> 1), values[1], values[2],
                                &outcome)) {
                goto core_call;
            }
            fiber->value_count -= 3;
        }
            /* fall through */
        calculated: {
            /* The core call at the place gives the result, a number or a boolean. */
            observe_at(context, fiber, frame, place);
            core_count_steps(context, 1);
            const struct instruction *next = &instructions[place + 1];
            if (next->operation == OPERATION_JUMP_IF_FALSE) {
                place = core_is_true(outcome) ? place + 2 : next->a;
                break;
            }
            keep(fiber, outcome);
            if (is_tail(&instructions[place])) {
                goto leave;
            }
            place++;
            break;
        }
        case OPERATION_CORE_CALLEE:
        core_callee:
            if (holds_core(constants, instruction->a)) {
                keep(fiber, core_nil()); /* in place of the function, which the code keeps */
                place += 2;
                break;
            }
            /* fall through */
        case OPERATION_CALLEE: {
            const struct symbol *symbol = constants[instruction->a].as.symbol;
            frame->place_in_code = place;
            if (symbol->macro) {
                core_fault(context,
                           "%s is a macro, and was not defined before the whole expression",
                           symbol->name);
                fault(context, fiber);
                return;
            }
            struct value value = symbol->global;
            if (!symbol->defined || symbol->special != NOT_SPECIAL) {
                if (core_is_pending(symbol) && core_define_pending(context, symbol) == ISTLE_OK) {
                    break; /* again, with the value that a library just gave it (ADR-062) */
                }
                core_look_up(context, constants[instruction->a], NULL, &value);
                frame->place_in_code = place + 1; /* where the name is */
                fault(context, fiber);
                return;
            }
            if (!takes(value, instruction->c) &&
                core_check_call(context, value, symbol, instruction->c) != ISTLE_OK) {
                fault(context, fiber);
                return;
            }
            keep(fiber, core_retain(value));
            place += 2;
            break;
        }
        case OPERATION_CHECK_CALL: {
            uint32_t name = instruction->a;
            struct value function = fiber->values[fiber->value_count - 1];
            if (!takes(function, instruction->c) &&
                core_check_call(context, function,
                                name == CORE_NO_NAME ? NULL : constants[name].as.symbol,
                                instruction->c) != ISTLE_OK) {
                frame->place_in_code = place;
                fault(context, fiber);
                return;
            }
            place++;
            break;
        }
        case OPERATION_CORE_CALL:
        core_call: {
            size_t base = fiber->value_count - instruction->a - 1;
            if (fiber->values[base].type != ISTLE_NIL) {
                goto call; /* the name holds another function now */
            }
            frame->place_in_code = place;
            observe(context, fiber, NULL);
            reserve(fiber, 8); /* as call_core does */
            size_t end = fiber->value_count;
            struct value result = core_nil();
            istle_status status = constants[instruction->c].as.function->core(
                context, instruction->a, fiber->values + base + 1, &result);
            observe(context, fiber, constants[instruction->c].as.function->name);
            core_count_steps(context, 1);
            if (status == ISTLE_OK && fiber->state == FIBER_RUNNING && fiber->value_count == end &&
                !core_must_look(context, 0)) {
                /* The usual case, which needs neither the place of the function nor a move. */
                for (size_t i = base + 1; i < end; i++) {
                    core_release(context, fiber->values[i]);
                }
                fiber->values[base] = result;
                fiber->value_count = base + 1;
                place++;
                if (is_tail(instruction)) {
                    goto leave;
                }
                break;
            }
            enum called called = finish_core(context, fiber, base, end, status, result);
            if (called == FAULTED) {
                fault(context, fiber);
                return;
            }
            if (called == PAUSED) {
                frame->work = WORK_CALL;
                frame->call_base = base;
                return;
            }
            place++;
            if (is_tail(instruction)) {
                goto leave;
            }
            break;
        }
        case OPERATION_CALL:
        case OPERATION_TAIL_CALL:
        call: {
            bool tail = instruction->operation == OPERATION_TAIL_CALL ||
                        (instruction->operation != OPERATION_CALL && is_tail(instruction));
            size_t base = fiber->value_count - instruction->a - 1;
            struct function *function = fiber->values[base].as.function;
            frame->place_in_code = place;
            if (function->code == NULL) {
                enum called called = function->core != NULL
                                         ? call_core(context, fiber, function->core, base)
                                         : call_native(context, fiber, function->native, base);
                if (called == FAULTED) {
                    fault(context, fiber);
                    return;
                }
                if (called == PAUSED) {
                    frame->work = WORK_CALL;
                    frame->call_base = base;
                    return;
                }
                place++;
                if (tail) {
                    goto leave; /* the return that follows, without going through it */
                }
                break;
            }
            observe(context, fiber, NULL);
            core_count_steps(context, 1);
            if (core_must_look(context, 0)) {
                goto limited;
            }
            if (!tail && fiber->activation_count >= context->nesting_limit) {
                core_fault_limit(context, ISTLE_LIMIT_NESTING);
                fault(context, fiber);
                return;
            }
            if (!tail) {
                push_call(fiber, function, base, NULL);
            } else {
                replace_call(fiber, base, NULL);
            }
            frame = innermost(fiber);
            instructions = frame->code->instructions;
            constants = frame->code->constants;
            place = 0;
            break;
        }
        case OPERATION_TRY: {
            struct value value = fiber->values[fiber->value_count - 1];
            if (value.type != ISTLE_ERROR) {
                place++;
                break;
            }
            if (instruction->b == 0) {
                fiber->value_count--;
                core_fault_uncaught(context, value);
                core_release(context, value);
                frame->place_in_code = place;
                fault(context, fiber);
                return;
            }
            /* It leaves the function with the error, as a return does. */
            fiber->value_count--;
            core_drop_values(fiber, frame->code->stacked ? frame->base + 1 : frame->base);
            keep(fiber, value);
        }
            /* fall through */
        case OPERATION_RETURN:
        leave: {
            observe_at(context, fiber, frame, place);
            struct value value = fiber->values[--fiber->value_count];
            if (frame->code->stacked) {
                /* The names, and the function below them, which holds the code. */
                struct value *values = fiber->values;
                size_t end = fiber->value_count;
                size_t base = frame->base;
                fiber->value_count = base;
                fiber->activation_count--;
                for (size_t i = base; i < end; i++) {
                    core_release(context, values[i]);
                }
            } else {
                leave_framed(context, fiber, frame);
            }
            if (fiber->activation_count == 0) {
                end(context, fiber, value);
                return;
            }
            keep(fiber, value);
            frame = innermost(fiber);
            instructions = frame->code->instructions;
            constants = frame->code->constants;
            place = frame->place_in_code + 1;
            break;
        }
        case OPERATION_JUMP:
            place = instruction->a;
            break;
        case OPERATION_JUMP_IF_FALSE: {
            struct value condition = fiber->values[--fiber->value_count];
            bool is_true = core_is_true(condition);
            core_release(context, condition);
            place = is_true ? place + 1 : instruction->a;
            break;
        }
        case OPERATION_DISCARD: {
            struct value value = fiber->values[--fiber->value_count];
            if (value.type == ISTLE_ERROR && instruction->b == 0) {
                core_fault_uncaught(context, value);
                core_release(context, value);
                frame->place_in_code = place;
                fault(context, fiber);
                return;
            }
            core_release(context, value);
            place++;
            break;
        }
        case OPERATION_BIND: {
            /* A frame of its own, made after the value, which cannot keep it (ADR-032). */
            struct frame *scope = core_frame_new(context, frame->scope, 1);
            scope->slots[0] = fiber->values[--fiber->value_count];
            frame->scope = scope;
            place++;
            break;
        }
        case OPERATION_UNSCOPE:
            for (uint32_t i = 0; i < instruction->a; i++) {
                struct frame *scope = frame->scope;
                frame->scope = scope->parent;
                core_retain_object(frame->scope);
                core_release_object(context, scope);
            }
            place++;
            break;
        case OPERATION_JOIN: {
            uint32_t count = instruction->a;
            struct frame *outer = frame->scope;
            for (uint32_t i = 0; i < count; i++) {
                outer = outer->parent;
            }
            core_retain_object(outer);
            struct frame *joined = core_frame_new(context, outer, count);
            const struct frame *bound = frame->scope;
            for (uint32_t i = count; i > 0; i--, bound = bound->parent) {
                joined->slots[i - 1] = core_retain(bound->slots[0]);
            }
            core_release_object(context, frame->scope);
            frame->scope = joined;
            place++;
            break;
        }
        case OPERATION_AGAIN: {
            observe_at(context, fiber, frame, place);
            core_count_steps(context, 1);
            if (core_must_look(context, 0)) {
                goto limited;
            }
            uint16_t count = instruction->b;
            struct frame *outer = frame->scope;
            if (instruction->c == 1 && outer->object.references == 1 && outer->count == count) {
                fill_again(context, fiber, outer);
                place = instruction->a;
                break;
            }
            for (uint32_t i = 0; i < instruction->c; i++) {
                outer = outer->parent;
            }
            core_retain_object(outer);
            struct frame *scope = core_frame_new(context, outer, count);
            fiber->value_count -= count;
            memcpy(scope->slots, fiber->values + fiber->value_count,
                   count * sizeof scope->slots[0]);
            core_release_object(context, frame->scope);
            frame->scope = scope;
            place = instruction->a;
            break;
        }
        case OPERATION_VECTOR: {
            size_t first = fiber->value_count - instruction->a;
            struct vector *vector = core_vector_new(context);
            for (size_t i = first; i < fiber->value_count; i++) {
                vector = core_vector_append(context, vector, fiber->values[i]);
            }
            fiber->value_count = first;
            keep(fiber, core_vector(vector));
            place++;
            break;
        }
        case OPERATION_FILL: {
            size_t first = fiber->value_count - instruction->c;
            struct value result;
            istle_status status = core_fill_template(context, constants[instruction->a],
                                                     fiber->values + first, &result);
            core_drop_values(fiber, first);
            if (status != ISTLE_OK) {
                frame->place_in_code = place;
                fault(context, fiber);
                return;
            }
            keep(fiber, result);
            place++;
            break;
        }
        case OPERATION_FUNCTION:
            core_keep_value(
                fiber, core_function(make_function(context, frame->code->functions[instruction->a],
                                                   frame->scope)));
            place++;
            break;
        case OPERATION_MACRO:
            core_define_macro(context, constants[instruction->a].as.symbol,
                              core_function(make_function(
                                  context, frame->code->functions[instruction->c], frame->scope)));
            keep(fiber, core_nil());
            place++;
            break;
        case OPERATION_DEFINE: {
            struct symbol *symbol = constants[instruction->a].as.symbol;
            struct value value = fiber->values[fiber->value_count - 1];
            if (value.type == ISTLE_FUNCTION && value.as.function->name == NULL) {
                value.as.function->name = symbol;
            }
            core_define(context, symbol, core_retain(value));
            place++;
            break;
        }
        case OPERATION_DEFINE_START:
        case OPERATION_DOCUMENT:
        case OPERATION_DOCUMENTATION:
            frame->place_in_code = place;
            if (run_rare(context, fiber) != ISTLE_OK) {
                fault(context, fiber);
                return;
            }
            place++;
            break;
        case OPERATION_FAULT:
            core_fault(context, "%s", constants[instruction->a].as.string->bytes);
            context->fault_located = instruction->b != 0;
            frame->place_in_code = place;
            fault(context, fiber);
            return;
        case OPERATION_POSITION:
            /* Reached only where it marks a line, as others step over the one after them. */
            start_line(context, fiber, frame, place);
            place++;
            break;
        }
        continue;

        /*
         * An instruction that spent a step has to look at the limits (ADR-055). Without a fault, it
         * takes the step back and runs again. Kept here, since the code around it would be slower.
         */
    limited:
        frame->place_in_code = place;
        if (core_look(context, 0) != ISTLE_OK) {
            fault(context, fiber);
            return;
        }
        context->steps_until_look++;
    }
}

/* Goes on with the call that a function in C left when it paused the fiber, or that starts it. */
static void resume(istle_context *context, struct fiber *fiber) {
    struct activation *frame = innermost(fiber);
    size_t base = frame->call_base;
    struct function *function = fiber->values[base].as.function;
    frame->work = WORK_BODY;
    if (function->core == NULL && function->native == NULL) {
        if (core_spend(context, 1, 0) != ISTLE_OK) {
            fault(context, fiber);
            return;
        }
        if (frame->code == NULL) {
            replace_call(fiber, base, frame->next); /* it starts the fiber */
        } else {
            push_call(fiber, function, base, frame->next);
        }
        run(context, fiber);
        return;
    }
    enum called called = function->core != NULL
                             ? call_core(context, fiber, function->core, base)
                             : call_native(context, fiber, function->native, base);
    if (called == FAULTED) {
        fault(context, fiber);
        return;
    }
    if (called == PAUSED) {
        frame = innermost(fiber);
        frame->work = WORK_CALL;
        return;
    }
    frame = innermost(fiber);
    if (frame->code != NULL) {
        frame->place_in_code++;
        run(context, fiber);
        return;
    }
    /* The fiber only called the function, which gave its value. */
    struct value value = fiber->values[--fiber->value_count];
    core_pop(fiber);
    fiber->result = value;
    fiber->state = FIBER_ENDED;
}

void core_machine_step(istle_context *context, struct fiber *fiber) {
    if (fiber->activation_count == 0) { /* a fiber with nothing to do gives nil */
        fiber->state = FIBER_ENDED;
        return;
    }
    struct activation *frame = innermost(fiber);
    bool is_new = frame->work != WORK_CALL && frame->code == NULL;
    if (!is_new) {
        observe_between(context, "(between fibers)");
    }
    if (frame->work == WORK_CALL) {
        resume(context, fiber);
        return;
    }
    if (is_new) { /* an expression that was just read and expanded */
        frame->code = core_compile(context, frame->at, true);
        frame->place_in_code = 0;
        frame->work = WORK_BODY;
        reserve(fiber, frame->code->stack_size + 1);
        if (frame->code->stacked) {
            keep(fiber, core_nil()); /* where a call has its function */
        }
        observe_between(context, "(reading and compiling)");
    }
    run(context, fiber);
}
