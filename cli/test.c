#include "cli.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * istle test (ADR-042). A file is evaluated once to learn the names of its tests, and once more for
 * each test, in a context of its own, which then runs only that one. Each evaluation has a limit of
 * time, and ends with the functions given to after-test (ADR-063).
 */

enum { USUAL_TIME = 60000 }; /* in milliseconds */

struct name {
    char *bytes; /* followed by a null byte */
    size_t length;
};

/*
 * What register-test learns while a file is evaluated. A function of a plugin receives no data of
 * its own, so this is global. It belongs to one evaluation at a time.
 */
static struct {
    struct name *names; /* the tests seen so far */
    size_t count;
    const struct name *wanted; /* the test to run, or NULL when only learning the names */
    istle_value body;          /* of the wanted test, pinned, or NULL if it was not seen yet */
    char *fault_text;          /* what its fault must contain, or NULL when it must not fault */
    bool is_running;           /* whether the file has been evaluated */
    int64_t time;              /* the limit of the evaluation, in milliseconds */
    istle_value *cleanups;     /* the functions given to after-test, pinned */
    size_t cleanup_count;
    bool is_cleaning; /* whether they are running */
} registry;

/* These macros only exist under istle test. The code holds the function, not its name. */
static const char macros[] =
    "(define test \"A test, which fails if the body faults or gives an error.\""
    "  (macro (name (rest body))"
    "    (if (empty? body)"
    "      (error :invalid-form \"test: expected a name and a body\")"
    "      (template ((unquote register-test) (unquote name) nil"
    "                  (function () (unquote-splicing body)))))))"
    "(define test-fault"
    "  \"A test that passes only if the body ends in a fault whose message contains the text.\""
    "  (macro (name text (rest body))"
    "    (if (empty? body)"
    "      (error :invalid-form \"test-fault: expected a name, a text and a body\")"
    "      (template ((unquote register-test) (unquote name) (unquote text)"
    "                  (function () (unquote-splicing body)))))))";

static char *copy_text(const char *bytes, size_t length) {
    char *copy = istle_allocate(length + 1);
    memcpy(copy, bytes, length);
    copy[length] = '\0';
    return copy;
}

static bool same_name(const struct name *name, const char *bytes, size_t length) {
    return name->length == length && memcmp(name->bytes, bytes, length) == 0;
}

