#include "internal.h"

#include <string.h>

/*
 * Fibers (ADR-017): which one runs, what the others wait for and how an event loop wakes them. The
 * evaluator in eval.c does the work of each one.
 *
 * A fiber that has not ended owns one reference to itself, so it goes on even if the program
 * forgets it.
 */

#define EVENTS_AT_ONCE 64

/* --- Queues --- */

void core_fiber_enqueue(struct fiber_queue *queue, struct fiber *fiber) {
    fiber->queue = queue;
    fiber->previous = queue->last;
    fiber->next = NULL;
    if (queue->last == NULL) {
        queue->first = fiber;
    } else {
        queue->last->next = fiber;
    }
    queue->last = fiber;
    queue->count++;
}

/* --- Timers --- */

static bool comes_before(const struct fiber *a, const struct fiber *b) {
    return a->deadline < b->deadline ||
           (a->deadline == b->deadline && a->timer_order < b->timer_order);
}

static void place_timer(struct fiber *fiber, size_t place) {
    fiber->context->timers[place - 1] = fiber;
    fiber->timer = place;
}

/* Moves a timer from a place that is free to where it belongs, up or down the heap. */
static void settle_timer(struct fiber *fiber, size_t place) {
    istle_context *context = fiber->context;
    struct fiber **timers = context->timers;
    while (place > 1 && comes_before(fiber, timers[place / 2 - 1])) {
        place_timer(timers[place / 2 - 1], place);
        place /= 2;
    }
    for (;;) {
        size_t child = place * 2;
        if (child < context->timer_count && comes_before(timers[child], timers[child - 1])) {
            child++;
        }
        if (child > context->timer_count || comes_before(fiber, timers[child - 1])) {
            break;
        }
        place_timer(timers[child - 1], place);
        place = child;
    }
    place_timer(fiber, place);
}

/*
 * The clock of the event loop leaves out the fraction of the current millisecond, so one more makes
 * sure that the wait is never shorter than it should.
 */
void core_fiber_limit(istle_context *context, struct fiber *fiber, int64_t timeout) {
    int64_t now = context->event_loop->now(context->event_loop_data);
    fiber->deadline = now >= INT64_MAX - timeout ? INT64_MAX : now + timeout + 1;
    fiber->timer_order = context->timers_created++;
    context->timers = core_make_room(context->timers, context->timer_count,
                                     &context->timer_capacity, sizeof(struct fiber *));
    context->timer_count++;
    settle_timer(fiber, context->timer_count);
}

static void remove_timer(struct fiber *fiber) {
    istle_context *context = fiber->context;
    size_t place = fiber->timer;
    if (place == 0) {
        return;
    }
    fiber->timer = 0;
    struct fiber *last = context->timers[--context->timer_count];
    if (last != fiber) {
        settle_timer(last, place);
    }
}

/* Takes the fiber out of the queues that it is in, if any, and forgets what it was waiting for. */
static void dequeue(struct fiber *fiber) {
    struct fiber_queue *queue = fiber->queue;
    if (queue != NULL) {
        *(fiber->previous == NULL ? &queue->first : &fiber->previous->next) = fiber->next;
        *(fiber->next == NULL ? &queue->last : &fiber->next->previous) = fiber->previous;
        queue->count--;
        fiber->queue = NULL;
    }
    if (fiber->receivers != NULL) {
        core_channel_leave_lines(fiber);
    }
    remove_timer(fiber);
    if (fiber->wait.descriptor >= 0) {
        fiber->context->watched--;
        fiber->wait.descriptor = -1;
    }
    if (fiber->awaited_stream != NULL) {
        fiber->awaited_stream->waiting--;
        fiber->awaited_stream = NULL;
    }
}

/* --- Lifetime --- */

