#include "istle.h"
#include "test.h"
#include "use.h"

#include <string.h>

/*
 * The limits of ADR-055 and a context that reaches nothing outside of it, through the public header
 * alone. That the memory counted returns to zero is checked wherever a context is destroyed.
 */

istle_init istle_event_loop_init;
istle_init istle_clock_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_text_init;
istle_init istle_json_init;
istle_init istle_binary_init;
istle_init istle_text_patterns_init;
istle_init istle_cryptography_init;
istle_init istle_dates_init;
istle_init istle_files_init;
istle_init istle_networking_init;
istle_init istle_tls_init;
istle_init istle_http_init;
istle_init istle_system_init;
istle_init istle_randomness_init;
istle_init istle_standard_streams_init;
istle_init istle_sqlite_init;

/* Those that only calculate, in an order that they can be loaded in. */
static istle_init *const pure[] = {istle_text_init, istle_prelude_init, istle_sequences_init,
                                   istle_json_init, istle_binary_init,  istle_text_patterns_init,
                                   istle_dates_init};

static const char uses[] = "(use text) (use sequences) (use json) (use binary) "
                           "(use text-patterns) (use dates)";

enum { PURE = sizeof pure / sizeof pure[0], MEGABYTE = 1 << 20 };

static istle_context *create(void) {
    istle_context *context = istle_context_create(NULL);
    for (size_t i = 0; i < PURE; i++) {
        CHECK(istle_library_load(context, pure[i]) == ISTLE_OK);
    }
    CHECK(istle_evaluate(context, "use", uses, sizeof uses - 1, NULL) == ISTLE_OK);
    return context;
}

static istle_status evaluate(istle_context *context, const char *source) {
    return istle_evaluate(context, "t", source, strlen(source), NULL);
}

/* Whether the source stops at the limit, with its message. */
static bool stops(istle_context *context, const char *source, istle_limit limit) {
    static const char *const messages[] = {
        [ISTLE_LIMIT_MEMORY] = "the limit of memory was reached",
        [ISTLE_LIMIT_STEPS] = "the limit of steps was reached",
        [ISTLE_LIMIT_TIME] = "the limit of time was reached",
        [ISTLE_LIMIT_NESTING] = "evaluation is nested too deeply",
    };
    istle_status status = evaluate(context, source);
    istle_limit reached = ISTLE_LIMIT_NESTING;
    bool same = status == ISTLE_FAULT && istle_limit_reached(context, &reached) &&
                reached == limit && strstr(istle_fault_message(context), messages[limit]) != NULL;
    if (!same) {
        fprintf(stderr, "%s\ngot: %s\n", source,
                status == ISTLE_OK ? "no fault" : istle_fault_message(context));
    }
    return same;
}

static bool works(istle_context *context, const char *source) {
    istle_status status = evaluate(context, source);
    istle_limit limit;
    if (status != ISTLE_OK) {
        fprintf(stderr, "%s\ngot: %s\n", source, istle_fault_message(context));
    }
    return status == ISTLE_OK && !istle_limit_reached(context, &limit);
}

/* --- Steps --- */

static void test_steps(void) {
    static const char *const endless[] = {
        "(loop () (again))",
        "(loop (i 0) (again (+ i 1)))",
        "(define turn (function () (turn))) (turn)",
        "(define left (function () (right))) (define right (function () (left))) (left)",
        "(define both (function (n) (do (both n) (both n)))) (loop () (do (both 1) (again)))",
        "(wait (start (function () (loop () (again)))))",
        "(start (function () (loop () (do (pause) (again))))) (loop () (do (pause) (again)))",
        "(try (loop () (again)))",
    };
    for (size_t i = 0; i < sizeof endless / sizeof endless[0]; i++) {
        istle_context *context = create();
        CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 20000) == ISTLE_OK);
        CHECK(stops(context, endless[i], ISTLE_LIMIT_STEPS));
        /* They are over for good, until the limit is set again. */
        CHECK(stops(context, "1", ISTLE_LIMIT_STEPS));
        CHECK(istle_run(context) == ISTLE_FAULT);
        CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 20000) == ISTLE_OK);
        CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 0) == ISTLE_OK);
        CHECK(works(context, "(+ 1 2)"));
        istle_context_destroy(context);
    }
}

