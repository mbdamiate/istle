#ifndef ISTLE_TEST_H
#define ISTLE_TEST_H

/* Minimal test harness: one executable per *_test.c file, each with its own main. */

#include <stdio.h>
#include <string.h>

static int test_count;
static int test_failures;

/* Records a failure and carries on, so one run reports every broken check. */
#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            test_failures++;                                                                       \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
        }                                                                                          \
    } while (0)

#define RUN(test)                                                                                  \
    do {                                                                                           \
        test_count++;                                                                              \
        test();                                                                                    \
    } while (0)

/*
 * The first line of the message of a fault: where it happened and what went wrong, without the
 * calls that were in progress. Valid until the next call.
 */
static inline const char *fault_line(const char *message) {
    static char line[1024];
    size_t length = strcspn(message, "\n");
    snprintf(line, sizeof line, "%.*s", (int)length, message);
    return line;
}

/* Prints a summary and returns the exit status for main. */
static int test_report(const char *name) {
    printf("%s: %d tests, %d failed checks\n", name, test_count, test_failures);
    return test_failures == 0 ? 0 : 1;
}

#endif