struct fiber *core_fiber_new(istle_context *context) {
    struct fiber *fiber = core_allocate(context, sizeof *fiber);
    *fiber = (struct fiber){.object = core_object(context, OBJECT_FIBER),
                            .context = context,
                            .next_in_context = context->fibers,
                            .link = &context->fibers,
                            .state = FIBER_READY,
                            .received = core_nil(),
                            .wait.descriptor = -1};
    if (context->fibers != NULL) {
        context->fibers->link = &fiber->next_in_context;
    }
    context->fibers = fiber;
    return fiber;
}

static void unlink_from_context(struct fiber *fiber) {
    if (fiber->link == NULL) {
        return;
    }
    *fiber->link = fiber->next_in_context;
    if (fiber->next_in_context != NULL) {
        fiber->next_in_context->link = fiber->link;
    }
    fiber->link = NULL;
}

struct value core_fiber_free(struct fiber *fiber) {
    struct value result = fiber->result;
    if (result.type == ISTLE_ERROR && !fiber->awaited) {
        struct node **tail = &fiber->context->lost_errors;
        while (*tail != NULL) {
            tail = &(*tail)->rest;
        }
        *tail = core_node_new(fiber->context, result, NULL);
        (*tail)->position = fiber->origin.position;
        result = core_nil();
    }
    unlink_from_context(fiber);
    core_free(fiber->context, fiber->activations,
              fiber->activation_capacity * sizeof fiber->activations[0]);
    core_free(fiber->context, fiber->values, fiber->value_capacity * sizeof fiber->values[0]);
    return result;
}

/* Fibers can refer to each other, even in circles, so each one is emptied. */
void core_fibers_destroy(istle_context *context) {
    while (context->fibers != NULL) {
        struct fiber *fiber = context->fibers;
        bool unfinished = fiber->state != FIBER_ENDED && fiber->state != FIBER_FAULTED;
        struct value result = fiber->result;
        core_retain_object(fiber);
        unlink_from_context(fiber);
        dequeue(fiber);
        core_unwind(context, fiber);
        fiber->state = FIBER_FAULTED;
        fiber->result = core_nil();
        core_release(context, result);
        core_release(context, fiber->received);
        fiber->received = core_nil();
        if (unfinished) {
            core_release_object(context, fiber);
        }
        core_release_object(context, fiber);
    }
    for (size_t i = 0; i < context->watch_capacity; i++) {
        istle_free(context->watches[i]);
    }
    istle_free(context->watches);
    istle_free(context->timers);
    if (context->event_loop != NULL && context->event_loop->release != NULL) {
        context->event_loop->release(context->event_loop_data);
    }
}

istle_status core_check_lost_errors(istle_context *context) {
    struct node *lost = context->lost_errors;
    if (lost == NULL) {
        return ISTLE_OK;
    }
    context->lost_errors = lost->rest;
    lost->rest = NULL;
    core_fault_uncaught(context, lost->first);
    core_locate_fault(context, lost->position);
    core_tell_fault(context);
    core_release_object(context, lost);
    return ISTLE_FAULT;
}

/* --- Waiting --- */

void core_fiber_wake(struct fiber *fiber) {
    dequeue(fiber);
    core_fiber_start(fiber);
}

/* Makes sure that a fault of the event loop has a message. */
static istle_status check_event_loop(istle_context *context, istle_status status) {
    if (status != ISTLE_OK && context->fault == NULL) {
        core_fault(context, "the event loop faulted without a message");
    }
    return status == ISTLE_OK ? ISTLE_OK : ISTLE_FAULT;
}

/* Tells the event loop what the fibers that wait for a descriptor need, if that has changed. */
static istle_status update_watch(istle_context *context, int descriptor) {
    struct watch *watch = context->watches[descriptor];
    istle_event event = {.descriptor = descriptor};
    for (const struct fiber *fiber = watch->fibers.first; fiber != NULL; fiber = fiber->next) {
        event.reading = event.reading || !fiber->wait.writing;
        event.writing = event.writing || fiber->wait.writing;
    }
    if (event.reading == watch->reading && event.writing == watch->writing) {
        return ISTLE_OK;
    }
    watch->reading = event.reading;
    watch->writing = event.writing;
    bool always_ready = false;
    core_clear_fault(context);
    istle_status status =
        context->event_loop->watch(context, context->event_loop_data, &event, &always_ready);
    if (status == ISTLE_OK && always_ready) {
        watch->reading = false;
        watch->writing = false;
        while (watch->fibers.first != NULL) {
            core_fiber_wake(watch->fibers.first);
        }
    }
    return check_event_loop(context, status);
}