/* A step is a call or a turn of a loop, and the limit is the number of steps that can be taken. */
static void test_count_of_steps(void) {
    static const struct {
        const char *source;
        int64_t steps;
    } counted[] = {
        {"1", 0},
        {"(if true 1 2)", 0},
        {"(+ 1 2)", 1},
        {"(+ 1 (* 2 3))", 2},
        {"(define twice (function (x) (+ x x)))", 0},
        {"(twice 4)", 2},
        {"(loop (i 0) (if (= i 10) i (again (+ i 1))))", 11 + 10 + 10},
        {"(= [1 2] [1 2])", 1 + 3}, /* the vectors and the two pairs of elements */
    };
    istle_context *context = create();
    for (size_t i = 0; i < sizeof counted / sizeof counted[0]; i++) {
        if (counted[i].steps > 0) {
            if (counted[i].steps > 1) {
                istle_limit_set(context, ISTLE_LIMIT_STEPS, counted[i].steps - 1);
                CHECK(stops(context, counted[i].source, ISTLE_LIMIT_STEPS));
            }
            istle_limit_set(context, ISTLE_LIMIT_STEPS, counted[i].steps);
        }
        CHECK(works(context, counted[i].source));
        if (counted[i].steps > 0) {
            CHECK(stops(context, "(+ 1 2)", ISTLE_LIMIT_STEPS));
        }
        istle_limit_set(context, ISTLE_LIMIT_STEPS, 0);
    }
    istle_context_destroy(context);
}

/* --- Memory --- */

static void test_memory(void) {
    static const char *const growing[] = {
        "(loop (all []) (again (append all 1)))",
        "(loop (all (list)) (again (prepend 1 all)))",
        "(loop (all [] i 0) (again (append all (table i (text/of [i]))) (+ i 1)))",
        "(loop (all (table) i 0) (again (put all i i) (+ i 1)))",
        "(loop (all (buffer 1)) (again (buffer all all)))",
        "(loop (all \"a\") (again (string all all)))",
        "(loop (all \"a\") (again (text/join [all all all all] all)))",
        "(loop (all \"aa\") (again (text/replace all \"a\" \"aaaa\")))",
        "(loop (all [1]) (again [all (text/of all)]))",
        "(define deep (function (n) (+ 1 (deep n)))) (deep 1)",
        "(define all (cell [])) (loop () (do (set-cell all (append (cell-value all) 1)) (again)))",
        "(define many (channel 1000000000)) (loop () (do (send many 1) (again)))",
        "(loop () (do (start (function () (receive (channel)))) (again)))",
        "(define keep (function (last) (function () last))) (loop (last nil) (again (keep last)))",
    };
    for (size_t i = 0; i < sizeof growing / sizeof growing[0]; i++) {
        istle_context *context = create();
        CHECK(istle_limit_set(context, ISTLE_LIMIT_NESTING, INT64_MAX) == ISTLE_OK);
        CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 4 * MEGABYTE) == ISTLE_OK);
        CHECK(stops(context, growing[i], ISTLE_LIMIT_MEMORY));
        istle_context_destroy(context);
    }
}

/* What the fault gave up is free again, without setting the limit. */
static void test_memory_given_back(void) {
    istle_context *context = create();
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 4 * MEGABYTE) == ISTLE_OK);
    for (int i = 0; i < 3; i++) {
        CHECK(stops(context, "(loop (all []) (again (append all 1)))", ISTLE_LIMIT_MEMORY));
        CHECK(works(context, "(length (loop (all [] i 0)"
                             "  (if (= i 1000) all (again (append all i) (+ i 1)))))"));
    }
    /* What a name keeps is not, until the limit is higher. */
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 1) == ISTLE_OK);
    CHECK(stops(context, "1", ISTLE_LIMIT_MEMORY));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 4 * MEGABYTE) == ISTLE_OK);
    CHECK(works(context, "1"));
    istle_context_destroy(context);
}

/* A source that is itself too large, and functions that would allocate much at once. */
static void test_large_requests(void) {
    static char source[4 * MEGABYTE];
    source[0] = '[';
    for (size_t i = 1; i + 3 < sizeof source; i += 2) {
        memcpy(source + i, "1 ", 2);
    }
    source[sizeof source - 3] = ']';
    source[sizeof source - 2] = ' ';
    istle_context *context = create();
    CHECK(load_and_use(context, istle_randomness_init, "randomness") == ISTLE_OK);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 2 * MEGABYTE) == ISTLE_OK);
    CHECK(stops(context, source, ISTLE_LIMIT_MEMORY));
    CHECK(stops(context, "(randomness/buffer 9000000000000000000)", ISTLE_LIMIT_MEMORY));
    CHECK(works(context, "(randomness/buffer 1000)"));
    istle_context_destroy(context);
}

/* --- Values whose parts are shared --- */

