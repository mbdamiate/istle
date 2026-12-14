#include "istle.h"

/* The sequences plugin: evaluates sequences.ist, as the prelude plugin does with its source. */

static const unsigned char source[] = {
#include "sequences_source.inc"
};

istle_init istle_sequences_init;

/* The source has no name, so that faults point to the program that uses the plugin. */
istle_status istle_sequences_init(istle_context *context) {
    if (istle_plugin_declare(context, "sequences", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_plugin_require(context, "prelude") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_evaluate(context, NULL, (const char *)source, sizeof source, NULL);
}
