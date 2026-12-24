#define _DEFAULT_SOURCE /* mkdtemp and setenv */
#define _DARWIN_C_SOURCE

#include "istle.h"
#include "test.h"
#include "use.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * Covers libraries/system/. SIGPIPE keeps its default action here, so that a write to a child that
 * closed its input would end the test if the library let it through.
 */

istle_init istle_event_loop_init;
istle_init istle_clock_init;
istle_init istle_prelude_init;
istle_init istle_text_init;
istle_init istle_sequences_init;
istle_init istle_system_init;

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = istle_fault_message(context);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    istle_scope_close(context, scope);
    return same;
}

static istle_context *create_context(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_clock_init, "clock") == ISTLE_OK);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    CHECK(load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK);
    CHECK(load_and_use(context, istle_system_init, "system") == ISTLE_OK);
    return context;
}

/* The lowest descriptor that is free, which tells whether another one is still open. */
static int next_descriptor(void) {
    int descriptor = open("/dev/null", O_RDONLY);
    close(descriptor);
    return descriptor;
}

/*
 * Whether this process has no child left, ended or not. A start that fails on macOS can leave for a
 * moment a child that the system removes by itself, later on a busy machine, so this waits up to
 * 30 seconds for it; a child left behind and never reaped stays.
 */
static bool no_children(void) {
    for (int i = 0; i < 3000; i++) {
        siginfo_t information;
        if (waitid(P_ALL, 0, &information, WEXITED | WNOHANG | WNOWAIT) < 0 && errno == ECHILD) {
            return true;
        }
        poll(NULL, 0, 10);
    }
    return false;
}

/*
 * Whether a child that ended is still there, waiting to be reaped, which this does not do. Waits up
 * to 30 seconds for one to end.
 */
static bool has_ended_child(void) {
    for (int i = 0; i < 3000; i++) {
        siginfo_t information = {0};
        if (waitid(P_ALL, 0, &information, WEXITED | WNOHANG | WNOWAIT) < 0) {
            return false;
        }
        if (information.si_pid != 0) {
            return true;
        }
        poll(NULL, 0, 10);
    }
    return false;
}

static const char run_definition[] =
    "(define run (function (program arguments options input)"
    "  (let (child (try (system/start-process program arguments options))"
    "        writer (start (function () (do (try (write-all (get child :input) input))"
    "                                 (close (get child :input))))))"
    "    [(string (try (read-all (get child :output))))"
    "     (string (try (read-all (get child :error))))"
    "     (system/wait-process (get child :process))"
    "     (wait writer)])))";

static void test_streams(void) {
    istle_context *context = create_context();
    CHECK(istle_evaluate(context, "t", run_definition, strlen(run_definition), NULL) == ISTLE_OK);
    CHECK(gives(context, "(run \"sort\" [\"-r\"] (table) (buffer \"a\\nc\\nb\\n\"))",
                "[\"c\\nb\\na\\n\" \"\" 0 nil]"));
    CHECK(gives(context,
                "(run \"sh\" (list \"-c\" \"cat; echo err >&2; exit 3\") (table) (buffer \"in\"))",
                "[\"in\" \"err\\n\" 3 nil]"));
    /* There is no shell, so nothing in the arguments is interpreted. */
    CHECK(gives(context, "(run \"echo\" [\"$HOME\" \"a b\" \"*\"] (table) (buffer))",
                "[\"$HOME a b *\\n\" \"\" 0 nil]"));
    CHECK(gives(context, "(run \"false\" [] (table) (buffer))", "[\"\" \"\" 1 nil]"));
    CHECK(gives(
        context,
        "(let (child (system/start-process \"true\")) [(get child :input) (get child :output)"
        "  (get child :error) (get child :process) (system/wait-process (get child :process))])",
        "[<process-input> <process-output> <process-error> <process> 0]"));
    /* A megabyte through cat, in both directions at once. */
    CHECK(gives(context,
                "(let (input (text/join (map (function (i) (buffer \"0123456789\")) "
                "(sequences/range 0 100000)) (buffer))"
                "      result (run \"cat\" [] (table) input))"
                "  [(= (buffer (first result)) input) (rest result)])",
                "[true [\"\" 0 nil]]"));
    istle_context_destroy(context);
    CHECK(no_children());
}

