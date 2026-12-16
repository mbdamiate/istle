#include "istle.h"

/*
 * The dates plugin: evaluates dates.ist, whose bytes the Makefile puts in dates_source.inc
 * (ADR-031).
 *
 * The source gives a vector with date-of, time-of and date-text, which only this function defines,
 * so that the functions they use stay out of the global names.
 */

static const unsigned char source[] = {
#include "dates_source.inc"
};

istle_init istle_dates_init;

/* The source has no name, so that faults point to the program that uses the plugin. */
istle_status istle_dates_init(istle_context *context) {
    static const char *const names[] = {"date-of", "time-of", "date-text"};
    istle_value result;
    size_t count;
    istle_value *functions = NULL;
    if (istle_plugin_declare(context, "dates", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_plugin_require(context, "prelude") != ISTLE_OK ||
        istle_plugin_require(context, "text") != ISTLE_OK ||
        istle_evaluate(context, NULL, (const char *)source, sizeof source, &result) != ISTLE_OK ||
        istle_get_elements(context, result, &count, &functions) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && i < sizeof names / sizeof names[0] && status == ISTLE_OK; i++) {
        status = istle_global_define(context, names[i], functions[i]);
    }
    istle_free(functions);
    return status;
}
