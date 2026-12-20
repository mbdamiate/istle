#include "istle.h"
#include "test.h"

#include <string.h>

/* Covers plugins/dates/: the calendar at its edges, offsets, text and the faults of each function.
 */

istle_init istle_prelude_init;
istle_init istle_text_init;
istle_init istle_dates_init;

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = istle_fault_message(context);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "%s\n  got: %.500s\n", source, actual);
    }
    istle_scope_close(context, scope);
    return same;
}

static istle_context *create_context(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_text_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_dates_init) == ISTLE_OK);
    return context;
}

/* The plugin needs the prelude and text, and leaves only its three names. */
static void test_requirements(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_dates_init) == ISTLE_FAULT);
    istle_context_destroy(context);
    context = create_context();
    CHECK(gives(context, "(type-of date-of)", ":function"));
    CHECK(gives(context, "floor-quotient", "t:1:1: undefined name: floor-quotient"));
    istle_context_destroy(context);
}

/* Some times and their text, checked against other implementations of the calendar. */
static void test_known_dates(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(date-text 0)", "\"1970-01-01T00:00:00.000Z\""));
    CHECK(gives(context, "(date-text -1)", "\"1969-12-31T23:59:59.999Z\""));
    CHECK(gives(context, "(date-text 951782400000)", "\"2000-02-29T00:00:00.000Z\""));
    CHECK(gives(context, "(date-text -2203891200000)", "\"1900-03-01T00:00:00.000Z\""));
    CHECK(gives(context, "(date-text 1797422838500 -180)", "\"2026-12-16T09:07:18.500-03:00\""));
    CHECK(gives(context, "(date-text 1797422838500 345)", "\"2026-12-16T17:52:18.500+05:45\""));
    CHECK(gives(context, "(date-text -62167219200000)", "\"0000-01-01T00:00:00.000Z\""));
    CHECK(gives(context, "(date-text 253402300799999)", "\"9999-12-31T23:59:59.999Z\""));
    CHECK(gives(context, "(date-text -62167219200000 1439)", "\"0000-01-01T23:59:00.000+23:59\""));
    CHECK(gives(context, "(date-text 253402300799999 -1439)", "\"9999-12-31T00:00:59.999-23:59\""));
    CHECK(gives(context,
                "(map (function (time) (get (date-of time) :weekday)) "
                "[0 -86400000 951782400000 -2203891200000 -62167219200000])",
                "[:thursday :wednesday :tuesday :thursday :saturday]"));
    CHECK(gives(context,
                "(= (date-of 1797422838500 -180) (table :year 2026 :month 12 :day 16 :hour 9 "
                ":minute 7 :second 18 :millisecond 500 :weekday :wednesday :offset -180))",
                "true"));
    istle_context_destroy(context);
}

/*
 * Times from 1 March of the year 0 to the end of 9999, about two years apart and at different times
 * of the day, at offsets from -1439 to 1439, come back from their text and from their table.
 */
static void test_round_trips(void) {
    istle_context *context = create_context();
    CHECK(gives(
        context,
        "(loop (time -62162035200000 offset -1439 count 0)"
        "  (if (> time 253402214400000)"
        "    count"
        "    (let (text (date-text time offset)"
        "          date (date-of time offset))"
        "      (if (and (= (time-of text) time) (= (time-of date) time)"
        "               (= (date-of (time-of text) offset) date))"
        "        (again (+ time 63113851999 (* 997 count)) (- (remainder (+ offset 1478) 2879) "
        "1439) (+ count 1))"
        "        [time offset text]))))",
        "5000"));
    istle_context_destroy(context);
}

