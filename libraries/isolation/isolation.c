#define _DEFAULT_SOURCE /* glibc hides getentropy from -std=c11 */

#include "istle.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <unistd.h>

/*
 * The isolation library: isolation/evaluate runs code in a context of its own, with only libraries
 * that reach nothing outside of it, and always with limits of steps and memory (ADR-056).
 *
 * The two contexts share no value. What goes in and what comes out is copied, and only data can be.
 */

istle_init istle_text_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_json_init;
istle_init istle_binary_init;
istle_init istle_text_patterns_init;
istle_init istle_dates_init;

istle_init istle_isolation_init;

#define DEFAULT_STEPS 10000000
#define DEFAULT_MEMORY ((int64_t)64 << 20) /* in bytes */
#define LARGEST_LIMIT 1000000000000000     /* far from what 64 bits can count */

/* How deep values that are copied can nest, as in JSON, since copying one recurs. */
#define MAXIMUM_DEPTH 512

/* About what an element takes, beside the bytes of its text. */
#define ELEMENT_BYTES 64

/* All that isolated code can have, in an order that they can be loaded in. */
static const struct {
    const char *name;
    istle_init *init;
} libraries[] = {
    {"text", istle_text_init},           {"prelude", istle_prelude_init},
    {"sequences", istle_sequences_init}, {"json", istle_json_init},
    {"binary", istle_binary_init},       {"text-patterns", istle_text_patterns_init},
    {"dates", istle_dates_init},
};

enum { LIBRARY_COUNT = sizeof libraries / sizeof libraries[0] };

/* What a call asks for. The handles belong to the context of the caller. */
struct request {
    const char *source;
    size_t length;
    const char *name;
    istle_value values; /* a table, or NULL */
    bool chosen[LIBRARY_COUNT];
    int64_t steps;
    int64_t memory;
};

/* Faults with a message that starts with the name of the function. */
static istle_status fault(istle_context *context, const char *format, ...) {
    char message[1024];
    va_list arguments;
    va_start(arguments, format);
    int start = snprintf(message, sizeof message, "isolation/evaluate: ");
    vsnprintf(message + start, sizeof message - (size_t)start, format, arguments);
    va_end(arguments);
    return istle_fault(context, message);
}

/* --- Copying data between contexts --- */

struct copier {
    istle_context *from;
    istle_context *to;
    istle_context *isolated; /* one of the two, which pays for the steps */
    int64_t bytes_left;
    bool too_large;      /* whether the copy would take more bytes than were left */
    const char *problem; /* why the value is not data, or NULL */
};

/* Why a value of this type cannot be copied, or NULL if it can. */
static const char *refusal(istle_type type) {
    switch (type) {
    case ISTLE_NIL:
    case ISTLE_BOOLEAN:
    case ISTLE_INTEGER:
    case ISTLE_FLOAT:
    case ISTLE_STRING:
    case ISTLE_BUFFER:
    case ISTLE_KEYWORD:
    case ISTLE_VECTOR:
    case ISTLE_TABLE:
        return NULL;
    case ISTLE_SYMBOL:
        return "a symbol cannot be copied";
    case ISTLE_LIST:
        return "a list cannot be copied, but a vector can";
    case ISTLE_ERROR:
        return "an error inside another value cannot be copied";
    case ISTLE_FUNCTION:
        return "a function cannot be copied";
    case ISTLE_RESOURCE:
        return "a resource cannot be copied";
    case ISTLE_FIBER:
        return "a fiber cannot be copied";
    case ISTLE_CELL:
        return "a cell cannot be copied";
    case ISTLE_CHANNEL:
        return "a channel cannot be copied";
    }
    return "a value of this type cannot be copied";
}

/*
 * Pays for one element with this much text. Parts that a value shares are copied each time that
 * they come, so a small value can stand for a copy that would never end or fit.
 */
static istle_status pay(struct copier *copier, size_t length) {
    if (length > (size_t)LARGEST_LIMIT || (int64_t)length + ELEMENT_BYTES > copier->bytes_left) {
        copier->too_large = true;
        return ISTLE_FAULT;
    }
    copier->bytes_left -= (int64_t)length + ELEMENT_BYTES;
    return istle_limit_spend(copier->isolated, 1, 0);
}

static istle_status copy(struct copier *copier, istle_value value, size_t depth,
                         istle_value *result);