/* Does the same after a fiber stopped waiting for the descriptor, if it was for any. */
static istle_status stop_watching(istle_context *context, int descriptor) {
    return descriptor < 0 ? ISTLE_OK : update_watch(context, descriptor);
}

static struct watch *find_watch(istle_context *context, int descriptor) {
    size_t index = (size_t)descriptor;
    if (index >= context->watch_capacity) {
        size_t capacity = (index + 1) * 2;
        context->watches = istle_reallocate(context->watches, capacity * sizeof(struct watch *));
        for (size_t i = context->watch_capacity; i < capacity; i++) {
            context->watches[i] = NULL;
        }
        context->watch_capacity = capacity;
    }
    if (context->watches[index] == NULL) {
        context->watches[index] = istle_allocate(sizeof(struct watch));
        *context->watches[index] = (struct watch){0};
    }
    return context->watches[index];
}

/*
 * Pauses a fiber that is in no queue. Without anything to wait for, it only goes to the end of the
 * line. The stream can be NULL.
 */
static istle_status pause_for(istle_context *context, struct fiber *fiber, struct resource *stream,
                              const istle_wait *wait) {
    if (wait->timeout < 0) {
        return core_fault(context, "cannot wait for a negative time");
    }
    bool watching = wait->descriptor >= 0;
    if (context->event_loop == NULL || (!watching && wait->timeout == 0)) {
        core_fiber_start(fiber);
        return ISTLE_OK;
    }
    enum fiber_state state = fiber->state;
    fiber->state = FIBER_WAITING;
    fiber->wait = *wait;
    fiber->awaited_stream = stream;
    if (stream != NULL) {
        stream->waiting++;
    }
    if (wait->timeout > 0) {
        core_fiber_limit(context, fiber, wait->timeout);
    }
    if (!watching) {
        fiber->wait.descriptor = -1;
        return ISTLE_OK;
    }
    core_fiber_enqueue(&find_watch(context, wait->descriptor)->fibers, fiber);
    context->watched++;
    if (update_watch(context, wait->descriptor) != ISTLE_OK) {
        dequeue(fiber);
        fiber->state = state;
        return ISTLE_FAULT;
    }
    return ISTLE_OK;
}