static void test_options(void) {
    istle_context *context = create_context();
    CHECK(istle_evaluate(context, "t", run_definition, strlen(run_definition), NULL) == ISTLE_OK);
    CHECK(gives(context, "(first (run \"pwd\" [] (table :directory \"/\") (buffer)))", "\"/\\n\""));
    CHECK(gives(context,
                "(first (run \"sh\" [\"-c\" \"echo $A-$HOME\"]"
                "  (table :environment (table \"A\" \"1\")) (buffer)))",
                "\"1-\\n\""));
    CHECK(setenv("ISTLE_TEST_VARIABLE", "inherited", 1) == 0);
    CHECK(gives(context,
                "(first (run \"sh\" [\"-c\" \"echo $ISTLE_TEST_VARIABLE\"] (table) (buffer)))",
                "\"inherited\\n\""));
    CHECK(unsetenv("ISTLE_TEST_VARIABLE") == 0);
    istle_context_destroy(context);
    CHECK(no_children());
}

static void test_errors(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(system/start-process \"no-such-program\")",
                "(error :not-found \"cannot start no-such-program: No such file or directory\" "
                "(table :program \"no-such-program\"))"));
    CHECK(
        gives(context, "(get (error-data (system/start-process \"./none\")) :kind)", ":not-found"));
    CHECK(gives(context,
                "(get (error-data (system/start-process \"pwd\" [] (table :directory \"none\"))) "
                ":kind)",
                ":not-found"));
    CHECK(close(open("script", O_WRONLY | O_CREAT, 0644)) == 0);
    CHECK(gives(context, "(get (error-data (system/start-process \"./script\")) :kind)",
                ":permission-denied"));
    CHECK(unlink("script") == 0);
    CHECK(gives(context, "(get (error-data (system/start-process (string (buffer 97 0)))) :kind)",
                ":invalid-path"));
    CHECK(gives(context,
                "(get (error-data (system/start-process \"pwd\" [] (table :directory (string "
                "(buffer 0))))) "
                ":kind)",
                ":invalid-path"));
    CHECK(gives(
        context,
        "(let (data (error-data (system/start-process \"echo\" [\"a\" (string (buffer 98 0))])))"
        "  [(get data :kind) (= (get (get data :context) :argument) (string (buffer 98 0)))])",
        "[:invalid-argument true]"));
    CHECK(gives(context,
                "(get (error-data (system/start-process \"true\" [] (table :environment (table "
                "\"A=B\" \"\"))))"
                " :kind)",
                ":invalid-argument"));
    CHECK(gives(context,
                "(get (error-data (system/start-process \"true\" [] (table :environment (table "
                "\"\" \"\"))))"
                " :kind)",
                ":invalid-argument"));
    istle_context_destroy(context);
    CHECK(no_children());
}

static void test_faults(void) {
    istle_context *context = create_context();
    CHECK(gives(
        context, "(system/start-process)",
        "t:1:1: system/start-process: expected a program and, optionally, arguments and options"));
    CHECK(gives(context, "(system/start-process 1)",
                "t:1:1: system/start-process: expected a string, got an integer"));
    CHECK(gives(context, "(system/start-process \"true\" \"a\")",
                "t:1:1: system/start-process: expected the arguments in a list or a vector"));
    CHECK(gives(context, "(system/start-process \"true\" [1])",
                "t:1:1: system/start-process: expected a string, got an integer"));
    CHECK(gives(context, "(system/start-process \"true\" [] [])",
                "t:1:1: system/start-process: expected the options in a table"));
    CHECK(gives(context, "(system/start-process \"true\" [] (table :environment []))",
                "t:1:1: system/start-process: expected the :environment in a table"));
    CHECK(gives(context, "(system/start-process \"true\" [] (table :directory 1))",
                "t:1:1: system/start-process: expected a string, got an integer"));
    CHECK(gives(context, "(system/wait-process 1)",
                "t:1:1: system/wait-process: expected a process"));
    CHECK(
        gives(context, "(system/stop-process)", "t:1:1: system/stop-process: expected a process"));
    CHECK(gives(context, "(do (define child (system/start-process \"true\")) nil)", "nil"));
    CHECK(gives(context, "(system/stop-process (get child :process) :gently)",
                "t:1:1: system/stop-process: expected the option :force"));
    CHECK(gives(context, "(system/wait-process (get child :process))", "0"));
    CHECK(gives(context, "(system/environment-variable :home)",
                "t:1:1: system/environment-variable: expected the name of a variable"));
    istle_context_destroy(context);
    CHECK(no_children());
}

