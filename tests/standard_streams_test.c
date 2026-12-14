#define _DEFAULT_SOURCE /* dup and dup2 */
#define _DARWIN_C_SOURCE

#include "istle.h"
#include "test.h"

#include <fcntl.h>
#include <string.h>
#include <unistd.h>

istle_init istle_standard_streams_init;

/* Evaluates the source with another descriptor in place of a standard one. */
static bool gives(int standard, int replacement, const char *source, const char *expected) {
    istle_context *context = istle_context_create();
    CHECK(istle_plugin_load(context, istle_standard_streams_init) == ISTLE_OK);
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
    CHECK(gives(STDIN_FILENO, ends[0], "(read standard-input)",
                "(error :not-ready \"the stream is not ready\")"));
    CHECK(write(ends[1], "hi\n", 3) == 3);
    CHECK(gives(STDIN_FILENO, ends[0], "(read standard-input)", "(buffer \"hi\\n\")"));
    close(ends[1]);
    CHECK(gives(STDIN_FILENO, ends[0], "(read standard-input)", "nil"));
    close(ends[0]);
    int unreadable = open("/dev/null", O_WRONLY);
    CHECK(gives(STDIN_FILENO, unreadable, "(read standard-input)",
                "(error :read-failed \"cannot read from standard input\")"));
    close(unreadable);
}

static void test_output(void) {
    int ends[2];
    char bytes[16];
    CHECK(pipe(ends) == 0);
    CHECK(gives(STDOUT_FILENO, ends[1], "(print \"out\")", "nil"));
    CHECK(read(ends[0], bytes, sizeof bytes) == 4 && memcmp(bytes, "out\n", 4) == 0);
    CHECK(gives(STDERR_FILENO, ends[1], "(print-to standard-error 1)", "nil"));
    CHECK(read(ends[0], bytes, sizeof bytes) == 2 && memcmp(bytes, "1\n", 2) == 0);
    /* Closing the stream leaves the descriptor to the process. */
    CHECK(gives(STDOUT_FILENO, ends[1], "(close standard-output)", "nil"));
    CHECK(fcntl(STDOUT_FILENO, F_GETFD) >= 0);
    close(ends[0]);
    close(ends[1]);

    int unwritable = open("/dev/null", O_RDONLY);
    CHECK(gives(STDOUT_FILENO, unwritable, "(print 1)",
                "(error :write-failed \"cannot write to standard output\")"));
    close(unwritable);
}

static void test_directions(void) {
    CHECK(gives(STDIN_FILENO, STDIN_FILENO, "(write standard-input (buffer 1))",
                "t:1:1: cannot write to the stream standard-input"));
    CHECK(gives(STDIN_FILENO, STDIN_FILENO, "(read standard-output)",
                "t:1:1: cannot read from the stream standard-output"));
}

int main(void) {
    RUN(test_input);
    RUN(test_output);
    RUN(test_directions);
    return test_report("standard-streams");
}
