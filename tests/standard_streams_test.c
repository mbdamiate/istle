#define _DEFAULT_SOURCE /* dup and dup2 */
#define _DARWIN_C_SOURCE

#include "istle.h"
#include "test.h"
#include "use.h"

#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

istle_init istle_event_loop_init;
istle_init istle_standard_streams_init;

/* Evaluates the source with another descriptor in place of a standard one. */
static bool gives(int standard, int replacement, const char *source, const char *expected) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_standard_streams_init, "standard-streams") == ISTLE_OK);
    fflush(stdout);
    int original = dup(standard);
    CHECK(original >= 0 && dup2(replacement, standard) >= 0);
    istle_value result;
    istle_status status = istle_evaluate(context, "t", source, strlen(source), &result);
    dup2(original, standard);
    close(original);

    const char *actual = istle_fault_message(context);
    size_t length;
    if (status == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    istle_context_destroy(context);
    return same;
}

static void test_input(void) {
    int ends[2];
    CHECK(pipe(ends) == 0);
    CHECK(write(ends[1], "hi\n", 3) == 3);
    CHECK(gives(STDIN_FILENO, ends[0], "(read standard-streams/input)", "(buffer \"hi\\n\")"));
    close(ends[1]);
    CHECK(gives(STDIN_FILENO, ends[0], "(read standard-streams/input)", "nil"));
    close(ends[0]);
    int unreadable = open("/dev/null", O_WRONLY);
    CHECK(gives(STDIN_FILENO, unreadable, "(read standard-streams/input)",
                "(error :read-failed \"cannot read from standard input\")"));
    close(unreadable);
}

static void test_output(void) {
    int ends[2];
    char bytes[16];
    CHECK(pipe(ends) == 0);
    CHECK(gives(STDOUT_FILENO, ends[1], "(standard-streams/print \"out\")", "nil"));
    CHECK(read(ends[0], bytes, sizeof bytes) == 4 && memcmp(bytes, "out\n", 4) == 0);
    CHECK(gives(STDERR_FILENO, ends[1], "(print-to standard-streams/error 1)", "nil"));
    CHECK(read(ends[0], bytes, sizeof bytes) == 2 && memcmp(bytes, "1\n", 2) == 0);
    /* Closing the stream leaves the descriptor to the process. */
    CHECK(gives(STDOUT_FILENO, ends[1], "(close standard-streams/output)", "nil"));
    CHECK(fcntl(STDOUT_FILENO, F_GETFD) >= 0);
    close(ends[0]);
    close(ends[1]);

    int unwritable = open("/dev/null", O_RDONLY);
    CHECK(gives(STDOUT_FILENO, unwritable, "(standard-streams/print 1)",
                "(error :write-failed \"cannot write to standard output\")"));
    close(unwritable);
}

/* Another process writes to the descriptor, or reads from it until the end, but not right away. */
static pid_t use_later(int descriptor, int unused, const char *bytes) {
    fflush(stdout);
    pid_t process = fork();
    if (process == 0) {
        close(unused);
        usleep(50000);
        char buffer[4096];
        ssize_t count = bytes == NULL ? 1 : write(descriptor, bytes, strlen(bytes));
        while (bytes == NULL && count > 0) {
            count = read(descriptor, buffer, sizeof buffer);
        }
        _exit(count < 0 ? 1 : 0);
    }
    return process;
}

static bool succeeds(pid_t process) {
    int status = -1;
    return waitpid(process, &status, 0) == process && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/* The streams wait without blocking: other fibers run meanwhile. */
static void test_not_ready(void) {
    int ends[2];
    CHECK(pipe(ends) == 0);
    pid_t writer = use_later(ends[1], ends[0], "late");
    CHECK(gives(STDIN_FILENO, ends[0],
                "(define other (start (function () (do (pause) (pause) 1))))"
                "(define reader (start read standard-streams/input))"
                "[(wait other) (wait reader)]",
                "[1 (buffer \"late\")]"));
    CHECK(succeeds(writer));

    /* More than the pipe holds. */
    pid_t reader = use_later(ends[0], ends[1], NULL);
    CHECK(gives(STDOUT_FILENO, ends[1],
                "(define other (start (function () (do (pause) (pause) 1))))"
                "(define send (function (bytes n) (if (= n 0) n"
                "  (let (left (try (write standard-streams/output bytes))) (send bytes (- n 1))))))"
                "(define double (function (bytes n) (if (= n 0) bytes (double (buffer bytes bytes) "
                "(- n 1)))))"
                "(define writer (start send (double (buffer 65) 12) 500))"
                "[(wait other) (wait writer)]",
                "[1 0]"));
    close(ends[1]);
    close(ends[0]);
    CHECK(succeeds(reader));

    /* The same with standard-streams/print. */
    CHECK(pipe(ends) == 0);
    reader = use_later(ends[0], ends[1], NULL);
    CHECK(gives(STDOUT_FILENO, ends[1],
                "(define other (start (function () (do (pause) (pause) 1))))"
                "(define double (function (text n) (if (= n 0) text (double (string text text) "
                "(- n 1)))))"
                "(define writer (start standard-streams/print (double \"a\" 20) :end))"
                "[(wait other) (wait writer)]",
                "[1 nil]"));
    close(ends[1]);
    close(ends[0]);
    CHECK(succeeds(reader));
}

/* The process must ignore SIGPIPE, or the write ends it. */
static void test_broken_pipe(void) {
    int ends[2];
    CHECK(pipe(ends) == 0);
    close(ends[0]);
    CHECK(gives(STDOUT_FILENO, ends[1], "(standard-streams/print 1)",
                "(error :write-failed \"cannot write to standard output\")"));
    close(ends[1]);
}

static void test_directions(void) {
    CHECK(gives(STDIN_FILENO, STDIN_FILENO, "(write standard-streams/input (buffer 1))",
                "t:1:1: cannot write to the stream standard-input"));
    CHECK(gives(STDIN_FILENO, STDIN_FILENO, "(read standard-streams/output)",
                "t:1:1: cannot read from the stream standard-output"));
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    RUN(test_input);
    RUN(test_output);
    RUN(test_not_ready);
    RUN(test_broken_pipe);
    RUN(test_directions);
    return test_report("standard-streams");
}
