#include "istle.h"

/*
 * The prelude library: evaluates prelude.ist, whose bytes the Makefile puts in prelude_source.inc.
 */

static const unsigned char source[] = {
#include "prelude_source.inc"
};

istle_init istle_prelude_init;

/* The source has no name, so that faults point to the program that uses the prelude. */
static istle_status define_names(istle_context *context) {
    return istle_evaluate(context, NULL, (const char *)source, sizeof source, NULL);
}

/* The names are those that the source defines, which it does when one is first used (ADR-062). */
istle_status istle_prelude_init(istle_context *context) {
    static const char *const names[] = {"or",   "and", "when",   "unless",   "assert",
                                        "not",  ">",   "<=",     ">=",       "reduce",
                                        "each", "map", "filter", "read-all", "write-all"};
    if (istle_library_declare(context, "prelude", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, sizeof names / sizeof names[0], names, define_names);
}
