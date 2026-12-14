#define _DEFAULT_SOURCE /* glibc hides getentropy from -std=c11 */

#include "istle.h"

#include <sys/random.h>
#include <unistd.h>

/*
 * The randomness plugin: integers, floats and bytes that nobody can predict. All of them come
 * straight from the operating system, so they are good enough for passwords and keys.
 */

enum { LARGEST_REQUEST = 256 }; /* that getentropy accepts */

/* Without random bytes there is nothing that a program could do, so it is a fault (ADR-021). */
static istle_status fill_random(istle_context *context, void *bytes, size_t length) {
    for (size_t done = 0; done < length;) {
        size_t part = length - done < LARGEST_REQUEST ? length - done : LARGEST_REQUEST;
        if (getentropy((char *)bytes + done, part) != 0) {
            return istle_fault(context, "the operating system gave no random bytes");
        }
        done += part;
    }
    return ISTLE_OK;
}

static istle_status random_integer(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    if (count != 2 || istle_type_of(arguments[0]) != ISTLE_INTEGER ||
        istle_type_of(arguments[1]) != ISTLE_INTEGER) {
        return istle_fault(context, "random-integer: expected two integers, the start and the end");
    }
    int64_t start;
    int64_t end;
    if (istle_get_integer(context, arguments[0], &start) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &end) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (end <= start) {
        return istle_fault(context, "random-integer: expected an end after the start");
    }
    uint64_t choices = (uint64_t)end - (uint64_t)start;
    /* 2^64 modulo the choices. Leaving out as many numbers makes every choice as likely. */
    uint64_t excess = (0 - choices) % choices;
    uint64_t number;
    do {
        if (fill_random(context, &number, sizeof number) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    } while (number < excess);
    *result = istle_integer(context, (int64_t)((uint64_t)start + number % choices));
    return ISTLE_OK;
}

static istle_status random_float(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    (void)arguments;
    if (count != 0) {
        return istle_fault(context, "random-float: expected no arguments");
    }
    uint64_t bits;
    if (fill_random(context, &bits, sizeof bits) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_float(context, (double)(bits >> 11) * 0x1p-53, result); /* 53 bits fit exactly */
}

static istle_status random_buffer(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    int64_t length = -1;
    if (count == 1 && istle_type_of(arguments[0]) == ISTLE_INTEGER &&
        istle_get_integer(context, arguments[0], &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (length < 0) {
        return istle_fault(context, "random-buffer: expected the number of bytes, zero or more");
    }
    char *bytes = istle_allocate((size_t)length + 1); /* never of size zero */
    istle_status status = fill_random(context, bytes, (size_t)length);
    if (status == ISTLE_OK) {
        *result = istle_buffer(context, bytes, (size_t)length);
    }
    istle_free(bytes);
    return status;
}

istle_init istle_randomness_init;

istle_status istle_randomness_init(istle_context *context) {
    if (istle_plugin_declare(context, "randomness", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "random-integer", random_integer) != ISTLE_OK ||
        istle_function_register(context, "random-float", random_float) != ISTLE_OK ||
        istle_function_register(context, "random-buffer", random_buffer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return ISTLE_OK;
}
