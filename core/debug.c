#include "internal.h"

#include <string.h>

/*
 * The debugger (ADR-089). The machine of machine_debugged.c asks here whether to stop, at the
 * places where lines start, which the compiler marks, and at every instruction while a step is in
 * progress or somebody asked for a stop. Whoever started the debugger receives each stop, looks at
 * the program with the functions at the end of this file, and says how to go on.
 */

void istle_debug_start(istle_context *context, istle_debug_way way, istle_debug_report *report,
                       istle_debug_line *line, void *data) {
    istle_debug_stop(context);
    struct debug *debug = istle_allocate(sizeof *debug);
    *debug = (struct debug){.stepping = way != ISTLE_WAY_CONTINUE,
                            .way = way,
                            .most_calls = SIZE_MAX,
                            .modules = way == ISTLE_WAY_STEP ? SIZE_MAX : 0,
                            .report = report,
                            .line = line,
                            .data = data};
    atomic_init(&debug->asked, false);
    context->debug = debug;
}

void istle_debug_ask(istle_context *context) {
    atomic_store_explicit(&context->debug->asked, true, memory_order_relaxed);
}

void istle_debug_stop(istle_context *context) {
    istle_free(context->debug);
    context->debug = NULL;
}

void core_names_free(struct code_names *names) {
    if (names == NULL) {
        return;
    }
    for (uint32_t i = 0; i < names->scope_count; i++) {
        istle_free(names->scopes[i].names);
    }
    for (uint32_t i = 0; i < names->around_count; i++) {
        istle_free(names->around[i].names);
    }
    istle_free(names->scopes);
    istle_free(names->around);
    istle_free(names);
}

/* --- Stopping --- */

/* Starts a step from where the program is. */
static void go_on(const istle_context *context, istle_debug_way way) {
    struct debug *debug = context->debug;
    const struct fiber *fiber = context->current;
    size_t modules = core_modules_loading(context);
    debug->stepping = way != ISTLE_WAY_CONTINUE;
    debug->way = way;
    debug->fiber = fiber;
    debug->calls = fiber == NULL ? 0 : fiber->activation_count;
    debug->most_calls = SIZE_MAX;
    debug->modules = way == ISTLE_WAY_STEP ? SIZE_MAX : modules;
    if (fiber == NULL || way == ISTLE_WAY_STEP) {
        return;
    }
    debug->most_calls = debug->calls;
    if (way == ISTLE_WAY_FINISH && debug->calls > 0) {
        debug->most_calls--;
        if (debug->calls == 1 && fiber->activations[0].running == NULL) {
            /* Outside any function, it goes on to the end of the file. */
            debug->stepping = modules > 0;
            debug->modules = modules - 1;
        }
    }
}

/*
 * Tells the owner. Looking at values can fault and spends steps, so the fault and the limits of the
 * program are put aside meanwhile.
 */
static void stop(istle_context *context, istle_debug_reason reason) {
    struct debug *debug = context->debug;
    char *fault = context->fault;
    bool located = context->fault_located;
    bool at_caller = context->fault_at_caller;
    bool escapes = context->fault_escapes;
    size_t length = context->fault_length;
    int reached = context->reached;
    int64_t room = context->memory_limit == INT64_MAX ? 0 : INT64_MAX / 2;
    context->fault = NULL;
    context->memory_left += room;
    struct core_limits_state limits = core_limits_suspend(context);
    istle_scope scope = istle_scope_open(context);

    char *message = NULL;
    if (reason == ISTLE_STOP_FAULT && fault != NULL) { /* without the calls */
        size_t size = length > 0 ? length : strlen(fault);
        message = istle_allocate(size + 1);
        memcpy(message, fault, size);
        message[size] = '\0';
    }
    atomic_store_explicit(&debug->asked, false, memory_order_relaxed);
    istle_debug_way way = debug->report(context, reason, message, debug->data);
    istle_free(message);

    istle_scope_close(context, scope);
    core_limits_resume(context, &limits);
    context->memory_left -= room;
    core_clear_fault(context);
    context->fault = fault;
    context->fault_located = located;
    context->fault_at_caller = at_caller;
    context->fault_escapes = escapes;
    context->fault_length = length;
    context->reached = reached;
    if (way != ISTLE_WAY_AS_BEFORE) {
        go_on(context, way);
    }
}

static bool is_asked(const struct debug *debug) {
    return atomic_load_explicit(&debug->asked, memory_order_relaxed);
}

/* Whether a step can stop in this fiber, with the calls that it has. */
static bool can_end_step(const istle_context *context, const struct fiber *fiber) {
    const struct debug *debug = context->debug;
    if (!debug->stepping) {
        return false;
    }
    if (debug->fiber != NULL) {
        return debug->fiber == fiber && fiber->activation_count <= debug->most_calls;
    }
    return !fiber->expands && core_modules_loading(context) <= debug->modules;
}

