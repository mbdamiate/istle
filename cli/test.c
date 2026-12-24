#define _DEFAULT_SOURCE /* glibc hides getentropy and clock_gettime from -std=c11 */

#include "cli.h"
#include "property.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

/*
 * istle test (ADR-042). A file is evaluated once to learn the names of its tests, and once more for
 * each test, in a context of its own, which then runs only that one. Each evaluation has a limit of
 * time, and ends with the functions given to after-test (ADR-063).
 *
 * A property (ADR-071) runs many times in the context of its test. Each run that fails takes the
 * context with it, and the next one evaluates the file again.
 */

enum {
    USUAL_TIME = 60000, /* in milliseconds */
    USUAL_RUNS = 100,
    MAX_SEED = 1000000000 /* of those that nobody chose, which are short to write */
};

struct name {
    char *bytes; /* followed by a null byte */
    size_t length;
    bool is_property;
};

/*
 * What register-test learns while a file is evaluated. A function of a library receives no data of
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
    int64_t deadline;          /* when it ends, by the clock of now */
    bool is_shrinking;         /* whether limit-test-time does nothing, as the time is shared */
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

/* The time in milliseconds, by a clock that never goes back. */
static int64_t now(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

static istle_status add_test(istle_context *context, size_t count, const istle_value *arguments,
                             bool is_property) {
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
    registry.names[registry.count++] = (struct name){copy_text(name, length), length, is_property};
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

/* (register-test name text body): the text is nil for a test that must not fault. */
static istle_status register_test(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    (void)result;
    return add_test(context, count, arguments, false);
}

/* The same for a property, whose text is always nil. */
istle_status cli_register_property(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    (void)result;
    return add_test(context, count, arguments, true);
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
    if (registry.is_shrinking) {
        return ISTLE_OK;
    }
    registry.time = time;
    registry.deadline = now() + time;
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
    if (istle_library_declare(context, "tests", ISTLE_ABI_VERSION) != ISTLE_OK ||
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
    if (istle_evaluate(context, NULL, macros, sizeof macros - 1, NULL) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return cli_property_names_init(context);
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
 * of the test, but for the oldest ones, as many as those to keep. Adds what goes wrong to the
 * reason of the test, which it takes, and returns it.
 */
static char *clean_up(istle_context *context, char *reason, size_t kept) {
    registry.is_running = true;
    registry.is_cleaning = true;
    while (registry.cleanup_count > kept) {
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
    registry.is_cleaning = false;
    return reason;
}

/* A file of tests, and the test of it that runs. */
struct file {
    const char *path;
    const char *source;
    size_t length;
    const struct name *wanted; /* or NULL when only learning the names */
};

/*
 * Evaluates the file in a new context with this limit of time. Leaves the names of the tests and
 * the body of the wanted one in the registry. *reason says why it failed, or is NULL if it did not.
 * Returns NULL only when there is no context. Anything else goes to close_file.
 */
static istle_context *open_file(const struct file *file, int64_t time, char **reason) {
    registry.wanted = file->wanted;
    istle_status status;
    istle_context *context = cli_create_context(cli_tests_init, &status);
    if (context == NULL) {
        *reason = cli_join("", "cannot create a context");
        return NULL;
    }
    *reason = NULL;
    if (status != ISTLE_OK || istle_limit_set(context, ISTLE_LIMIT_TIME, time) != ISTLE_OK ||
        istle_evaluate(context, file->path, file->source, file->length, NULL) != ISTLE_OK) {
        *reason = cli_join("", istle_fault_message(context));
    } else if (file->wanted != NULL && registry.body == NULL) {
        *reason = cli_join("", "the file did not define this test when evaluated again");
    }
    return context;
}

/* Cleans up and destroys the context, if any. Takes the reason and returns it, as clean_up does. */
static char *close_file(istle_context *context, char *reason) {
    if (context == NULL) {
        return reason;
    }
    reason = clean_up(context, reason, 0);
    istle_free(registry.cleanups);
    istle_unpin(registry.body);
    istle_context_destroy(context);
    istle_free(registry.fault_text);
    registry.cleanups = NULL;
    registry.body = NULL;
    registry.fault_text = NULL;
    registry.is_running = false;
    return reason;
}

static void set_time(int64_t time) {
    registry.time = time;
    registry.deadline = now() + time;
}

/*
 * Evaluates the file in a new context, then runs the wanted test, if any, and what comes after it.
 * Returns why that failed, or NULL if it did not. Leaves the names of the tests in the registry.
 */
static char *evaluate_file(const struct file *file, int64_t time) {
    set_time(time);
    char *reason;
    istle_context *context = open_file(file, time, &reason);
    if (reason == NULL && file->wanted != NULL) {
        reason = run_body(context);
    }
    return close_file(context, reason);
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

/* Frees the names of the latest evaluation, as another one starts with none. */
static void forget_names(void) {
    size_t count;
    struct name *names = take_names(&count);
    free_names(names, count);
}

/* --- Properties (ADR-071) --- */

/* A property that runs, and the context where its file was evaluated, or NULL for a new one. */
struct property {
    const struct file *file;
    istle_context *context;
    int64_t attempt_time; /* the limit of each attempt at a smaller input, in milliseconds */
    const char *reason;   /* of the first failure */
};

/* How a run ended. */
struct outcome {
    char *reason; /* why it failed, or NULL */
    char *inputs; /* if it failed, a line for each */
    struct cli_choices choices;
    bool has_inputs; /* whether the body started */
    bool is_out_of_time;
};

static void free_outcome(struct outcome *outcome) {
    istle_free(outcome->reason);
    istle_free(outcome->inputs);
    istle_free(outcome->choices.items);
}

static int64_t time_left(void) {
    int64_t left = registry.deadline - now();
    return left > 0 ? left : 1;
}

static void close_property(struct property *property, char **reason) {
    *reason = close_file(property->context, *reason);
    property->context = NULL;
    forget_names();
}

/*
 * Runs the property once, with these choices or with random ones from the seed, for up to the limit
 * of time. A run that fails closes the context.
 */
static struct outcome run_once(struct property *property, const struct cli_choices *choices,
                               uint64_t seed, int64_t limit) {
    struct outcome outcome = {NULL, NULL, {NULL, 0}, false, false};
    if (property->context == NULL) {
        property->context = open_file(property->file, time_left(), &outcome.reason);
        if (outcome.reason != NULL) {
            close_property(property, &outcome.reason);
            outcome.inputs = cli_join("", "");
            return outcome;
        }
    }
    istle_context *context = property->context;
    int64_t left = time_left();
    istle_scope scope = istle_scope_open(context);
    size_t kept = registry.cleanup_count; /* those of the top level */
    cli_property_start(choices, seed);
    if (istle_limit_set(context, ISTLE_LIMIT_TIME, limit < left ? limit : left) != ISTLE_OK) {
        outcome.reason = cli_join("", istle_fault_message(context));
    } else {
        outcome.reason = run_body(context);
        outcome.is_out_of_time = outcome.reason != NULL && is_out_of_time(context);
    }
    outcome.reason = clean_up(context, outcome.reason, kept);
    outcome.has_inputs = cli_property_has_inputs();
    outcome.choices = cli_property_copy_choices();
    if (outcome.reason != NULL) {
        /* Writing a value as text stops where a limit was reached, so there is none now. */
        istle_limit_set(context, ISTLE_LIMIT_TIME, 0);
        outcome.inputs = cli_property_show_inputs(context);
    }
    cli_property_end();
    istle_scope_close(context, scope);
    if (outcome.reason != NULL) {
        close_property(property, &outcome.reason);
    }
    return outcome;
}

/*
 * How many bytes at the start of a reason say where or how it failed, without the values: the place
 * of a fault, or the kind of an error.
 */
static size_t cause_length(const char *reason) {
    static const char error[] = "the test gave (error ";
    if (strncmp(reason, error, sizeof error - 1) == 0) {
        return sizeof error - 1 + strcspn(reason + sizeof error - 1, " )");
    }
    const char *end = strstr(reason, ": ");
    return end == NULL ? strlen(reason) : (size_t)(end - reason);
}

static bool same_cause(const char *a, const char *b) {
    size_t length = cause_length(a);
    return length == cause_length(b) && memcmp(a, b, length) == 0;
}

/* An attempt at a smaller input, for cli_choices_shrink. */
static enum cli_attempt attempt(struct cli_choices *choices, void *data) {
    struct property *property = data;
    if (now() >= registry.deadline) {
        return CLI_ATTEMPT_LAST;
    }
    struct outcome outcome = run_once(property, choices, 0, property->attempt_time);
    enum cli_attempt result = CLI_ATTEMPT_PASSES;
    if (outcome.reason != NULL && !outcome.is_out_of_time &&
        same_cause(outcome.reason, property->reason)) {
        istle_free(choices->items);
        *choices = outcome.choices;
        outcome.choices.items = NULL;
        result = CLI_ATTEMPT_FAILS;
    }
    free_outcome(&outcome);
    return result;
}

/* Runs the choices again in a new context. Gives whether they fail as the property did first. */
static bool fails_again(struct property *property, const struct cli_choices *choices,
                        struct outcome *outcome) {
    char *reason = NULL;
    close_property(property, &reason);
    istle_free(reason);
    *outcome = run_once(property, choices, 0, time_left());
    return outcome->reason != NULL && !outcome->is_out_of_time &&
           same_cause(outcome->reason, property->reason);
}

/*
 * Puts a smaller input that fails in the place of the first one. Gives false, and changes nothing,
 * if the first one does not even fail alone.
 */
static bool shrink(struct property *property, struct outcome *first) {
    struct outcome again;
    bool is_repeated = fails_again(property, &first->choices, &again);
    free_outcome(&again);
    if (!is_repeated) {
        return now() >= registry.deadline; /* when nobody knows */
    }
    struct cli_choices best = first->choices;
    first->choices.items = NULL;
    cli_choices_shrink(&best, attempt, property);
    /* The runs before it in its context may have helped it to fail. */
    if (fails_again(property, &best, &again)) {
        struct outcome before = *first;
        *first = again;
        again = before;
    }
    free_outcome(&again);
    istle_free(best.items);
    return true;
}

/* The reason of a property that failed: why, with which inputs and how to see it again. */
static char *describe_failure(const struct outcome *outcome, bool is_alone, int64_t seed,
                              int64_t first_seed, int64_t runs) {
    char numbers[96];
    const char *note = "";
    if (is_alone) {
        snprintf(numbers, sizeof numbers, "repeat with: --seed %lld", (long long)seed);
    } else {
        note = "it did not fail again alone: it depends on the runs before it, or on something "
               "outside\n";
        snprintf(numbers, sizeof numbers, "repeat with: --seed %lld --runs %lld",
                 (long long)first_seed, (long long)runs);
    }
    char *start = cli_join(outcome->reason, "\n");
    char *inputs = cli_join(start, outcome->inputs);
    char *noted = cli_join(inputs, note);
    char *result = cli_join(noted, numbers);
    istle_free(noted);
    istle_free(inputs);
    istle_free(start);
    return result;
}

/*
 * Runs a property as many times as the options say, each with the seed after that of the run before
 * it, so that the seed of the run that fails is enough to repeat it. Returns why it failed, or
 * NULL.
 */
static char *run_property(const struct file *file, int64_t time, int64_t runs, int64_t first_seed) {
    struct property property = {file, NULL, 0, NULL};
    set_time(time);
    char *reason;
    property.context = open_file(file, time, &reason);
    if (reason != NULL) {
        close_property(&property, &reason);
        return reason;
    }
    for (int64_t i = 0; i < runs; i++) {
        int64_t start = now();
        uint64_t seed = (uint64_t)first_seed + (uint64_t)i;
        struct outcome outcome = run_once(&property, NULL, seed, INT64_MAX);
        if (outcome.reason != NULL) {
            char *first_reason = cli_join(outcome.reason, "");
            property.reason = first_reason;
            property.attempt_time = 1000 + 10 * (now() - start);
            registry.is_shrinking = true;
            /* Neither a run that took all the time nor a generator that failed gets smaller. */
            bool is_alone =
                outcome.is_out_of_time || !outcome.has_inputs || shrink(&property, &outcome);
            registry.is_shrinking = false;
            reason = describe_failure(&outcome, is_alone, (int64_t)seed, first_seed, i + 1);
            istle_free(first_reason);
        }
        free_outcome(&outcome);
        if (reason != NULL) {
            char *ignored = NULL;
            close_property(&property, &ignored);
            istle_free(ignored);
            return reason;
        }
    }
    close_property(&property, &reason);
    return reason;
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
static void run_test(const struct file *file, const struct cli_test_options *options, int64_t time,
                     struct totals *totals) {
    totals->tests++;
    char *reason = file->wanted->is_property
                       ? run_property(file, time, options->runs, options->seed)
                       : evaluate_file(file, time);
    totals->failures += count_failure(file->path, file->wanted->bytes, reason);
    forget_names();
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
    struct file file = {path, source, length, NULL};
    char *reason = evaluate_file(&file, time);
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
                file.wanted = &names[i];
                run_test(&file, options, time, totals);
            } else {
                totals->not_chosen++;
            }
        }
    }
    free_names(names, count);
    free(source);
}

/* A seed that nobody chose, greater than 0. Without random bytes, no context can exist either. */
static int64_t choose_seed(void) {
    uint64_t number = 0;
    if (getentropy(&number, sizeof number) != 0) {
        return 1;
    }
    return (int64_t)(number % MAX_SEED) + 1;
}

int cli_run_tests(const struct cli_test_options *given, size_t count, char **paths) {
    struct cli_test_options complete = *given;
    const struct cli_test_options *options = &complete;
    complete.runs = given->runs > 0 ? given->runs : USUAL_RUNS;
    complete.seed = given->seed > 0 ? given->seed : choose_seed();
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