static istle_status copy_text(struct copier *copier, istle_value value, istle_value *result) {
    const char *bytes;
    size_t length;
    bool is_string = istle_type_of(value) == ISTLE_STRING;
    if ((is_string ? istle_get_string(copier->from, value, &bytes, &length)
                   : istle_get_buffer(copier->from, value, &bytes, &length)) != ISTLE_OK ||
        pay(copier, length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (is_string) {
        return istle_string(copier->to, bytes, length, result);
    }
    *result = istle_buffer(copier->to, bytes, length);
    return ISTLE_OK;
}

/* A vector, or a table with each key followed by its value. */
static istle_status copy_collection(struct copier *copier, istle_value value, size_t depth,
                                    istle_value *result) {
    if (depth == MAXIMUM_DEPTH) {
        copier->problem = "a value that nests deeper than 512 levels cannot be copied";
        return ISTLE_FAULT;
    }
    if (pay(copier, 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    bool is_table = istle_type_of(value) == ISTLE_TABLE;
    istle_scope scope = istle_scope_open(copier->from);
    istle_value *elements = NULL;
    size_t count = 0;
    istle_status status = is_table ? istle_get_pairs(copier->from, value, &count, &elements)
                                   : istle_get_elements(copier->from, value, &count, &elements);
    size_t handles = is_table ? 2 * count : count;
    for (size_t i = 0; i < handles && status == ISTLE_OK; i++) {
        status = copy(copier, elements[i], depth + 1, &elements[i]);
    }
    if (status == ISTLE_OK) {
        *result = is_table ? istle_table(copier->to, count, elements)
                           : istle_vector(copier->to, count, elements);
    }
    istle_free(elements);
    istle_scope_close(copier->from, scope);
    return status;
}

/* Faults when the value is not data or is too large, or when the isolated context has no steps. */
static istle_status copy(struct copier *copier, istle_value value, size_t depth,
                         istle_value *result) {
    istle_type type = istle_type_of(value);
    copier->problem = refusal(type);
    if (copier->problem != NULL) {
        return ISTLE_FAULT;
    }
    if (type == ISTLE_VECTOR || type == ISTLE_TABLE) {
        return copy_collection(copier, value, depth, result);
    }
    if (type == ISTLE_STRING || type == ISTLE_BUFFER) {
        return copy_text(copier, value, result);
    }
    if (pay(copier, 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (type == ISTLE_BOOLEAN) {
        bool boolean = false;
        istle_status status = istle_get_boolean(copier->from, value, &boolean);
        *result = istle_boolean(copier->to, boolean);
        return status;
    }
    if (type == ISTLE_INTEGER) {
        int64_t integer = 0;
        istle_status status = istle_get_integer(copier->from, value, &integer);
        *result = istle_integer(copier->to, integer);
        return status;
    }
    if (type == ISTLE_FLOAT) {
        double number;
        return istle_get_float(copier->from, value, &number) == ISTLE_OK
                   ? istle_float(copier->to, number, result)
                   : ISTLE_FAULT;
    }
    if (type == ISTLE_KEYWORD) {
        const char *name;
        return istle_get_keyword(copier->from, value, &name) == ISTLE_OK
                   ? istle_keyword(copier->to, name, result)
                   : ISTLE_FAULT;
    }
    *result = istle_nil(copier->to);
    return ISTLE_OK;
}

/* --- What a call asks for --- */

static istle_status read_name(istle_context *context, istle_value value, struct request *request) {
    size_t length;
    if (istle_type_of(value) != ISTLE_STRING ||
        istle_get_string(context, value, &request->name, &length) != ISTLE_OK ||
        strlen(request->name) != length) {
        return fault(context, "the :name must be a string without null bytes");
    }
    return ISTLE_OK;
}

static istle_status read_limit(istle_context *context, const char *option, istle_value value,
                               int64_t *limit) {
    if (istle_type_of(value) != ISTLE_INTEGER ||
        istle_get_integer(context, value, limit) != ISTLE_OK || *limit < 1 ||
        *limit > LARGEST_LIMIT) {
        return fault(context, "the :%s must be an integer from 1 to 1,000,000,000,000,000", option);
    }
    return ISTLE_OK;
}

static istle_status choose_library(istle_context *context, istle_value value,
                                   struct request *request) {
    const char *name;
    if (istle_type_of(value) != ISTLE_KEYWORD ||
        istle_get_keyword(context, value, &name) != ISTLE_OK) {
        return fault(context, "the :libraries must be keywords");
    }
    for (size_t i = 0; i < LIBRARY_COUNT; i++) {
        if (strcmp(libraries[i].name, name) == 0) {
            request->chosen[i] = true;
            return ISTLE_OK;
        }
    }
    return fault(context, "isolated code cannot have the library :%s", name);
}

static istle_status read_libraries(istle_context *context, istle_value value,
                                   struct request *request) {
    istle_type type = istle_type_of(value);
    istle_value *names;
    size_t count;
    if ((type != ISTLE_VECTOR && type != ISTLE_LIST) ||
        istle_get_elements(context, value, &count, &names) != ISTLE_OK) {
        return fault(context, "the :libraries must be a vector of keywords");
    }
    memset(request->chosen, 0, sizeof request->chosen);
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        status = choose_library(context, names[i], request);
    }
    istle_free(names);
    return status;
}

static istle_status read_option(istle_context *context, istle_value key, istle_value value,
                                struct request *request) {
    const char *name;
    if (istle_type_of(key) != ISTLE_KEYWORD || istle_get_keyword(context, key, &name) != ISTLE_OK) {
        return fault(context, "the options must be keywords");
    }
    if (strcmp(name, "name") == 0) {
        return read_name(context, value, request);
    }
    if (strcmp(name, "values") == 0) {
        request->values = value;
        return istle_type_of(value) == ISTLE_TABLE ? ISTLE_OK
                                                   : fault(context, "the :values must be a table");
    }
    if (strcmp(name, "libraries") == 0) {
        return read_libraries(context, value, request);
    }
    if (strcmp(name, "steps") == 0) {
        return read_limit(context, name, value, &request->steps);
    }
    if (strcmp(name, "memory") == 0) {
        return read_limit(context, name, value, &request->memory);
    }
    /* One that was written wrong could be a limit. */
    return fault(context, "there is no option :%s", name);
}

static istle_status read_request(istle_context *context, size_t count, const istle_value *arguments,
                                 struct request *request) {
    if (count < 1 || count > 2) {
        return fault(context, "expected a source and, optionally, options");
    }
    istle_type type = istle_type_of(arguments[0]);
    if ((type != ISTLE_STRING ||
         istle_get_string(context, arguments[0], &request->source, &request->length) != ISTLE_OK) &&
        (type != ISTLE_BUFFER ||
         istle_get_buffer(context, arguments[0], &request->source, &request->length) != ISTLE_OK)) {
        return fault(context, "the source must be a string or a buffer");
    }
    if (count == 1) {
        return ISTLE_OK;
    }
    istle_value *pairs;
    size_t pair_count;
    if (istle_type_of(arguments[1]) != ISTLE_TABLE ||
        istle_get_pairs(context, arguments[1], &pair_count, &pairs) != ISTLE_OK) {
        return fault(context, "expected the options in a table");
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < pair_count && status == ISTLE_OK; i++) {
        status = read_option(context, pairs[2 * i], pairs[2 * i + 1], request);
    }
    istle_free(pairs);
    return status;
}

/* --- Answers --- */

/* The error for an isolated context that faulted, because of a limit or not. */
static istle_status give_fault(istle_context *context, istle_context *isolated,
                               istle_value *result) {
    static const char *const names[] = {
        [ISTLE_LIMIT_MEMORY] = "memory",
        [ISTLE_LIMIT_STEPS] = "steps",
        [ISTLE_LIMIT_TIME] = "time",
        [ISTLE_LIMIT_NESTING] = "nesting",
    };
    const char *message = istle_fault_message(isolated);
    istle_limit limit;
    if (!istle_limit_reached(isolated, &limit)) {
        return istle_error(context, "isolated-fault", message, NULL, result);
    }
    istle_value pair[2];
    if (istle_keyword(context, "limit", &pair[0]) != ISTLE_OK ||
        istle_keyword(context, names[limit], &pair[1]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_error(context, "limit-reached", message, istle_table(context, 1, pair), result);
}

/* The error for a value that could not be copied. */
static istle_status give_refusal(istle_context *context, const struct copier *copier,
                                 istle_value *result) {
    if (copier->problem != NULL) {
        return istle_error(context, "invalid-result", copier->problem, NULL, result);
    }
    if (copier->too_large) {
        istle_value pair[2];
        if (istle_keyword(context, "limit", &pair[0]) != ISTLE_OK ||
            istle_keyword(context, "memory", &pair[1]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        return istle_error(context, "limit-reached", "the limit of memory was reached",
                           istle_table(context, 1, pair), result);
    }
    return give_fault(context, copier->isolated, result);
}

/* Copies what the code gave. An error of its own goes inside another, so that it passes for none
 * of those that this function gives. */
static istle_status give_value(istle_context *context, istle_context *isolated, istle_value value,
                               int64_t memory, istle_value *result) {
    bool is_error = istle_type_of(value) == ISTLE_ERROR;
    if (is_error && istle_error_data(isolated, value, &value) != ISTLE_OK) {
        return give_fault(context, isolated, result);
    }
    struct copier copier = {
        .from = isolated, .to = context, .isolated = isolated, .bytes_left = memory};
    istle_value copied;
    if (copy(&copier, value, 0, &copied) != ISTLE_OK) {
        return give_refusal(context, &copier, result);
    }
    if (is_error) {
        return istle_error(context, "isolated-error", "the isolated code gave an error", copied,
                           result);
    }
    *result = copied;
    return ISTLE_OK;
}

/* --- Running --- */

/*
 * Defines a name for each of the values. What is wrong with them is a fault of the caller, but a
 * limit that they reach is an error, in which case *stopped is true.
 */
static istle_status define_values(istle_context *context, istle_context *isolated,
                                  const struct request *request, bool *stopped,
                                  istle_value *result) {
    istle_value *pairs;
    size_t count;
    if (request->values == NULL) {
        return ISTLE_OK;
    }
    if (istle_get_pairs(context, request->values, &count, &pairs) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct copier copier = {
        .from = context, .to = isolated, .isolated = isolated, .bytes_left = request->memory};
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && status == ISTLE_OK && !*stopped; i++) {
        const char *name;
        istle_value copied;
        if (istle_type_of(pairs[2 * i]) != ISTLE_KEYWORD ||
            istle_get_keyword(context, pairs[2 * i], &name) != ISTLE_OK) {
            status = fault(context, "the keys of the :values must be keywords");
        } else if (copy(&copier, pairs[2 * i + 1], 0, &copied) != ISTLE_OK) {
            *stopped = copier.problem == NULL;
            status = *stopped ? give_refusal(context, &copier, result)
                              : fault(context, "in the value of :%s, %s", name, copier.problem);
        } else if (istle_global_define(isolated, name, copied) != ISTLE_OK) {
            status = fault(context, "%s", istle_fault_message(isolated));
        }
    }
    istle_free(pairs);
    return status;
}

/* Runs the code in the context made for it, until the fibers that it started have ended. */
static istle_status run(istle_context *context, istle_context *isolated,
                        const struct request *request, istle_value *result) {
    for (size_t i = 0; i < LIBRARY_COUNT; i++) {
        if (request->chosen[i] && istle_library_load(isolated, libraries[i].init) != ISTLE_OK) {
            return fault(context, "%s", istle_fault_message(isolated));
        }
    }
    if (istle_limit_set(isolated, ISTLE_LIMIT_MEMORY, request->memory) != ISTLE_OK ||
        istle_limit_set(isolated, ISTLE_LIMIT_STEPS, request->steps) != ISTLE_OK) {
        return fault(context, "%s", istle_fault_message(isolated));
    }
    bool stopped = false;
    istle_status status = define_values(context, isolated, request, &stopped, result);
    if (status != ISTLE_OK || stopped) {
        return status;
    }
    istle_value value;
    if (istle_evaluate(isolated, request->name, request->source, request->length, &value) !=
            ISTLE_OK ||
        istle_run(isolated) != ISTLE_OK) {
        return give_fault(context, isolated, result);
    }
    return give_value(context, isolated, value, request->memory, result);
}

static istle_status evaluate_isolated(istle_context *context, size_t count,
                                      const istle_value *arguments, istle_value *result) {
    struct request request = {.name = "isolated", .steps = DEFAULT_STEPS, .memory = DEFAULT_MEMORY};
    for (size_t i = 0; i < LIBRARY_COUNT; i++) {
        request.chosen[i] = true;
    }
    if (read_request(context, count, arguments, &request) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    /* Otherwise code with limits of its own would go beyond them in other contexts. */
    if (istle_limit_spend(context, (uint64_t)request.steps, (size_t)request.memory) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    unsigned char seed[ISTLE_SEED_SIZE];
    if (getentropy(seed, sizeof seed) != 0) {
        return fault(context, "cannot get random bytes: %s", strerror(errno));
    }
    istle_context *isolated = istle_context_create(seed);
    istle_status status = run(context, isolated, &request, result);
    istle_context_destroy(isolated);
    return status;
}

istle_status istle_isolation_init(istle_context *context) {
    if (istle_library_declare(context, "isolation", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "evaluate", evaluate_isolated) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_documentation_set(
        context, "evaluate",
        "`(isolation/evaluate source options)`: evaluates a source, a string or a buffer, in a "
        "context of its own, which reaches nothing outside and has limits, and gives a copy of its "
        "value or an error. The options, a table, are optional: `:name`, `:values`, `:libraries`, "
        "`:steps` and `:memory`.");
}
