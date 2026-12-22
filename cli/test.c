#include "cli.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * istle test (ADR-042). A file is evaluated once to learn the names of its tests, and once more for
 * each test, in a context of its own, which then runs only that one.
 */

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

/* The text before, the value or the message, in new memory. */
static char *join(const char *before, const char *after) {
    size_t size = strlen(before) + strlen(after) + 1;
    char *text = istle_allocate(size);
    snprintf(text, size, "%s%s", before, after);
    return text;
}

/* Runs the wanted test, whose file was evaluated. Returns why it failed, or NULL if it did not. */
static char *run_body(istle_context *context) {
    static const char call[] = "(register-test)";
    istle_value result = NULL;
    registry.is_running = true;
    istle_status status = istle_global_define(context, "register-test", registry.body);
    if (status == ISTLE_OK) {
        status = istle_evaluate(context, NULL, call, sizeof call - 1, &result);
    }
    char *problem = NULL;
    if (status == ISTLE_OK && istle_type_of(result) == ISTLE_ERROR) {
        const char *text;
        size_t length;
        if (istle_get_string(context, istle_to_text(context, result), &text, &length) == ISTLE_OK) {
            problem = join("the test gave ", text);
        }
    }
    if (status == ISTLE_OK && problem == NULL) {
        status = istle_run(context);
    }
    if (status != ISTLE_OK) {
        const char *message = istle_fault_message(context);
        if (registry.fault_text != NULL && strstr(message, registry.fault_text) != NULL) {
            return NULL;
        }
        problem = join("", message);
    }
    if (registry.fault_text == NULL) {
        return problem;
    }
    char *expected = join("expected a fault with: ", registry.fault_text);
    if (problem == NULL) {
        problem = join("", "the test ended without one");
    }
    char *line = join(expected, "\n");
    char *reason = join(line, problem);
    istle_free(line);
    istle_free(expected);
    istle_free(problem);
    return reason;
}

/*
 * Evaluates the file in a new context, then runs the wanted test, if any. Returns why that failed,
 * or NULL if it did not. Leaves the names of the tests in the registry.
 */
static char *evaluate_file(const char *path, const char *source, size_t length,
                           const struct name *wanted) {
    registry.wanted = wanted;
    istle_status status;
    istle_context *context = cli_create_context(cli_tests_init, &status);
    if (context == NULL) {
        return join("", "cannot create a context");
    }
    char *reason = NULL;
    if (status != ISTLE_OK || istle_evaluate(context, path, source, length, NULL) != ISTLE_OK) {
        reason = join("", istle_fault_message(context));
    } else if (wanted != NULL) {
        reason = registry.body != NULL
                     ? run_body(context)
                     : join("", "the file did not define this test when evaluated again");
    }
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

/* Runs the tests of a file. Returns how many failures there were, and adds to the count of tests.
 */
static size_t run_file(const char *path, size_t *test_count) {
    size_t length;
    char *source = cli_read_file(path, &length);
    if (source == NULL) {
        return count_failure(path, NULL, join("cannot read the file: ", strerror(errno)));
    }
    char *reason = evaluate_file(path, source, length, NULL);
    size_t count;
    struct name *names = take_names(&count);
    if (reason == NULL && count == 0) {
        reason = join("", "the file has no tests");
    }
    size_t failures = 0;
    if (reason != NULL) {
        failures = count_failure(path, NULL, reason);
    } else {
        *test_count += count;
        for (size_t i = 0; i < count; i++) {
            failures +=
                count_failure(path, names[i].bytes, evaluate_file(path, source, length, &names[i]));
            size_t seen;
            struct name *again = take_names(&seen);
            free_names(again, seen);
        }
    }
    free_names(names, count);
    free(source);
    return failures;
}

int cli_run_tests(size_t count, char **paths) {
    size_t tests = 0;
    size_t failures = 0;
    for (size_t i = 0; i < count; i++) {
        failures += run_file(paths[i], &tests);
    }
    printf("%zu test%s, %zu failure%s\n", tests, tests == 1 ? "" : "s", failures,
           failures == 1 ? "" : "s");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
