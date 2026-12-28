#include "internal.h"
#include "test.h"

#include <stdlib.h>

/*
 * Covers core/debug.c, and what core/compile.c and core/machine.c do for it (ADR-089). The sessions
 * of istle debug are in tests/debug.sh. The tree walker never stops, so there is nothing to test on
 * it.
 */

/* What the program does at each stop, and what was seen there. */
static struct {
    istle_debug_way way;
    uint32_t line; /* where to stop, or 0 */
    size_t stops;
    size_t faults;
    char lines[256];  /* of the stops, each with a space after it */
    char names[1024]; /* of the innermost call at the last stop: name=value, with spaces */
    char outer[1024]; /* the same, of the call around it */
    char fault[256];
    bool asks;
    bool passes; /* whether faults do not end a step */
} seen;

static void add(char *text, size_t size, const char *more) {
    size_t length = strlen(text);
    snprintf(text + length, size - length, "%s", more);
}

static void add_name(istle_context *context, const char *name, istle_value value, void *data) {
    const char *shown = "gone";
    size_t length;
    if (value != NULL) {
        CHECK(istle_get_string(context, istle_to_text(context, value), &shown, &length) ==
              ISTLE_OK);
    }
    add(data, sizeof seen.names, name);
    add(data, sizeof seen.names, "=");
    add(data, sizeof seen.names, shown);
    add(data, sizeof seen.names, " ");
}

static istle_debug_way look(istle_context *context, istle_debug_reason reason, const char *fault,
                            void *data) {
    (void)data;
    seen.stops++;
    if (reason == ISTLE_STOP_FAULT) {
        seen.faults++;
        snprintf(seen.fault, sizeof seen.fault, "%s", fault);
    }
    istle_debug_fiber *fibers;
    size_t fiber_count;
    istle_debug_fibers(context, &fibers, &fiber_count);
    for (size_t i = 0; i < fiber_count; i++) {
        if (!fibers[i].is_current) {
            continue;
        }
        istle_debug_call *calls;
        size_t call_count;
        istle_debug_calls(context, fibers[i].fiber, &calls, &call_count);
        char line[32];
        snprintf(line, sizeof line, "%u ", (unsigned)calls[0].line);
        add(seen.lines, sizeof seen.lines, line);
        seen.names[0] = '\0';
        seen.outer[0] = '\0';
        istle_debug_names(context, fibers[i].fiber, 0, add_name, seen.names);
        istle_debug_names(context, fibers[i].fiber, 1, add_name, seen.outer);
        istle_debug_names(context, fibers[i].fiber, call_count, add_name, seen.outer);
        istle_free(calls);
    }
    istle_free(fibers);
    if (seen.asks) {
        istle_debug_ask(context);
    }
    return seen.passes && reason == ISTLE_STOP_FAULT ? ISTLE_WAY_AS_BEFORE : seen.way;
}

static bool is_line(const char *source, uint32_t line, void *data) {
    (void)data;
    return strcmp(source, "t") == 0 && line == seen.line;
}

/* Runs the source in the debugger. Gives whether it ended without a fault. */
static bool debug(const char *source, uint32_t line, istle_debug_way way) {
    istle_context *context = istle_context_create(NULL);
    memset(&seen, 0, sizeof seen);
    seen.way = way;
    seen.line = line;
    istle_debug_start(context, way, look, is_line, NULL);
    bool ended = istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK &&
                 istle_run(context) == ISTLE_OK;
    istle_context_destroy(context);
    return ended;
}

static bool is(const char *actual, const char *expected) {
    if (strcmp(actual, expected) != 0) {
        fprintf(stderr, "got: %s\nexpected: %s\n", actual, expected);
        return false;
    }
    return true;
}

static void test_names_on_the_stack(void) {
    static const char source[] = "(define f (function (a (rest more))\n"
                                 "  (let (b (+ a 1)\n"
                                 "        a [b])\n"
                                 "    (loop (i 0 c b)\n"
                                 "      (if (= i 0)\n"
                                 "        (again 1 (length more))\n"
                                 "        (do\n"
                                 "          (+ i c)\n"
                                 "          a))))))\n"
                                 "(first (f 1 2 3))";
    CHECK(debug(source, 3, ISTLE_WAY_CONTINUE) && is(seen.names, "b=2 a=1 more=(2 3) "));
    CHECK(debug(source, 5, ISTLE_WAY_CONTINUE) && is(seen.lines, "5 5 "));
    CHECK(is(seen.names, "c=2 i=1 a=[2] b=2 more=(2 3) "));
    CHECK(debug(source, 9, ISTLE_WAY_CONTINUE) && is(seen.names, "c=2 i=1 a=[2] b=2 more=(2 3) "));
}

