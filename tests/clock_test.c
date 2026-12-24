#define _DEFAULT_SOURCE /* glibc hides parts of POSIX from -std=c11 */

#include "istle.h"
#include "test.h"
#include "use.h"

#include <string.h>
#include <time.h>
#include <unistd.h>

/* The clock library, with the real event loop and without any. */

istle_init istle_event_loop_init;
istle_init istle_clock_init;

static istle_context *start(bool with_event_loop) {
    istle_context *context = istle_context_create(NULL);
    if (with_event_loop) {
        CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
    }
    CHECK(load_and_use(context, istle_clock_init, "clock") == ISTLE_OK);
    return context;
}

static bool evaluate(istle_context *context, const char *source, istle_value *result) {
    if (istle_evaluate(context, "t", source, strlen(source), result) != ISTLE_OK) {
        fprintf(stderr, "got: %s\n", istle_fault_message(context));
        return false;
    }
    return true;
}

/* Evaluates code that gives an integer; -1 when it does not. */
static int64_t number(istle_context *context, const char *source) {
    istle_value result;
    int64_t integer = -1;
    istle_scope scope = istle_scope_open(context);
    CHECK(evaluate(context, source, &result) &&
          istle_get_integer(context, result, &integer) == ISTLE_OK);
    istle_scope_close(context, scope);
    return integer;
}

static bool faults(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    istle_status status = istle_evaluate(context, "t", source, strlen(source), &result);
    return status == ISTLE_FAULT && strcmp(istle_fault_message(context), expected) == 0;
}

/* The upper limits are generous, since the machine may be busy. */
static void test_sleep(bool with_event_loop) {
    istle_context *context = start(with_event_loop);
    static const char sleep[] = "(define before (clock/running-time)) (clock/sleep 50)"
                                "(- (clock/running-time) before)";
    int64_t elapsed = number(context, sleep);
    CHECK(elapsed >= 50 && elapsed < 5000);

    /* Together they take as long as the longest one, not as their sum. */
    elapsed = number(context, "(define before (clock/running-time))"
                              "(define many (function (n) (if (= n 0) n"
                              "  (do (start clock/sleep 100) (many (- n 1))))))"
                              "(many 100) (clock/sleep 100) (- (clock/running-time) before)");
    CHECK(elapsed >= 100 && elapsed < 5000);
    CHECK(istle_run(context) == ISTLE_OK);

    elapsed =
        number(context, "(define before (clock/running-time)) (clock/sleep 0) (clock/sleep -1000)"
                        "(clock/sleep -9223372036854775808) (- (clock/running-time) before)");
    CHECK(elapsed >= 0 && elapsed < 1000);

    /* As long as it gets. The context goes away first. */
    CHECK(number(context, "(start clock/sleep 9223372036854775807) (pause) (pause) 1") == 1);
    istle_context_destroy(context);
}

static void test_with_event_loop(void) { test_sleep(true); }

static void test_without_event_loop(void) { test_sleep(false); }

static void test_idle(void) {
    istle_context *context = start(true);
    clock_t before = clock();
    CHECK(number(context, "(start clock/sleep 300) (start clock/sleep 200) (clock/sleep 300) 1") ==
          1);
    CHECK((clock() - before) * 1000 / CLOCKS_PER_SEC < 150);
    istle_context_destroy(context);
}

/* A descriptor that becomes ready ends its wait, while another fiber sleeps. */
static void test_descriptor(void) {
    istle_context *context = start(true);
    int ends[2];
    CHECK(pipe(ends) == 0);
    CHECK(number(context, "(define sleeper (start clock/sleep 10000)) (pause) 1") == 1);
    int64_t before = number(context, "(clock/running-time)");
    istle_wait wait = {.descriptor = ends[0], .timeout = 50};
    CHECK(istle_wait_for(context, &wait) == ISTLE_OK);
    int64_t elapsed = number(context, "(clock/running-time)") - before;
    CHECK(elapsed >= 50 && elapsed < 5000);

    CHECK(write(ends[1], "x", 1) == 1);
    wait.timeout = 10000;
    CHECK(istle_wait_for(context, &wait) == ISTLE_OK);
    CHECK(number(context, "(clock/running-time)") - before < 5000);
    close(ends[0]);
    close(ends[1]);
    istle_context_destroy(context);
}

