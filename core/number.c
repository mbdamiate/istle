#include "internal.h"

#include <locale.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Conversion between floats and text, and comparison of numbers. */

/* --- Text --- */

bool core_parse_float(const char *bytes, size_t length, double *result) {
    /* strtod expects the decimal point of the locale of the process. */
    const char *point = localeconv()->decimal_point;
    size_t point_length = strlen(point);
    char *text = istle_allocate(length + point_length + 1);
    size_t used = 0;
    for (size_t i = 0; i < length; i++) {
        if (bytes[i] == '.') { /* there is at most one */
            memcpy(text + used, point, point_length);
            used += point_length;
        } else {
            text[used++] = bytes[i];
        }
    }
    text[used] = '\0';
    *result = strtod(text, NULL);
    istle_free(text);
    return isfinite(*result);
}

enum { MAX_DIGITS = 17 }; /* always enough to tell two floats apart */

/*
 * Non-negative integers large enough for the exact digits of any float: 1,280 bits, as the scaled
 * value of the smallest one, 2^-1074, needs about 1,190.
 */
enum { BIG_INTEGER_LIMBS = 40 };

struct big_integer {
    uint32_t limbs[BIG_INTEGER_LIMBS]; /* the lowest first */
    int count;                         /* of the limbs in use; the highest one is not zero */
};

static void big_integer_set(struct big_integer *a, uint64_t value) {
    a->count = 0;
    for (; value != 0; value >>= 32) {
        a->limbs[a->count++] = (uint32_t)value;
    }
}

static void big_integer_shift_left(struct big_integer *a, int bits) {
    if (a->count == 0) {
        return;
    }
    int limbs = bits / 32;
    int rest = bits % 32;
    uint32_t carry = 0;
    for (int i = a->count - 1; i >= 0; i--) {
        uint32_t limb = a->limbs[i];
        if (rest != 0 && i == a->count - 1) {
            carry = limb >> (32 - rest);
        }
        uint32_t below = rest != 0 && i > 0 ? a->limbs[i - 1] >> (32 - rest) : 0;
        a->limbs[i + limbs] = (uint32_t)(limb << rest) | below;
    }
    for (int i = 0; i < limbs; i++) {
        a->limbs[i] = 0;
    }
    a->count += limbs;
    if (carry != 0) {
        a->limbs[a->count++] = carry;
    }
}

static void big_integer_multiply(struct big_integer *a, uint32_t factor) {
    uint64_t carry = 0;
    for (int i = 0; i < a->count; i++) {
        uint64_t product = (uint64_t)a->limbs[i] * factor + carry;
        a->limbs[i] = (uint32_t)product;
        carry = product >> 32;
    }
    if (carry != 0) {
        a->limbs[a->count++] = (uint32_t)carry;
    }
}

static void big_integer_multiply_power_of_ten(struct big_integer *a, int exponent) {
    for (; exponent >= 9; exponent -= 9) {
        big_integer_multiply(a, 1000000000);
    }
    static const uint32_t powers[] = {1,      10,      100,      1000,     10000,
                                      100000, 1000000, 10000000, 100000000};
    big_integer_multiply(a, powers[exponent]);
}

static int big_integer_compare(const struct big_integer *a, const struct big_integer *b) {
    if (a->count != b->count) {
        return a->count < b->count ? -1 : 1;
    }
    for (int i = a->count - 1; i >= 0; i--) {
        if (a->limbs[i] != b->limbs[i]) {
            return a->limbs[i] < b->limbs[i] ? -1 : 1;
        }
    }
    return 0;
}

static void big_integer_add(struct big_integer *result, const struct big_integer *a,
                            const struct big_integer *b) {
    uint64_t carry = 0;
    int count = a->count > b->count ? a->count : b->count;
    for (int i = 0; i < count; i++) {
        uint64_t sum = carry + (i < a->count ? a->limbs[i] : 0) + (i < b->count ? b->limbs[i] : 0);
        result->limbs[i] = (uint32_t)sum;
        carry = sum >> 32;
    }
    result->count = count;
    if (carry != 0) {
        result->limbs[result->count++] = (uint32_t)carry;
    }
}

/* Takes b from a, which is not less than b. */
static void big_integer_subtract(struct big_integer *a, const struct big_integer *b) {
    uint64_t borrow = 0;
    for (int i = 0; i < a->count; i++) {
        uint64_t difference = (uint64_t)a->limbs[i] - (i < b->count ? b->limbs[i] : 0) - borrow;
        a->limbs[i] = (uint32_t)difference;
        borrow = difference >> 63;
    }
    while (a->count > 0 && a->limbs[a->count - 1] == 0) {
        a->count--;
    }
}