/* Whether an instruction only ends what a line did, so that there is nothing to see before it. */
static bool ends_line(enum instruction_operation operation) {
    return operation == OPERATION_DISCARD || operation == OPERATION_UNSCOPE ||
           operation == OPERATION_STACK_UNSCOPE || operation == OPERATION_JUMP ||
           operation == OPERATION_RETURN;
}

void core_debug_instruction(istle_context *context, const struct fiber *fiber,
                            enum instruction_operation operation) {
    const struct debug *debug = context->debug;
    if (operation == OPERATION_POSITION) {
        return; /* the start of a line, which comes next */
    }
    if (is_asked(debug)) {
        stop(context, ISTLE_STOP_ASKED);
        return;
    }
    /* Back in the middle of a line whose call ended. */
    const struct activation *frame = &fiber->activations[fiber->activation_count - 1];
    if (debug->fiber == fiber && fiber->activation_count < debug->calls &&
        can_end_step(context, fiber) &&
        frame->code->positions[frame->place_in_code].source != NULL &&
        (debug->way == ISTLE_WAY_FINISH || !ends_line(operation))) {
        stop(context, ISTLE_STOP_STEP);
    }
}

void core_debug_line(istle_context *context, const struct fiber *fiber) {
    const struct debug *debug = context->debug;
    const struct activation *frame = &fiber->activations[fiber->activation_count - 1];
    const struct position *position = &frame->code->positions[frame->place_in_code];
    if (is_asked(debug)) {
        stop(context, ISTLE_STOP_ASKED);
    } else if (debug->line(position->source->name, position->line, debug->data)) {
        stop(context, ISTLE_STOP_LINE);
    } else if (can_end_step(context, fiber)) {
        stop(context, ISTLE_STOP_STEP);
    }
}

/*
 * The call that a step to the next line follows ends here, unless the function calls itself, which
 * is how some loops are written.
 */
void core_debug_tail_call(istle_context *context, const struct fiber *fiber,
                          const struct function *function) {
    struct debug *debug = context->debug;
    const struct function *running = fiber->activations[fiber->activation_count - 1].running;
    if (debug->stepping && debug->way == ISTLE_WAY_NEXT && debug->fiber == fiber &&
        fiber->activation_count == debug->most_calls &&
        (running == NULL || running->code != function->code)) {
        debug->most_calls--;
    }
}

void core_debug_fiber_end(istle_context *context, const struct fiber *fiber) {
    struct debug *debug = context->debug;
    if (debug->fiber == fiber) {
        debug->fiber = NULL; /* the step goes on to the next line of any */
    }
}

void core_debug_wait(istle_context *context) {
    if (is_asked(context->debug)) {
        stop(context, ISTLE_STOP_ASKED);
    }
}

void core_debug_fault(istle_context *context) { stop(context, ISTLE_STOP_FAULT); }

/* --- Looking at the program --- */

static uint64_t find_awaited(const istle_context *context, const struct fiber *fiber) {
    for (const struct fiber *other = context->fibers; other != NULL;
         other = other->next_in_context) {
        if (fiber->queue == &other->waiters) {
            return other->number;
        }
    }
    return 0;
}

static istle_debug_state state_of(const struct fiber *fiber, uint64_t awaited) {
    if (fiber->state != FIBER_WAITING) {
        return fiber->state == FIBER_RUNNING ? ISTLE_FIBER_RUNNING : ISTLE_FIBER_READY;
    }
    return awaited != 0                  ? ISTLE_FIBER_WAITS_FIBER
           : fiber->sending_to != NULL   ? ISTLE_FIBER_WAITS_SENDING
           : fiber->receiver_count > 0   ? ISTLE_FIBER_WAITS_RECEIVING
           : fiber->wait.descriptor >= 0 ? ISTLE_FIBER_WAITS_STREAM
                                         : ISTLE_FIBER_WAITS_TIME;
}

static bool is_alive(const struct fiber *fiber) {
    return fiber->state != FIBER_ENDED && fiber->state != FIBER_FAULTED;
}

void istle_debug_fibers(istle_context *context, istle_debug_fiber **fibers, size_t *count) {
    size_t alive = 0;
    for (const struct fiber *fiber = context->fibers; fiber != NULL;
         fiber = fiber->next_in_context) {
        alive += is_alive(fiber);
    }
    *count = alive;
    *fibers = istle_allocate((alive + 1) * sizeof **fibers);
    for (struct fiber *fiber = context->fibers; fiber != NULL; fiber = fiber->next_in_context) {
        if (!is_alive(fiber)) {
            continue;
        }
        uint64_t awaited = find_awaited(context, fiber);
        /* The context has the newest one first. */
        (*fibers)[--alive] = (istle_debug_fiber){
            .fiber = core_handle(context, core_retain(core_fiber(fiber))),
            .number = fiber->number,
            .state = state_of(fiber, awaited),
            .is_current = fiber == context->current,
            .waits_for = awaited,
        };
    }
}

