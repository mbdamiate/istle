#include "internal.h"
#include "test.h"

#include <stdlib.h>
#include <string.h>

/*
 * The names on the stack (ADR-078): which code has them, and that it gives what code with frames
 * gives. The combined instructions (ADR-066): that the compiler makes them, that they give what the
 * calls that they stand for give, and that whatever is not the usual case goes through those calls.
 * The tests run on the tree walker too, which has neither.
 */

static istle_status evaluate(istle_context *context, const char *source, istle_value *result) {
    return istle_evaluate(context, "t", source, strlen(source), result);
}

/* Evaluates the source and compares the last value, as text, or the whole message of the fault. */
static bool gives(const char *source, const char *expected) {
    istle_context *context = istle_context_create(NULL);
    istle_value result;
    const char *actual;
    size_t length;
    if (evaluate(context, source, &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = istle_fault_message(context);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "%s\ngot: %s\n", source, actual);
    }
    istle_context_destroy(context);
    return same;
}

static bool on_tree_walker(void) {
    const char *evaluator = getenv("ISTLE_EVALUATOR");
    return evaluator != NULL && strcmp(evaluator, "tree") == 0;
}

/* How many of these instructions the code of the function that the source gives has. */
static int count(const char *source, enum instruction_operation operation) {
    istle_context *context = istle_context_create(NULL);
    istle_value result;
    int found = 0;
    CHECK(evaluate(context, source, &result) == ISTLE_OK);
    const struct code *code = result->value.as.function->code;
    for (uint32_t i = 0; i < code->count; i++) {
        found += code->instructions[i].operation == operation;
    }
    istle_context_destroy(context);
    return found;
}

static void test_combining(void) {
    if (on_tree_walker()) {
        return; /* it has no bytecode */
    }
    static const char *const names[] = {"+", "-", "*", "/", "remainder", "<", "="};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        char source[128];
        snprintf(source, sizeof source, "(function (a) (%s a 2))", names[i]);
        CHECK(count(source, OPERATION_CALCULATE) == 1);
        snprintf(source, sizeof source, "(function (a) (%s (first a) 2))", names[i]);
        CHECK(count(source, OPERATION_CALCULATE_LAST) == 1);
        snprintf(source, sizeof source, "(function (a) (%s a (first a)))", names[i]);
        CHECK(count(source, OPERATION_CALCULATE_KEPT) == 1);
    }
    CHECK(count("(define n 1) (function (a) (+ n a))", OPERATION_CALCULATE) == 1);
    CHECK(count("(define n 1) (function (a) (+ (first a) n))", OPERATION_CALCULATE_KEPT) == 1);
    /* Other functions, and other counts of arguments, are called as before. */
    static const char *const others[] = {
        "(function (a) (get a 2))",
        "(function (a) (+ a 2 3))",
        "(function (a) (- a))",
        "(function (a) (+))",
        "(define + (function (a b) a)) (function (a) (+ a 2))",
        "(function (+ a) (+ a 2))",
    };
    for (size_t i = 0; i < sizeof others / sizeof others[0]; i++) {
        CHECK(count(others[i], OPERATION_CALCULATE) == 0);
        CHECK(count(others[i], OPERATION_CALCULATE_LAST) == 0);
        CHECK(count(others[i], OPERATION_CALCULATE_KEPT) == 0);
    }
}