/* A vector with itself twice, 100 times over: small in memory, but with 2^100 elements inside. */
#define SHARED "(loop (value [1] i 0) (if (= i 100) value (again [value value] (+ i 1))))"

static void test_shared_values(void) {
    static const char *const walks[] = {
        "(text/of shared)",
        "(json/of shared)",
        "(show shared)",
        "(string \"\" (text/of shared))",
        "(= shared other)",
        "(put (table) shared 1)",
        "(get (table 1 2) shared)",
        "(error :kind (text/of shared))",
        "(define expanded (macro () shared-list)) (expanded)",
        "shared-error",
    };
    for (size_t i = 0; i < sizeof walks / sizeof walks[0]; i++) {
        for (int by_memory = 0; by_memory < 2; by_memory++) {
            istle_context *context = create();
            CHECK(works(context, "(define show (function (x) (do (text/of x) nil)))"
                                 "(define shared " SHARED ") (define other " SHARED ")"
                                 "(define shared-list (loop (value (quote (+ 1 1)) i 0)"
                                 "  (if (= i 100) value"
                                 "    (again (list (quote +) value value) (+ i 1)))))"));
            CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 8 * MEGABYTE) == ISTLE_OK);
            istle_limit limit = ISTLE_LIMIT_MEMORY;
            if (by_memory == 0) {
                CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 20000) == ISTLE_OK);
                limit = ISTLE_LIMIT_STEPS;
            } else {
                /* Some of them only take time, so there is an end to it too, but a late one. */
                CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 3000000) == ISTLE_OK);
            }
            const char *source = walks[i];
            if (strcmp(source, "shared-error") == 0) { /* the message of its fault has the value */
                source = "(error :kind \"text\" (table :value shared))";
            }
            istle_limit reached = ISTLE_LIMIT_NESTING;
            CHECK(evaluate(context, source) == ISTLE_FAULT);
            CHECK(istle_limit_reached(context, &reached));
            CHECK(by_memory == 0 ? reached == limit
                                 : reached == ISTLE_LIMIT_MEMORY || reached == ISTLE_LIMIT_STEPS);
            istle_context_destroy(context);
        }
    }
}

/* The calls of the owner itself cannot take forever either. */
static void test_text_for_the_owner(void) {
    istle_context *context = create();
    istle_value value;
    CHECK(istle_evaluate(context, "t", SHARED, strlen(SHARED), &value) == ISTLE_OK);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 1000) == ISTLE_OK);
    CHECK(istle_type_of(istle_to_text(context, value)) == ISTLE_STRING);
    CHECK(stops(context, "1", ISTLE_LIMIT_STEPS));
    istle_context_destroy(context);
}

/* --- Time --- */

static int64_t now(istle_context *context) {
    static const char source[] = "(use clock) (clock/running-time)";
    istle_value value;
    int64_t time = -1;
    CHECK(istle_evaluate(context, "t", source, sizeof source - 1, &value) == ISTLE_OK &&
          istle_get_integer(context, value, &time) == ISTLE_OK);
    return time;
}

static void test_time(void) {
    static const char *const waits[] = {
        "(loop () (again))",
        "(clock/sleep 60000)",
        "(wait (start (function () (clock/sleep 60000))))",
        "(receive (channel) 60000)",
        "(start (function () (loop () (do (clock/sleep 1) (again))))) (clock/sleep 60000)",
        "(start (function () (clock/sleep 60000))) (loop () (do (pause) (again)))",
    };
    istle_context *context = create();
    istle_limit limit;
    CHECK(istle_limit_set(context, ISTLE_LIMIT_TIME, 10) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "a limit of time needs an event loop") == 0);
    CHECK(!istle_limit_reached(context, &limit));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_TIME, 0) == ISTLE_OK);
    istle_context_destroy(context);
    for (size_t i = 0; i < sizeof waits / sizeof waits[0]; i++) {
        context = create();
        CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
        CHECK(load_and_use(context, istle_clock_init, "clock") == ISTLE_OK);
        int64_t start = now(context);
        CHECK(istle_limit_set(context, ISTLE_LIMIT_TIME, 30) == ISTLE_OK);
        CHECK(stops(context, waits[i], ISTLE_LIMIT_TIME));
        CHECK(stops(context, "1", ISTLE_LIMIT_TIME));
        CHECK(istle_run(context) == ISTLE_FAULT && istle_limit_reached(context, &limit));
        CHECK(istle_limit_set(context, ISTLE_LIMIT_TIME, 0) == ISTLE_OK);
        int64_t passed = now(context) - start;
        CHECK(passed >= 30 && passed < 30000); /* not before, and long before the end */
        CHECK(istle_limit_set(context, ISTLE_LIMIT_TIME, INT64_MAX) == ISTLE_OK);
        CHECK(works(context, "(clock/sleep 1)"));
        istle_context_destroy(context);
    }
}

