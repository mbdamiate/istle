#include "internal.h"

#include <math.h>
#include <string.h>

/* The public API, apart from creating and destroying contexts (context.c). */

/* --- Plugins --- */

istle_status istle_plugin_load(istle_context *context, istle_init *init) {
    bool outer = context->plugin_declared;
    context->plugin_declared = false;
    istle_scope scope = istle_scope_open(context);
    core_clear_error(context);
    istle_status status = init(context);
    if (status != ISTLE_OK && context->error == NULL) {
        core_fail(context, "plugin failed to load without a message");
    } else if (status == ISTLE_OK && !context->plugin_declared) {
        status = core_fail(context, "plugin did not declare its name and ABI version");
    }
    istle_scope_close(context, scope);
    context->plugin_declared = outer;
    return status == ISTLE_OK ? ISTLE_OK : ISTLE_ERROR;
}

istle_status istle_plugin_declare(istle_context *context, const char *name, uint32_t abi_version) {
    if (abi_version != ISTLE_ABI_VERSION) {
        return core_fail(context, "plugin %s was built for ABI %lu, but this is ABI %lu", name,
                         (unsigned long)abi_version, (unsigned long)ISTLE_ABI_VERSION);
    }
    context->plugin_declared = true;
    return ISTLE_OK;
}

istle_status istle_function_register(istle_context *context, const char *name,
                                     istle_function *function) {
    if (!context->plugin_declared) {
        return core_fail(context, "cannot register %s before istle_plugin_declare", name);
    }
    if (!core_is_symbol_name(name) ||
        core_intern(context, name, strlen(name))->special != NOT_SPECIAL) {
        return core_fail(context, "cannot register a function with the name: %s", name);
    }
    core_define_native(context, name, function);
    return ISTLE_OK;
}

/* --- Evaluation --- */

istle_status istle_evaluate(istle_context *context, const char *name, const char *source,
                            size_t length, istle_value *result) {
    core_clear_error(context);
    struct node *program;
    istle_status status =
        core_read(context, core_intern(context, name, strlen(name)), source, length, &program);
    if (status != ISTLE_OK) {
        return status;
    }
    struct value last = core_nil();
    for (const struct node *node = program; node != NULL; node = node->rest) {
        core_release(last);
        status = core_evaluate(context, node, &last);
        if (status != ISTLE_OK) {
            break;
        }
    }
    core_release_object(program);
    if (status != ISTLE_OK) {
        return status;
    }
    if (result != NULL) {
        *result = core_handle(context, last);
    } else {
        core_release(last);
    }
    return ISTLE_OK;
}

const char *istle_error_message(const istle_context *context) {
    return context->error == NULL ? "" : context->error;
}

istle_status istle_fail(istle_context *context, const char *message) {
    return core_fail(context, "%s", message);
}

/* --- Values --- */

istle_type istle_type_of(istle_value value) { return value->value.type; }

istle_value istle_nil(istle_context *context) { return core_handle(context, core_nil()); }

istle_value istle_boolean(istle_context *context, bool value) {
    return core_handle(context, core_boolean(value));
}

istle_value istle_integer(istle_context *context, int64_t value) {
    return core_handle(context, core_integer(value));
}

istle_status istle_float(istle_context *context, double value, istle_value *result) {
    if (!isfinite(value)) {
        return core_fail(context, "float is not a finite number");
    }
    *result = core_handle(context, core_float(value));
    return ISTLE_OK;
}

istle_status istle_string(istle_context *context, const char *bytes, size_t length,
                          istle_value *result) {
    if (core_utf8_prefix(bytes, length) != length) {
        return core_fail(context, "string is not valid UTF-8");
    }
    struct string *string = core_string_new(length);
    if (length > 0) { /* bytes may be NULL when there are none */
        memcpy(string->bytes, bytes, length);
    }
    *result = core_handle(context, (struct value){.type = ISTLE_STRING, .as.string = string});
    return ISTLE_OK;
}

static istle_status expect_type(istle_context *context, istle_value value, istle_type type) {
    if (value->value.type == type) {
        return ISTLE_OK;
    }
    return core_fail(context, "expected %s, got %s", core_type_name(type),
                     core_type_name(value->value.type));
}

istle_status istle_get_boolean(istle_context *context, istle_value value, bool *result) {
    if (expect_type(context, value, ISTLE_BOOLEAN) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    *result = value->value.as.boolean;
    return ISTLE_OK;
}

istle_status istle_get_integer(istle_context *context, istle_value value, int64_t *result) {
    if (expect_type(context, value, ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    *result = value->value.as.integer;
    return ISTLE_OK;
}

istle_status istle_get_float(istle_context *context, istle_value value, double *result) {
    if (expect_type(context, value, ISTLE_FLOAT) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    *result = value->value.as.floating;
    return ISTLE_OK;
}

istle_status istle_get_string(istle_context *context, istle_value value, const char **bytes,
                              size_t *length) {
    if (expect_type(context, value, ISTLE_STRING) != ISTLE_OK) {
        return ISTLE_ERROR;
    }
    *bytes = value->value.as.string->bytes;
    *length = value->value.as.string->length;
    return ISTLE_OK;
}

istle_value istle_to_text(istle_context *context, istle_value value) {
    return core_handle(context, core_to_text(value->value));
}
