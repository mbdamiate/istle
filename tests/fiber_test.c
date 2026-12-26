#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and so does macOS */

#include "istle.h"
#include "test.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* Fibers that wait for real descriptors, for simulated event loops and for functions in C. */

istle_init istle_event_loop_init;

/* --- Streams over descriptors --- */

static istle_status answer_count(istle_context *context, ssize_t count, int descriptor,
                                 bool writing, istle_stream_answer *answer) {
    if (count > 0) {
        answer->count = (size_t)count;
    } else if (count == 0) {
        answer->state = ISTLE_STREAM_END;
    } else if (errno == EAGAIN) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait = (istle_wait){.descriptor = descriptor, .writing = writing};
    } else {
        answer->state = ISTLE_STREAM_ERROR;
        return istle_error(context, "failed", strerror(errno), NULL, &answer->error);
    }
    return ISTLE_OK;
}

static istle_status read_descriptor(istle_context *context, void *data, char *bytes,
                                    size_t capacity, istle_stream_answer *answer) {
    int descriptor = *(int *)data;
    return answer_count(context, read(descriptor, bytes, capacity), descriptor, false, answer);
}

static istle_status write_descriptor(istle_context *context, void *data, const char *bytes,
                                     size_t length, istle_stream_answer *answer) {
    int descriptor = *(int *)data;
    return answer_count(context, write(descriptor, bytes, length), descriptor, true, answer);
}

static istle_status close_descriptor(istle_context *context, void *data,
                                     istle_stream_answer *answer) {
    (void)context;
    (void)answer;
    int *descriptor = data;
    close(*descriptor);
    *descriptor = -1;
    return ISTLE_OK;
}

static void release_descriptor(void *data) {
    if (*(int *)data >= 0) {
        close(*(int *)data);
    }
    istle_free(data);
}

static const istle_stream_operations operations = {
    .read = read_descriptor, .write = write_descriptor, .close = close_descriptor};
static const istle_resource_type descriptor_type = {
    .name = "descriptor", .release = release_descriptor, .stream = &operations};

/* Gives a name to a stream that takes over the descriptor. */
static void define_descriptor(istle_context *context, const char *name, int descriptor) {
    int *data = istle_allocate(sizeof *data);
    *data = descriptor;
    CHECK(fcntl(descriptor, F_SETFL, O_NONBLOCK) == 0);
    istle_scope scope = istle_scope_open(context);
    istle_value stream = istle_resource(context, &descriptor_type, data);
    CHECK(istle_global_define(context, name, stream) == ISTLE_OK);
    istle_scope_close(context, scope);
}

static void define_pipe(istle_context *context, const char *reader, const char *writer) {
    int ends[2];
    CHECK(pipe(ends) == 0);
    define_descriptor(context, reader, ends[0]);
    define_descriptor(context, writer, ends[1]);
}

/* --- Simulated streams and event loops --- */

/* A stream that is not ready for a while. Reading gives one byte. */
struct slow {
    int descriptor;
    int not_ready; /* how many of the next operations */
    int64_t timeout;
};

static istle_status read_slow(istle_context *context, void *data, char *bytes, size_t capacity,
                              istle_stream_answer *answer) {
    (void)context;
    (void)capacity;
    struct slow *slow = data;
    if (slow->not_ready > 0) {
        slow->not_ready--;
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait.descriptor = slow->descriptor;
        answer->wait.timeout = slow->timeout;
        return ISTLE_OK;
    }
    bytes[0] = 'x';
    answer->count = 1;
    return ISTLE_OK;
}

static const istle_stream_operations slow_operations = {.read = read_slow};
static const istle_resource_type slow_type = {.name = "slow", .stream = &slow_operations};

static void define_slow(istle_context *context, struct slow *slow) {
    istle_scope scope = istle_scope_open(context);
    CHECK(istle_global_define(context, "slow", istle_resource(context, &slow_type, slow)) ==
          ISTLE_OK);
    istle_scope_close(context, scope);
}

/*
 * An event loop where everything watched is ready at once, unless it is quiet. Waiting without any
 * event takes exactly the timeout.
 */
struct simulated {
    int64_t time;
    int64_t timeout; /* of the latest wait */
    bool quiet;
    istle_event watched;
    int watches;
    int released;
    bool always_ready;
    bool failing_to_watch;
    bool failing_to_wait;
};

static istle_status watch_simulated(istle_context *context, void *data, const istle_event *event,
                                    bool *always_ready) {
    (void)context;
    struct simulated *simulated = data;
    simulated->watched = *event;
    simulated->watches++;
    *always_ready = simulated->always_ready;
    return simulated->failing_to_watch ? ISTLE_FAULT : ISTLE_OK;
}

static istle_status wait_simulated(istle_context *context, void *data, int64_t timeout,
                                   istle_event *events, size_t capacity, size_t *count) {
    struct simulated *simulated = data;
    simulated->timeout = timeout;
    if (simulated->failing_to_wait) {
        return istle_fault(context, "no more waiting");
    }
    if (capacity > 1 && !simulated->quiet &&
        (simulated->watched.reading || simulated->watched.writing)) {
        events[0] = simulated->watched;
        events[1] = (istle_event){.descriptor = 1000000, .reading = true}; /* unheard of */
        *count = 2;
    } else if (timeout < 0) {
        return istle_fault(context, "nothing would ever end this wait");
    } else {
        simulated->time += timeout;
    }
    return ISTLE_OK;
}

