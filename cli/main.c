#define _DEFAULT_SOURCE /* glibc hides getentropy from -std=c11 */

#include "cli.h"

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
istle_init istle_system_init;
istle_init istle_clock_init;
istle_init istle_randomness_init;
istle_init istle_networking_init;
istle_init istle_tls_init;
istle_init istle_text_init;
istle_init istle_json_init;
istle_init istle_binary_init;
istle_init istle_cryptography_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_http_init;
istle_init istle_dates_init;
istle_init istle_repl_init;

char *cli_read_file(const char *path, size_t *length) {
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

/* Reads the file of a module that use asks for (ADR-027). */
static istle_status read_module(istle_context *context, const char *path, void *data,
                                istle_value *source) {
    (void)data;
    size_t length;
    char *bytes = cli_read_file(path, &length);
    if (bytes == NULL) {
        const char *reason = strerror(errno);
        size_t size = strlen(path) + strlen(reason) + sizeof "cannot read : ";
        char *message = istle_allocate(size);
        snprintf(message, size, "cannot read %s: %s", path, reason);
        istle_status status = istle_fault(context, message);
        istle_free(message);
        return status;
    }
    *source = istle_buffer(context, bytes, length);
    free(bytes);
    return ISTLE_OK;
}

/*
 * (exit status): ends the program at once, without waiting for the other fibers or closing
 * streams, whose bytes were already handed to the system.
 */
static istle_status exit_program(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    (void)result;
    int64_t status;
    if (count != 1 || istle_type_of(arguments[0]) != ISTLE_INTEGER ||
        istle_get_integer(context, arguments[0], &status) != ISTLE_OK || status < 0 ||
        status > 255) {
        return istle_fault(context, "exit: expected a status from 0 to 255");
    }
    fflush(NULL);
    exit((int)status);
}

istle_status cli_command_line_init(istle_context *context) {
    if (istle_plugin_declare(context, "command-line", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "exit", exit_program) != ISTLE_OK ||
        istle_documentation_set(context, "exit",
                                "`(exit status)`: ends the program at once with the status, an "
                                "integer from 0 to 255.") != ISTLE_OK ||
        cli_check_source_init(context) != ISTLE_OK || cli_format_source_init(context) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return ISTLE_OK;
}

istle_status cli_arguments_define(istle_context *context, size_t count, const istle_value *values) {
    if (istle_global_define(context, "program-arguments", istle_vector(context, count, values)) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_documentation_set(
        context, "program-arguments",
        "A vector of strings with what comes after the file on the command line.");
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
        status = cli_arguments_define(context, count, values);
    }
    istle_free(values);
    return status;
}

istle_context *cli_create_context(istle_init *last_plugin, istle_status *status) {
    static istle_init *const plugins[] = {
        istle_event_loop_init, istle_standard_streams_init,
        istle_files_init,      istle_system_init,
        istle_clock_init,      istle_randomness_init,
        istle_networking_init, istle_tls_init,
        istle_text_init,       istle_json_init,
        istle_binary_init,     istle_cryptography_init,
        istle_prelude_init,    istle_sequences_init,
        istle_http_init,       istle_dates_init,
        istle_repl_init,
    };
    unsigned char seed[ISTLE_SEED_SIZE];
    if (getentropy(seed, sizeof seed) != 0) {
        fprintf(stderr, "istle: cannot get random bytes: %s\n", strerror(errno));
        return NULL;
    }
    istle_context *context = istle_context_create(seed);
    istle_set_module_reader(context, read_module, NULL);
    *status = ISTLE_OK;
    for (size_t i = 0; i < sizeof plugins / sizeof *plugins && *status == ISTLE_OK; i++) {
        *status = istle_plugin_load(context, plugins[i]);
    }
    if (*status == ISTLE_OK) {
        *status = istle_plugin_load(context, last_plugin);
    }
    return context;
}

/* Evaluates the source of a program and waits for the fibers that it started. */
static int run(const char *name, const char *source, size_t length, size_t argument_count,
               char **arguments) {
    istle_status status;
    istle_context *context = cli_create_context(cli_command_line_init, &status);
    if (context == NULL) {
        return EXIT_FAILURE;
    }
    int exit_status = EXIT_SUCCESS;
    if (status != ISTLE_OK || define_arguments(context, argument_count, arguments) != ISTLE_OK ||
        istle_evaluate(context, name, source, length, NULL) != ISTLE_OK ||
        istle_run(context) != ISTLE_OK) {
        fprintf(stderr, "%s\n", istle_fault_message(context));
        exit_status = EXIT_FAILURE;
    }
    istle_context_destroy(context);
    return exit_status;
}

static int run_file(const char *path, size_t argument_count, char **arguments) {
    size_t length;
    char *source = cli_read_file(path, &length);
    if (source == NULL) {
        fprintf(stderr, "istle: cannot read %s: %s\n", path, strerror(errno));
        return EXIT_FAILURE;
    }
    int exit_status = run(path, source, length, argument_count, arguments);
    free(source);
    return exit_status;
}

/* The path of the history of the REPL (ADR-051), to free, or NULL without one. */
static char *history_path(void) {
    const char *directory = "";
    const char *name = getenv("ISTLE_HISTORY");
    if (name == NULL) {
        directory = getenv("HOME");
        name = "/.istle-history";
        if (directory == NULL || directory[0] == '\0') {
            return NULL;
        }
    }
    if (name[0] == '\0') {
        return NULL;
    }
    size_t size = strlen(directory) + strlen(name) + 1;
    char *path = istle_allocate(size);
    snprintf(path, size, "%s%s", directory, name);
    return path;
}

/* Starts the REPL, whose code has the path of the history as a string of the language. */
static istle_status start_repl(istle_context *context) {
    char *path = history_path();
    istle_value value = NULL;
    if (path != NULL && istle_string(context, path, strlen(path), &value) != ISTLE_OK) {
        fprintf(stderr, "istle: the path of the history is not valid UTF-8\n");
        value = NULL;
    }
    istle_free(path);
    if (value == NULL) {
        return istle_evaluate(context, "istle", "(repl)", strlen("(repl)"), NULL);
    }
    const char *text;
    size_t length;
    if (istle_get_string(context, istle_to_text(context, value), &text, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t size = length + sizeof "(repl (table :history ))";
    char *source = istle_allocate(size);
    snprintf(source, size, "(repl (table :history %s))", text);
    istle_status status = istle_evaluate(context, "istle", source, size - 1, NULL);
    istle_free(source);
    return status;
}

static int run_repl(void) {
    istle_status status;
    istle_context *context = cli_create_context(cli_command_line_init, &status);
    if (context == NULL) {
        return EXIT_FAILURE;
    }
    int exit_status = EXIT_SUCCESS;
    if (status != ISTLE_OK || define_arguments(context, 0, NULL) != ISTLE_OK ||
        start_repl(context) != ISTLE_OK) {
        fprintf(stderr, "%s\n", istle_fault_message(context));
        exit_status = EXIT_FAILURE;
    }
    istle_context_destroy(context);
    return exit_status;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        return run_repl();
    }
    bool is_test = strcmp(argv[1], "test") == 0;
    bool is_check = strcmp(argv[1], "check") == 0;
    bool is_lint = strcmp(argv[1], "lint") == 0;
    bool is_format = strcmp(argv[1], "format") == 0;
    bool only_check = is_format && argc > 2 && strcmp(argv[2], "--check") == 0;
    int first_file = only_check ? 3 : 2;
    if (argv[1][0] == '-' ||
        ((is_test || is_check || is_lint || is_format) &&
         (argc <= first_file || argv[first_file][0] == '-'))) { /* kept for options */
        fprintf(stderr, "usage: istle [file.ist [argument ...]]\n"
                        "       istle test file.ist ...\n"
                        "       istle check file.ist ...\n"
                        "       istle lint file.ist ...\n"
                        "       istle format [--check] file.ist ...\n");
        return EXIT_USAGE;
    }
    if (is_format) {
        return cli_run_format(only_check, (size_t)(argc - first_file), argv + first_file);
    }
    if (is_test) {
        return cli_run_tests((size_t)argc - 2, argv + 2);
    }
    if (is_check) {
        return cli_run_check((size_t)argc - 2, argv + 2);
    }
    if (is_lint) {
        return cli_run_lint((size_t)argc - 2, argv + 2);
    }
    return run_file(argv[1], (size_t)argc - 2, argv + 2);
}