/* Divides a by b, when the quotient is less than ten, and leaves the remainder in a. */
static int big_integer_divide_digit(struct big_integer *a, const struct big_integer *b) {
    int digit = 0;
    while (big_integer_compare(a, b) >= 0) {
        big_integer_subtract(a, b);
        digit++;
    }
    return digit;
}

/* Adds one to the last of the digits; nine and nine more carry to the digit before. */
static void round_up(char digits[MAX_DIGITS], int count, int *exponent) {
    int i = count - 1;
    for (; i >= 0 && digits[i] == '9'; i--) {
        digits[i] = '0';
    }
    if (i >= 0) {
        digits[i]++;
    } else { /* all nines: 9.99 becomes 10.0 */
        digits[0] = '1';
        (*exponent)++;
    }
}

/*
 * Finds the fewest significant digits that identify the positive number, rounded to the nearest,
 * and the exponent of the first. It tries one digit, then two, and so on, as printf with growing
 * precision and strtod would, but exactly, with the number scaled to a fraction of big integers.
 *
 * The number is f * 2^e. The digits read back as the same number when they fall within half the
 * distance to each neighbour, the ends included when f is even, as reading rounds to even.
 */
static int shortest_positive_digits(double number, char digits[MAX_DIGITS], int *exponent) {
    int binary_exponent;
    frexp(number,
          &binary_exponent); /* number = fraction * 2^binary_exponent, fraction in [0.5, 1) */
    int e = binary_exponent - 53 < -1074 ? -1074 : binary_exponent - 53;
    uint64_t f = (uint64_t)ldexp(number, -e);
    bool even = f % 2 == 0;
    /* number = remainder / scale; the distance to the neighbours is above / scale and below /
     * scale. */
    struct big_integer remainder;
    struct big_integer scale;
    struct big_integer above;
    struct big_integer below;
    bool closer_below = f == (uint64_t)1 << 52 && e > -1074; /* the neighbour below is nearer */
    big_integer_set(&remainder, f);
    big_integer_set(&above, 1);
    big_integer_set(&below, 1);
    big_integer_set(&scale, 1);
    int doubling = closer_below ? 2 : 1; /* the distances are halved, and above twice below */
    big_integer_shift_left(&remainder, doubling);
    big_integer_shift_left(&above, doubling - 1);
    if (e >= 0) {
        big_integer_shift_left(&remainder, e);
        big_integer_shift_left(&above, e);
        big_integer_shift_left(&below, e);
        big_integer_shift_left(&scale, doubling);
    } else {
        big_integer_shift_left(&scale, doubling - e);
    }
    /* The power of ten of the first digit, estimated from below and corrected once. */
    int power = (int)ceil((binary_exponent - 1) * 0.30102999566398114 - 1e-10);
    if (power >= 0) {
        big_integer_multiply_power_of_ten(&scale, power);
    } else {
        big_integer_multiply_power_of_ten(&remainder, -power);
        big_integer_multiply_power_of_ten(&above, -power);
        big_integer_multiply_power_of_ten(&below, -power);
    }
    if (big_integer_compare(&remainder, &scale) >= 0) {
        big_integer_multiply(&scale, 10);
        power++;
    }
    *exponent = power - 1;
    struct big_integer twice;
    struct big_integer top;
    for (int count = 1;; count++) {
        big_integer_multiply(&remainder, 10);
        big_integer_multiply(&above, 10);
        big_integer_multiply(&below, 10);
        digits[count - 1] = (char)('0' + big_integer_divide_digit(&remainder, &scale));
        twice = remainder;
        big_integer_shift_left(&twice, 1);
        int half = big_integer_compare(&twice, &scale);
        bool up = half > 0 || (half == 0 && (digits[count - 1] - '0') % 2 == 1);
        int reach; /* how the distance to the rounded digits compares with that to the neighbour */
        if (up) {
            big_integer_add(&top, &remainder, &above);
            reach = -big_integer_compare(&top, &scale);
        } else {
            reach = big_integer_compare(&remainder, &below);
        }
        if (reach < 0 || (reach == 0 && even) || count == MAX_DIGITS) {
            if (up) {
                round_up(digits, count, exponent);
            }
            return count;
        }
    }
}