static int64_t now_simulated(void *data) { return ((struct simulated *)data)->time; }

static void release_simulated(void *data) { ((struct simulated *)data)->released++; }

static const istle_event_loop simulated_loop = {.watch = watch_simulated,
                                                .wait = wait_simulated,
                                                .now = now_simulated,
                                                .release = release_simulated};

/* --- Functions that pause --- */

static istle_status give_first(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    (void)context;
    CHECK(count == 1);
    *result = arguments[0];
    return ISTLE_OK;
}

static istle_status get_wait(istle_context *context, size_t count, const istle_value *arguments,
                             istle_wait *wait) {
    int64_t descriptor;
    if (count != 3 || istle_get_integer(context, arguments[0], &descriptor) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &wait->timeout) != ISTLE_OK) {
        return istle_fault(context, "expected a descriptor, a timeout and a value");
    }
    wait->descriptor = (int)descriptor;
    return ISTLE_OK;
}

/* (pause-for descriptor timeout value) gives the value after the wait. */
static istle_status pause_for(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    (void)result;
    istle_wait wait = {0};
    if (get_wait(context, count, arguments, &wait) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_pause(context, &wait, give_first, 1, &arguments[2]);
}

/* Breaks the rules: it asks for a second pause, which is refused. */
static istle_status pause_twice(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    istle_status status = pause_for(context, count, arguments, result);
    return status == ISTLE_OK ? pause_for(context, count, arguments, result) : status;
}

/* (pause-in-order timeout) checks that the shortest pauses end first. */
static int64_t latest_timeout;
static int resumed;

static istle_status check_order(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    (void)count;
    (void)result;
    int64_t timeout;
    if (istle_get_integer(context, arguments[0], &timeout) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    CHECK(timeout >= latest_timeout);
    latest_timeout = timeout;
    resumed++;
    return ISTLE_OK;
}

static istle_status pause_in_order(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    (void)count;
    (void)result;
    istle_wait wait = {.descriptor = -1};
    if (istle_get_integer(context, arguments[0], &wait.timeout) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_pause(context, &wait, check_order, 1, arguments);
}

static istle_status pauses_init(istle_context *context) {
    if (istle_library_declare(context, "pauses") != ISTLE_OK ||
        istle_function_register(context, "pause-in-order", pause_in_order) != ISTLE_OK ||
        istle_function_register(context, "pause-twice", pause_twice) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "pause-for", pause_for);
}

static istle_context *start_simulated(struct simulated *simulated) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_event_loop_set(context, &simulated_loop, simulated) == ISTLE_OK);
    CHECK(istle_owner_load(context, pauses_init) == ISTLE_OK);
    return context;
}

/* --- Checks --- */

static istle_context *start(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
    return context;
}

static bool is_same(const char *actual, const char *expected) {
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    return same;
}

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual = NULL;
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = fault_line(istle_fault_message(context));
    }
    bool same = is_same(actual, expected);
    istle_scope_close(context, scope);
    return same;
}

static bool faults(istle_context *context, istle_status status, const char *expected) {
    return status == ISTLE_FAULT && is_same(fault_line(istle_fault_message(context)), expected);
}

/* --- Tests --- */