/* The activation of a call, from the innermost one, or NULL. Those only about to call are none. */
static const struct activation *find_call(const struct fiber *fiber, size_t call) {
    for (size_t i = fiber->activation_count; i > 0; i--) {
        if (fiber->activations[i - 1].code != NULL && call-- == 0) {
            return &fiber->activations[i - 1];
        }
    }
    return NULL;
}

static istle_debug_call describe(const struct activation *activation) {
    const struct function *function = activation->running;
    const struct position *position = &activation->code->positions[activation->place_in_code];
    istle_debug_call call = {0};
    if (function != NULL) {
        call.name = function->name == NULL ? "function" : function->name->name;
        if (position->source == NULL && function->body != NULL) {
            position = &function->body->position;
        }
    }
    if (position->source != NULL) {
        call.source = position->source->name;
        call.line = position->line;
        call.column = position->column;
        call.macro = position->macro == NULL ? NULL : position->macro->name;
    }
    return call;
}

void istle_debug_calls(istle_context *context, istle_value fiber, istle_debug_call **calls,
                       size_t *count) {
    (void)context;
    const struct fiber *looked = fiber->value.as.fiber;
    *count = 0;
    *calls = istle_allocate((looked->activation_count + 1) * sizeof **calls);
    for (size_t i = looked->activation_count; i > 0; i--) {
        if (looked->activations[i - 1].code != NULL) {
            (*calls)[(*count)++] = describe(&looked->activations[i - 1]);
        }
    }
}

/* What was told so far, to leave out the names that others hide. */
struct told {
    const struct symbol **names;
    size_t count;
    size_t capacity;
};

static void tell(istle_context *context, struct told *told, const struct symbol *name,
                 struct value value, istle_debug_name *report, void *data) {
    /* A dot is in the names that macros made unique, and in those that modules keep private. */
    if (name->module == NULL && strchr(name->name, '.') != NULL) {
        return;
    }
    for (size_t i = 0; i < told->count; i++) {
        if (told->names[i] == name) {
            return;
        }
    }
    told->names = core_make_room(told->names, told->count, &told->capacity, sizeof *told->names);
    told->names[told->count++] = name;
    size_t length = strcspn(name->name, ".");
    char *shown = istle_allocate(length + 1);
    memcpy(shown, name->name, length);
    shown[length] = '\0';
    bool taken = value.type == ISTLE_NIL && value.as.integer == CORE_TAKEN;
    report(context, shown, taken ? NULL : core_handle(context, core_retain(value)), data);
    istle_free(shown);
}

void istle_debug_names(istle_context *context, istle_value fiber, size_t call,
                       istle_debug_name *report, void *data) {
    const struct fiber *looked = fiber->value.as.fiber;
    const struct activation *activation = find_call(looked, call);
    if (activation == NULL || activation->code->names == NULL) {
        return;
    }
    const struct code *code = activation->code;
    const struct frame *frame = activation->scope;
    struct told told = {0};
    for (uint32_t i = code->names->scope_count; i > 0; i--) {
        const struct name_scope *scope = &code->names->scopes[i - 1];
        if (activation->place_in_code < scope->from || activation->place_in_code >= scope->to) {
            continue;
        }
        const struct value *slots =
            code->stacked ? looked->values + activation->base + 1 + scope->place : frame->slots;
        for (uint32_t j = 0; j < scope->count; j++) {
            tell(context, &told, scope->names[j], slots[j], report, data);
        }
        if (!code->stacked) {
            frame = frame->parent;
        }
    }
    for (uint32_t i = 0; i < code->names->around_count; i++, frame = frame->parent) {
        const struct name_scope *scope = &code->names->around[i];
        for (uint32_t j = 0; j < scope->count; j++) {
            tell(context, &told, scope->names[j], frame->slots[j], report, data);
        }
    }
    istle_free(told.names);
}

istle_status istle_debug_global(istle_context *context, istle_value fiber, size_t call,
                                const char *name, istle_value *value) {
    const struct activation *activation =
        fiber == NULL ? NULL : find_call(fiber->value.as.fiber, call);
    const struct symbol *source =
        activation == NULL ? NULL : activation->code->positions[activation->place_in_code].source;
    const struct symbol *symbol = core_name_in_file(context, source, name, strlen(name));
    if (symbol->special != NOT_SPECIAL) {
        return core_fault(context, "%s is a special form", name);
    }
    if (!symbol->defined) {
        return core_fault(context,
                          core_is_pending(symbol) ? "%s was not used yet, so it has no value"
                                                  : "%s is not defined here",
                          name);
    }
    if (symbol->macro) {
        return core_fault(context, "%s is a macro", name);
    }
    *value = core_handle(context, core_retain(symbol->global));
    return ISTLE_OK;
}
