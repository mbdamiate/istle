#include "istle.h"

/*
 * The http plugin: evaluates http.ist, whose bytes the Makefile puts in http_source.inc (ADR-028).
 *
 * The source gives a vector with serve-http and request-http, which only this function defines, so
 * that the functions they use stay out of the global names.
 */

static const unsigned char source[] = {
#include "http_source.inc"
};

istle_init istle_http_init;

/* The source has no name, so that faults point to the program that uses the plugin. */
istle_status istle_http_init(istle_context *context) {
    static const char *const names[] = {"serve-http", "request-http"};
    static const char *const texts[] = {
        "Answers the requests of each connection that the listener accepts, with the table that "
        "the handler gives for each one, until the listener is closed.",
        "Sends a request, described by a table with its `:url`, and gives the response as a table.",
    };
    istle_value result;
    size_t count;
    istle_value *functions = NULL;
    if (istle_plugin_declare(context, "http", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_plugin_require(context, "prelude") != ISTLE_OK ||
        istle_plugin_require(context, "networking") != ISTLE_OK ||
        istle_plugin_require(context, "text") != ISTLE_OK ||
        istle_evaluate(context, NULL, (const char *)source, sizeof source, &result) != ISTLE_OK ||
        istle_get_elements(context, result, &count, &functions) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && i < sizeof names / sizeof names[0] && status == ISTLE_OK; i++) {
        status = istle_global_define(context, names[i], functions[i]);
        if (status == ISTLE_OK) {
            status = istle_documentation_set(context, names[i], texts[i]);
        }
    }
    istle_free(functions);
    return status;
}
