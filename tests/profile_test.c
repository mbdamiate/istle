#include "internal.h"
#include "test.h"

#include <stdlib.h>

/*
 * Covers core/profile.c (ADR-086). What istle profile does with the samples is in tests/profile.sh.
 * The tree walker takes none, so with it these tests only look at the end of a profile.
 */

static struct {
    size_t samples;
    size_t of_time;
    uint64_t bytes;
    size_t most_calls;
    bool found; /* a sample of time inside work, called at line 3 */
} seen;

static void take(void *data, const istle_profile_call *calls, size_t count, bool is_time,
                 uint64_t bytes) {
    seen.samples++;
    seen.of_time += is_time;
    seen.bytes += bytes;
    seen.most_calls = count > seen.most_calls ? count : seen.most_calls;
    CHECK(count > 0);
    for (size_t i = 1; i < count && is_time; i++) {
        const istle_profile_call *inner = &calls[i - 1];
        if (inner->name != NULL && strcmp(inner->name, "work") == 0 && inner->line == 1 &&
            inner->start == 1 && strcmp(inner->source, "t") == 0 && calls[i].name == NULL &&
            calls[i].line == 3) {
            seen.found = true;
        }
    }
    if (data != NULL) {
        istle_profile_ask(data);
    }
}

static bool has_machine(void) {
    const char *evaluator = getenv("ISTLE_EVALUATOR");
    return evaluator == NULL || strcmp(evaluator, "tree") != 0;
}

static bool runs(istle_context *context, const char *source) {
    return istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK;
}

static void test_time(void) {
    istle_context *context = istle_context_create(NULL);
    memset(&seen, 0, sizeof seen);
    istle_profile_start(context, take, context);
    istle_profile_ask(context);
    CHECK(runs(context,
               "(define work (function (n) (if (= n 0) 0 (work (- n 1)))))\n\n(+ 1 (work 9))"));
    CHECK(!has_machine() || (seen.of_time > 9 && seen.found));
    istle_profile_stop(context);
    size_t before = seen.samples;
    CHECK(runs(context, "(work 9)"));
    CHECK(seen.samples == before);
    istle_context_destroy(context);
}

static void test_memory(void) {
    istle_context *context = istle_context_create(NULL);
    memset(&seen, 0, sizeof seen);
    CHECK(istle_profile_allocated(context) == 0);
    istle_profile_start(context, take, NULL);
    CHECK(istle_profile_allocated(context) == 0);
    CHECK(runs(context,
               "(loop (i 0 items []) (if (= i 100000) nil (again (+ i 1) (append items i))))"));
    uint64_t allocated = istle_profile_allocated(context);
    CHECK(seen.of_time == 0);
    CHECK(allocated > 1000000);
    CHECK(!has_machine() || (seen.samples > 10 && seen.bytes <= allocated &&
                             allocated - seen.bytes <= UINT64_C(65536) + 1024));
    istle_context_destroy(context); /* which ends the profile */
}

static void test_many_calls(void) {
    istle_context *context = istle_context_create(NULL);
    memset(&seen, 0, sizeof seen);
    istle_profile_start(context, take, context);
    istle_profile_ask(context);
    CHECK(runs(context,
               "(define deep (function (n) (if (= n 0) 0 (+ 1 (deep (- n 1)))))) (deep 2000)"));
    CHECK(!has_machine() || seen.most_calls == 512);
    istle_profile_start(context, take, NULL); /* takes the place of the one before */
    CHECK(istle_profile_allocated(context) == 0);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_time);
    RUN(test_memory);
    RUN(test_many_calls);
    return test_report("profile");
}
