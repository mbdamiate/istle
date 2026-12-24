#define _DEFAULT_SOURCE /* glibc hides parts of POSIX from -std=c11 */

#include "istle.h"

#include <stdatomic.h>
#include <time.h>

/*
 * The clock library: the time, and functions that wait for it to pass. Programs count it in whole
 * milliseconds.
 */

#define NANOSECONDS 1000000 /* in a millisecond */

/* When the library was first loaded in this process, or 0 before that. */
static _Atomic int64_t start;

/* In nanoseconds, since any moment. Never goes back. */
static int64_t read_monotonic(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 * NANOSECONDS + time.tv_nsec;
}

/* Receives when to stop waiting, by the monotonic clock. Checks it again after each pause. */
static istle_status sleep_until(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    (void)result;
    int64_t deadline;
    if (istle_get_integer(context, arguments[0], &deadline) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int64_t left = deadline - read_monotonic();
    if (left <= 0) {
        return ISTLE_OK;
    }
    istle_wait wait = {.descriptor = -1, .timeout = (left - 1) / NANOSECONDS + 1};
    return istle_pause(context, &wait, sleep_until, count, arguments);
}

static istle_status sleep_for(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    if (count != 1 || istle_type_of(arguments[0]) != ISTLE_INTEGER) {
        return istle_fault(context, "clock/sleep: expected an integer, the number of milliseconds");
    }
    int64_t milliseconds;
    if (istle_get_integer(context, arguments[0], &milliseconds) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (milliseconds <= 0) {
        return ISTLE_OK;
    }
    int64_t now = read_monotonic();
    bool fits = milliseconds <= (INT64_MAX - now) / NANOSECONDS; /* otherwise, centuries */
    istle_value deadline =
        istle_integer(context, fits ? now + milliseconds * NANOSECONDS : INT64_MAX);
    return sleep_until(context, 1, &deadline, result);
}

static istle_status running_time(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    (void)arguments;
    if (count != 0) {
        return istle_fault(context, "clock/running-time: expected no arguments");
    }
    *result = istle_integer(context, (read_monotonic() - atomic_load(&start)) / NANOSECONDS);
    return ISTLE_OK;
}

static istle_status current_time(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    (void)arguments;
    if (count != 0) {
        return istle_fault(context, "clock/current-time: expected no arguments");
    }
    struct timespec time;
    clock_gettime(CLOCK_REALTIME, &time);
    *result = istle_integer(context, (int64_t)time.tv_sec * 1000 + time.tv_nsec / NANOSECONDS);
    return ISTLE_OK;
}

/* Faults unless every can work with these arguments. clock.ist does the rest. */
static istle_status check_every(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    (void)result;
    int64_t milliseconds = 0;
    if (count == 2 && istle_type_of(arguments[0]) == ISTLE_INTEGER &&
        istle_get_integer(context, arguments[0], &milliseconds) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (milliseconds < 1) {
        return istle_fault(context, "clock/every: expected an integer, 1 or more milliseconds");
    }
    if (istle_type_of(arguments[1]) != ISTLE_FUNCTION) {
        return istle_fault(context, "clock/every: expected a function to call");
    }
    return ISTLE_OK;
}

static const unsigned char source[] = {
#include "clock_source.inc"
};

istle_init istle_clock_init;

/* The source gives every. It has no name, so that faults point to the program. */
istle_status istle_clock_init(istle_context *context) {
    istle_value every;
    int64_t unset = 0;
    atomic_compare_exchange_strong(&start, &unset, read_monotonic());
    if (istle_library_declare(context, "clock", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "sleep", sleep_for) != ISTLE_OK ||
        istle_function_register(context, "running-time", running_time) != ISTLE_OK ||
        istle_function_register(context, "current-time", current_time) != ISTLE_OK ||
        istle_function_register(context, "every", check_every) != ISTLE_OK ||
        istle_evaluate(context, NULL, (const char *)source, sizeof source, &every) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_global_define(context, "every", every) != ISTLE_OK ||
        istle_documentation_set(
            context, "sleep",
            "`(clock/sleep milliseconds)`: pauses the fiber for this long, and gives `nil`.") !=
            ISTLE_OK ||
        istle_documentation_set(context, "running-time",
                                "`(clock/running-time)`: the milliseconds since the program "
                                "started. It never goes back.") != ISTLE_OK ||
        istle_documentation_set(
            context, "current-time",
            "`(clock/current-time)`: the milliseconds since the start of 1970, in UTC.") !=
            ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_documentation_set(
        context, "every",
        "Calls the action, a function without arguments, each time that this long passes, until it "
        "gives an error, and gives that error.");
}
