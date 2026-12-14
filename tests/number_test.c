#include "internal.h"
#include "test.h"

#include <locale.h>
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

static void test_locale(void) {
    static const char *const names[] = {"de_DE.UTF-8", "de_DE.utf8", "pt_BR.UTF-8", "pt_BR.utf8"};
    const char *found = NULL;
    for (size_t i = 0; i < sizeof names / sizeof names[0] && found == NULL; i++) {
        found = setlocale(LC_ALL, names[i]);
    }
    if (found == NULL) {
        printf("number: skipped the decimal comma, no such locale here\n");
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
    RUN(test_locale);
    RUN(test_comparison);
    return test_report("number");
}