static void test_stop(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(do (define child (system/start-process \"sleep\" [\"100\"])) nil)",
                "nil"));
    CHECK(gives(context, "(system/stop-process (get child :process))", "nil"));
    CHECK(gives(context, "(system/wait-process (get child :process))", "143")); /* 128 + SIGTERM */
    /* A child that ended is left alone, and keeps its status. */
    CHECK(gives(context, "(system/stop-process (get child :process) :force)", "nil"));
    CHECK(gives(context, "(system/wait-process (get child :process))", "143"));
    /* A child that ignores SIGTERM. */
    CHECK(gives(
        context,
        "(do (define child (system/start-process \"sh\" [\"-c\" \"trap '' TERM; echo ready; sleep "
        "100\"])) nil)",
        "nil"));
    CHECK(gives(context, "(read (get child :output))", "(buffer \"ready\\n\")"));
    CHECK(gives(context, "(system/stop-process (get child :process))", "nil"));
    CHECK(gives(context, "(clock/sleep 100)", "nil"));
    CHECK(gives(context, "(system/stop-process (get child :process) :force)", "nil"));
    CHECK(gives(context, "(system/wait-process (get child :process))", "137")); /* 128 + SIGKILL */
    /* Fibers that wait for the same child all receive its status. */
    CHECK(gives(context, "(do (define child (system/start-process \"sleep\" [\"0.1\"])) nil)",
                "nil"));
    CHECK(gives(context,
                "(let (waiters (map (function (n) (start system/wait-process (get child "
                ":process))) [1 2 3]))"
                "  (map wait waiters))",
                "[0 0 0]"));
    istle_context_destroy(context);
    CHECK(no_children());
}

/* A child that does not read its input, which the parent writes to. */
static void test_closed_input(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(let (child (system/start-process \"true\")"
                "      ended (system/wait-process (get child :process))"
                "      written (write-all (get child :input) (text/join (map (function (i) (buffer "
                "\"0123456789\")) (sequences/range 0 10000)) (buffer))))"
                "  [ended (get (error-data written) :kind)])",
                "[0 :write-failed]"));
    istle_context_destroy(context);
    CHECK(no_children());
}

/* Neither the streams nor the process of a child that nothing refers to stay behind. */
static void test_release(void) {
    istle_context *context = create_context();
    int before = next_descriptor();
    CHECK(gives(context, "(do (system/start-process \"sleep\" [\"0.2\"]) nil)", "nil"));
    CHECK(next_descriptor() == before);
    CHECK(has_ended_child());
    /* The next function of processes reaps the child left behind. */
    CHECK(gives(context, "(system/wait-process (get (system/start-process \"true\") :process))",
                "0"));
    CHECK(no_children());
    /* A child left behind that has already ended is reaped at once. */
    CHECK(gives(context, "(do (define child (system/start-process \"true\")) nil)", "nil"));
    CHECK(has_ended_child());
    CHECK(gives(context, "(do (define child nil) nil)", "nil"));
    CHECK(no_children());
    istle_context_destroy(context);
    CHECK(next_descriptor() <= before);
}

static void test_environment(void) {
    istle_context *context = create_context();
    CHECK(setenv("ISTLE_TEST_VARIABLE", "olá", 1) == 0);
    CHECK(gives(context, "(system/environment-variable \"ISTLE_TEST_VARIABLE\")", "\"olá\""));
    CHECK(setenv("ISTLE_TEST_VARIABLE", "\xff", 1) == 0);
    CHECK(gives(context,
                "(get (error-data (system/environment-variable \"ISTLE_TEST_VARIABLE\")) :kind)",
                ":invalid-text"));
    CHECK(unsetenv("ISTLE_TEST_VARIABLE") == 0);
    CHECK(gives(context, "(system/environment-variable \"ISTLE_TEST_VARIABLE\")", "nil"));
    CHECK(gives(context, "(system/environment-variable \"\")", "nil"));
    CHECK(gives(context,
                "(get (error-data (system/environment-variable (string (buffer 65 0)))) :kind)",
                ":invalid-argument"));
    istle_context_destroy(context);
}

int main(void) {
    char directory[] = "/tmp/istle-system-XXXXXX";
    if (mkdtemp(directory) == NULL || chdir(directory) != 0) {
        perror("system: cannot use a temporary directory");
        return 1;
    }
    RUN(test_streams);
    RUN(test_options);
    RUN(test_errors);
    RUN(test_faults);
    RUN(test_stop);
    RUN(test_closed_input);
    RUN(test_release);
    RUN(test_environment);
    CHECK(rmdir(directory) == 0); /* each test leaves it empty */
    return test_report("system");
}
