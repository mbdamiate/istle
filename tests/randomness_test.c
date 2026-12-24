#include "istle.h"
#include "test.h"
#include "use.h"

#include <string.h>

/* The randomness library. No check can fail by chance more than once in 2^60 runs or so. */

istle_init istle_randomness_init;

static istle_context *start(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(load_and_use(context, istle_randomness_init, "randomness") == ISTLE_OK);
    return context;
}

static bool evaluate(istle_context *context, const char *source, istle_value *result) {
    if (istle_evaluate(context, "t", source, strlen(source), result) != ISTLE_OK) {
        fprintf(stderr, "got: %s\n", istle_fault_message(context));
        return false;
    }
    return true;
}

static bool faults(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    istle_status status = istle_evaluate(context, "t", source, strlen(source), &result);
    return status == ISTLE_FAULT && strcmp(istle_fault_message(context), expected) == 0;
}

static int64_t integer(istle_context *context, const char *source) {
    istle_value result;
    int64_t number = 0;
    istle_scope scope = istle_scope_open(context);
    CHECK(evaluate(context, source, &result) &&
          istle_get_integer(context, result, &number) == ISTLE_OK);
    istle_scope_close(context, scope);
    return number;
}

static void test_small_ranges(void) {
    istle_context *context = start();
    int counts[6] = {0};
    for (int i = 0; i < 6000; i++) {
        int64_t number = integer(context, "(randomness/integer -2 4)");
        CHECK(number >= -2 && number < 4);
        if (number >= -2 && number < 4) {
            counts[number + 2]++;
        }
    }
    for (int i = 0; i < 6; i++) { /* about 1000 each, give or take 29 */
        CHECK(counts[i] > 700 && counts[i] < 1300);
    }
    CHECK(integer(context, "(randomness/integer 7 8)") == 7);
    istle_context_destroy(context);
}

static void test_large_ranges(void) {
    istle_context *context = start();
    static const char all[] = "(randomness/integer -9223372036854775808 9223372036854775807)";
    int negative = 0;
    int large = 0; /* far from zero */
    for (int i = 0; i < 1000; i++) {
        int64_t number = integer(context, all);
        negative += number < 0 ? 1 : 0;
        large += number > INT64_MAX / 2 || number < INT64_MIN / 2 ? 1 : 0;
    }
    CHECK(negative > 300 && negative < 700);
    CHECK(large > 300 && large < 700);
    CHECK(integer(context, "(randomness/integer 9223372036854775806 9223372036854775807)") ==
          INT64_MAX - 1);
    CHECK(integer(context, "(randomness/integer -9223372036854775808 -9223372036854775807)") ==
          INT64_MIN);

    /* Three quarters of 2^64. Without leaving numbers out, the first third would get half. */
    int first_third = 0;
    for (int i = 0; i < 6000; i++) {
        int64_t number =
            integer(context, "(randomness/integer -9223372036854775808 4611686018427387904)");
        CHECK(number < INT64_C(4611686018427387904));
        first_third += number < -INT64_C(4611686018427387904) ? 1 : 0;
    }
    CHECK(first_third > 1600 && first_third < 2400);
    istle_context_destroy(context);
}

static void test_floats(void) {
    istle_context *context = start();
    int low = 0;
    for (int i = 0; i < 1000; i++) {
        istle_value result;
        double number = -1;
        istle_scope scope = istle_scope_open(context);
        CHECK(evaluate(context, "(randomness/float)", &result) &&
              istle_get_float(context, result, &number) == ISTLE_OK);
        istle_scope_close(context, scope);
        CHECK(number >= 0 && number < 1);
        low += number < 0.5 ? 1 : 0;
    }
    CHECK(low > 300 && low < 700);
    istle_context_destroy(context);
}

static void test_buffers(void) {
    istle_context *context = start();
    /* More than the operating system gives at once. Every part has to be filled. */
    istle_value buffer;
    const char *bytes = NULL;
    size_t length = 0;
    CHECK(evaluate(context, "(randomness/buffer 1000)", &buffer) &&
          istle_get_buffer(context, buffer, &bytes, &length) == ISTLE_OK);
    CHECK(length == 1000);
    static const char zeros[40] = {0};
    for (size_t i = 0; i + sizeof zeros <= length; i += sizeof zeros) {
        CHECK(memcmp(bytes + i, zeros, sizeof zeros) != 0);
    }

    istle_value result;
    bool yes = false;
    CHECK(evaluate(context, "(= (randomness/buffer 16) (randomness/buffer 16))", &result) &&
          istle_get_boolean(context, result, &yes) == ISTLE_OK && !yes);
    CHECK(evaluate(context, "(= (randomness/buffer 0) (buffer))", &result) &&
          istle_get_boolean(context, result, &yes) == ISTLE_OK && yes);
    istle_context_destroy(context);
}

