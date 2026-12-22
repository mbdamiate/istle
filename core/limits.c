#include "internal.h"

/*
 * Limits of memory, steps, time and nesting (ADR-055). Code spends a step in each call and in each
 * turn of a loop, and functions that walk through nested values spend one for each element, since
 * parts that are shared can make a small value take a very long time.
 *
 * Between two looks, spending a step only counts it and compares the memory in use. A look happens
 * when the steps set apart for the next ones run out, which is soon when there is a limit of time.
 */

enum { STEPS_BETWEEN_CLOCKS = 64 };

void core_limits_start(istle_context *context) {
    context->steps_until_look = INT64_MAX;
    context->memory_limit = INT64_MAX;
    context->memory_left = INT64_MAX;
    context->pending_limit = CORE_NO_LIMIT;
    context->reached = CORE_NO_LIMIT;
    context->nesting_limit = CORE_DEFAULT_CALLS;
}

/* Puts back the steps set apart, so that the next one looks. */
static void look_next(istle_context *context) {
    if (context->steps_until_look > 0) {
        context->steps_left += context->steps_limited ? context->steps_until_look : 0;
        context->steps_until_look = 0;
    }
}

static bool is_time_over(const istle_context *context) {
    return context->time_limited &&
           context->event_loop->now(context->event_loop_data) >= context->time_limit;
}

/* Pays for the steps already taken and sets others apart. Returns whether there were enough. */
static bool pay_steps(istle_context *context) {
    int64_t taken = -context->steps_until_look;
    if (context->steps_limited && taken > context->steps_left) {
        context->steps_left = 0;
        context->steps_until_look = -1; /* so that every step from here on faults */
        return false;
    }
    int64_t next = context->time_limited ? STEPS_BETWEEN_CLOCKS : INT64_MAX / 2;
    if (context->steps_limited) {
        context->steps_left -= taken;
        next = next < context->steps_left ? next : context->steps_left;
        context->steps_left -= next;
    }
    context->steps_until_look = next;
    return true;
}

int core_find_limit(istle_context *context, size_t bytes) {
    int pending = context->pending_limit;
    if (pending != CORE_NO_LIMIT) {
        context->pending_limit = CORE_NO_LIMIT;
        return pending;
    }
    if (context->steps_until_look < 0 && !pay_steps(context)) {
        return ISTLE_LIMIT_STEPS;
    }
    if (is_time_over(context)) {
        look_next(context);
        return ISTLE_LIMIT_TIME;
    }
    if (context->memory_left < 0 || bytes > (uint64_t)context->memory_left) {
        return ISTLE_LIMIT_MEMORY;
    }
    return CORE_NO_LIMIT;
}

istle_status core_fault_limit(istle_context *context, int limit) {
    static const char *const names[] = {
        [ISTLE_LIMIT_MEMORY] = "memory",
        [ISTLE_LIMIT_STEPS] = "steps",
        [ISTLE_LIMIT_TIME] = "time",
    };
    if (limit == ISTLE_LIMIT_NESTING) {
        core_fault(context, "evaluation is nested too deeply");
    } else {
        core_fault(context, "the limit of %s was reached", names[limit]);
    }
    context->reached = limit;
    return ISTLE_FAULT;
}

istle_status core_look(istle_context *context, size_t bytes) {
    int limit = core_find_limit(context, bytes);
    return limit == CORE_NO_LIMIT ? ISTLE_OK : core_fault_limit(context, limit);
}

bool core_stop_walk(istle_context *context, size_t bytes) {
    int limit = core_find_limit(context, bytes);
    if (limit == CORE_NO_LIMIT) {
        return true;
    }
    look_next(context);
    context->pending_limit = limit;
    if (context->steps_until_look == 0) {
        context->steps_until_look = -1; /* even a function that takes no step looks */
    }
    return false;
}

istle_status core_check_limits(istle_context *context) {
    if (!context->time_limited && !core_must_look(context, 0)) {
        return ISTLE_OK;
    }
    return core_look(context, 0);
}

struct core_limits_state core_limits_suspend(istle_context *context) {
    struct core_limits_state state = {
        .steps_until_look = context->steps_until_look,
        .steps_left = context->steps_left,
        .time_limit = context->time_limit,
        .nesting_limit = context->nesting_limit,
        .pending_limit = context->pending_limit,
        .steps_limited = context->steps_limited,
        .time_limited = context->time_limited,
    };
    context->steps_until_look = INT64_MAX;
    context->steps_limited = false;
    context->time_limited = false;
    context->pending_limit = CORE_NO_LIMIT;
    context->nesting_limit = CORE_DEFAULT_CALLS;
    return state;
}

void core_limits_resume(istle_context *context, const struct core_limits_state *state) {
    context->steps_until_look = state->steps_until_look;
    context->steps_left = state->steps_left;
    context->time_limit = state->time_limit;
    context->nesting_limit = state->nesting_limit;
    context->pending_limit = state->pending_limit;
    context->steps_limited = state->steps_limited;
    context->time_limited = state->time_limited;
}

/* --- For embedders and plugins --- */

/* The moment when the time is over. One more millisecond makes up for the fraction left out. */
static istle_status set_time(istle_context *context, int64_t value) {
    if (value > 0 && context->event_loop == NULL) {
        return core_fault(context, "a limit of time needs an event loop");
    }
    context->time_limited = value > 0;
    if (value > 0) {
        int64_t now = context->event_loop->now(context->event_loop_data);
        context->time_limit = now >= INT64_MAX - value ? INT64_MAX : now + value + 1;
    }
    return ISTLE_OK;
}

istle_status istle_limit_set(istle_context *context, istle_limit limit, int64_t value) {
    if (value < 0) {
        return core_fault(context, "a limit cannot be negative");
    }
    look_next(context);
    if (context->pending_limit == (int)limit) {
        context->pending_limit = CORE_NO_LIMIT;
    }
    switch (limit) {
    case ISTLE_LIMIT_MEMORY:
        value = value == 0 ? INT64_MAX : value;
        context->memory_left += value - context->memory_limit;
        context->memory_limit = value;
        return ISTLE_OK;
    case ISTLE_LIMIT_STEPS:
        context->steps_limited = value > 0;
        context->steps_left = value;
        context->steps_until_look = 0;
        return ISTLE_OK;
    case ISTLE_LIMIT_TIME:
        return set_time(context, value);
    case ISTLE_LIMIT_NESTING:
        context->nesting_limit = value == 0                   ? CORE_DEFAULT_CALLS
                                 : (uint64_t)value > SIZE_MAX ? SIZE_MAX
                                                              : (size_t)value;
        return ISTLE_OK;
    }
    return core_fault(context, "there is no such limit");
}

bool istle_limit_reached(const istle_context *context, istle_limit *limit) {
    if (context->reached == CORE_NO_LIMIT) {
        return false;
    }
    *limit = (istle_limit)context->reached;
    return true;
}

istle_status istle_limit_spend(istle_context *context, uint64_t steps, size_t bytes) {
    return core_spend(context, steps, bytes);
}
