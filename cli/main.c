#define _DEFAULT_SOURCE /* glibc hides getentropy from -std=c11 */

#include "istle.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <unistd.h>

/* The istle executable: the core plus the bundled plugins. */

istle_init istle_event_loop_init;
istle_init istle_standard_streams_init;
istle_init istle_files_init;
istle_init istle_clock_init;
istle_init istle_randomness_init;
istle_init istle_networking_init;
istle_init istle_text_init;
istle_init istle_json_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_repl_init;

enum { EXIT_USAGE = 2 };

/* Returns the whole file, or NULL with errno set. */
static char *read_file(const char *path, size_t *length) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    size_t capacity = 4096;
    char *bytes = malloc(capacity);
    *length = 0;
    while (bytes != NULL) {
        *length += fread(bytes + *length, 1, capacity - *length, file);
        if (*length < capacity) {
            break;
        }
        capacity *= 2;
        char *larger = realloc(bytes, capacity);
        if (larger == NULL) {
            free(bytes);
        }
        bytes = larger;
    }
    int error = errno; /* free and fclose may change it */
    if (bytes != NULL && ferror(file)) {
        free(bytes);
        bytes = NULL;
    }
    fclose(file);
    errno = error;
    return bytes;
}

/* Defines program-arguments, a vector of strings. */
static istle_status define_arguments(istle_context *context, size_t count, char **arguments) {
    istle_value *values = istle_allocate((count + 1) * sizeof *values); /* never of size zero */
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        if (istle_string(context, arguments[i], strlen(arguments[i]), &values[i]) != ISTLE_OK) {
            char message[64];
            snprintf(message, sizeof message, "istle: argument %zu is not valid UTF-8", i + 1);
            status = istle_fault(context, message);
        }
    }
    if (status == ISTLE_OK) {
        status =
            istle_global_define(context, "program-arguments", istle_vector(context, count, values));
    }
    istle_free(values);
    return status;
}

/* Evaluates the source and, if it is a program, waits for the fibers that it started. */
static int run(const char *name, const char *source, size_t length, bool is_program,
               size_t argument_count, char **arguments) {
    unsigned char seed[ISTLE_SEED_SIZE];
    if (getentropy(seed, sizeof seed) != 0) {
        fprintf(stderr, "istle: cannot get random bytes: %s\n", strerror(errno));
        return EXIT_FAILURE;
    }
    istle_context *context = istle_context_create(seed);
    int exit_status = EXIT_SUCCESS;
    if (istle_plugin_load(context, istle_event_loop_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_standard_streams_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_files_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_clock_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_randomness_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_networking_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_text_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_json_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_prelude_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_sequences_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_repl_init) != ISTLE_OK ||
        define_arguments(context, argument_count, arguments) != ISTLE_OK ||
        istle_evaluate(context, name, source, length, NULL) != ISTLE_OK ||
        (is_program && istle_run(context) != ISTLE_OK)) {
        fprintf(stderr, "%s\n", istle_fault_message(context));
        exit_status = EXIT_FAILURE;
    }
    istle_context_destroy(context);
    return exit_status;
}

static int run_file(const char *path, size_t argument_count, char **arguments) {
    size_t length;
    char *source = read_file(path, &length);
    if (source == NULL) {
        fprintf(stderr, "istle: cannot read %s: %s\n", path, strerror(errno));
        return EXIT_FAILURE;
    }
    int exit_status = run(path, source, length, true, argument_count, arguments);
    free(source);
    return exit_status;
}

int main(int argc, char **argv) {
    static const char start_repl[] = "(repl)";
    if (argc < 2) {
        return run("istle", start_repl, strlen(start_repl), false, 0, NULL);
    }
    if (argv[1][0] == '-') { /* kept for options */
        fprintf(stderr, "usage: istle [file.ist [argument ...]]\n");
        return EXIT_USAGE;
    }
    return run_file(argv[1], (size_t)argc - 2, argv + 2);
}
