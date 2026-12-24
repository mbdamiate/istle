#include "istle.h"

/*
 * The dates library: evaluates dates.ist, whose bytes the Makefile puts in dates_source.inc
 * (ADR-031).
 *
 * The source gives a vector with dates/of, dates/time-of and dates/text, which only this function
 * defines, so that the functions they use stay out of the global names.
 */

static const unsigned char source[] = {
#include "dates_source.inc"
};

istle_init istle_dates_init;

/* Defined when one of them is first used (ADR-062). */
static const char *const names[] = {"of", "time-of", "text"};

enum { NAME_COUNT = sizeof names / sizeof names[0] };

/* The source has no name, so that faults point to the program that uses the library. */
static istle_status define_names(istle_context *context) {
    static const char *const texts[] = {
        "A table with the fields of the date of a time, in milliseconds since 1970. The offset "
        "from UTC, in minutes, is optional and defaults to 0.",
        "The time, in milliseconds since 1970, of a table such as `dates/of` gives, or of text "
        "such "
        "as `\"2026-12-16T09:07:18.500-03:00\"`.",
        "The time as text, such as `\"2026-12-16T09:07:18.500-03:00\"`. The offset from UTC, in "
        "minutes, is optional and defaults to 0.",
    };
    istle_value result;
    size_t count;
    istle_value *functions = NULL;
    if (istle_evaluate(context, NULL, (const char *)source, sizeof source, &result) != ISTLE_OK ||
        istle_get_elements(context, result, &count, &functions) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && i < NAME_COUNT && status == ISTLE_OK; i++) {
        status = istle_global_define(context, names[i], functions[i]);
        if (status == ISTLE_OK) {
            status = istle_documentation_set(context, names[i], texts[i]);
        }
    }
    istle_free(functions);
    return status;
}

istle_status istle_dates_init(istle_context *context) {
    if (istle_library_declare(context, "dates", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_library_require(context, "prelude") != ISTLE_OK ||
        istle_library_require(context, "text") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, NAME_COUNT, names, define_names);
}