/* Each fiber can only go on after the other one has written. */
static void test_alternating(void) {
    istle_context *context = start();
    define_pipe(context, "in-a", "out-a");
    define_pipe(context, "in-b", "out-b");
    CHECK(gives(context,
                "(define play (function (in out heard n)"
                "  (if (= n 0)"
                "    heard"
                "    (let (bytes (read in) ignored (write out (buffer (+ 1 (get bytes 0)))))"
                "      (play in out (append heard (get bytes 0)) (- n 1))))))"
                "(define a (start play in-a out-b [] 4))"
                "(define b (start play in-b out-a [] 4))"
                "(write out-a (buffer 1))"
                "[(wait a) (wait b)]",
                "[[1 3 5 7] [2 4 6 8]]"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
}

/* More than a pipe holds, so both have to wait for each other many times. */
static void test_full_pipe(void) {
    istle_context *context = start();
    define_pipe(context, "in", "out");
    CHECK(gives(
        context,
        "(define grow (function (bytes n) (if (= n 0) bytes (grow (buffer bytes bytes) (- n 1)))))"
        "(define write-all (function (bytes)"
        "  (if (empty? bytes) (close out) (write-all (try (write out bytes))))))"
        "(define count (function (total)"
        "  (let (bytes (read in)) (if bytes (count (+ total (length bytes))) total))))"
        "(define writer (start write-all (grow (buffer \"0123456789abcdef\") 16)))"
        "[(count 0) (wait writer)]",
        "[1048576 nil]"));
    istle_context_destroy(context);
}

/* One fiber reads from a descriptor while another one writes to it. */
static void test_both_directions(void) {
    istle_context *context = start();
    int ends[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, ends) == 0);
    define_descriptor(context, "near", ends[0]);
    define_descriptor(context, "far", ends[1]);
    CHECK(gives(context,
                "(define reader (start read near))"
                "(define fill-up (function (bytes n) (if (= n 0) n (do (write near bytes) "
                "  (fill-up bytes (- n 1))))))"
                "(define chunk (buffer \"0123456789abcdef0123456789abcdef0123456789abcdef\"))"
                "(define writer (start fill-up chunk 50000))"
                "(define drain (function (total) (if (< total 2400000)"
                "  (drain (+ total (length (read far)))) total)))"
                "(pause)"
                "(write far (buffer \"hi\"))"
                "[(wait reader) (drain 0) (wait writer)]",
                "[(buffer \"hi\") 2400000 0]"));
    istle_context_destroy(context);
}

static void test_close_while_waiting(void) {
    istle_context *context = start();
    define_pipe(context, "in", "out");
    CHECK(gives(context, "(define reader (start read in)) (pause) (close in) 1", "1"));
    CHECK(faults(context, istle_run(context), "t:1:16: cannot read from a closed stream"));
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(gives(context, "(wait reader)", "t:1:1: wait: the fiber ended with a fault"));
    istle_context_destroy(context);
}

/* A fault ends only its own fiber and the evaluation that was waiting. */
static void test_fault_elsewhere(void) {
    istle_context *context = start();
    define_pipe(context, "in", "out");
    CHECK(gives(context,
                "(define survivor (start (function () (do (pause) (pause) (pause) :alive))))"
                "(start (function () (do (pause) (first 1))))"
                "(read in)",
                "t:1:108: first: expected a list or a vector, got an integer"));
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(gives(context, "(wait survivor)", ":alive"));
    /* The pipe can be watched again. */
    CHECK(gives(context, "(start write out (buffer 65)) (read in)", "(buffer \"A\")"));
    istle_context_destroy(context);
}

static void test_errors(void) {
    istle_context *context = start();
    /* Nobody can wait for the first, and nobody does for the second. */
    CHECK(gives(context, "(start error :a \"first\") 1", "1"));
    CHECK(gives(context, "(define f (start error :b \"second\")) 1", "1"));
    CHECK(faults(context, istle_run(context), "t:1:1: uncaught error: (error :a \"first\")"));
    CHECK(faults(context, istle_run(context), "t:1:11: uncaught error: (error :b \"second\")"));
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(gives(context, "(wait f)", "(error :b \"second\")"));
    /* The last reference to this one goes away after it ended. */
    CHECK(gives(context, "(define g (start error :c \"third\")) (pause) (define g 1)",
                "t:1:11: uncaught error: (error :c \"third\")"));
    /* Two at once become two faults. */
    CHECK(gives(context, "(do (start error :d \"d\") (start error :e \"e\") (pause) 1)",
                "t:1:5: uncaught error: (error :d \"d\")"));
    CHECK(faults(context, istle_run(context), "t:1:26: uncaught error: (error :e \"e\")"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
}

static void test_stuck(void) {
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define f (start (function () (wait g)))) (define g (start (function () (wait f)))) 1",
        "1"));
    CHECK(faults(context, istle_run(context),
                 "t:1:31: cannot go on: every fiber waits for another one"));
    CHECK(faults(context, istle_run(context), "t:1:73: wait: the fiber ended with a fault"));
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(gives(context, "(define h (start (function () (wait h)))) (wait h)",
                "t:1:43: cannot go on: every fiber waits for another one"));
    istle_context_destroy(context);
}

static void test_wait_for(void) {
    istle_context *context = start();
    define_pipe(context, "in", "out");
    int ends[2];
    CHECK(pipe(ends) == 0);
    define_descriptor(context, "other-out", ends[1]);
    CHECK(gives(context,
                "(define f (start (function () (do (pause) (write other-out (buffer 1)) 2)))) 1",
                "1"));
    /* The descriptor becomes ready because the fiber runs. */
    istle_wait wait = {.descriptor = ends[0]};
    CHECK(istle_wait_for(context, &wait) == ISTLE_OK);
    char byte = 0;
    CHECK(read(ends[0], &byte, 1) == 1 && byte == 1);

    /* Without a descriptor, the others get one turn. */
    CHECK(gives(context, "(define n (start (function () (do (pause) 3)))) 1", "1"));
    wait.descriptor = -1;
    CHECK(istle_wait_for(context, &wait) == ISTLE_OK);
    CHECK(istle_wait_for(context, &wait) == ISTLE_OK);

    CHECK(gives(context, "(start first 1) 1", "1"));
    wait.descriptor = ends[0];
    CHECK(faults(context, istle_wait_for(context, &wait),
                 "t:1:1: first: expected a list or a vector, got an integer"));
    close(ends[0]);
    istle_context_destroy(context);
}