/* Pauses the current fiber in the middle of a call, which another one will replace. */
static istle_status pause_call(istle_context *context, struct resource *stream,
                               const istle_wait *wait, istle_function *next, size_t count,
                               const istle_value *arguments) {
    struct fiber *fiber = context->current;
    if (pause_for(context, fiber, stream, wait) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    core_prepare_call(fiber, core_function(core_function_new(context, next, NULL, NULL, NULL)));
    for (size_t i = 0; i < count; i++) {
        core_prepare_argument(fiber, core_retain(arguments[i]->value));
    }
    return ISTLE_OK;
}

istle_status core_pause_for_stream(istle_context *context, istle_value stream,
                                   const istle_wait *wait, istle_function *next, size_t count,
                                   const istle_value *arguments) {
    return pause_call(context, stream->value.as.resource, wait, next, count, arguments);
}

istle_status istle_pause(istle_context *context, const istle_wait *wait, istle_function *next,
                         size_t count, const istle_value *arguments) {
    if (context->current == NULL || context->current->state != FIBER_RUNNING) {
        return core_fault(context, "there is no running fiber to pause");
    }
    return pause_call(context, NULL, wait, next, count, arguments);
}

istle_status core_wake_waiters(istle_context *context, struct resource *stream) {
    struct fiber *fiber = context->fibers;
    while (stream->waiting > 0 && fiber != NULL) {
        if (fiber->awaited_stream == stream) {
            int descriptor = fiber->wait.descriptor;
            core_fiber_wake(fiber);
            if (stop_watching(context, descriptor) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
        }
        fiber = fiber->next_in_context;
    }
    return ISTLE_OK;
}

/* Gives what the fibers wait for about a descriptor, or NULL if none ever did. */
static struct watch *get_watch(const istle_context *context, int descriptor) {
    bool known = descriptor >= 0 && (size_t)descriptor < context->watch_capacity;
    return known ? context->watches[descriptor] : NULL;
}

istle_status istle_wake(istle_context *context, int descriptor) {
    struct watch *watch = get_watch(context, descriptor);
    if (watch == NULL) {
        return ISTLE_OK;
    }
    while (watch->fibers.first != NULL) {
        core_fiber_wake(watch->fibers.first);
    }
    return update_watch(context, descriptor);
}

static istle_status handle_event(istle_context *context, const istle_event *event) {
    const struct watch *watch = get_watch(context, event->descriptor);
    if (watch == NULL) {
        return ISTLE_OK;
    }
    struct fiber *fiber = watch->fibers.first;
    while (fiber != NULL) {
        struct fiber *next = fiber->next;
        if (fiber->wait.writing ? event->writing : event->reading) {
            core_fiber_wake(fiber);
        }
        fiber = next;
    }
    return update_watch(context, event->descriptor);
}

/* How long the event loop can sleep before a deadline. */
static int64_t find_timeout(const istle_context *context) {
    if (context->timer_count == 0 && !context->time_limited) {
        return -1;
    }
    int64_t now = context->event_loop->now(context->event_loop_data);
    int64_t deadline = context->time_limited ? context->time_limit : INT64_MAX;
    if (context->timer_count > 0 && context->timers[0]->deadline < deadline) {
        deadline = context->timers[0]->deadline;
    }
    return deadline > now ? deadline - now : 0;
}

/* Wakes the fibers whose deadlines have passed, from the earliest one on. */
static istle_status wake_timers(istle_context *context) {
    if (context->timer_count == 0) {
        return ISTLE_OK;
    }
    int64_t now = context->event_loop->now(context->event_loop_data);
    while (context->timer_count > 0 && context->timers[0]->deadline <= now) {
        struct fiber *fiber = context->timers[0];
        int descriptor = fiber->wait.descriptor;
        core_channel_time_out(fiber);
        core_fiber_wake(fiber);
        if (stop_watching(context, descriptor) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* How long the debugger lets the event loop sleep at once, in milliseconds. */
enum { DEBUG_WAIT = 100 };

/* Wakes the fibers whose descriptors are ready or whose deadlines have passed. */
static istle_status ask_event_loop(istle_context *context, bool block) {
    istle_event events[EVENTS_AT_ONCE];
    size_t count = 0;
    int64_t timeout = block ? find_timeout(context) : 0;
    if (context->debug != NULL && block) {
        core_debug_wait(context);
        /* A signal that asks to stop can come right before the wait, which would not see it. */
        timeout = timeout < 0 || timeout > DEBUG_WAIT ? DEBUG_WAIT : timeout;
    }
    core_clear_fault(context);
    istle_status status = context->event_loop->wait(context, context->event_loop_data, timeout,
                                                    events, EVENTS_AT_ONCE, &count);
    if (check_event_loop(context, status) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < count && i < EVENTS_AT_ONCE; i++) {
        if (handle_event(context, &events[i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return wake_timers(context);
}

/* --- Running --- */

static bool has_ended(const struct fiber *fiber) {
    return fiber->state == FIBER_ENDED || fiber->state == FIBER_FAULTED;
}

void core_fiber_start(struct fiber *fiber) {
    fiber->state = FIBER_READY;
    core_fiber_enqueue(&fiber->context->ready, fiber);
}

/* Lets go of a fiber that has just ended. */
static void finish(struct fiber *fiber) {
    while (fiber->waiters.first != NULL) {
        core_fiber_wake(fiber->waiters.first);
    }
    core_release_object(fiber->context, fiber);
}

/* The current fault comes before any that the event loop may give. */
void core_cancel_pause(istle_context *context, struct fiber *fiber) {
    int descriptor = fiber->wait.descriptor;
    char *fault = context->fault;
    bool located = context->fault_located;
    bool escapes = context->fault_escapes;
    size_t length = context->fault_length;
    int reached = context->reached;
    dequeue(fiber);
    fiber->state = FIBER_RUNNING;
    context->fault = NULL;
    stop_watching(context, descriptor);
    istle_free(context->fault);
    context->fault = fault;
    context->fault_located = located;
    context->fault_escapes = escapes;
    context->fault_length = length;
    context->reached = reached;
}

struct value core_make_error(istle_context *context, const char *kind, const char *message) {
    size_t length = strlen(message);
    struct string *text = core_string_new(context, length);
    memcpy(text->bytes, message, length);
    struct value result = core_error(
        context, core_keyword(core_intern(context, kind, strlen(kind))), core_string(text), NULL);
    core_release_object(context, text);
    return result;
}

/*
 * Ends a fiber that is ready or paused, as cancel does (ADR-035). It leaves what it waits for, and
 * what it was evaluating is dropped. Nobody has to receive its error.
 */
static istle_status cancel_paused(istle_context *context, struct fiber *fiber) {
    int descriptor = fiber->wait.descriptor;
    core_channel_withdraw(fiber);
    dequeue(fiber);
    istle_status status = stop_watching(context, descriptor);
    core_unwind(context, fiber);
    fiber->result = core_make_error(context, "cancelled", "the fiber was cancelled");
    fiber->awaited = true;
    fiber->state = FIBER_ENDED;
    finish(fiber);
    return status;
}

/* Ends a paused fiber with the current fault. */
static void abandon(istle_context *context, struct fiber *fiber) {
    core_channel_withdraw(fiber);
    core_cancel_pause(context, fiber);
    core_unwind(context, fiber);
    fiber->state = FIBER_FAULTED;
    finish(fiber);
}

/* A part of the message of a fault as a string, with a mark for each byte that is not UTF-8. */
static struct value fault_text(istle_context *context, size_t length) {
    struct string *text = core_string_new(context, length);
    memcpy(text->bytes, context->fault, length);
    size_t valid = 0;
    while ((valid += core_utf8_prefix(text->bytes + valid, length - valid)) < length) {
        text->bytes[valid] = '?';
    }
    return core_string(text);
}

/*
 * Whether the current fault, which ended the fiber, stays in it: one of its own, and not of a limit
 * that the whole program shares. That of nesting belongs to each fiber.
 */
static bool is_contained(const istle_context *context, const struct fiber *fiber) {
    return fiber->supervised && !context->fault_escapes &&
           (context->reached == CORE_NO_LIMIT || context->reached == ISTLE_LIMIT_NESTING);
}

/* Ends a fiber that faulted with an error that has the fault, for whoever waits (ADR-084). */
static void contain(istle_context *context, struct fiber *fiber) {
    size_t length = strlen(context->fault);
    struct value kind = core_keyword(core_intern(context, "faulted", strlen("faulted")));
    struct value message =
        fault_text(context, context->fault_length > 0 ? context->fault_length : length);
    struct value report = core_keyword(core_intern(context, "report", strlen("report")));
    struct value details = core_table(
        core_table_put(context, core_table_new(context), report, fault_text(context, length)));
    fiber->result = core_error(context, kind, message, &details);
    fiber->state = FIBER_ENDED;
    core_release(context, message);
    core_release(context, details);
    core_clear_fault(context);
}

/*
 * Runs a fiber until it pauses or ends. Faults if it does, unless the fault stays in it, or if an
 * error was lost meanwhile.
 */
static istle_status run_turn(istle_context *context, struct fiber *fiber) {
    struct fiber *previous = context->current;
    context->current = fiber;
    fiber->state = FIBER_RUNNING;
    core_step(context, fiber);
    context->current = previous;
    if (fiber->state == FIBER_FAULTED && is_contained(context, fiber)) {
        contain(context, fiber);
    }
    bool faulted = fiber->state == FIBER_FAULTED;
    if (has_ended(fiber)) {
        fiber->cancelling = false;
        finish(fiber);
    } else if (fiber->cancelling) {
        fiber->cancelling = false;
        if (cancel_paused(context, fiber) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return faulted ? ISTLE_FAULT : core_check_lost_errors(context);
}

/*
 * Runs the fiber whose turn it is, or waits until there is one. The event loop is asked once for
 * each round of turns, so fibers that never wait do not keep others from noticing that they can go
 * on. Sets *idle if no fiber can.
 */
static istle_status run_next(istle_context *context, bool *idle) {
    if (context->time_limited && core_check_limits(context) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct fiber_queue *ready = &context->ready;
    bool has_waits = context->watched > 0 || context->timer_count > 0;
    if (!has_waits) {
        context->turns = ready->count;
    } else if (ready->count == 0 || context->turns == 0) {
        if (ask_event_loop(context, ready->count == 0) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        context->turns = ready->count;
    }
    struct fiber *fiber = ready->first;
    if (fiber == NULL) {
        *idle = !has_waits;
        return ISTLE_OK;
    }
    context->turns -= context->turns > 0 ? 1 : 0;
    dequeue(fiber);
    return run_turn(context, fiber);
}

static istle_status fault_stuck(istle_context *context) {
    core_fault(context, "cannot go on: every fiber waits for another one");
    core_tell_fault(context);
    return ISTLE_FAULT;
}

/*
 * Runs fibers until this one ends, which the status is about unless another one faults first. Then
 * this one is abandoned, and the fault is not of the fiber that waits for it here either.
 */
static istle_status run_until_end(istle_context *context, struct fiber *fiber,
                                  istle_status status) {
    while (status == ISTLE_OK && !has_ended(fiber)) {
        bool idle = false;
        status = run_next(context, &idle);
        if (idle) {
            status = fault_stuck(context);
        }
    }
    if (status != ISTLE_OK && fiber->state != FIBER_FAULTED) {
        context->fault_escapes = true;
    }
    if (!has_ended(fiber)) {
        abandon(context, fiber);
    }
    return status;
}

istle_status core_fiber_run(istle_context *context, struct fiber *fiber, const char *activity,
                            struct value *result) {
    core_retain_object(fiber); /* since it lets go of itself when it ends */
    fiber->awaited = true;
    istle_status status = core_enter(context, activity);
    if (status == ISTLE_OK) {
        status = run_until_end(context, fiber, run_turn(context, fiber));
        context->depth--;
    } else {
        abandon(context, fiber);
    }
    if (status == ISTLE_OK) {
        *result = fiber->result;
        fiber->result = core_nil();
    }
    core_release_object(context, fiber);
    return status;
}

istle_status core_evaluate(istle_context *context, const struct node *at, struct value *result) {
    struct fiber *fiber = core_fiber_new(context);
    core_prepare_expression(fiber, at);
    return core_fiber_run(context, fiber, "evaluation", result);
}

/* --- From C --- */

istle_status istle_wait_for(istle_context *context, const istle_wait *wait) {
    if (core_enter(context, "waiting") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    /* A fiber with nothing to do takes the place of the caller. */
    struct fiber *fiber = core_fiber_new(context);
    istle_status status = pause_for(context, fiber, NULL, wait);
    core_retain_object(fiber);
    if (status == ISTLE_OK) {
        status = run_until_end(context, fiber, status);
    } else {
        abandon(context, fiber);
    }
    core_release_object(context, fiber);
    context->depth--;
    return status;
}

/* Finds the oldest fiber left that cannot end well. */
static struct fiber *find_unresolved(const istle_context *context) {
    struct fiber *found = NULL;
    for (struct fiber *fiber = context->fibers; fiber != NULL; fiber = fiber->next_in_context) {
        if (fiber->state == FIBER_WAITING ||
            (fiber->result.type == ISTLE_ERROR && !fiber->awaited)) {
            found = fiber;
        }
    }
    return found;
}

istle_status istle_run(istle_context *context) {
    istle_status status = core_check_limits(context);
    if (status == ISTLE_OK) {
        status = core_check_lost_errors(context);
    }
    bool idle = false;
    while (status == ISTLE_OK && !idle) {
        status = run_next(context, &idle);
    }
    if (status != ISTLE_OK) {
        return status;
    }
    struct fiber *fiber = find_unresolved(context);
    if (fiber == NULL) {
        return ISTLE_OK;
    }
    if (fiber->state == FIBER_WAITING) {
        fault_stuck(context);
        abandon(context, fiber);
    } else {
        fiber->awaited = true;
        core_fault_uncaught(context, fiber->result);
        core_locate_fault(context, fiber->origin.position);
        core_tell_fault(context);
    }
    return ISTLE_FAULT;
}

istle_status istle_event_loop_set(istle_context *context, const istle_event_loop *event_loop,
                                  void *data) {
    if (context->event_loop != NULL) {
        return core_fault(context, "there is an event loop already");
    }
    context->event_loop = event_loop;
    context->event_loop_data = data;
    return ISTLE_OK;
}

/* --- Functions --- */

/* The subject is that of the fault about the arguments of the function. */
static istle_status start(istle_context *context, const char *name, const char *subject,
                          bool supervised, size_t count, const istle_value *arguments,
                          istle_value *result) {
    if (count == 0) {
        return core_fault(context, "%s: expected at least 1 argument, got 0", name);
    }
    struct value function = arguments[0]->value;
    if (function.type != ISTLE_FUNCTION) {
        return core_fault(context, "%s: expected a function, got %s", name,
                          core_type_name(function.type));
    }
    if (core_check_argument_count(context, subject, "", function.as.function, count - 1) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct fiber *current = context->current;
    struct fiber *fiber = core_fiber_new(context);
    fiber->supervised = supervised;
    fiber->number = ++context->fibers_started;
    fiber->origin.position = core_fiber_position(current);
    core_prepare_call(fiber, core_retain(function));
    for (size_t i = 1; i < count; i++) {
        core_prepare_argument(fiber, core_retain(arguments[i]->value));
    }
    core_fiber_start(fiber);
    *result = core_handle(context, core_retain(core_fiber(fiber)));
    return ISTLE_OK;
}

istle_status core_start(istle_context *context, size_t count, const istle_value *arguments,
                        istle_value *result) {
    return start(context, "start", "start: the function ", false, count, arguments, result);
}

istle_status core_start_supervised(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    return start(context, "start-supervised", "start-supervised: the function ", true, count,
                 arguments, result);
}

/* Gives the error of a wait whose limit ran out. */
static void time_out(istle_context *context, istle_value *result) {
    *result = core_handle(context,
                          core_make_error(context, "timed-out", "the fiber did not end in time"));
}

/*
 * Gives the value of a fiber that has ended, or puts the current one among those that wait for it,
 * to call the function again with the same arguments. With a timeout above 0, it waits for that
 * long at most.
 */
static istle_status wait_or_pause(istle_context *context, struct fiber *fiber, int64_t timeout,
                                  istle_function *again, size_t count, const istle_value *arguments,
                                  istle_value *result) {
    if (fiber->state == FIBER_FAULTED) {
        return core_fault(context, "wait: the fiber ended with a fault");
    }
    if (fiber->state == FIBER_ENDED) {
        fiber->awaited = true;
        *result = core_handle(context, core_retain(fiber->result));
        return ISTLE_OK;
    }
    struct fiber *current = context->current;
    core_prepare_call(current, core_function(core_function_new(context, again, NULL, NULL, NULL)));
    for (size_t i = 0; i < count; i++) {
        core_prepare_argument(current, core_retain(arguments[i]->value));
    }
    current->state = FIBER_WAITING;
    core_fiber_enqueue(&fiber->waiters, current);
    if (timeout > 0) {
        core_fiber_limit(context, current, timeout);
    }
    return ISTLE_OK;
}

/* Receives the fiber and the deadline by the clock of the event loop. */
static istle_status wait_until(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    struct fiber *fiber = arguments[0]->value.as.fiber;
    int64_t deadline = arguments[1]->value.as.integer;
    int64_t now = context->event_loop->now(context->event_loop_data);
    if (!has_ended(fiber) && now >= deadline) {
        time_out(context, result);
        return ISTLE_OK;
    }
    return wait_or_pause(context, fiber, deadline - now, wait_until, count, arguments, result);
}

istle_status core_wait(istle_context *context, size_t count, const istle_value *arguments,
                       istle_value *result) {
    if (count != 1 && count != 2) {
        return core_fault(context, "wait: expected 1 or 2 arguments, got %zu", count);
    }
    struct value awaited = arguments[0]->value;
    if (awaited.type != ISTLE_FIBER) {
        return core_fault(context, "wait: expected a fiber, got %s", core_type_name(awaited.type));
    }
    struct fiber *fiber = awaited.as.fiber;
    if (count == 1) {
        return wait_or_pause(context, fiber, 0, core_wait, count, arguments, result);
    }
    struct value limit = arguments[1]->value;
    if (limit.type != ISTLE_INTEGER || limit.as.integer < 0) {
        return core_fault(context, "wait: expected a limit of milliseconds, 0 or more");
    }
    if (has_ended(fiber)) {
        return wait_or_pause(context, fiber, 0, core_wait, 1, arguments, result);
    }
    if (limit.as.integer == 0) {
        time_out(context, result);
        return ISTLE_OK;
    }
    if (context->event_loop == NULL) {
        return core_fault(context, "wait: a limit of time needs an event loop");
    }
    int64_t now = context->event_loop->now(context->event_loop_data);
    int64_t deadline = now >= INT64_MAX - limit.as.integer ? INT64_MAX : now + limit.as.integer;
    istle_value pair[2] = {arguments[0], core_handle(context, core_integer(deadline))};
    return wait_or_pause(context, fiber, deadline - now, wait_until, 2, pair, result);
}

istle_status core_cancel(istle_context *context, size_t count, const istle_value *arguments,
                         istle_value *result) {
    (void)result;
    if (count != 1) {
        return core_fault(context, "cancel: expected 1 argument, got %zu", count);
    }
    struct value cancelled = arguments[0]->value;
    if (cancelled.type != ISTLE_FIBER) {
        return core_fault(context, "cancel: expected a fiber, got %s",
                          core_type_name(cancelled.type));
    }
    struct fiber *fiber = cancelled.as.fiber;
    if (has_ended(fiber)) {
        return ISTLE_OK;
    }
    if (fiber == context->current) {
        return core_fault(context, "cancel: a fiber cannot cancel itself");
    }
    if (fiber->state == FIBER_RUNNING) {
        fiber->cancelling = true; /* inside a function in C that runs the others */
        return ISTLE_OK;
    }
    return cancel_paused(context, fiber);
}

static istle_status finish_pause(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    (void)context;
    (void)count;
    (void)arguments;
    (void)result;
    return ISTLE_OK;
}

istle_status core_pause(istle_context *context, size_t count, const istle_value *arguments,
                        istle_value *result) {
    (void)arguments;
    (void)result;
    if (count != 0) {
        return core_fault(context, "pause: expected no arguments, got %zu", count);
    }
    struct fiber *fiber = context->current;
    core_prepare_call(fiber,
                      core_function(core_function_new(context, finish_pause, NULL, NULL, NULL)));
    core_fiber_start(fiber);
    return ISTLE_OK;
}