/* Every calculation with every pair of these values, against a call that is never combined. */
static void test_same_as_calls(void) {
    static const char *const names[] = {"+", "-", "*", "/", "remainder", "<", "="};
    static const char *const values[] = {"0",
                                         "1",
                                         "-1",
                                         "7",
                                         "9223372036854775807",
                                         "-9223372036854775808",
                                         "0.0",
                                         "-0.0",
                                         "2.5",
                                         "-7.0",
                                         "9007199254740993",
                                         "9007199254740992.0",
                                         "1e308",
                                         "-1e308",
                                         "5e-324",
                                         "nil",
                                         "true",
                                         ":key",
                                         "\"a\"",
                                         "\"b\"",
                                         "[1 2]"};
    /* The call that is never combined comes first, and the others are at the same place. */
    static const char *const shapes[] = {
        "((function (f a b)\n (f a b)) %s %s %s)",
        "((function (a b)\n (%s a b)) %s %s)",
        "((function (a b)\n (%s (do nil a) b)) %s %s)",
        "((function (a b)\n (%s a (do nil b))) %s %s)",
        "((function (a b)\n (%s (do nil a) (do nil b))) %s %s)",
        "((function (a b)\n (if (%s a b) true false)) %s %s)",
        "((function (a b)\n (let (c (%s a b)) c)) %s %s)",
    };
    enum { NAMES = sizeof names / sizeof names[0], VALUES = sizeof values / sizeof values[0] };
    enum { SHAPES = sizeof shapes / sizeof shapes[0] };
    istle_context *context = istle_context_create(NULL);
    for (size_t i = 0; i < NAMES * VALUES * VALUES; i++) {
        char expected[512] = "";
        bool condition = false; /* what an if would make of the expected value */
        for (size_t shape = 0; shape < SHAPES; shape++) {
            istle_scope scope = istle_scope_open(context);
            char source[256];
            snprintf(source, sizeof source, shapes[shape], names[i / VALUES / VALUES],
                     values[i / VALUES % VALUES], values[i % VALUES]);
            istle_value result;
            const char *actual;
            size_t length;
            bool faulted = evaluate(context, source, &result) != ISTLE_OK;
            if (faulted) { /* without the place, which the shapes change */
                actual = strchr(fault_line(istle_fault_message(context)), ' ');
            } else {
                istle_get_string(context, istle_to_text(context, result), &actual, &length);
            }
            if (shape == 0) {
                snprintf(expected, sizeof expected, "%s", actual);
                condition = !faulted && core_is_true(result->value);
            }
            const char *wanted = faulted || shape != 5 ? expected : condition ? "true" : "false";
            if (strcmp(actual, wanted) != 0) {
                fprintf(stderr, "%s\ngot: %s\nexpected: %s\n", source, actual, wanted);
                CHECK(false);
            }
            istle_scope_close(context, scope);
        }
    }
    istle_context_destroy(context);
}

static void test_results(void) {
    CHECK(
        gives("((function (a b) [(+ a b) (- a b) (* a b) (/ a b) (remainder a b) (< a b) (= a b)])"
              " 7 2)",
              "[9 5 14 3.5 1 false false]"));
    CHECK(gives("((function (a b) [(+ a b) (- a b) (* a b) (/ a b) (< a b) (= a b)]) 7 2.0)",
                "[9.0 5.0 14.0 3.5 false false]"));
    CHECK(gives("((function (a) [(= a a) (< a a) (- a a)]) 3)", "[true false 0]"));
    CHECK(gives("(remainder -9223372036854775808 -1)", "0"));
    /* An integer that no float has is not rounded to be compared. */
    CHECK(gives("(< 9007199254740992.0 9007199254740993)", "true"));
    CHECK(gives("(= 9007199254740992 9007199254740992.0)", "false"));
    CHECK(gives("(= 0.0 -0.0)", "true"));
    /* The names of a loop, of a let and of the functions around, and their last uses. */
    CHECK(gives("(loop (i 0 total 0) (if (= i 5) total (again (+ i 1) (+ total (* i i)))))", "30"));
    CHECK(gives("(let (a 5 b 3) ((function (c) ((function (d) (- (+ a d) (* b c))) 1)) 2))", "0"));
    CHECK(gives("((function (a) (let (b (+ a 1)) [a b])) 1)", "[1 2]"));
    /* A branch of an if as the last argument: the other one reaches the call by a jump. */
    CHECK(gives("((function (a c) (+ a (if c 10 20))) 1 true)", "11"));
    CHECK(gives("((function (a c) (+ a (if c 10 20))) 1 false)", "21"));
    CHECK(gives("((function (a c) (if (< a (if c 10 20)) :less :more)) 15 true)", ":more"));
    CHECK(gives("((function (a c) (if (< a (if c 10 20)) :less :more)) 15 false)", ":less"));
    /* A condition that is a number is true. */
    CHECK(gives("((function (a) (if (- a a) :yes :no)) 1)", ":yes"));
}