/* Writes the digits of the integer, and gives their count. */
static int integer_digits(uint64_t integer, char *digits) {
    char reversed[20];
    int count = 0;
    do {
        reversed[count++] = (char)('0' + integer % 10);
        integer /= 10;
    } while (integer != 0);
    for (int i = 0; i < count; i++) {
        digits[i] = reversed[count - 1 - i];
    }
    return count;
}

/*
 * The digits of a positive number that is the nearest float to a decimal of at most 15 digits, as
 * most numbers in programs and data are. Only one such decimal lies within half the distance to the
 * neighbours, since two of them are further apart than that, so its digits are the fewest, and
 * dividing by an exact power of ten rounds as reading does. Gives 0 for other numbers.
 */
static int short_decimal_digits(double number, char digits[MAX_DIGITS], int *exponent) {
    static const double powers_of_ten[] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,
                                           1e8,  1e9,  1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
                                           1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
    const double limit = 1e15;
    for (int power = 0; power < (int)(sizeof powers_of_ten / sizeof powers_of_ten[0]); power++) {
        double scaled = round(number * powers_of_ten[power]);
        if (scaled >= limit) {
            return 0;
        }
        if (scaled > 0 && scaled / powers_of_ten[power] == number) {
            int count = integer_digits((uint64_t)scaled, digits);
            *exponent = count - 1 - power;
            while (count > 1 && digits[count - 1] == '0') {
                count--;
            }
            return count;
        }
    }
    return 0;
}

/* The same for any number, zero included. */
static int shortest_digits(double number, char digits[MAX_DIGITS], int *exponent) {
    if (number == 0) {
        digits[0] = '0';
        *exponent = 0;
        return 1;
    }
    int count = short_decimal_digits(fabs(number), digits, exponent);
    return count > 0 ? count : shortest_positive_digits(fabs(number), digits, exponent);
}

int core_format_integer(int64_t integer, char text[CORE_INTEGER_TEXT_SIZE]) {
    /* The magnitude, without overflow for the most negative integer. */
    uint64_t magnitude = integer < 0 ? 0 - (uint64_t)integer : (uint64_t)integer;
    int length = 0;
    if (integer < 0) {
        text[length++] = '-';
    }
    length += integer_digits(magnitude, text + length);
    text[length] = '\0';
    return length;
}

void core_format_float(double number, char text[CORE_FLOAT_TEXT_SIZE]) {
    char digits[MAX_DIGITS] = {0};
    int exponent;
    int count = shortest_digits(number, digits, &exponent);
    bool scientific = exponent < -4 || exponent > 15;
    /* The position of the decimal point, counted from the first digit. */
    int point = scientific ? 1 : exponent + 1;
    char *end = text;
    if (signbit(number)) {
        *end++ = '-';
    }
    if (point <= 0) {
        *end++ = '0';
    }
    for (int i = point <= 0 ? point : 0; i < count || i < point; i++) {
        if (i == point) {
            *end++ = '.';
        }
        *end++ = i >= 0 && i < count ? digits[i] : '0';
    }
    if (scientific) {
        *end++ = 'e';
        if (exponent < 0) {
            *end++ = '-';
            exponent = -exponent;
        }
        end += integer_digits((uint64_t)exponent, end);
        *end = '\0';
    } else {
        memcpy(end, count <= point ? ".0" : "", count <= point ? 3 : 1);
    }
}

/* --- Comparison --- */

double core_to_float(struct value number) {
    return number.type == ISTLE_FLOAT ? number.as.floating : (double)number.as.integer;
}

/* The sign of integer - floating, without rounding the integer. */
static int compare_mixed(int64_t integer, double floating) {
    const double limit = 9223372036854775808.0; /* 2^63, one past the largest integer */
    if (floating >= limit) {
        return -1;
    }
    if (floating < -limit) {
        return 1;
    }
    int64_t whole = (int64_t)floating;
    if (integer != whole) {
        return integer < whole ? -1 : 1;
    }
    double fraction = floating - (double)whole;
    return (fraction < 0) - (fraction > 0);
}

bool core_less(struct value a, struct value b) {
    if (a.type == b.type) {
        return a.type == ISTLE_FLOAT ? a.as.floating < b.as.floating : a.as.integer < b.as.integer;
    }
    return a.type == ISTLE_INTEGER ? compare_mixed(a.as.integer, b.as.floating) < 0
                                   : compare_mixed(b.as.integer, a.as.floating) > 0;
}
