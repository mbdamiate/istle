#define _DEFAULT_SOURCE /* glibc hides getentropy from -std=c11 */

#include "cli.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <unistd.h>

/* The istle executable: the core plus the bundled libraries. */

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
istle_init istle_text_patterns_init;
istle_init istle_cryptography_init;
istle_init istle_compression_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_http_init;
istle_init istle_websockets_init;
istle_init istle_dates_init;
istle_init istle_command_line_init;
istle_init istle_isolation_init;
istle_init istle_sqlite_init;
istle_init istle_terminal_init;
istle_init istle_repl_init;
istle_init istle_memory_init;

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

istle_status cli_read_module(istle_context *context, const char *path, void *data,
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
    if (istle_library_declare(context, "executable") != ISTLE_OK ||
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

istle_context *cli_create_context(istle_init *last_library, istle_status *status) {
    static istle_init *const libraries[] = {
        istle_event_loop_init,    istle_standard_streams_init,
        istle_files_init,         istle_system_init,
        istle_clock_init,         istle_randomness_init,
        istle_networking_init,    istle_tls_init,
        istle_text_init,          istle_json_init,
        istle_binary_init,        istle_cryptography_init,
        istle_text_patterns_init, istle_prelude_init,
        istle_sequences_init,     istle_http_init,
        istle_dates_init,         istle_command_line_init,
        istle_isolation_init,     istle_sqlite_init,
        istle_websockets_init,    istle_compression_init,
        istle_terminal_init,      istle_repl_init,
        istle_memory_init,
    };
    unsigned char seed[ISTLE_SEED_SIZE];
    if (getentropy(seed, sizeof seed) != 0) {
        fprintf(stderr, "istle: cannot get random bytes: %s\n", strerror(errno));
        return NULL;
    }
    istle_context *context = istle_context_create(seed);
    istle_set_module_reader(context, cli_read_module, NULL);
    istle_set_package_finder(context, cli_find_package, NULL);
    istle_set_path_checker(context, cli_check_path, NULL);
    *status = ISTLE_OK;
    for (size_t i = 0; i < sizeof libraries / sizeof *libraries && *status == ISTLE_OK; i++) {
        *status = istle_library_load(context, libraries[i]);
    }
    if (*status == ISTLE_OK) {
        *status = istle_owner_load(context, last_library);
    }
    return context;
}

/* The limits of a program (ADR-055), or 0 for those that it does not have. */
struct limits {
    int64_t memory; /* in bytes */
    int64_t steps;
    int64_t time; /* in milliseconds */
};

static istle_status set_limits(istle_context *context, const struct limits *limits) {
    if (istle_limit_set(context, ISTLE_LIMIT_MEMORY, limits->memory) != ISTLE_OK ||
        istle_limit_set(context, ISTLE_LIMIT_STEPS, limits->steps) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_limit_set(context, ISTLE_LIMIT_TIME, limits->time);
}

/*
 * Destroys the context and then writes the message of the fault, if the program ended with one: a
 * terminal that the program took is given back only as its context goes away, and what was written
 * to it before would be lost with its screen.
 */
static int finish(istle_context *context, bool succeeded) {
    cli_profile_stop();
    cli_debug_stop(succeeded);
    char *message = succeeded ? NULL : cli_join(istle_fault_message(context), "\n");
    istle_context_destroy(context);
    if (message != NULL) {
        fputs(message, stderr);
        istle_free(message);
    }
    return succeeded ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* How to run a program. */
struct run_options {
    struct limits limits;
    bool profiled;
    const char *output; /* the file of the profile, or NULL */
    bool debugged;
    const char *commands;   /* the file of those of the debugger, or NULL */
    const char *connection; /* the path of the socket for them, or NULL */
};

/* Evaluates the source of a program and waits for the fibers that it started. */
static int run(const char *name, const char *source, size_t length,
               const struct run_options *options, size_t argument_count, char **arguments) {
    istle_status status;
    istle_context *context = cli_create_context(cli_command_line_init, &status);
    if (context == NULL) {
        return EXIT_FAILURE;
    }
    bool succeeded = status == ISTLE_OK &&
                     define_arguments(context, argument_count, arguments) == ISTLE_OK &&
                     set_limits(context, &options->limits) == ISTLE_OK;
    if (succeeded && options->profiled && !cli_profile_start(context, name, options->output)) {
        istle_context_destroy(context);
        return EXIT_FAILURE;
    }
    if (succeeded && options->debugged &&
        !cli_debug_start(context, name, options->commands, options->connection)) {
        istle_context_destroy(context);
        return EXIT_FAILURE;
    }
    succeeded = succeeded && istle_evaluate(context, name, source, length, NULL) == ISTLE_OK &&
                istle_run(context) == ISTLE_OK;
    return finish(context, succeeded);
}

static int run_file(const char *path, const struct run_options *options, size_t argument_count,
                    char **arguments) {
    size_t length;
    char *source = cli_read_file(path, &length);
    if (source == NULL) {
        fprintf(stderr, "istle: cannot read %s: %s\n", path, strerror(errno));
        return EXIT_FAILURE;
    }
    int exit_status = run(path, source, length, options, argument_count, arguments);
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

/*
 * Starts the REPL, whose code has the path of the history as a string of the language. What is
 * typed belongs to the same program, so it can write print and describe without a prefix.
 */
static istle_status start_repl(istle_context *context) {
    static const char uses[] = "(use standard-streams print)\n(use repl describe)";
    static const char start[] = "(repl/start)";
    if (istle_evaluate(context, "istle", uses, sizeof uses - 1, NULL) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    char *path = history_path();
    istle_value value = NULL;
    if (path != NULL && istle_string(context, path, strlen(path), &value) != ISTLE_OK) {
        fprintf(stderr, "istle: the path of the history is not valid UTF-8\n");
        value = NULL;
    }
    istle_free(path);
    if (value == NULL) {
        return istle_evaluate(context, "istle", start, sizeof start - 1, NULL);
    }
    const char *text;
    size_t length;
    if (istle_get_string(context, istle_to_text(context, value), &text, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t size = length + sizeof "(repl/start (table :history ))";
    char *source = istle_allocate(size);
    snprintf(source, size, "(repl/start (table :history %s))", text);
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
    return finish(context, status == ISTLE_OK && define_arguments(context, 0, NULL) == ISTLE_OK &&
                               start_repl(context) == ISTLE_OK);
}

/* istle packages (ADR-092): runs the program that the executable has for it. */
static int run_packages(size_t argument_count, char **arguments) {
    istle_status status;
    istle_context *context = cli_create_context(cli_packages_init, &status);
    if (context == NULL) {
        return EXIT_FAILURE;
    }
    return finish(context, status == ISTLE_OK &&
                               define_arguments(context, argument_count, arguments) == ISTLE_OK &&
                               istle_evaluate(context, "istle packages", cli_packages_source,
                                              cli_packages_source_length, NULL) == ISTLE_OK &&
                               istle_run(context) == ISTLE_OK);
}

static int show_usage(void) {
    fprintf(stderr, "usage: istle [file.ist [argument ...]]\n"
                    "       istle [--memory bytes] [--steps count] [--time milliseconds] file.ist "
                    "[argument ...]\n"
                    "       istle profile [--output file] [--memory bytes] [--steps count] "
                    "[--time milliseconds] file.ist [argument ...]\n"
                    "       istle debug [--commands file | --connect path] [--memory bytes] "
                    "[--steps count] file.ist "
                    "[argument ...]\n"
                    "       istle test [--name text] [--time milliseconds] [--runs count] "
                    "[--seed number] [path ...]\n"
                    "       istle check [file.ist ...]\n"
                    "       istle lint [file.ist ...]\n"
                    "       istle format [--check] file.ist ...\n"
                    "       istle packages fetch|add|update|remove [argument ...]\n"
                    "       istle doctor\n"
                    "       istle --version\n");
    return EXIT_USAGE;
}

/*
 * Reads a limit, an integer greater than zero in digits alone, or also with K, M or G at its end
 * for a number of bytes. Gives false if it is not one, or if it does not fit.
 */
static bool read_limit(const char *text, bool is_bytes, int64_t *limit) {
    int64_t number = 0;
    for (; *text >= '0' && *text <= '9'; text++) {
        int digit = *text - '0';
        if (number > (INT64_MAX - digit) / 10) {
            return false;
        }
        number = number * 10 + digit;
    }
    if (is_bytes && *text != '\0') {
        static const char units[] = "KMG";
        const char *unit = strchr(units, *text);
        if (unit == NULL) {
            return false;
        }
        int shift = 10 * (int)(unit - units + 1);
        if (number > INT64_MAX >> shift) {
            return false;
        }
        number <<= shift;
        text++;
    }
    *limit = number;
    return *text == '\0' && number > 0;
}

/* Reads the limit that an option needs, or says what is wrong with it and gives false. */
static bool read_limit_option(const char *option, const char *text, bool is_bytes, int64_t *limit) {
    if (read_limit(text, is_bytes, limit)) {
        return true;
    }
    fprintf(stderr, "istle: %s needs an integer greater than 0%s, not %s\n", option,
            is_bytes ? ", which can end in K, M or G" : "", text);
    return false;
}

/*
 * Reads the options before the file of a program, from this position on. Gives the position of the
 * file, or 0 when the command line is not valid, after saying what is wrong with a limit.
 */
static int read_options(int argc, char **argv, int first, struct run_options *options) {
    struct limits *limits = &options->limits;
    int i = first;
    for (; i < argc && argv[i][0] == '-'; i += 2) {
        if (options->profiled && i + 1 < argc && strcmp(argv[i], "--output") == 0) {
            options->output = argv[i + 1];
            continue;
        }
        if (options->debugged && i + 1 < argc && strcmp(argv[i], "--commands") == 0) {
            options->commands = argv[i + 1];
            continue;
        }
        if (options->debugged && i + 1 < argc && strcmp(argv[i], "--connect") == 0) {
            options->connection = argv[i + 1];
            continue;
        }
        if (options->debugged && strcmp(argv[i], "--time") == 0) {
            fprintf(stderr, "istle: debug takes no --time, which goes on while a program is "
                            "stopped\n");
            return 0;
        }
        bool is_memory = strcmp(argv[i], "--memory") == 0;
        int64_t *limit = is_memory                         ? &limits->memory
                         : strcmp(argv[i], "--steps") == 0 ? &limits->steps
                         : strcmp(argv[i], "--time") == 0  ? &limits->time
                                                           : NULL;
        if (limit == NULL || i + 1 == argc ||
            !read_limit_option(argv[i], argv[i + 1], is_memory, limit)) {
            return 0;
        }
    }
    bool is_valid = i < argc && (options->commands == NULL || options->connection == NULL);
    return is_valid ? i : 0;
}

/* Runs a command on the files of the project of the current directory (ADR-090). */
static int run_on_project(const char *command, const struct cli_test_options *options) {
    char *directory = cli_current_project();
    if (directory == NULL) {
        fprintf(stderr,
                "istle: %s needs files, or a project.ist here or in a directory above this one\n",
                command);
        return EXIT_USAGE;
    }
    enum cli_project_files chosen = options != NULL                 ? CLI_PROJECT_TESTS
                                    : strcmp(command, "check") == 0 ? CLI_PROJECT_ALL
                                                                    : CLI_PROJECT_SOURCES;
    struct cli_found_files files = cli_find_in_project(directory, chosen);
    istle_free(directory);
    char **paths = istle_allocate((files.count + 1) * sizeof *paths);
    int exit_status = EXIT_SUCCESS;
    size_t count = 0;
    for (size_t i = 0; i < files.count; i++) {
        if (files.items[i].problem == NULL) {
            paths[count++] = files.items[i].path;
        } else {
            fprintf(stderr, "istle: %s: %s\n", files.items[i].path, files.items[i].problem);
            exit_status = EXIT_FAILURE;
        }
    }
    int result = options != NULL                 ? cli_run_tests(options, count, paths)
                 : strcmp(command, "check") == 0 ? cli_run_check(count, paths)
                                                 : cli_run_lint(count, paths);
    istle_free(paths);
    cli_free_files(&files);
    return result == EXIT_SUCCESS ? exit_status : result;
}

/* istle test: reads the options before the paths, and runs the tests (ADR-063, ADR-071). */
static int run_tests(int argc, char **argv) {
    struct cli_test_options options = {istle_allocate((size_t)argc * sizeof *options.names), 0, 0,
                                       0, 0};
    int i = 2;
    bool is_valid = true;
    for (; is_valid && i < argc && argv[i][0] == '-'; i += 2) {
        if (i + 1 < argc && strcmp(argv[i], "--name") == 0) {
            options.names[options.name_count++] = argv[i + 1];
        } else {
            int64_t *number = strcmp(argv[i], "--time") == 0   ? &options.time
                              : strcmp(argv[i], "--runs") == 0 ? &options.runs
                              : strcmp(argv[i], "--seed") == 0 ? &options.seed
                                                               : NULL;
            is_valid = number != NULL && i + 1 < argc &&
                       read_limit_option(argv[i], argv[i + 1], false, number);
        }
    }
    int exit_status = !is_valid  ? show_usage()
                      : i < argc ? cli_run_tests(&options, (size_t)(argc - i), argv + i)
                                 : run_on_project("test", &options);
    istle_free(options.names);
    return exit_status;
}

static bool is_command(const char *name) {
    return strcmp(name, "test") == 0 || strcmp(name, "profile") == 0 ||
           strcmp(name, "debug") == 0 || strcmp(name, "check") == 0 || strcmp(name, "lint") == 0 ||
           strcmp(name, "format") == 0 || strcmp(name, "packages") == 0 ||
           strcmp(name, "doctor") == 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        return run_repl();
    }
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("istle %s\n", cli_version);
        return EXIT_SUCCESS;
    }
    if (strcmp(argv[1], "doctor") == 0) {
        return argc == 2 ? cli_run_doctor() : show_usage();
    }
    bool is_profile = strcmp(argv[1], "profile") == 0;
    bool is_debug = strcmp(argv[1], "debug") == 0;
    bool is_run = !is_command(argv[1]);
    if (is_profile || is_debug || is_run) {
        struct run_options options = {.profiled = is_profile, .debugged = is_debug};
        int file = read_options(argc, argv, is_run ? 1 : 2, &options);
        /* The limits are only for programs. */
        if (file == 0 || (is_run && is_command(argv[file]))) {
            return show_usage();
        }
        return run_file(argv[file], &options, (size_t)(argc - file - 1), argv + file + 1);
    }
    if (strcmp(argv[1], "test") == 0) {
        return run_tests(argc, argv);
    }
    if (strcmp(argv[1], "packages") == 0) {
        return run_packages((size_t)(argc - 2), argv + 2);
    }
    bool is_format = strcmp(argv[1], "format") == 0;
    bool only_check = is_format && argc > 2 && strcmp(argv[2], "--check") == 0;
    int first_file = only_check ? 3 : 2;
    if (argc == 2 && !is_format) {
        return run_on_project(argv[1], NULL);
    }
    if (argc <= first_file || argv[first_file][0] == '-') { /* kept for options */
        return show_usage();
    }
    size_t count = (size_t)(argc - first_file);
    if (is_format) {
        return cli_run_format(only_check, count, argv + first_file);
    }
    if (strcmp(argv[1], "check") == 0) {
        return cli_run_check(count, argv + first_file);
    }
    return cli_run_lint(count, argv + first_file);
}