/* The message, the place and the callers are those of the call. */
static void test_faults(void) {
    CHECK(gives("(define f (function (a b)\n  (+ a b)))\n(f 1 nil)",
                "t:2:3: +: expected a number, got nil\n  in f, called at t:3:1"));
    CHECK(gives("(define f (function (a b)\n  (+ (* a a) b)))\n(f 1 nil)",
                "t:2:3: +: expected a number, got nil\n  in f, called at t:3:1"));
    CHECK(gives("(define f (function (a b)\n  (+ a (* b b))))\n(f nil 1)",
                "t:2:3: +: expected a number, got nil\n  in f, called at t:3:1"));
    CHECK(gives("(define f (function (a)\n  (if (< a 1)\n    1 2)))\n(f :a)",
                "t:2:7: <: expected a number or a string, got a keyword\n"
                "  in f, called at t:4:1"));
    CHECK(gives("((function (a) (* a 2)) 9223372036854775807)",
                "t:1:16: *: result does not fit in 64 bits\n  in function, called at t:1:1"));
    CHECK(gives("((function (a) (* a 2)) 1e308)",
                "t:1:16: *: result does not fit in a float\n  in function, called at t:1:1"));
    CHECK(gives("((function (a) (/ a 0)) 1)",
                "t:1:16: /: division by zero\n  in function, called at t:1:1"));
    CHECK(gives("((function (a) (remainder a 0)) 1)",
                "t:1:16: remainder: division by zero\n  in function, called at t:1:1"));
    CHECK(gives("((function (a) (+ a missing)) 1)",
                "t:1:21: undefined name: missing\n  in function, called at t:1:1"));
    CHECK(gives("((function (a) (+ missing a)) 1)",
                "t:1:19: undefined name: missing\n  in function, called at t:1:1"));
}

/*
 * A program may give the name of a function of the core another value at any moment, for the code
 * that comes after.
 */
static void test_other_values_of_names(void) {
    CHECK(gives("(define + -) (define f (function (a b) (+ a b))) (f 5 3)", "2"));
    CHECK(gives("(define + *) (define f (function (a b) (+ (- a 0) b))) (f 5 3)", "15"));
    CHECK(gives("(define + *) (define f (function (a b) (+ a (- b 0)))) (f 5 3)", "15"));
    CHECK(gives("(define < (function (a b) (= a 5)))"
                "(define f (function (a b) (if (< a b) :yes :no))) (f 5 3)",
                ":yes"));
    CHECK(gives("(define + 7) (define f (function (a) (+ a 1))) (f 5)",
                "t:1:38: cannot call an integer\n  in f, called at t:1:48"));
    CHECK(gives("(define f (function (a) (plus a 1))) (define plus (macro (a b) 7)) (f 5)",
                "t:1:25: plus is a macro, and was not defined before the whole expression\n"
                "  in f, called at t:1:68"));
    CHECK(gives("(define f (function (a b) (+ a b))) (define + -) [(f 5 3) (+ 5 3)]", "[8 2]"));
    CHECK(gives("(define n 1) (define f (function (a) (+ a n))) (define n 2.5) (f 1)", "3.5"));
}

/* The function is the one that the name held before the arguments, even if they change it. */
static void test_names_changed_by_arguments(void) {
    static const char *const calls[] = {
        "(- (do (receive go) 5) 3)",
        "(- (do (receive go) 5) (do nil 3))",
        "(- 5 (do (receive go) 3))",
        "(- 5 (if (receive go) 3 4))",
    };
    for (size_t i = 0; i < sizeof calls / sizeof calls[0]; i++) {
        char source[256];
        snprintf(source, sizeof source,
                 "(define go (channel)) (define ready (channel))"
                 "(define fiber (start (function () (do (send ready 1) %s))))"
                 "(receive ready) (define - +) (send go true) [(wait fiber) (- 5 3)]",
                 calls[i]);
        CHECK(gives(source, "[2 8]"));
    }
}