/* A value that could be used again in place leaves its name at its last use, and others stay. */
static void test_names_no_longer_kept(void) {
    static const char source[] = "(define f (function (items n)\n"
                                 "  (let (more (append items n))\n"
                                 "    (length more))))\n"
                                 "(+ 0 (f [1] 2))";
    CHECK(debug(source, 2, ISTLE_WAY_CONTINUE) && is(seen.names, "items=[1] n=2 "));
    CHECK(debug(source, 3, ISTLE_WAY_CONTINUE) && is(seen.names, "more=[1 2] items=gone n=2 "));
}

static void test_names_in_frames(void) {
    static const char source[] = "(define f (function (a)\n"
                                 "  (let (b (+ a 1)\n"
                                 "        g (function (n)\n"
                                 "            (let (d (* n 2))\n"
                                 "              (+ a b d n))))\n"
                                 "    (loop (i 0 c 5)\n"
                                 "      (if (= i 0)\n"
                                 "        (again 1 (+ (g c) 0))\n"
                                 "        (let (e 7)\n"
                                 "          (+ i c e)))))))\n"
                                 "(+ 0 (f 1))";
    CHECK(debug(source, 5, ISTLE_WAY_CONTINUE) && is(seen.names, "d=10 n=5 b=2 a=1 "));
    CHECK(is(seen.outer, "i=0 c=5 g=<function> b=2 a=1 "));
    CHECK(debug(source, 10, ISTLE_WAY_CONTINUE) &&
          is(seen.names, "e=7 i=1 c=18 g=<function> b=2 a=1 "));
    CHECK(debug(source, 7, ISTLE_WAY_CONTINUE) && is(seen.lines, "7 7 "));
    CHECK(is(seen.names, "i=1 c=18 g=<function> b=2 a=1 "));
}

/* What macros and patterns bind under names that nobody can write is left out. */
static void test_names_of_macros(void) {
    static const char source[] = "(define twice (macro (form)\n"
                                 "  (template (let (made (unquote form)) (+ made made)))))\n"
                                 "(define f (function (x)\n"
                                 "  (let ([one two] [x 2])\n"
                                 "    (twice (+ one\n"
                                 "      (length [two]))))))\n"
                                 "(+ 1 (f 5))";
    CHECK(debug(source, 6, ISTLE_WAY_CONTINUE));
    CHECK(strstr(seen.names, "made") == NULL && strstr(seen.names, "one=5") != NULL &&
          strstr(seen.names, "two=2") != NULL && strstr(seen.names, "x=5") != NULL);
    /* Steps go over the code of the macro, and stops do not. */
    CHECK(debug(source, 0, ISTLE_WAY_STEP) && is(seen.lines, "1 3 7 4 5 6 7 "));
    CHECK(debug(source, 2, ISTLE_WAY_CONTINUE) && is(seen.lines, "2 "));
}

static void test_ways(void) {
    static const char source[] = "(define g (function (n)\n"
                                 "  (+ n 1)))\n"
                                 "(define f (function (n)\n"
                                 "  (g n)\n"
                                 "  (+ 0 (g n))))\n"
                                 "(+ 1 (f 1))\n"
                                 "2";
    CHECK(debug(source, 0, ISTLE_WAY_STEP) && is(seen.lines, "1 3 6 4 2 5 2 5 6 7 "));
    CHECK(debug(source, 0, ISTLE_WAY_NEXT) && is(seen.lines, "1 3 6 7 "));
    CHECK(debug(source, 4, ISTLE_WAY_NEXT) && is(seen.lines, "1 3 6 4 5 6 7 "));
    CHECK(debug(source, 2, ISTLE_WAY_FINISH) && is(seen.lines, "1 2 4 2 5 6 "));
}

static void test_branches(void) {
    static const char source[] = "(define f (function (n)\n"
                                 "  (if n\n"
                                 "    (length [1]) (length [2]))))\n"
                                 "(+ (f true) (f false))";
    CHECK(debug(source, 3, ISTLE_WAY_CONTINUE) && is(seen.lines, "3 3 "));
}

static void test_faults(void) {
    CHECK(!debug("(define f (function (n) (+ (/ n 0) 1)))\n(+ (f 1) 1)", 0, ISTLE_WAY_CONTINUE));
    CHECK(seen.faults == 1 && is(seen.names, "n=1 "));
    CHECK(is(seen.fault, "t:1:28: /: division by zero"));
    /* Once, though it goes through the call of the macro too. */
    CHECK(!debug("(define m (macro (form) (/ 1 0)))\n(m 1)", 0, ISTLE_WAY_CONTINUE));
    CHECK(seen.faults == 1);
    CHECK(debug("(define f (function () (/ 1 0)))\n(error? (wait (start-supervised f)))", 0,
                ISTLE_WAY_CONTINUE));
    CHECK(seen.faults == 1);
    /* Those that the machine does not see. */
    CHECK(!debug("(error :broken \"on purpose\")", 0, ISTLE_WAY_CONTINUE));
    CHECK(seen.faults == 1);
    CHECK(!debug("(define c (channel 1))\n(receive c)", 0, ISTLE_WAY_CONTINUE));
    CHECK(seen.faults == 1);
    CHECK(!debug("(start (function () (error :broken \"on purpose\")))", 0, ISTLE_WAY_CONTINUE));
    CHECK(seen.faults == 1);
}

