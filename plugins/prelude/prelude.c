#include "istle.h"

/* The prelude plugin: evaluates prelude.ist, whose bytes the Makefile puts in prelude_source.inc.
 */

static const unsigned char source[] = {
#include "prelude_source.inc"
};

istle_init istle_prelude_init;

/* The source has no name, so that faults point to the program that uses the prelude. */
istle_status istle_prelude_init(istle_context *context) {
    if (istle_plugin_declare(context, "prelude", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_evaluate(context, NULL, (const char *)source, sizeof source, NULL);
}
