#include "istle.h"

/*
 * The command-line library: evaluates command-line.ist, whose bytes the Makefile puts in
 * command_line_source.inc (ADR-061).
 *
 * The source gives a vector with command-line/parse-arguments and command-line/help, which only
 * this function defines, so that the functions they use stay out of the global names.
 */

static const unsigned char source[] = {
#include "command_line_source.inc"
};

istle_init istle_command_line_init;

/* Defined when one of them is first used (ADR-062). */
static const char *const names[] = {"parse-arguments", "help"};

enum { NAME_COUNT = sizeof names / sizeof names[0] };

/* The source has no name, so that faults point to the program that uses the library. */
static istle_status define_names(istle_context *context) {
    static const char *const texts[] = {
        "A table with the values that the arguments give to the options and the arguments of a "
        "command, or an error. A function that reads the environment, such as "
        "`system/environment-variable`, is needed only by options with a `:variable`.",
        "The text that explains how to call a command, with its options and arguments.",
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

istle_status istle_command_line_init(istle_context *context) {
    if (istle_library_declare(context, "command-line", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_library_require(context, "prelude") != ISTLE_OK ||
        istle_library_require(context, "sequences") != ISTLE_OK ||
        istle_library_require(context, "text") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, NAME_COUNT, names, define_names);
}
