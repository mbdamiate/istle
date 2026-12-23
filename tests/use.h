#ifndef ISTLE_TEST_USE_H
#define ISTLE_TEST_USE_H

#include "istle.h"

#include <stdio.h>
#include <string.h>

/* Loads a plugin and declares its use, so that the sources of the test can call its names. */
static inline istle_status load_and_use(istle_context *context, istle_init *init,
                                        const char *plugin) {
    char source[128];
    istle_value result;
    if (istle_plugin_load(context, init) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int length = snprintf(source, sizeof source, "(use %s)", plugin);
    return istle_evaluate(context, "use", source, (size_t)length, &result);
}

static inline istle_status print_nothing(istle_context *context, size_t count,
                                         const istle_value arguments[], istle_value *result) {
    (void)count;
    (void)arguments;
    *result = istle_nil(context);
    return ISTLE_OK;
}

/* An init of an embedder that gives a print without a prefix, which writes nothing. */
static inline istle_status register_print(istle_context *context) {
    if (istle_plugin_declare(context, "test", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "print", print_nothing);
}

#endif