static void test_text(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(time-of \"2026-12-16T09:07:18.5-03:00\")", "1797422838500"));
    CHECK(gives(context, "(time-of \"2026-12-16t12:07:18z\")", "1797422838000"));
    CHECK(gives(context, "(time-of \"2026-12-16T12:07:18.123456789+00:00\")", "1797422838123"));
    CHECK(gives(context, "(time-of \"2026-12-16T12:07:18-00:00\")", "1797422838000"));
    CHECK(gives(context, "(time-of \"0000-01-01T00:00:00+23:59\")", "-62167305540000"));
    CHECK(gives(context, "(time-of \"2024-02-29T00:00:00Z\")", "1709164800000"));
    static const char *const not_dates[] = {
        "",
        "2026-12-16",
        "2026-12-16T12:07Z",
        "2026-1-16T12:07:18Z",
        "2026-12-16 12:07:18Z",
        "2026-12-16T12:07:18",
        "2026-12-16T12:07:18.Z",
        "2026-12-16T12:07:18ZZ",
        "2026-12-16T12:07:18+3:00",
        "2026-12-16T12:07:18+03:00 ",
        " 2026-12-16T12:07:18Z",
        "+2026-12-16T12:07:18Z",
        "2026/12/16T12:07:18Z",
        "2026-12-16T12:07:18+24:00",
        "2026-12-16T12:07:18+03:60",
        "２026-12-16T12:07:18Z",
    };
    for (size_t i = 0; i < sizeof not_dates / sizeof not_dates[0]; i++) {
        char source[160];
        char expected[240];
        snprintf(source, sizeof source, "(time-of \"%s\")", not_dates[i]);
        snprintf(expected, sizeof expected,
                 "(error :invalid-date \"the text is not a date\" (table :text \"%s\"))",
                 not_dates[i]);
        CHECK(gives(context, source, expected));
    }
    static const char *const not_existing[] = {
        "2026-02-29T00:00:00Z", "2100-02-29T00:00:00Z", "2026-04-31T00:00:00Z",
        "2026-13-01T00:00:00Z", "2026-00-01T00:00:00Z", "2026-12-00T00:00:00Z",
        "2026-12-16T24:00:00Z", "2026-12-16T23:60:00Z", "2026-12-31T23:59:60Z",
    };
    for (size_t i = 0; i < sizeof not_existing / sizeof not_existing[0]; i++) {
        char source[160];
        char expected[240];
        snprintf(source, sizeof source, "(time-of \"%s\")", not_existing[i]);
        snprintf(expected, sizeof expected,
                 "(error :invalid-date \"the date does not exist\" (table :text \"%s\"))",
                 not_existing[i]);
        CHECK(gives(context, source, expected));
    }
    istle_context_destroy(context);
}

static void test_tables(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(time-of (table :year 1970 :month 1 :day 1))", "0"));
    CHECK(gives(context,
                "(time-of (table :year 2026 :month 12 :day 16 :hour 9 :minute 7 :second 18 "
                ":millisecond 500 :offset -180 :weekday :sunday))",
                "1797422838500"));
    CHECK(gives(context, "(time-of (table :year 2024 :month 2 :day 29))", "1709164800000"));
    istle_context_destroy(context);
}

/* What the program computed wrong is a fault, which points to the call in the program. */
static void test_faults(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(time-of (table :year 2026 :month 2 :day 29))",
                "t:1:1: uncaught error: (error :invalid-date \"time-of: the day 29 does not "
                "exist in the month 2 of 2026\")"));
    CHECK(gives(context, "(time-of (table :year 2026 :month 13 :day 1))",
                "t:1:1: uncaught error: (error :invalid-date \"time-of: the :month must be an "
                "integer from 1 to 12, not 13\")"));
    CHECK(gives(context, "(time-of (table :month 1 :day 1))",
                "t:1:1: uncaught error: (error :invalid-date \"time-of: the :year must be an "
                "integer from 0 to 9999, not nil\")"));
    CHECK(gives(context, "(time-of (table :year 2026 :month 1 :day 1 :hour 1.5))",
                "t:1:1: uncaught error: (error :invalid-date \"time-of: the :hour must be an "
                "integer from 0 to 23, not 1.5\")"));
    CHECK(gives(context, "(time-of (table :year 2026 :month 1 :day 1 :offset 1440))",
                "t:1:1: uncaught error: (error :invalid-date \"time-of: the :offset must be an "
                "integer from -1439 to 1439, not 1440\")"));
    CHECK(gives(context, "(time-of 0)",
                "t:1:1: uncaught error: (error :invalid-date \"time-of: expected a table or a "
                "string, not 0\")"));
    CHECK(gives(context, "(date-of 0 -1440)",
                "t:1:1: uncaught error: (error :invalid-date \"date-of: the :offset must be an "
                "integer from -1439 to 1439, not -1440\")"));
    CHECK(gives(context, "(date-text 0 0 0)",
                "t:1:1: uncaught error: (error :invalid-date \"date-text: expected a time and "
                "perhaps an offset\")"));
    CHECK(gives(context, "(date-of 1.5)",
                "t:1:1: uncaught error: (error :invalid-date \"date-of: expected a time from the "
                "year 0 to 9999, not 1.5\")"));
    CHECK(gives(context, "(date-of 9223372036854775807)",
                "t:1:1: uncaught error: (error :invalid-date \"date-of: expected a time from the "
                "year 0 to 9999, not 9223372036854775807\")"));
    CHECK(gives(context, "(date-text -62167219200000 -1)",
                "t:1:1: uncaught error: (error :invalid-date \"date-text: the time "
                "-62167219200000 at the offset -1 falls outside the years from 0 to 9999\")"));
    CHECK(gives(context, "(date-of 253402300800000)",
                "t:1:1: uncaught error: (error :invalid-date \"date-of: the time 253402300800000 "
                "at the offset 0 falls outside the years from 0 to 9999\")"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_requirements);
    RUN(test_known_dates);
    RUN(test_round_trips);
    RUN(test_text);
    RUN(test_tables);
    RUN(test_faults);
    return test_report("dates");
}
