#include "internal.h"
#include "test.h"

#include <string.h>

/* Evaluates the source and gives the last value, as text, or the message of the fault. */
static bool evaluates(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = fault_line(istle_fault_message(context));
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    CHECK(context->depth == 0);
    return same;
}

static bool gives(const char *source, const char *expected) {
    istle_context *context = istle_context_create(NULL);
    bool same = evaluates(context, source, expected);
    istle_context_destroy(context);
    return same;
}

/* Receives from a channel until it closes, and gives the values in a vector. */
#define RECEIVE_ALL                                                                                \
    "(define receive-all (function (from) (loop (got []) (let (value (receive from))"              \
    "  (if (error? value) got (again (append got value)))))))"

static void test_cells(void) {
    CHECK(gives("(define c (cell 1)) [(cell-value c) (set-cell c 2) (cell-value c)]", "[1 2 2]"));
    CHECK(gives("(define c (cell [1])) (define v (cell-value c)) (set-cell c (append v 2)) v",
                "[1]"));
    CHECK(gives("[(cell nil) (type-of (cell 1))]", "[<cell> :cell]"));
    CHECK(gives("(define c (cell 1)) [(= c c) (= c (cell 1)) (get (table c 1) c)]",
                "[true false 1]"));
    CHECK(gives("(cell)", "t:1:1: cell: expected 1 argument, got 0"));
    CHECK(gives("(cell-value 1)", "t:1:1: cell-value: expected a cell, got an integer"));
    CHECK(gives("(set-cell (cell 1))", "t:1:1: set-cell: expected 2 arguments, got 1"));
}

/* A cell that holds itself is a cycle, which the context frees when it is destroyed. */
static void test_cycle(void) {
    CHECK(gives("(define c (cell nil)) (set-cell c [c]) (define c nil)", "nil"));
    CHECK(gives("(define c (channel 1)) (send c c) (define c nil)", "nil"));
}

static void test_fibers_share_a_cell(void) {
    CHECK(gives("(define total (cell 0))"
                "(define add (function (n) (loop (n n) (if (= n 0) nil"
                "  (do (set-cell total (+ (cell-value total) 1)) (pause) (again (- n 1)))))))"
                "(define a (start add 100)) (define b (start add 50))"
                "(wait a) (wait b) (cell-value total)",
                "150"));
}

static void test_channels(void) {
    CHECK(gives("[(channel) (type-of (channel 2))]", "[<channel> :channel]"));
    CHECK(gives("(define c (channel)) [(= c c) (= c (channel))]", "[true false]"));
    CHECK(gives("(define c (channel 2)) [(send c 1) (send c 2) (receive c) (receive c)]",
                "[nil nil 1 2]"));
    CHECK(gives(RECEIVE_ALL "(define c (channel))"
                            "(define r (start receive-all c))"
                            "(send c 1) (send c 2) (send c 3) (close c) (wait r)",
                "[1 2 3]"));
    CHECK(gives(RECEIVE_ALL "(define c (channel 2))"
                            "(define s (start (function () (do (send c 1) (send c 2) (send c 3)"
                            "  (send c 4) (close c)))))"
                            "(receive-all c)",
                "[1 2 3 4]"));
}

/* Each send waits for a receive when the channel has no room. */
static void test_rendezvous(void) {
    CHECK(gives("(define c (channel)) (define log (cell []))"
                "(define note (function (x) (set-cell log (append (cell-value log) x))))"
                "(define s (start (function () (do (note :sending) (send c 1) (note :sent)))))"
                "(pause) (note :receiving) (note (receive c)) (wait s) (cell-value log)",
                "[:sending :receiving 1 :sent]"));
}

/* Senders and receivers go on in the order in which they started waiting. */
static void test_order(void) {
    CHECK(gives(RECEIVE_ALL "(define c (channel 1))"
                            "(define a (start (function () (send c :a))))"
                            "(define b (start (function () (send c :b))))"
                            "(define d (start (function () (send c :c))))"
                            "(pause) (pause) [(receive c) (receive c) (receive c)]",
                "[:a :b :c]"));
    CHECK(gives("(define c (channel))"
                "(define a (start (function () (receive c))))"
                "(define b (start (function () (receive c))))"
                "(pause) (send c 1) (send c 2) [(wait a) (wait b)]",
                "[1 2]"));
}

static void test_closing(void) {
    CHECK(gives("(define c (channel 3)) (send c 1) (send c 2) (close c) (close c)"
                "[(receive c) (receive c) (receive c)]",
                "[1 2 (error :closed \"the channel is closed\")]"));
    CHECK(gives("(define c (channel)) (define r (start (function () (receive c))))"
                "(pause) (close c) (wait r)",
                "(error :closed \"the channel is closed\")"));
    CHECK(
        gives("(define c (channel)) (close c) (send c 1)", "t:1:32: send: the channel is closed"));
    CHECK(gives("(define c (channel)) (start (function () (do (pause) (close c)))) (send c 1)",
                "t:1:67: send: the channel closed before anyone received the value"));
    /* A sender whose value was accepted before the channel closed goes on. */
    CHECK(gives("(define c (channel 1))"
                "(define s (start (function () (do (send c 1) (send c 2) :done))))"
                "(pause) [(receive c) (close c) (wait s) (receive c)]",
                "[1 nil :done 2]"));
}

static void test_faults(void) {
    CHECK(gives("(channel 1 2)", "t:1:1: channel: expected 0 or 1 arguments, got 2"));
    CHECK(gives("(channel 1.0)", "t:1:1: channel: expected an integer, got a float"));
    CHECK(gives("(channel -1)", "t:1:1: channel: the capacity cannot be negative, got -1"));
    CHECK(gives("(send (channel))", "t:1:1: send: expected 2 arguments, got 1"));
    CHECK(gives("(send 1 2)", "t:1:1: send: expected a channel, got an integer"));
    CHECK(gives("(receive (cell 1))", "t:1:1: receive: expected a channel, got a cell"));
    CHECK(gives("(close (cell 1))", "t:1:1: close: expected a stream, got a cell"));
    CHECK(gives("(receive (channel))", "t:1:1: cannot go on: every fiber waits for another one"));
    CHECK(gives("(send (channel) 1)", "t:1:1: cannot go on: every fiber waits for another one"));
    CHECK(gives("(define c (channel)) (define r (start (function () (receive c)))) (receive c)",
                "t:1:67: cannot go on: every fiber waits for another one"));
}

/* After a fault, a value that a fiber left behind was waiting to send is never received. */
static void test_left_behind(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(evaluates(context, "(define c (channel 1)) (send c 1) 1", "1"));
    CHECK(evaluates(context, "(start (function () (+ 1 nil))) (send c 2)",
                    "t:1:21: +: expected a number, got nil"));
    CHECK(
        evaluates(context, "(define s (start (function () (send c 3)))) (pause) (receive c)", "1"));
    CHECK(evaluates(context, "[(receive c) (wait s)]", "[3 nil]"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_cells);
    RUN(test_cycle);
    RUN(test_fibers_share_a_cell);
    RUN(test_channels);
    RUN(test_rendezvous);
    RUN(test_order);
    RUN(test_closing);
    RUN(test_faults);
    RUN(test_left_behind);
    return test_report("state");
}