/* Each takes the step of the call that it stands for, and stops where that would. */
static void test_steps(void) {
    static const struct {
        const char *source;
        int64_t steps;
    } counted[] = {
        {"(+ 1 2)", 1},
        {"(* (+ 1 2) 3)", 2},
        {"(- 1 (+ 1 2))", 2},
        {"(< (+ 1 2) (* 3 4))", 3},
        {"(if (= 1 2) 3 4)", 1},
        {"(+ 1.5 2)", 1},
        {"(loop (i 0) (if (< i 10) (again (+ i 1)) i))", 11 + 10 + 10},
    };
    for (size_t i = 0; i < sizeof counted / sizeof counted[0]; i++) {
        istle_context *context = istle_context_create(NULL);
        istle_value result;
        CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, counted[i].steps) == ISTLE_OK);
        CHECK(evaluate(context, counted[i].source, &result) == ISTLE_OK);
        CHECK(evaluate(context, "(+ 1 2)", &result) == ISTLE_FAULT);
        if (counted[i].steps > 1) {
            istle_limit_set(context, ISTLE_LIMIT_STEPS, counted[i].steps - 1);
            CHECK(evaluate(context, counted[i].source, &result) == ISTLE_FAULT);
            CHECK(strstr(istle_fault_message(context), "the limit of steps was reached") != NULL);
        }
        istle_context_destroy(context);
    }
}

/* Only a function made inside another could keep its names, so only that one has frames. */
static void test_names_on_the_stack(void) {
    if (on_tree_walker()) {
        return;
    }
    CHECK(count("(function (a) a)", OPERATION_STACK_MOVE) == 1);
    CHECK(count("(function (a) [a a])", OPERATION_STACK_LOCAL) == 1);
    CHECK(count("(function (a) (let (b a) (loop (c b) (again c))))", OPERATION_BIND) == 0);
    CHECK(count("(function (a) (loop (c a) (again c)))", OPERATION_STACK_AGAIN) == 1);
    CHECK(count("(function (a) (first (let (b a) b)))", OPERATION_STACK_UNSCOPE) == 1);
    /* The name of the function around is in a frame, and its own is not. */
    CHECK(count("((function (a) (function (b) [a b])) 1)", OPERATION_LOCAL) == 1);
    CHECK(count("((function (a) (function (b) [a b])) 1)", OPERATION_STACK_MOVE) == 1);
    /* This one makes a function. */
    CHECK(count("(function (a) (function () a))", OPERATION_STACK_LOCAL) == 0);
    CHECK(count("(function (a) (let (b a) (function () b)))", OPERATION_BIND) == 1);
}

static void test_scopes(void) {
    /* Names bound while other values wait on the stack. */
    CHECK(gives("((function (a) [a (let (b (+ a 1) c [a b]) [c b a]) (let (d 9) d) a]) 1)",
                "[1 [[1 2] 2 1] 9 1]"));
    CHECK(gives("[0 (let (a 1) (+ a (let (b 2 a 5) (+ a b)))) (let (a 3) a)]", "[0 8 3]"));
    CHECK(gives("((function (a) (let (a [a a] a [a]) a)) 1)", "[[1 1]]"));
    CHECK(gives("((function () (do (let () 1) (let (a 2) a) (let (b 3) b))))", "3"));
    /* Loops inside others, and again from inside a let. */
    CHECK(gives("((function (n) (loop (i 0 all []) (if (= i n) all"
                " (let (inner (loop (j 0 sum i) (if (= j 3) sum (again (+ j 1) (+ sum j)))))"
                " (again (+ i 1) (append all [i inner])))))) 3)",
                "[[0 3] [1 4] [2 5]]"));
    CHECK(gives("((function (n) (+ 100 (loop (i 0 last 0) (if (< i n)"
                " (let (a (* i 2) b (+ a 1)) (again (+ i 1) b)) last)))) 4)",
                "107"));
    CHECK(gives("((function (a b) (loop (c a d b i 0) (if (= i 3) [c d] (again d c (+ i 1)))))"
                " :x :y)",
                "[:y :x]"));
    CHECK(gives("((function (n) (loop () (if (= n 1) :end (again)))) 1)", ":end"));
    /* A let that is wrong in one branch leaves the names after the if where they were. */
    CHECK(gives("((function (a) (let (b (if a :right (let (x 1 3 4) x)) c 2) [b c a])) true)",
                "[:right 2 true]"));
    CHECK(gives("((function (a) (let (b (if a (let (x 1 y 2 3 4) x) :right) c 2) [b c a])) false)",
                "[:right 2 false]"));
    CHECK(gives("((function (a) [(if a 1 (loop (x 1 3 4) x)) (let (c 2) c)]) true)", "[1 2]"));
}

