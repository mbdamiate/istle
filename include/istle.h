#ifndef ISTLE_H
#define ISTLE_H

/*
 * The public API of Istle, for embedders and plugins.
 *
 * ABI 0 is unstable: anything here may change until ABI 1.
 *
 * Functions that can fail return a status and leave a message in the context. Running out of memory
 * is not reported: it aborts the process.
 *
 * A context must be used by one thread at a time. Evaluation uses the C stack and expects the 8 MiB
 * that main threads usually get.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ISTLE_ABI_VERSION 0

/* An independent instance of the language. */
typedef struct istle_context istle_context;

/*
 * An opaque value. It stays valid until the scope it was created in closes: the innermost one
 * opened with istle_scope_open, otherwise the plugin call that received or created it, otherwise
 * the context. It belongs to a single context.
 */
typedef const struct istle_slot *istle_value;

/* ISTLE_INCOMPLETE is an error that only istle_evaluate reports. */
typedef enum { ISTLE_OK, ISTLE_ERROR, ISTLE_INCOMPLETE } istle_status;

typedef enum {
    ISTLE_NIL,
    ISTLE_BOOLEAN,
    ISTLE_INTEGER,
    ISTLE_FLOAT,
    ISTLE_STRING,
    ISTLE_SYMBOL,
    ISTLE_KEYWORD,
    ISTLE_LIST,
    ISTLE_VECTOR,
    ISTLE_TABLE,
    ISTLE_FUNCTION
} istle_type;

/*
 * The single entry point of a plugin. It calls istle_plugin_declare first, then registers the
 * plugin's functions.
 */
typedef istle_status istle_init(istle_context *context);

/*
 * A function provided by a plugin. *result starts as nil. To fail, return istle_fail(...) or the
 * error status of another call.
 */
typedef istle_status istle_function(istle_context *context, size_t count,
                                    const istle_value *arguments, istle_value *result);

/* --- For embedders --- */

istle_context *istle_context_create(void);
void istle_context_destroy(istle_context *context);

/* Runs a plugin's init function. Fails if the plugin was built for another ABI version. */
istle_status istle_plugin_load(istle_context *context, istle_init *init);

/*
 * Reads all of the source, then evaluates each expression in order. *result receives the value of
 * the last one; result may be NULL. The name identifies the source in error messages.
 *
 * Returns ISTLE_INCOMPLETE, having evaluated nothing, when the source ends in the middle of an
 * expression, so that more text could complete it.
 */
istle_status istle_evaluate(istle_context *context, const char *name, const char *source,
                            size_t length, istle_value *result);

/* The message of the latest failure, valid until the next call that takes the context. */
const char *istle_error_message(const istle_context *context);

/* --- Scopes --- */

/*
 * Closing a scope releases every value created since it was opened. Scopes nest, and closing one
 * closes those opened after it. A plugin function closes only the scopes it opened; those left open
 * close when it returns.
 */
typedef size_t istle_scope;

istle_scope istle_scope_open(const istle_context *context);
void istle_scope_close(istle_context *context, istle_scope scope);

/* --- Memory --- */

/* The allocator of the core, shared by all contexts. These never return NULL. */
void *istle_allocate(size_t size);
void *istle_reallocate(void *memory, size_t size); /* memory may be NULL */
void istle_free(void *memory);                     /* ignores NULL */

/* --- For init functions --- */

/* abi_version is always ISTLE_ABI_VERSION, as the plugin saw it when it was compiled. */
istle_status istle_plugin_declare(istle_context *context, const char *name, uint32_t abi_version);

istle_status istle_function_register(istle_context *context, const char *name,
                                     istle_function *function);

/* --- Values --- */

istle_type istle_type_of(istle_value value);

istle_value istle_nil(istle_context *context);
istle_value istle_boolean(istle_context *context, bool value);
istle_value istle_integer(istle_context *context, int64_t value);

/* Fails if the number is infinite or not a number, which the language does not have. */
istle_status istle_float(istle_context *context, double value, istle_value *result);

/* Copies the bytes. Fails if they are not valid UTF-8. */
istle_status istle_string(istle_context *context, const char *bytes, size_t length,
                          istle_value *result);

/* The getters fail when the value has another type; integers and floats do not convert. */
istle_status istle_get_boolean(istle_context *context, istle_value value, bool *result);
istle_status istle_get_integer(istle_context *context, istle_value value, int64_t *result);
istle_status istle_get_float(istle_context *context, istle_value value, double *result);

/*
 * The bytes live as long as the value. A null byte follows them, but they may also contain null
 * bytes.
 */
istle_status istle_get_string(istle_context *context, istle_value value, const char **bytes,
                              size_t *length);

/* A string with the value written as in source code; a string gets quotes and escapes. */
istle_value istle_to_text(istle_context *context, istle_value value);

/* Records a failure message, which is copied, and returns ISTLE_ERROR. */
istle_status istle_fail(istle_context *context, const char *message);

#ifdef __cplusplus
}
#endif

#endif