/* A step goes on over the fault of another fiber, as if the program had not stopped. */
static void test_going_on_as_before(void) {
    static const char source[] = "(define broken (function (n)\n"
                                 "  (+ (/ n 0) 1)))\n"
                                 "(define f (function (fiber)\n"
                                 "  (let (one (error? (wait fiber)))\n"
                                 "    (list one\n"
                                 "      (error? one)))))\n"
                                 "(f (start-supervised broken 1))";
    for (int passes = 0; passes <= 1; passes++) {
        istle_context *context = istle_context_create(NULL);
        memset(&seen, 0, sizeof seen);
        seen.way = ISTLE_WAY_NEXT;
        seen.line = 4;
        seen.passes = passes == 1;
        istle_debug_start(context, ISTLE_WAY_CONTINUE, look, is_line, NULL);
        CHECK(istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK);
        CHECK(seen.faults == 1);
        CHECK(is(seen.lines, "4 2 5 6 "));
        istle_context_destroy(context);
    }
}

static void test_asking(void) {
    istle_context *context = istle_context_create(NULL);
    static const char source[] = "(define f (function (n) (if (= n 0) 0 (f (- n 1)))))\n(f 3)";
    memset(&seen, 0, sizeof seen);
    istle_debug_start(context, ISTLE_WAY_CONTINUE, look, is_line, NULL);
    istle_debug_ask(context);
    seen.asks = true; /* again at each stop */
    CHECK(istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK);
    CHECK(seen.stops > 10);
    istle_debug_stop(context);
    size_t before = seen.stops;
    CHECK(istle_evaluate(context, "t", "(f 3)", 5, NULL) == ISTLE_OK);
    CHECK(seen.stops == before);
    istle_context_destroy(context);
}

/* Looking spends nothing of the program, and its limits hold afterwards. */
static void test_limits(void) {
    static const char source[] = "(define f (function (n)\n  (f (append n 1))))\n(f [])";
    for (int i = 0; i < 2; i++) {
        istle_limit limit = i == 0 ? ISTLE_LIMIT_STEPS : ISTLE_LIMIT_MEMORY;
        istle_context *context = istle_context_create(NULL);
        memset(&seen, 0, sizeof seen);
        seen.line = 2;
        CHECK(istle_limit_set(context, limit, i == 0 ? 50 : 1000000) == ISTLE_OK);
        istle_debug_start(context, ISTLE_WAY_CONTINUE, look, is_line, NULL);
        CHECK(istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_FAULT);
        istle_limit reached;
        CHECK(istle_limit_reached(context, &reached) && reached == limit);
        CHECK(seen.faults == 1 && seen.stops > 20);
        istle_context_destroy(context);
    }
}

static void test_globals(void) {
    istle_context *context = istle_context_create(NULL);
    istle_value value;
    int64_t number;
    CHECK(istle_evaluate(context, "t", "(define n 4) (define m (macro () 1))", 36, NULL) ==
          ISTLE_OK);
    CHECK(istle_debug_global(context, NULL, 0, "n", &value) == ISTLE_OK &&
          istle_get_integer(context, value, &number) == ISTLE_OK && number == 4);
    CHECK(istle_debug_global(context, NULL, 0, "m", &value) == ISTLE_FAULT);
    CHECK(istle_debug_global(context, NULL, 0, "if", &value) == ISTLE_FAULT);
    CHECK(istle_debug_global(context, NULL, 0, "none", &value) == ISTLE_FAULT);
    CHECK(is(istle_fault_message(context), "none is not defined here"));
    istle_context_destroy(context);
}

int main(void) {
    const char *evaluator = getenv("ISTLE_EVALUATOR");
    if (evaluator == NULL || strcmp(evaluator, "tree") != 0) {
        RUN(test_names_on_the_stack);
        RUN(test_names_no_longer_kept);
        RUN(test_names_in_frames);
        RUN(test_names_of_macros);
        RUN(test_ways);
        RUN(test_branches);
        RUN(test_faults);
        RUN(test_going_on_as_before);
        RUN(test_asking);
        RUN(test_limits);
    }
    RUN(test_globals);
    return test_report("debug");
}
