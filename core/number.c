#include "internal.h"

#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Conversion between floats and text, and comparison of numbers. */

/* --- Text --- */

bool core_parse_float(const char *bytes, size_t length, double *result) {
    /* strtod expects the decimal point of the embedder's locale. */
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

/* Finds the fewest significant digits that identify the number, and the exponent of the first. */
static int shortest_digits(double number, char digits[MAX_DIGITS], int *exponent) {
    for (int count = 1;; count++) {
        char text[40];
        snprintf(text, sizeof text, "%.*e", count - 1, number);
        if (count < MAX_DIGITS && strtod(text, NULL) != number) {
            continue;
        }
        const char *byte = text;
        int found = 0;
        for (; *byte != 'e'; byte++) { /* skips the sign and the decimal point */
            if (*byte >= '0' && *byte <= '9') {
                digits[found++] = *byte;
            }
        }
        *exponent = (int)strtol(byte + 1, NULL, 10);
        return count;
    }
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
        snprintf(end, CORE_FLOAT_TEXT_SIZE - (size_t)(end - text), "e%d", exponent);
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
