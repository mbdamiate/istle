#include "internal.h"
#include "test.h"

#include <locale.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Formats the number and reads it back. */
static bool formats(double number, const char *expected) {
    char text[CORE_FLOAT_TEXT_SIZE];
    core_format_float(number, text);
    double back;
    bool same = strcmp(text, expected) == 0 && core_parse_float(text, strlen(text), &back) &&
                back == number;
    if (!same) {
        fprintf(stderr, "got: %s\n", text);
    }
    return same;
}

static void test_format(void) {
    CHECK(formats(0.0, "0.0"));
    CHECK(formats(-0.0, "-0.0"));
    CHECK(formats(1.0, "1.0"));
    CHECK(formats(-120.0, "-120.0"));
    CHECK(formats(0.1, "0.1"));
    CHECK(formats(0.1 + 0.2, "0.30000000000000004"));
    CHECK(formats(123.456, "123.456"));
    CHECK(formats(0.00012, "0.00012"));
    CHECK(formats(0.000012, "1.2e-5"));
    CHECK(formats(9007199254740993.0, "9007199254740992.0"));
    CHECK(formats(1e16, "1e16"));
    CHECK(formats(5e-324, "5e-324"));
    CHECK(formats(-2.2250738585072014e-308, "-2.2250738585072014e-308")); /* the longest */
    CHECK(formats(1.7976931348623157e308, "1.7976931348623157e308"));
}

/*
 * The fewest digits that read back as the number, by printf with growing precision and strtod, as
 * the core found them before it had an algorithm of its own. The core must write the same.
 */
static void format_by_printf(double number, char text[CORE_FLOAT_TEXT_SIZE]) {
    char digits[17];
    int exponent = 0;
    int count = 1;
    for (;; count++) {
        char printed[40];
        snprintf(printed, sizeof printed, "%.*e", count - 1, number);
        if (count < 17 && strtod(printed, NULL) != number) {
            continue;
        }
        const char *byte = printed;
        int found = 0;
        for (; *byte != 'e'; byte++) {
            if (*byte >= '0' && *byte <= '9') {
                digits[found++] = *byte;
            }
        }
        exponent = (int)strtol(byte + 1, NULL, 10);
        break;
    }
    bool scientific = exponent < -4 || exponent > 15;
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

static bool formats_as_printf(double number) {
    char expected[CORE_FLOAT_TEXT_SIZE];
    char text[CORE_FLOAT_TEXT_SIZE];
    format_by_printf(number, expected);
    core_format_float(number, text);
    if (strcmp(text, expected) != 0) {
        fprintf(stderr, "%a: got %s, expected %s\n", number, text, expected);
        return false;
    }
    return true;
}

static double from_bits(uint64_t bits) {
    double number;
    memcpy(&number, &bits, sizeof number);
    return number;
}

/* Every power of two, the ends of each binade, short decimals, and random bit patterns. */
static void test_format_as_printf(void) {
    bool same = true;
    for (int e = -1074; e <= 1023 && same; e++) {
        double power = ldexp(1.0, e);
        same = formats_as_printf(power) && formats_as_printf(nextafter(power, 0)) &&
               formats_as_printf(nextafter(power, INFINITY));
    }
    for (int i = 1; i <= 100000 && same; i++) {
        same = formats_as_printf(i / 1000.0) && formats_as_printf((double)i * 1e17) &&
               formats_as_printf(i * 1e-300) && formats_as_printf(i * 1.5) &&
               formats_as_printf(i / 7.0) && formats_as_printf(i * 1e-15) &&
               formats_as_printf((double)i * 9999999999.0);
    }
    uint64_t state = 0x9e3779b97f4a7c15u; /* xorshift64, from a fixed seed */
    for (int i = 0; i < 1000000 && same; i++) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        double number = from_bits(state);
        same = !isfinite(number) || formats_as_printf(number);
    }
    CHECK(same);
}

static void test_locale(void) {
    static const char *const names[] = {"de_DE.UTF-8", "de_DE.utf8", "pt_BR.UTF-8", "pt_BR.utf8"};
    const char *found = NULL;
    for (size_t i = 0; i < sizeof names / sizeof names[0] && found == NULL; i++) {
        found = setlocale(LC_ALL, names[i]);
    }
    if (found == NULL) {
        printf("text/number: skipped the decimal comma, no such locale here\n");
        return;
    }
    CHECK(strcmp(localeconv()->decimal_point, ",") == 0);
    CHECK(formats(1234.5, "1234.5"));
    CHECK(formats(1.5e-7, "1.5e-7"));
    setlocale(LC_ALL, "C");
}

static bool less(struct value a, struct value b) { return core_less(a, b) && !core_less(b, a); }

static bool neither(struct value a, struct value b) { return !core_less(a, b) && !core_less(b, a); }

static void test_comparison(void) {
    CHECK(less(core_integer(1), core_integer(2)));
    CHECK(less(core_float(1.0), core_float(1.5)));
    CHECK(less(core_integer(1), core_float(1.5)));
    CHECK(less(core_float(-1.5), core_integer(-1)));
    CHECK(less(core_float(0.5), core_integer(1)));
    CHECK(neither(core_integer(2), core_float(2.0)));
    CHECK(neither(core_integer(0), core_float(-0.0)));
    /* As floats, these integers would be equal to the other side. */
    CHECK(less(core_float(9007199254740992.0), core_integer(9007199254740993)));
    CHECK(less(core_integer(INT64_MAX), core_float(9223372036854775808.0)));
    CHECK(neither(core_integer(INT64_MIN), core_float(-9223372036854775808.0)));
    CHECK(less(core_integer(INT64_MAX), core_float(1e300)));
    CHECK(less(core_float(-1e300), core_integer(INT64_MIN)));
}

int main(void) {
    RUN(test_format);
    RUN(test_format_as_printf);
    RUN(test_locale);
    RUN(test_comparison);
    return test_report("text/number");
}
