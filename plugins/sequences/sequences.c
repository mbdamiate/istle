#include "istle.h"

/* The sequences plugin: evaluates sequences.ist, as the prelude plugin does with its source. */

static const unsigned char source[] = {
#include "sequences_source.inc"
};

istle_init istle_sequences_init;

/* The source has no name, so that faults point to the program that uses the plugin. */
static istle_status define_names(istle_context *context) {
    return istle_evaluate(context, NULL, (const char *)source, sizeof source, NULL);
}

/* The names are those that the source defines, which it does when one is first used (ADR-062). */
istle_status istle_sequences_init(istle_context *context) {
    static const char *const names[] = {
        "concatenate", "reverse",  "range",    "take",    "drop",
        "sort",        "sort-by",  "sum",      "minimum", "maximum",
        "reduce-by",   "group-by", "count-by", "pairs",   "table-from-pairs",
        "map-values",  "update",   "get-in",   "put-in",  "update-in"};
    if (istle_plugin_declare(context, "sequences", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_plugin_require(context, "prelude") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, sizeof names / sizeof names[0], names, define_names);
}
