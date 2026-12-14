#include "istle.h"

#include <stdio.h>

/*
 * The stdout plugin. It writes synchronously until streams arrive in P05. Output goes through the
 * buffer of stdio, so the embedder flushes it at the end.
 */

static istle_status print(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    bool written = true;
    for (size_t i = 0; i < count; i++) {
        istle_value text = arguments[i];
        if (istle_type_of(text) != ISTLE_STRING) {
            text = istle_to_text(context, text);
        }
        const char *bytes;
        size_t length;
        if (istle_get_string(context, text, &bytes, &length) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        written = written && (i == 0 || putchar(' ') != EOF) &&
                  fwrite(bytes, 1, length, stdout) == length;
    }
    if (!written || putchar('\n') == EOF) {
        return istle_error(context, "write-failed", "cannot write to standard output", NULL,
                           result);
    }
    return ISTLE_OK;
}

istle_init istle_stdout_init;

istle_status istle_stdout_init(istle_context *context) {
    if (istle_plugin_declare(context, "stdout", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "print", print);
}