/* istle_run too, whose fibers nobody waits for. */
static void test_time_of_run(void) {
    istle_context *context = create();
    istle_limit limit = ISTLE_LIMIT_MEMORY;
    CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_clock_init, "clock") == ISTLE_OK);
    CHECK(works(context, "(start (function () (clock/sleep 60000)))"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_TIME, 10) == ISTLE_OK);
    CHECK(istle_run(context) == ISTLE_FAULT);
    CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_TIME);
    istle_context_destroy(context);
}

/* --- Nesting --- */

static void test_nesting(void) {
    static const char define[] = "(define deep (function (n) (if (= n 0) 0 (+ 1 (deep (- n 1))))))";
    istle_context *context = create();
    CHECK(works(context, define));
    CHECK(stops(context, "(deep 100000)", ISTLE_LIMIT_NESTING));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_NESTING, 50) == ISTLE_OK);
    CHECK(stops(context, "(deep 60)", ISTLE_LIMIT_NESTING));
    CHECK(works(context, "(deep 5)"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_NESTING, 1000000) == ISTLE_OK);
    CHECK(works(context, "(deep 100000)"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_NESTING, 0) == ISTLE_OK);
    CHECK(stops(context, "(deep 100000)", ISTLE_LIMIT_NESTING));
    CHECK(works(context, "(deep 5)"));
    istle_context_destroy(context);
}

/* --- Supervised fibers --- */

/* Only the limit of nesting, which each fiber has for itself, ends in an error (ADR-084). */
static void test_supervised(void) {
    static const char *const sources[] = {
        [ISTLE_LIMIT_MEMORY] = "(wait (start-supervised grow [1]))",
        [ISTLE_LIMIT_STEPS] = "(wait (start-supervised (function () (loop () (again)))))",
        [ISTLE_LIMIT_TIME] = "(wait (start-supervised (function () (loop () (again)))))",
    };
    static const int64_t values[] = {
        [ISTLE_LIMIT_MEMORY] = MEGABYTE, [ISTLE_LIMIT_STEPS] = 20000, [ISTLE_LIMIT_TIME] = 10};
    static const istle_limit limits[] = {ISTLE_LIMIT_MEMORY, ISTLE_LIMIT_STEPS, ISTLE_LIMIT_TIME};
    for (size_t i = 0; i < sizeof limits / sizeof limits[0]; i++) {
        istle_context *context = create();
        CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
        CHECK(works(context, "(define grow (function (all) (grow (sequences/concatenate all all))))"
                             "(sequences/concatenate [1] [2])"));
        CHECK(istle_limit_set(context, limits[i], values[limits[i]]) == ISTLE_OK);
        CHECK(stops(context, sources[limits[i]], limits[i]));
        istle_context_destroy(context);
    }
    istle_context *context = create();
    CHECK(works(context, "(define deep (function (n) (+ 1 (deep n))))"
                         "(define kind (get (error-data (wait (start-supervised deep 1))) :kind))"
                         "(assert (= kind :faulted))"));
    istle_context_destroy(context);
}

/* --- The interface --- */

static istle_status spend(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    int64_t steps;
    int64_t bytes;
    (void)result;
    if (count != 2 || istle_get_integer(context, arguments[0], &steps) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &bytes) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_limit_spend(context, (uint64_t)steps, (size_t)bytes);
}

static istle_status spend_init(istle_context *context) {
    return istle_library_declare(context, "spend") == ISTLE_OK
               ? istle_function_register(context, "spend", spend)
               : ISTLE_FAULT;
}

static void test_libraries(void) {
    istle_context *context = create();
    CHECK(istle_owner_load(context, spend_init) == ISTLE_OK);
    CHECK(works(context, "(spend 9000000000000000000 9000000000000000000)"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, MEGABYTE) == ISTLE_OK);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 1000) == ISTLE_OK);
    CHECK(works(context, "(spend 100 1000)"));
    CHECK(stops(context, "(spend 0 1048576)", ISTLE_LIMIT_MEMORY));
    CHECK(works(context, "(spend 100 1000)"));
    CHECK(stops(context, "(spend 1000 0)", ISTLE_LIMIT_STEPS));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 1000) == ISTLE_OK);
    CHECK(stops(context, "(spend -1 0)", ISTLE_LIMIT_STEPS)); /* the largest there is */
    istle_context_destroy(context);
}