/* (register-test name text body): the text is nil for a test that must not fault. */
static istle_status register_test(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    (void)result;
    if (registry.is_running) {
        return istle_fault(context, "test: a test cannot be inside another");
    }
    if (count != 3 || istle_type_of(arguments[0]) != ISTLE_STRING) {
        return istle_fault(context, "test: the name must be a string");
    }
    bool faults = istle_type_of(arguments[1]) != ISTLE_NIL;
    if (faults && istle_type_of(arguments[1]) != ISTLE_STRING) {
        return istle_fault(context, "test-fault: the text of the fault must be a string");
    }
    const char *name;
    size_t length;
    if (istle_get_string(context, arguments[0], &name, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < registry.count; i++) {
        if (same_name(&registry.names[i], name, length)) {
            static const char start[] = "test: the file already has a test with the name: ";
            char *message = istle_allocate(sizeof start + length);
            snprintf(message, sizeof start + length, "%s%s", start, name);
            istle_status status = istle_fault(context, message);
            istle_free(message);
            return status;
        }
    }
    registry.names =
        istle_reallocate(registry.names, (registry.count + 1) * sizeof *registry.names);
    registry.names[registry.count++] = (struct name){copy_text(name, length), length};
    if (registry.wanted != NULL && same_name(registry.wanted, name, length)) {
        if (faults) {
            const char *text;
            if (istle_get_string(context, arguments[1], &text, &length) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            registry.fault_text = copy_text(text, length);
        }
        registry.body = istle_pin(context, arguments[2]);
    }
    return ISTLE_OK;
}

/* (after-test function): the function runs when the test has ended, even by a fault. */
static istle_status after_test(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    (void)result;
    if (count != 1 || istle_type_of(arguments[0]) != ISTLE_FUNCTION) {
        return istle_fault(context, "after-test: expected a function");
    }
    if (registry.is_cleaning) {
        return istle_fault(context, "after-test: the test has already ended");
    }
    registry.cleanups = istle_reallocate(registry.cleanups,
                                         (registry.cleanup_count + 1) * sizeof *registry.cleanups);
    registry.cleanups[registry.cleanup_count++] = istle_pin(context, arguments[0]);
    return ISTLE_OK;
}

/* (limit-test-time milliseconds): replaces the limit of time, which counts from now on. */
static istle_status limit_test_time(istle_context *context, size_t count,
                                    const istle_value *arguments, istle_value *result) {
    (void)result;
    int64_t time;
    if (count != 1 || istle_type_of(arguments[0]) != ISTLE_INTEGER ||
        istle_get_integer(context, arguments[0], &time) != ISTLE_OK || time <= 0) {
        return istle_fault(context,
                           "limit-test-time: expected milliseconds, an integer greater than 0");
    }
    registry.time = time;
    return istle_limit_set(context, ISTLE_LIMIT_TIME, time);
}

/* (exit status): would end the command, and the tests after this one with it. */
static istle_status refuse_exit(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    (void)count;
    (void)arguments;
    (void)result;
    return istle_fault(context, "exit: a test cannot end the program");
}

istle_status cli_tests_init(istle_context *context) {
    if (istle_plugin_declare(context, "tests", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "exit", refuse_exit) != ISTLE_OK ||
        istle_documentation_set(context, "exit", "Faults, as a test cannot end the program.") !=
            ISTLE_OK ||
        istle_function_register(context, "register-test", register_test) != ISTLE_OK ||
        istle_documentation_set(
            context, "register-test",
            "What `test` and `test-fault` call. Programs have no use for it.") != ISTLE_OK ||
        istle_function_register(context, "after-test", after_test) != ISTLE_OK ||
        istle_documentation_set(context, "after-test",
                                "`(after-test function)`: calls the function, without arguments, "
                                "when the test has ended, even by a fault.") != ISTLE_OK ||
        istle_function_register(context, "limit-test-time", limit_test_time) != ISTLE_OK ||
        istle_documentation_set(context, "limit-test-time",
                                "`(limit-test-time milliseconds)`: gives the test this much time "
                                "from now on, in place of its limit.") != ISTLE_OK ||
        cli_check_source_init(context) != ISTLE_OK || cli_format_source_init(context) != ISTLE_OK ||
        cli_arguments_define(context, 0, NULL) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_evaluate(context, NULL, macros, sizeof macros - 1, NULL);
}

/* Shows a failure, whose reason can have many lines. The name is NULL for the file itself. */
static void show_failure(const char *path, const char *name, const char *reason) {
    printf("failed: %s%s%s\n", path, name == NULL ? "" : ": ", name == NULL ? "" : name);
    while (*reason != '\0') {
        size_t length = strcspn(reason, "\n");
        printf("  %.*s\n", (int)length, reason);
        reason += length;
        if (*reason == '\n') {
            reason++;
        }
    }
    fflush(stdout); /* the next test writes to the descriptor itself */
}

/* Calls a function. If it gives an error, *problem is what to say, after the text before. */
static istle_status call_function(istle_context *context, istle_value function, const char *before,
                                  char **problem) {
    static const char call[] = "(register-test)";
    istle_value result = NULL;
    *problem = NULL;
    if (istle_global_define(context, "register-test", function) != ISTLE_OK ||
        istle_evaluate(context, NULL, call, sizeof call - 1, &result) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_type_of(result) == ISTLE_ERROR) {
        const char *text;
        size_t length;
        if (istle_get_string(context, istle_to_text(context, result), &text, &length) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        *problem = cli_join(before, text);
    }
    return ISTLE_OK;
}

/* Whether the latest fault is that the time was over, which no test can expect. */
static bool is_out_of_time(const istle_context *context) {
    istle_limit limit;
    return istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_TIME;
}

/* Runs the wanted test, whose file was evaluated. Returns why it failed, or NULL if it did not. */
static char *run_body(istle_context *context) {
    char *problem;
    registry.is_running = true;
    istle_status status = call_function(context, registry.body, "the test gave ", &problem);
    if (status == ISTLE_OK && problem == NULL) {
        status = istle_run(context);
    }
    if (status != ISTLE_OK) {
        const char *message = istle_fault_message(context);
        if (registry.fault_text != NULL && strstr(message, registry.fault_text) != NULL &&
            !is_out_of_time(context)) {
            return NULL;
        }
        problem = cli_join("", message);
    }
    if (registry.fault_text == NULL) {
        return problem;
    }
    char *expected = cli_join("expected a fault with: ", registry.fault_text);
    if (problem == NULL) {
        problem = cli_join("", "the test ended without one");
    }
    char *line = cli_join(expected, "\n");
    char *reason = cli_join(line, problem);
    istle_free(line);
    istle_free(expected);
    istle_free(problem);
    return reason;
}

/* Adds a line to the reason, which can be NULL, and takes both. */
static char *add_line(char *reason, char *line) {
    if (reason == NULL) {
        return line;
    }
    char *start = cli_join(reason, "\n");
    char *both = cli_join(start, line);
    istle_free(start);
    istle_free(reason);
    istle_free(line);
    return both;
}

/*
 * Calls the functions given to after-test, from the last one to the first, each with the whole time
 * of the test. Adds what goes wrong to the reason of the test, which it takes, and returns it.
 */
static char *clean_up(istle_context *context, char *reason) {
    registry.is_running = true;
    registry.is_cleaning = true;
    while (registry.cleanup_count > 0) {
        istle_value function = registry.cleanups[--registry.cleanup_count];
        char *problem = NULL;
        if (istle_limit_set(context, ISTLE_LIMIT_TIME, registry.time) != ISTLE_OK ||
            call_function(context, function, "after the test: the function gave ", &problem) !=
                ISTLE_OK) {
            problem = cli_join("after the test: ", istle_fault_message(context));
        }
        istle_unpin(function);
        if (problem != NULL) {
            reason = add_line(reason, problem);
        }
    }
    istle_free(registry.cleanups);
    registry.cleanups = NULL;
    registry.is_cleaning = false;
    return reason;
}

/*
 * Evaluates the file in a new context, then runs the wanted test, if any, and what comes after it.
 * Returns why that failed, or NULL if it did not. Leaves the names of the tests in the registry.
 */
static char *evaluate_file(const char *path, const char *source, size_t length,
                           const struct name *wanted, int64_t time) {
    registry.wanted = wanted;
    registry.time = time;
    istle_status status;
    istle_context *context = cli_create_context(cli_tests_init, &status);
    if (context == NULL) {
        return cli_join("", "cannot create a context");
    }
    char *reason = NULL;
    if (status != ISTLE_OK || istle_limit_set(context, ISTLE_LIMIT_TIME, time) != ISTLE_OK ||
        istle_evaluate(context, path, source, length, NULL) != ISTLE_OK) {
        reason = cli_join("", istle_fault_message(context));
    } else if (wanted != NULL) {
        reason = registry.body != NULL
                     ? run_body(context)
                     : cli_join("", "the file did not define this test when evaluated again");
    }
    reason = clean_up(context, reason);
    istle_unpin(registry.body);
    istle_context_destroy(context);
    istle_free(registry.fault_text);
    registry.body = NULL;
    registry.fault_text = NULL;
    registry.is_running = false;
    return reason;
}

/* Empties the registry, and returns the names that it had. */
static struct name *take_names(size_t *count) {
    struct name *names = registry.names;
    *count = registry.count;
    registry.names = NULL;
    registry.count = 0;
    return names;
}

static void free_names(struct name *names, size_t count) {
    for (size_t i = 0; i < count; i++) {
        istle_free(names[i].bytes);
    }
    istle_free(names);
}

/* Shows the failure, if there is a reason, which it frees. Returns how many failures that is. */
static size_t count_failure(const char *path, const char *name, char *reason) {
    if (reason == NULL) {
        return 0;
    }
    show_failure(path, name, reason);
    istle_free(reason);
    return 1;
}

struct totals {
    size_t tests; /* that ran */
    size_t failures;
    size_t not_chosen;
};

static bool is_chosen(const struct cli_test_options *options, const struct name *name) {
    for (size_t i = 0; i < options->name_count; i++) {
        if (strstr(name->bytes, options->names[i]) != NULL) {
            return true;
        }
    }
    return options->name_count == 0;
}

/* Runs one test. */
static void run_test(const char *path, const char *source, size_t length, const struct name *name,
                     int64_t time, struct totals *totals) {
    totals->tests++;
    totals->failures +=
        count_failure(path, name->bytes, evaluate_file(path, source, length, name, time));
    size_t seen;
    struct name *again = take_names(&seen);
    free_names(again, seen);
}

/* Runs the tests of a file that the options choose. */
static void run_file(const char *path, const struct cli_test_options *options,
                     struct totals *totals) {
    size_t length;
    char *source = cli_read_file(path, &length);
    if (source == NULL) {
        totals->failures +=
            count_failure(path, NULL, cli_join("cannot read the file: ", strerror(errno)));
        return;
    }
    int64_t time = options->time > 0 ? options->time : USUAL_TIME;
    char *reason = evaluate_file(path, source, length, NULL, time);
    size_t count;
    struct name *names = take_names(&count);
    if (reason == NULL && count == 0) {
        reason = cli_join("", "the file has no tests");
    }
    if (reason != NULL) {
        totals->failures += count_failure(path, NULL, reason);
    } else {
        for (size_t i = 0; i < count; i++) {
            if (is_chosen(options, &names[i])) {
                run_test(path, source, length, &names[i], time, totals);
            } else {
                totals->not_chosen++;
            }
        }
    }
    free_names(names, count);
    free(source);
}

int cli_run_tests(const struct cli_test_options *options, size_t count, char **paths) {
    struct totals totals = {0, 0, 0};
    struct cli_found_files files = cli_find_tests(count, paths);
    for (size_t i = 0; i < files.count; i++) {
        if (files.items[i].problem != NULL) {
            show_failure(files.items[i].path, NULL, files.items[i].problem);
            totals.failures++;
        } else {
            run_file(files.items[i].path, options, &totals);
        }
    }
    cli_free_files(&files);
    if (totals.tests == 0 && totals.not_chosen > 0) {
        show_failure("--name", NULL, "no test has a name with this text");
        totals.failures++;
    }
    printf("%zu test%s, %zu failure%s", totals.tests, totals.tests == 1 ? "" : "s", totals.failures,
           totals.failures == 1 ? "" : "s");
    if (options->name_count > 0) {
        printf(", %zu not chosen", totals.not_chosen);
    }
    printf("\n");
    return totals.failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