/* Functions that others make keep the names they saw, which later turns and calls do not change. */
static void test_closures(void) {
    CHECK(gives("(define make (function (a) (function (b) (let (c (+ a b)) [a b c]))))"
                "(define one (make 1)) (define two (make 2)) [(one 5) (two 6) (one 7)]",
                "[[1 5 6] [2 6 8] [1 7 8]]"));
    CHECK(gives("(define all (loop (i 0 all []) (if (= i 3) all"
                " (again (+ i 1) (append all (function () i))))))"
                "[((get all 0)) ((get all 1)) ((get all 2))]",
                "[0 1 2]"));
    CHECK(gives("((((function (a) (let (b 2) (function (c) (let (d 4) (function (e)"
                " (let (f 6) [a b c d e f])))))) 1) 3) 5)",
                "[1 2 3 4 5 6]"));
    /* A function that ends while it still runs: the name goes to another. */
    CHECK(gives("(define go (channel)) (define ready (channel))"
                "(define f (function (a) (let (b (do (send ready 1) (receive go))) [a b])))"
                "(define fiber (start (function () (f 1))))"
                "(receive ready) (define f nil) (send go 2) (wait fiber)",
                "[1 2]"));
}

static void test_calls(void) {
    /* A rest parameter, with and without others, on the stack and in a frame. */
    CHECK(gives("(define f (function (a (rest b)) [a b])) [(f 1) (f 1 2) (f 1 2 3)]",
                "[[1 ()] [1 (2)] [1 (2 3)]]"));
    CHECK(gives("(define f (function (a (rest b)) ((function () [a b])))) [(f 1) (f 1 2 3)]",
                "[[1 ()] [1 (2 3)]]"));
    CHECK(gives("(define f (function ((rest a)) a)) [(f) (f 1 2)]", "[() (1 2)]"));
    CHECK(gives("(define m (macro (a (rest b)) (template (quote [(unquote a) (unquote b)]))))"
                "[(m 1) (m x y (z 1))]",
                "[[1 ()] [x (y (z 1))]]"));
    /* Tail calls between functions with names on the stack and in frames, of other sizes. */
    CHECK(gives("(define small (function (n) (if (= n 0) :small (large (- n 1) n [n]))))"
                "(define large (function (n a b) (let (c [a b]) (if (= n 0) c (framed n c)))))"
                "(define framed (function (n a) (let (f (function () n)) (small (- (f) 1)))))"
                "[(small 100000) (small 100001) (small 99999)]",
                "[:small [1 [1]] [1 [1]]]"));
    CHECK(gives("(define f (function (n (rest a)) (if (= n 0) a (f (- n 1) n a)))) (f 2)",
                "(1 (2 ()))"));
    /* An error that leaves from under names and values. */
    CHECK(gives("(define f (function (a) (let (b 1) [a (try (error :wrong \"a\"))])))"
                "(let (c (f 5)) [(error? c) 7])",
                "[true 7]"));
    /* The stack grows under calls in progress. */
    CHECK(gives("(define f (function (n a) (if (= n 0) 0 (let (b [n]) (+ (f (- n 1) b)"
                " (length a) (length b)))))) (f 5000 [])",
                "9999"));
}