static void test_setting(void) {
    istle_context *context = create();
    istle_limit limit;
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, -1) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "a limit cannot be negative") == 0);
    CHECK(istle_limit_set(context, (istle_limit)9, 1) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "there is no such limit") == 0);
    CHECK(!istle_limit_reached(context, &limit));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 10) == ISTLE_OK);
    CHECK(stops(context, "(loop () (again))", ISTLE_LIMIT_STEPS));
    /* Another fault, or none, takes its place. */
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 0) == ISTLE_OK);
    CHECK(evaluate(context, "missing") == ISTLE_FAULT);
    CHECK(!istle_limit_reached(context, &limit));
    /* Each context has limits of its own. */
    istle_context *other = create();
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 10) == ISTLE_OK);
    CHECK(stops(context, "(loop () (again))", ISTLE_LIMIT_STEPS));
    CHECK(works(other, "(loop (i 0) (if (= i 1000) i (again (+ i 1))))"));
    istle_context_destroy(other);
    istle_context_destroy(context);
}

/* --- What a context reaches --- */

struct names {
    istle_context *without; /* where the names must not be, or NULL to count them */
    size_t count;
};

static void find_name(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    struct names *names = data;
    istle_value value;
    if (names->without == NULL ||
        (istle_global_get(names->without, name->name, &value) != ISTLE_OK &&
         strstr(istle_fault_message(names->without), "is a macro") == NULL)) {
        names->count++;
    }
}

/*
 * With only the libraries that calculate, no name reaches files, networks, processes, the clock or
 * randomness: none of those that the other libraries define is there.
 */
static void test_sandbox(void) {
    static istle_init *const reaching[] = {
        istle_event_loop_init,       istle_clock_init,        istle_files_init,
        istle_networking_init,       istle_system_init,       istle_randomness_init,
        istle_standard_streams_init, istle_cryptography_init, istle_sqlite_init};
    static const char *const missing[] = {
        "(read-file \"/etc/hosts\")",
        "(networking/connect \"localhost\" 80)",
        "(run-process [\"ls\"])",
        "(clock/current-time)",
        "(randomness/buffer 8)",
        "(system/environment-variable \"HOME\")",
        "(standard-streams/print 1)",
        "(clock/sleep 1)",
        "(cryptography/hash-password \"x\")",
        "(sqlite/open-database :memory)",
    };
    istle_context *sandbox = create();
    struct names inside = {NULL, 0};
    CHECK(istle_global_names(sandbox, find_name, &inside) == ISTLE_OK);
    struct names special = {sandbox, 0}; /* the special forms, which are names without a value */
    CHECK(istle_global_names(sandbox, find_name, &special) == ISTLE_OK);
    for (size_t i = 0; i < sizeof reaching / sizeof reaching[0]; i++) {
        istle_context *context = create();
        if (reaching[i] != istle_event_loop_init) {
            CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
        }
        CHECK(istle_library_load(context, reaching[i]) == ISTLE_OK);
        struct names all = {NULL, 0};
        struct names outside = {sandbox, 0};
        CHECK(istle_global_names(context, find_name, &all) == ISTLE_OK);
        CHECK(istle_global_names(context, find_name, &outside) == ISTLE_OK);
        CHECK(outside.count - special.count == all.count - inside.count);
        CHECK(outside.count > special.count || reaching[i] == istle_event_loop_init);
        istle_context_destroy(context);
    }
    for (size_t i = 0; i < sizeof missing / sizeof missing[0]; i++) {
        CHECK(evaluate(sandbox, missing[i]) == ISTLE_FAULT);
    }
    CHECK(evaluate(sandbox, "(use files)") == ISTLE_FAULT);
    CHECK(strstr(istle_fault_message(sandbox), "there is no library files") != NULL);
    CHECK(evaluate(sandbox, "(use \"module\" name)") == ISTLE_FAULT);
    CHECK(strstr(istle_fault_message(sandbox), "no module reader") != NULL);
    CHECK(works(sandbox, "(json/of (map (function (x) (* x x)) [1 2 3]))"));
    istle_context_destroy(sandbox);
}

int main(void) {
    RUN(test_steps);
    RUN(test_count_of_steps);
    RUN(test_memory);
    RUN(test_memory_given_back);
    RUN(test_large_requests);
    RUN(test_shared_values);
    RUN(test_text_for_the_owner);
    RUN(test_time);
    RUN(test_time_of_run);
    RUN(test_nesting);
    RUN(test_supervised);
    RUN(test_libraries);
    RUN(test_setting);
    RUN(test_sandbox);
    return test_report("limits");
}