/* Evaluates the source and compares the last value, as text. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual = "";
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (evaluate(context, source, &result)) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    istle_scope_close(context, scope);
    return same;
}

/* A seed gives the same values everywhere and always (ADR-036), as xoshiro256** gives them. */
static void test_generators(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(let (g (randomness/generator 42))"
                "  [(randomness/integer 0 100 g) (randomness/integer 0 100 g) (randomness/float g)"
                "   (randomness/buffer 10 g)"
                "   (randomness/integer -9223372036854775808 9223372036854775807 g)])",
                "[42 2 0.6800434110281394 (buffer 161 96 179 3 71 173 184 236 100 94)"
                " 4975814793210974776]"));
    CHECK(gives(context,
                "[(randomness/buffer 3 (randomness/generator 0)) (randomness/buffer 3 "
                "(randomness/generator -1))]",
                "[(buffer 180 242 117) (buffer 8 173 126)]"));
    CHECK(gives(context, "(randomness/generator 1)", "<random-generator>"));
    CHECK(gives(context, "(= (randomness/generator 1) (randomness/generator 1))", "false"));
    CHECK(gives(context, "(randomness/buffer 0 (randomness/generator 1))", "(buffer)"));
    istle_context_destroy(context);
}

static void test_shuffle(void) {
    istle_context *context = start();
    CHECK(gives(context, "(randomness/shuffle [1 2 3 4 5 6 7 8] (randomness/generator 1))",
                "[8 1 2 5 4 3 7 6]"));
    CHECK(gives(context, "(randomness/shuffle (quote (a b c d)) (randomness/generator 1))",
                "(c a d b)"));
    CHECK(gives(context,
                "[(randomness/shuffle []) (randomness/shuffle ()) (randomness/shuffle [1]) "
                "(randomness/shuffle (quote (1)))]",
                "[[] () [1] (1)]"));

    /* Each of the six orders of three elements comes up about as often as the others. */
    static const char *const orders[] = {"[1 2 3]", "[1 3 2]", "[2 1 3]",
                                         "[2 3 1]", "[3 1 2]", "[3 2 1]"};
    int counts[6] = {0};
    for (int i = 0; i < 3000; i++) {
        istle_value result;
        const char *text = "";
        size_t length;
        istle_scope scope = istle_scope_open(context);
        CHECK(evaluate(context, "(randomness/shuffle [1 2 3])", &result));
        istle_get_string(context, istle_to_text(context, result), &text, &length);
        for (int j = 0; j < 6; j++) {
            counts[j] += strcmp(text, orders[j]) == 0 ? 1 : 0;
        }
        istle_scope_close(context, scope);
    }
    for (int i = 0; i < 6; i++) { /* about 500 each, give or take 20 */
        CHECK(counts[i] > 300 && counts[i] < 700);
    }
    istle_context_destroy(context);
}

static void test_faults(void) {
    istle_context *context = start();
    static const char types[] =
        "t:1:1: randomness/integer: expected two integers, the start and the "
        "end, and maybe a generator";
    CHECK(faults(context, "(randomness/integer 10)", types));
    CHECK(faults(context, "(randomness/integer 0 1.5)", types));
    CHECK(faults(context, "(randomness/integer 0 1 2)", types));
    CHECK(faults(context, "(randomness/integer 0 1 (randomness/generator 1) 2)", types));
    static const char order[] = "t:1:1: randomness/integer: expected an end after the start";
    CHECK(faults(context, "(randomness/integer 3 3)", order));
    CHECK(faults(context, "(randomness/integer 3 -3 (randomness/generator 1))", order));
    static const char floats[] = "t:1:1: randomness/float: expected no arguments, or a generator";
    CHECK(faults(context, "(randomness/float 1)", floats));
    CHECK(faults(context, "(randomness/float (randomness/generator 1) 1)", floats));
    static const char size[] = "t:1:1: randomness/buffer: expected the number of bytes, zero or "
                               "more, and maybe a generator";
    CHECK(faults(context, "(randomness/buffer)", size));
    CHECK(faults(context, "(randomness/buffer -1)", size));
    CHECK(faults(context, "(randomness/buffer 1.0)", size));
    CHECK(faults(context, "(randomness/buffer 1 2)", size));
    CHECK(faults(context, "(randomness/buffer -1 (randomness/generator 1))", size));
    static const char seed[] = "t:1:1: randomness/generator: expected an integer, the seed";
    CHECK(faults(context, "(randomness/generator)", seed));
    CHECK(faults(context, "(randomness/generator 1.5)", seed));
    CHECK(faults(context, "(randomness/generator 1 2)", seed));
    static const char shuffle[] =
        "t:1:1: randomness/shuffle: expected a list or a vector, and maybe a generator";
    CHECK(faults(context, "(randomness/shuffle)",
                 "t:1:1: randomness/shuffle: expected at least 1 argument, got 0"));
    CHECK(faults(context, "(randomness/shuffle \"abc\")", shuffle));
    CHECK(faults(context, "(randomness/shuffle [1] 2)", shuffle));
    CHECK(faults(context, "(randomness/shuffle [1] (randomness/generator 1) 2)", shuffle));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_small_ranges);
    RUN(test_large_ranges);
    RUN(test_floats);
    RUN(test_buffers);
    RUN(test_generators);
    RUN(test_shuffle);
    RUN(test_faults);
    return test_report("randomness");
}