/* Pauses in the middle of calls, whose names stay on the stack of each fiber. */
static void test_pauses(void) {
    CHECK(gives("(define line (channel))"
                "(define add (function (n) (loop (i 0 sum 0) (if (= i n) sum"
                " (let (value (receive line)) (again (+ i 1) (+ sum value)))))))"
                "(define give (function (from to) (if (< from to)"
                " (do (send line from) (give (+ from 1) to)) :given)))"
                "(define a (start add 10)) (define b (start add 10)) (define c (start give 0 20))"
                "[(+ (wait a) (wait b)) (wait c)]",
                "[190 :given]"));
    /* One that is cancelled there gives everything back, which ending the context checks. */
    CHECK(gives("(define line (channel))"
                "(define f (function (a) (let (b [a]) [b (let (c [b]) [c (receive line)])])))"
                "(define fiber (start f [1])) (define other (start (function () 1)))"
                "(wait other) (cancel fiber) :cancelled",
                ":cancelled"));
}

/* The places and the callers of a fault, under names, values and tail calls. */
static void test_places(void) {
    CHECK(gives("(define f (function (a)\n (let (b 1)\n  [b (first a)])))\n"
                "(define g (function (a)\n (loop (i 0)\n  (+ i (f a)))))\n(g 5)",
                "t:3:6: first: expected a list or a vector, got an integer\n"
                "  in f, called at t:6:8\n  in g, called at t:7:1"));
    CHECK(gives("(define f (function (a)\n (first a)))\n(define g (function (a)\n (f a)))\n(g 5)",
                "t:2:2: first: expected a list or a vector, got an integer\n"
                "  in f, called at t:4:2"));
    CHECK(gives("(define f (function (a) a))\n((function (b) (+ b (f b b))) 1)",
                "t:2:21: f: expected 1 argument, got 2\n  in function, called at t:2:1"));
    CHECK(gives("((function (a)\n (let (b 2 3 4) b)) 1)", "t:2:2: expected a name, got an integer\n"
                                                          "  in function, called at t:1:1"));
}

static void test_limits(void) {
    static const char *const forever[] = {
        "(define f (function (a) (let (b a) (f b)))) (f 1)",
        "((function (a) (loop (b a) (again b))) 1)",
        "(define f (function (a) (+ 1 (f a)))) (f 1)",
    };
    for (size_t i = 0; i < sizeof forever / sizeof forever[0]; i++) {
        istle_context *context = istle_context_create(NULL);
        istle_value result;
        istle_limit_set(context, ISTLE_LIMIT_STEPS, 1000);
        CHECK(evaluate(context, forever[i], &result) == ISTLE_FAULT);
        CHECK(strstr(istle_fault_message(context), "the limit of steps was reached") != NULL);
        istle_context_destroy(context);
    }
    /* What waits on the stack counts, in calls that never return. */
    istle_context *context = istle_context_create(NULL);
    istle_value result;
    istle_limit_set(context, ISTLE_LIMIT_NESTING, 1000000);
    istle_limit_set(context, ISTLE_LIMIT_MEMORY, (int64_t)4 * 1024 * 1024);
    CHECK(evaluate(context, forever[2], &result) == ISTLE_FAULT);
    CHECK(strstr(istle_fault_message(context), "the limit of memory was reached") != NULL);
    istle_limit_set(context, ISTLE_LIMIT_NESTING, 50);
    istle_limit_set(context, ISTLE_LIMIT_MEMORY, 0);
    CHECK(evaluate(context, "(f 1)", &result) == ISTLE_FAULT);
    CHECK(strstr(istle_fault_message(context), "evaluation is nested too deeply") != NULL);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_combining);
    RUN(test_same_as_calls);
    RUN(test_results);
    RUN(test_faults);
    RUN(test_other_values_of_names);
    RUN(test_names_changed_by_arguments);
    RUN(test_steps);
    RUN(test_names_on_the_stack);
    RUN(test_scopes);
    RUN(test_closures);
    RUN(test_calls);
    RUN(test_pauses);
    RUN(test_places);
    RUN(test_limits);
    return test_report("machine");
}
