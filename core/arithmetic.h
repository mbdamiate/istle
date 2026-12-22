#ifndef ISTLE_CORE_ARITHMETIC_H
#define ISTLE_CORE_ARITHMETIC_H

#include "internal.h"

#include <math.h>

/*
 * The arithmetic of two numbers, in one place for the functions of the core and for the machine,
 * which does it by itself in its combined instructions (ADR-066). What can fault gives false, and
 * the function of the core then finds the message.
 */

/* A result that is not finite does not fit in a float. */
static inline bool core_fits(double number, struct value *result) {
    *result = core_float(number);
    return isfinite(number);
}

/* When one of them is a float. Out of the loop of the machine, where it would take registers. */
bool core_calculate_floats(enum calculation calculation, struct value a, struct value b,
                           struct value *result);

/*
 * Gives false, with any result, for what is not a number, for what does not fit, for a division by
 * zero, and for the comparisons that need more than this.
 */
static inline bool core_calculate(enum calculation calculation, struct value a, struct value b,
                                  struct value *result) {
    if (a.type != ISTLE_INTEGER || b.type != ISTLE_INTEGER) {
        return core_calculate_floats(calculation, a, b, result);
    }
    int64_t left = a.as.integer;
    int64_t right = b.as.integer;
    switch (calculation) {
    case CALCULATION_ADD:
        result->type = ISTLE_INTEGER;
        return !__builtin_add_overflow(left, right, &result->as.integer);
    case CALCULATION_SUBTRACT:
        result->type = ISTLE_INTEGER;
        return !__builtin_sub_overflow(left, right, &result->as.integer);
    case CALCULATION_MULTIPLY:
        result->type = ISTLE_INTEGER;
        return !__builtin_mul_overflow(left, right, &result->as.integer);
    case CALCULATION_DIVIDE: /* the result is always a float */
        return core_calculate_floats(calculation, a, b, result);
    case CALCULATION_REMAINDER:
        if (right == 0) {
            return false;
        }
        *result = core_integer(right == -1 ? 0 : left % right); /* INT64_MIN % -1 */
        return true;
    case CALCULATION_LESS:
        *result = core_boolean(left < right);
        return true;
    case CALCULATION_EQUAL:
        *result = core_boolean(left == right);
        return true;
    case NO_CALCULATION:
        break;
    }
    return false;
}

#endif