static istle_status evaluate_inside(istle_context *context, size_t count,
                                    const istle_value *arguments, istle_value *result) {
    const char *source;
    size_t length;
    if (count != 1 || istle_get_string(context, arguments[0], &source, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_evaluate(context, "inside", source, length, result);
}

static istle_status inside_init(istle_context *context) {
    if (istle_library_declare(context, "inside") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "evaluate", evaluate_inside);
}

/* Code that functions in C and macros run can wait too, while the other fibers go on. */
static void test_nested(void) {
    istle_context *context = start();
    define_pipe(context, "in", "out");
    CHECK(istle_owner_load(context, inside_init) == ISTLE_OK);
    CHECK(
        gives(context, "(start write out (buffer 65)) (evaluate \"(read in)\")", "(buffer \"A\")"));
    CHECK(gives(context,
                "(define later (macro () (read in)))"
                "(define writer (start (function () (do (pause) (write out (buffer 66))))))"
                "(later)",
                "(buffer \"B\")"));
    CHECK(gives(context, "(define f (start evaluate \"(wait f)\")) (wait f)",
                "inside:1:1: cannot go on: every fiber waits for another one"));
    istle_context_destroy(context);
}

static void test_simulated_loops(void) {
    struct simulated simulated = {0};
    struct slow slow = {.descriptor = 7, .not_ready = 2};
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_event_loop_set(context, &simulated_loop, &simulated) == ISTLE_OK);
    CHECK(faults(context, istle_event_loop_set(context, &simulated_loop, NULL),
                 "there is an event loop already"));
    define_slow(context, &slow);
    CHECK(gives(context, "(read slow)", "(buffer \"x\")"));
    CHECK(simulated.watches == 4 && !simulated.watched.reading); /* on and off, twice */

    /* Fibers that wait for the same thing share a watch. */
    slow.not_ready = 2;
    CHECK(gives(context,
                "(define a (start read slow)) (define b (start read slow)) [(wait a) (wait b)]",
                "[(buffer \"x\") (buffer \"x\")]"));
    CHECK(simulated.watches == 6);

    slow.not_ready = 1;
    simulated.always_ready = true;
    CHECK(gives(context, "(read slow)", "(buffer \"x\")"));
    simulated.always_ready = false;

    slow.not_ready = 1;
    simulated.failing_to_watch = true;
    CHECK(gives(context, "(read slow)", "t:1:1: the event loop faulted without a message"));
    simulated.failing_to_watch = false;

    slow.not_ready = 1;
    simulated.failing_to_wait = true;
    CHECK(gives(context, "(read slow)", "t:1:1: no more waiting"));
    simulated.failing_to_wait = false;

    /* Some still wait when the context goes away. */
    slow.not_ready = 1;
    CHECK(gives(context, "(define a (start read slow)) (pause) (define b (start wait a)) 1", "1"));
    CHECK(simulated.released == 0);
    istle_context_destroy(context);
    CHECK(simulated.released == 1);
}

static void test_deadlines(void) {
    struct simulated simulated = {.time = 1000};
    istle_context *context = start_simulated(&simulated);
    /* The clock may be almost a millisecond late, so waits take one more. */
    CHECK(gives(context, "(pause-for -1 50 :done)", ":done"));
    CHECK(simulated.timeout == 51 && simulated.time == 1051);

    /* The longest one decides how long they take, and those that end together keep their order. */
    CHECK(gives(context,
                "(define a (start pause-for -1 30 :a)) (define b (start pause-for -1 10 :b))"
                "(define c (start pause-for -1 30 :c)) (pause-for -1 20 :d)",
                ":d"));
    CHECK(simulated.time == 1072);
    CHECK(gives(context, "[(wait a) (wait b) (wait c)]", "[:a :b :c]"));
    CHECK(simulated.time == 1082);

    /* Others go on meanwhile, without letting the event loop sleep. */
    CHECK(gives(context,
                "(define sleeper (start pause-for -1 100 :slept))"
                "(define turns (function (n) (if (= n 0) n (do (pause) (turns (- n 1))))))"
                "(turns 50)",
                "0"));
    CHECK(simulated.timeout == 0 && simulated.time == 1082);
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(simulated.time == 1183);

    CHECK(gives(context, "(pause-for -1 9223372036854775807 :end)", ":end"));
    CHECK(simulated.time == INT64_MAX);
    istle_context_destroy(context);
}

static void test_descriptor_and_deadline(void) {
    struct simulated simulated = {0};
    struct slow slow = {.descriptor = 7, .not_ready = 1, .timeout = 40};
    istle_context *context = start_simulated(&simulated);
    define_slow(context, &slow);
    /* The descriptor comes first. */
    CHECK(gives(context, "(read slow)", "(buffer \"x\")"));
    CHECK(simulated.time == 0 && simulated.watches == 2 && !simulated.watched.reading);

    /* The deadline comes first, and the descriptor is not watched anymore. */
    simulated.quiet = true;
    slow.not_ready = 1;
    CHECK(gives(context, "(read slow)", "(buffer \"x\")"));
    CHECK(simulated.time == 41 && simulated.watches == 4 && !simulated.watched.reading);

    /* A stream can have nothing but a deadline, and closing it ends the wait. */
    slow = (struct slow){.descriptor = -1, .not_ready = 1, .timeout = 40};
    CHECK(gives(context, "(read slow)", "(buffer \"x\")"));
    CHECK(simulated.time == 82 && simulated.watches == 4);
    slow.not_ready = 1;
    CHECK(gives(context, "(define reader (start read slow)) (pause) (close slow) 1", "1"));
    CHECK(faults(context, istle_run(context), "t:1:16: cannot read from a closed stream"));
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(simulated.time == 82);

    istle_wait wait = {.descriptor = 7, .timeout = 10};
    CHECK(istle_wait_for(context, &wait) == ISTLE_OK);
    CHECK(simulated.time == 93);

    /* Some still wait when the context goes away. */
    CHECK(gives(context, "(start pause-for -1 10 1) (start pause-for 7 20 1) (pause) 1", "1"));
    istle_context_destroy(context);
    CHECK(simulated.time == 93 && simulated.released == 1);
}

/* Many deadlines in no order, while others leave from between them. */
static void test_many_deadlines(void) {
    struct simulated simulated = {.quiet = true};
    istle_context *context = start_simulated(&simulated);
    uint32_t random = 1;
    char source[64];
    for (int i = 0; i < 600; i++) {
        random = random * 1103515245u + 12345u;
        snprintf(source, sizeof source,
                 i % 3 == 0 ? "(start pause-for 7 %u 1) 1" : "(start pause-in-order %u) 1",
                 (random >> 16) % 1000 + 1);
        CHECK(gives(context, source, "1"));
    }
    CHECK(gives(context, "(pause) 1", "1"));
    CHECK(simulated.watched.reading && resumed == 0);
    simulated.quiet = false;
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(!simulated.watched.reading && resumed == 400);
    istle_context_destroy(context);
}

static void test_pause_misuse(void) {
    struct simulated simulated = {0};
    istle_context *context = start_simulated(&simulated);
    const istle_wait wait = {.descriptor = -1, .timeout = 1};
    const istle_wait negative = {.descriptor = -1, .timeout = -1};
    CHECK(faults(context, istle_pause(context, &wait, give_first, 0, NULL),
                 "there is no running fiber to pause"));
    CHECK(faults(context, istle_wait_for(context, &negative), "cannot wait for a negative time"));
    CHECK(gives(context, "(pause-for -1 -5 1)", "t:1:1: cannot wait for a negative time"));
    /* A fault after the pause leaves nothing behind. */
    CHECK(gives(context, "(pause-twice -1 5 1)", "t:1:1: there is no running fiber to pause"));
    CHECK(gives(context, "(pause-twice 7 5 1)", "t:1:1: there is no running fiber to pause"));
    CHECK(gives(context, "(pause-twice -1 0 1)", "t:1:1: there is no running fiber to pause"));
    CHECK(!simulated.watched.reading);
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(simulated.time == 0);
    istle_context_destroy(context);
}

/* Ends every wait for a descriptor, with and without a deadline, and no other. */
static void test_wake(void) {
    struct simulated simulated = {.quiet = true};
    istle_context *context = start_simulated(&simulated);
    CHECK(gives(context,
                "(define first-one (start pause-for 7 0 :first))"
                "(define second-one (start pause-for 7 1000 :second))"
                "(define other (start pause-for 8 50 :other))"
                "(pause) 1",
                "1"));
    CHECK(istle_wake(context, 7) == ISTLE_OK);
    CHECK(simulated.watched.descriptor == 7 && !simulated.watched.reading);
    CHECK(gives(context, "[(wait first-one) (wait second-one)]", "[:first :second]"));
    CHECK(simulated.time == 0);
    CHECK(gives(context, "(wait other)", ":other"));
    CHECK(simulated.time >= 50);
    /* Nobody waits for these. */
    int watches = simulated.watches;
    CHECK(istle_wake(context, 7) == ISTLE_OK);
    CHECK(istle_wake(context, -1) == ISTLE_OK);
    CHECK(istle_wake(context, 1000000) == ISTLE_OK);
    CHECK(simulated.watches == watches);
    istle_context_destroy(context);
}

/* A limit for waiting for a fiber, counted by the clock of the event loop (ADR-035). */
static void test_wait_limits(void) {
    struct simulated simulated = {.time = 1000, .quiet = true};
    istle_context *context = start_simulated(&simulated);
    static const char timed_out[] = "(error :timed-out \"the fiber did not end in time\")";
    CHECK(gives(context, "(define late (start pause-for -1 100 :late)) (wait late 30)", timed_out));
    CHECK(simulated.time == 1031);
    CHECK(gives(context, "(wait late 1000)", ":late"));
    CHECK(simulated.time == 1101);
    CHECK(gives(context, "(wait late 0)", ":late"));

    /* A limit of 0 only checks, and one that is not needed leaves no timer behind. */
    CHECK(gives(context, "(define soon (start pause-for -1 5 :soon)) (wait soon 0)", timed_out));
    CHECK(simulated.time == 1101);
    CHECK(gives(context, "(wait soon 1000)", ":soon"));
    CHECK(simulated.time == 1107);
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(simulated.time == 1107);
    CHECK(gives(context, "(wait (start (function () :at-once)) 9223372036854775807)", ":at-once"));

    CHECK(gives(context, "(wait late -1)",
                "t:1:1: wait: expected a limit of milliseconds, 0 or more"));
    CHECK(gives(context, "(wait late 1.5)",
                "t:1:1: wait: expected a limit of milliseconds, 0 or more"));
    CHECK(gives(context, "(wait late 1 2)", "t:1:1: wait: expected 1 or 2 arguments, got 3"));
    istle_context_destroy(context);

    /* Without an event loop there is no clock. */
    context = istle_context_create(NULL);
    CHECK(gives(context, "(define later (start (function () (pause)))) (wait later 0)", timed_out));
    CHECK(gives(context, "(wait later 10)", "t:1:1: wait: a limit of time needs an event loop"));
    CHECK(gives(context, "(wait later)", "nil"));
    istle_context_destroy(context);
}

/* Limits for channels, counted by the clock of the event loop too (ADR-039). */
static void test_channel_limits(void) {
    struct simulated simulated = {.time = 1000, .quiet = true};
    istle_context *context = start_simulated(&simulated);
    static const char late[] = "(error :timed-out \"no value arrived in time\")";
    static const char unsent[] = "(error :timed-out \"nobody received the value in time\")";
    CHECK(gives(context, "(define a (channel)) (define b (channel)) (receive a 30)", late));
    CHECK(simulated.time == 1031);
    CHECK(gives(context, "(receive-any [a b] 30)", late));
    CHECK(simulated.time == 1062);
    CHECK(gives(context, "(send a 1 30)", unsent));
    CHECK(simulated.time == 1093);
    /* Nothing stays in the channels, neither the value nor those who waited. */
    CHECK(gives(context, "(receive a 0)", late));
    CHECK(gives(context, "(send b 1 0)", unsent));

    /* The value of the sender in the middle leaves, and the others keep their order. */
    CHECK(gives(context,
                "(define s (start send a 1)) (define t (start send a 2 10)) (define u (start send "
                "a 3)) (define outcome (wait t)) [(receive a) (receive a) (wait s) (wait u)]",
                "[1 3 nil nil]"));
    CHECK(gives(context, "outcome", unsent));

    /* A value in time leaves no timer behind. */
    int64_t before = simulated.time;
    CHECK(gives(context,
                "(define r (start receive a 100000)) (define s (start receive-any [b a] 100000))"
                "(define t (start send b 5 100000)) (pause) (send a 4) [(wait r) (wait t)]",
                "[4 nil]"));
    CHECK(gives(context, "(= (wait s) [b 5])", "true"));
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(simulated.time == before);
    CHECK(gives(context,
                "(define r (start receive a 9223372036854775807)) (pause) (send a 6)"
                "(wait r)",
                "6"));

    /* Closing ends the wait, and cancelling takes the timer away. */
    CHECK(gives(context,
                "(define r (start receive-any [a b] 1000)) (define s (start receive a 1000))"
                "(define t (start send (channel) 1 1000)) (pause) (cancel r) (cancel t) (close a)"
                "(wait s)",
                "(error :closed \"the channel is closed\")"));
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(simulated.time == before);
    CHECK(gives(context, "(define r (start send b 1 1000)) (pause) (close b) (wait r)",
                "t:1:11: send: the channel closed before anyone received the value"));
    istle_context_destroy(context);

    /* A value sent after the time ran out, but before the fiber goes on, is still received. */
    simulated = (struct simulated){.quiet = true};
    context = start_simulated(&simulated);
    CHECK(gives(context,
                "(define c (channel 1))"
                "(define first-one (start (function () (do (pause-for -1 10 1) (send c :just)))))"
                "(define second-one (start receive c 10))"
                "(wait second-one)",
                ":just"));
    istle_context_destroy(context);
}

/* Cancelling ends any wait, and whoever waits for the fiber receives :cancelled (ADR-035). */
static void test_cancel(void) {
    struct simulated simulated = {.quiet = true};
    struct slow slow = {.descriptor = 9, .not_ready = 1000};
    istle_context *context = start_simulated(&simulated);
    define_slow(context, &slow);
    static const char cancelled[] = "(error :cancelled \"the fiber was cancelled\")";
    CHECK(gives(context,
                "(define on-time (start pause-for -1 100 :time))"
                "(define on-descriptor (start pause-for 7 0 :descriptor))"
                "(define on-stream (start read slow))"
                "(define jobs (channel))"
                "(define on-receive (start receive jobs))"
                "(define on-send (start send (channel) 1))"
                "(define on-fiber (start wait on-time))"
                "(pause)"
                "(define waiter (start wait on-fiber))"
                "(pause)",
                "nil"));
    CHECK(simulated.watched.descriptor == 9 && simulated.watched.reading);
    CHECK(gives(context,
                "(define never-ran (start (function () :ran)))"
                "[(cancel on-descriptor) (cancel on-stream) (cancel on-receive) (cancel on-send)"
                " (cancel on-fiber) (cancel never-ran)]",
                "[nil nil nil nil nil nil]"));
    CHECK(!simulated.watched.reading);
    CHECK(gives(context, "(wait waiter)", cancelled));
    CHECK(gives(context, "(wait never-ran)", cancelled));
    CHECK(gives(context, "(cancel on-time) (cancel on-time) (wait on-time)", cancelled));

    /* Nobody has to receive the error, and no timer is left. */
    CHECK(gives(context, "(cancel (start pause-for -1 500 :forgotten))", "nil"));
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(simulated.time == 0);

    /* A value that nobody took leaves the channel. */
    CHECK(gives(context,
                "(define room (channel 1)) (send room 1)"
                "(define blocked (start send room 2)) (pause) (cancel blocked)"
                "(close room) [(receive room) (receive room)]",
                "[1 (error :closed \"the channel is closed\")]"));

    CHECK(gives(context,
                "(define done (start (function () 1))) (wait done) (cancel done) (wait done)",
                "1"));
    CHECK(gives(context, "(cancel 1)", "t:1:1: cancel: expected a fiber, got an integer"));
    CHECK(gives(context, "(cancel)", "t:1:1: cancel: expected 1 argument, got 0"));
    CHECK(gives(context,
                "(define self (cell nil))"
                "(set-cell self (start (function () (cancel (cell-value self)))))"
                "(wait (cell-value self))",
                "t:1:60: cancel: a fiber cannot cancel itself"));
    istle_context_destroy(context);
}

/* A fiber inside a function in C that runs the others is cancelled once it pauses. */
static void test_cancel_inside(void) {
    istle_context *context = start();
    CHECK(istle_owner_load(context, inside_init) == ISTLE_OK);
    CHECK(gives(context,
                "(define reached (cell :no))"
                "(define outer (start (function () (do (evaluate \"(cancel outer)\") (pause)"
                " (set-cell reached :yes)))))"
                "[(wait outer) (cell-value reached)]",
                "[(error :cancelled \"the fiber was cancelled\") :no]"));
    /* One that ends first keeps its value. */
    CHECK(gives(context,
                "(define ending (start (function () (do (evaluate \"(cancel ending)\") :ended))))"
                "(wait ending)",
                ":ended"));
    istle_context_destroy(context);
}

/* Gives the message of the fault of a fiber, which its waiters receive. */
#define DEFINE_MESSAGE "(define message (function (f) (get (error-data (wait f)) :message)))"

static void test_supervised(void) {
    istle_context *context = start();
    define_pipe(context, "in", "out");
    CHECK(gives(context, DEFINE_MESSAGE, "<function>"));
    CHECK(gives(context, "(wait (start-supervised + 1 2))", "3"));
    CHECK(gives(context, "(wait (start-supervised error :a \"b\"))", "(error :a \"b\")"));
    CHECK(gives(context,
                "(define half (function (n) (/ n 0)))"
                "(define f (start-supervised (function () (+ 1 (half 2)))))"
                "[(wait f) (= (wait f) (wait f))]",
                "[(error :faulted \"t:1:28: /: division by zero\" (table :report "
                "\"t:1:28: /: division by zero\\n  in half, called at t:1:83\\n  in function, "
                "called at t:1:47\")) true]"));
    /* Many wait, before and after it ends. */
    CHECK(gives(context,
                "(define f (start-supervised (function () (do (pause) (first 1)))))"
                "(define others [(start message f) (start message f)])"
                "[(= (wait (get others 0)) (wait (get others 1))) (message f)]",
                "[true \"t:1:54: first: expected a list or a vector, got an integer\"]"));
    /* While it waits for a stream, a channel or a limit of time. */
    CHECK(gives(context,
                "(define f (start-supervised (function () (read in)))) (pause) (close in)"
                "(message f)",
                "\"t:1:42: cannot read from a closed stream\""));
    CHECK(gives(context,
                "(define c (channel)) (define f (start-supervised (function () (send c 1))))"
                "(pause) (close c) (message f)",
                "\"t:1:63: send: the channel closed before anyone received the value\""));
    CHECK(gives(
        context,
        "(define f (start-supervised (function () (let (late (wait (start receive (channel)) 5))"
        " (first 1)))))"
        "(message f)",
        "\"t:1:89: first: expected a list or a vector, got an integer\""));
    CHECK(gives(context, "(define f (start-supervised receive (channel))) (cancel f) (message f)",
                "\"the fiber was cancelled\""));
    CHECK(gives(context, "(start-supervised)",
                "t:1:1: start-supervised: expected at least 1 argument, got 0"));
    CHECK(gives(context, "(start-supervised 1)",
                "t:1:1: start-supervised: expected a function, got an integer"));
    CHECK(gives(context, "(start-supervised (function (x) x))",
                "t:1:1: start-supervised: the function expected 1 argument, got 0"));
    istle_context_destroy(context);
}

/* What the supervision of a fiber does not keep from ending the program. */
static void test_not_contained(void) {
    static const char first_fault[] = "t:1:46: first: expected a list or a vector, got an integer";
    istle_context *context = start();
    CHECK(istle_owner_load(context, inside_init) == ISTLE_OK);
    CHECK(gives(context, DEFINE_MESSAGE, "<function>"));
    /* A fault that nobody can receive, and one that nobody did. */
    CHECK(gives(context, "(start-supervised first 1) (pause) 1",
                "t:1:1: uncaught error: (error :faulted \"t:1:1: first: expected a list or a "
                "vector, got an integer\" (table :report \"t:1:1: first: expected a list or a "
                "vector, got an integer\"))"));
    CHECK(gives(context, "(define lost (start-supervised first 1)) 1", "1"));
    CHECK(istle_run(context) == ISTLE_FAULT &&
          strstr(istle_fault_message(context), "uncaught error: (error :faulted") != NULL);
    /* A fiber that a supervised one started. */
    CHECK(gives(context,
                "(define f (start-supervised (function () (do (start first 1) (pause) 1))))"
                "(message f)",
                first_fault));
    CHECK(istle_run(context) == ISTLE_OK);
    /* The fault of another fiber, even inside a function in C or a macro of the supervised one. */
    CHECK(gives(context,
                "(define g (start (function () (do (pause) (first 1)))))"
                "(define f (start-supervised evaluate \"(receive (channel))\"))"
                "(message f)",
                "t:1:43: first: expected a list or a vector, got an integer"));
    CHECK(istle_run(context) == ISTLE_OK);
    CHECK(gives(context, "(wait f)", "t:1:1: wait: the fiber ended with a fault"));
    CHECK(gives(context,
                "(define f (start-supervised evaluate"
                " \"(do (start error :a (string)) (pause) (pause))\"))"
                "(message f)",
                "inside:1:5: uncaught error: (error :a \"\")"));
    /* Its own fault there is still its own. */
    CHECK(gives(context, "(message (start-supervised evaluate \"(+ 1 (first 1))\"))",
                "\"inside:1:6: first: expected a list or a vector, got an integer\""));
    CHECK(gives(context,
                "(define broken (macro () (first 1)))"
                "(message (start-supervised expand (quote (broken))))",
                "\"t:1:26: first: expected a list or a vector, got an integer\""));
    CHECK(gives(context, "(define f (start-supervised (function () (wait f)))) (wait f)",
                "t:1:54: cannot go on: every fiber waits for another one"));
    istle_context_destroy(context);
}

static istle_status fault_with_bytes(istle_context *context, size_t count,
                                     const istle_value *arguments, istle_value *result) {
    (void)count;
    (void)arguments;
    (void)result;
    return istle_fault(context, "\xff"
                                "a\xc3");
}

static istle_status bytes_init(istle_context *context) {
    if (istle_library_declare(context, "bytes") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "fault-with-bytes", fault_with_bytes);
}

/* The message of a library may not be text, but a string always is. */
static void test_supervised_bytes(void) {
    istle_context *context = start();
    CHECK(istle_owner_load(context, bytes_init) == ISTLE_OK);
    CHECK(gives(context, "(get (error-data (wait (start-supervised fault-with-bytes))) :message)",
                "\"t:1:24: ?a?\""));
    istle_context_destroy(context);
}

/* Trying again is all that a fiber can do, after the others had their turn. */
static void test_without_loop(void) {
    struct slow slow = {.descriptor = 7, .not_ready = 3};
    istle_context *context = istle_context_create(NULL);
    define_slow(context, &slow);
    CHECK(gives(context, "(define other (start (function () (pause)))) (read slow) (wait other)",
                "nil"));
    CHECK(slow.not_ready == 0);
    CHECK(istle_owner_load(context, pauses_init) == ISTLE_OK);
    CHECK(gives(context, "(pause-for 7 1000000 :again)", ":again"));
    istle_context_destroy(context);
}

/* A file never has to wait, whatever the stream says. */
static void test_file(void) {
    struct slow slow = {.descriptor = open(__FILE__, O_RDONLY), .not_ready = 2};
    CHECK(slow.descriptor >= 0);
    istle_context *context = start();
    define_slow(context, &slow);
    CHECK(gives(context, "(read slow)", "(buffer \"x\")"));
    istle_context_destroy(context);
    close(slow.descriptor);
}

/* Waiting for a descriptor that is not valid ends at once, and whoever uses it finds out. */
static void test_invalid_descriptor(void) {
    struct slow slow = {.descriptor = 100000, .not_ready = 2};
    istle_context *context = start();
    define_slow(context, &slow);
    CHECK(gives(context, "(read slow)", "(buffer \"x\")"));
    istle_wait wait = {.descriptor = 100000, .writing = true};
    CHECK(istle_wait_for(context, &wait) == ISTLE_OK);
    istle_context_destroy(context);
}

static void test_second_loop(void) {
    istle_context *context = start();
    CHECK(faults(context, istle_library_load(context, istle_event_loop_init),
                 "there is an event loop already"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_alternating);
    RUN(test_full_pipe);
    RUN(test_both_directions);
    RUN(test_close_while_waiting);
    RUN(test_fault_elsewhere);
    RUN(test_errors);
    RUN(test_stuck);
    RUN(test_wait_for);
    RUN(test_nested);
    RUN(test_simulated_loops);
    RUN(test_deadlines);
    RUN(test_descriptor_and_deadline);
    RUN(test_many_deadlines);
    RUN(test_pause_misuse);
    RUN(test_wake);
    RUN(test_wait_limits);
    RUN(test_channel_limits);
    RUN(test_cancel);
    RUN(test_cancel_inside);
    RUN(test_supervised);
    RUN(test_not_contained);
    RUN(test_supervised_bytes);
    RUN(test_without_loop);
    RUN(test_file);
    RUN(test_invalid_descriptor);
    RUN(test_second_loop);
    return test_report("fiber");
}