static void test_times(void) {
    istle_context *context = start(true);
    int64_t earliest = (int64_t)time(NULL) * 1000;
    int64_t current = number(context, "(clock/current-time)");
    CHECK(current >= earliest - 1000 && current <= (int64_t)time(NULL) * 1000 + 2000);
    CHECK(number(context, "(clock/running-time)") >= 0);
    istle_context_destroy(context);
}

/* The times are counted from the start, and those that pass while the action runs are skipped. */
static void test_every(bool with_event_loop) {
    istle_context *context = start(with_event_loop);
    static const char every[] = "(define count (cell 0)) (define before (clock/running-time))"
                                "(define times (cell []))"
                                "(define outcome (clock/every 40 (function ()"
                                "  (do (set-cell count (+ (cell-value count) 1))"
                                "    (set-cell times (append (cell-value times)"
                                "      (- (clock/running-time) before)))"
                                "    (if (= (cell-value count) 2) (clock/sleep 60) nil)"
                                "    (if (= (cell-value count) 3) (error :enough \"\") nil)))))"
                                "(get (cell-value times) 0)";
    int64_t first = number(context, every);
    CHECK(first >= 40 && first < 5000);
    CHECK(number(context, "(get (cell-value times) 1)") >= 80);
    CHECK(number(context, "(get (cell-value times) 2)") >= 160);
    CHECK(number(context, "(if (= outcome (error :enough \"\")) 1 0)") == 1);

    /* Other fibers go on, and cancelling it is how it ends from outside. */
    CHECK(number(context, "(define count (cell 0))"
                          "(define ticking (start clock/every 1 (function ()"
                          "  (set-cell count (+ (cell-value count) 1)))))"
                          "(loop () (if (< (cell-value count) 3) (do (pause) (again)) nil))"
                          "(cancel ticking) (cell-value count)") >= 3);
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(number(context, "(start clock/every 9223372036854775807 pause) (pause) (pause) 1") == 1);
    istle_context_destroy(context);
}

static void test_every_with_event_loop(void) { test_every(true); }

static void test_every_without_event_loop(void) { test_every(false); }

static void test_faults(void) {
    istle_context *context = start(true);
    static const char expected[] =
        "t:1:1: clock/sleep: expected an integer, the number of milliseconds";
    CHECK(faults(context, "(clock/sleep)", expected));
    CHECK(faults(context, "(clock/sleep 1.5)", expected));
    CHECK(faults(context, "(clock/sleep 1 2)", expected));
    static const char expected_every[] =
        "t:1:1: clock/every: expected an integer, 1 or more milliseconds";
    CHECK(faults(context, "(clock/every 0 pause)", expected_every));
    CHECK(faults(context, "(clock/every 1.5 pause)", expected_every));
    CHECK(faults(context, "(clock/every 1 2)", "t:1:1: clock/every: expected a function to call"));
    CHECK(faults(context, "(clock/every 1)", "t:1:1: clock/every: expected 2 arguments, got 1"));
    CHECK(faults(context, "(clock/running-time 1)",
                 "t:1:1: clock/running-time: expected no arguments"));
    CHECK(faults(context, "(clock/current-time 1)",
                 "t:1:1: clock/current-time: expected no arguments"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_with_event_loop);
    RUN(test_without_event_loop);
    RUN(test_idle);
    RUN(test_descriptor);
    RUN(test_times);
    RUN(test_every_with_event_loop);
    RUN(test_every_without_event_loop);
    RUN(test_faults);
    return test_report("clock");
}
