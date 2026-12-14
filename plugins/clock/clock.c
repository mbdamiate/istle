#define _DEFAULT_SOURCE /* glibc hides parts of POSIX from -std=c11 */

#include "istle.h"

#include <stdatomic.h>
#include <time.h>

/*
 * The clock plugin: the time, and functions that wait for it to pass. Programs count it in whole
 * milliseconds.
 */

#define NANOSECONDS 1000000 /* in a millisecond */

/* When the plugin was first loaded in this process, or 0 before that. */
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
        return istle_fault(context, "sleep: expected an integer, the number of milliseconds");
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
        return istle_fault(context, "running-time: expected no arguments");
    }
    *result = istle_integer(context, (read_monotonic() - atomic_load(&start)) / NANOSECONDS);
    return ISTLE_OK;
}

static istle_status current_time(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    (void)arguments;
    if (count != 0) {
        return istle_fault(context, "current-time: expected no arguments");
    }
    struct timespec time;
    clock_gettime(CLOCK_REALTIME, &time);
    *result = istle_integer(context, (int64_t)time.tv_sec * 1000 + time.tv_nsec / NANOSECONDS);
    return ISTLE_OK;
}

istle_init istle_clock_init;

istle_status istle_clock_init(istle_context *context) {
    int64_t unset = 0;
    atomic_compare_exchange_strong(&start, &unset, read_monotonic());
    if (istle_plugin_declare(context, "clock", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "sleep", sleep_for) != ISTLE_OK ||
        istle_function_register(context, "running-time", running_time) != ISTLE_OK ||
        istle_function_register(context, "current-time", current_time) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return ISTLE_OK;
}
