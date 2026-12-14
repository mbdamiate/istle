#include "istle.h"
#include "test.h"

#include <string.h>

/* The randomness plugin. No check can fail by chance more than once in 2^60 runs or so. */

istle_init istle_randomness_init;

static istle_context *start(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_randomness_init) == ISTLE_OK);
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
        int64_t number = integer(context, "(random-integer -2 4)");
        CHECK(number >= -2 && number < 4);
        if (number >= -2 && number < 4) {
            counts[number + 2]++;
        }
    }
    for (int i = 0; i < 6; i++) { /* about 1000 each, give or take 29 */
        CHECK(counts[i] > 700 && counts[i] < 1300);
    }
    CHECK(integer(context, "(random-integer 7 8)") == 7);
    istle_context_destroy(context);
}

static void test_large_ranges(void) {
    istle_context *context = start();
    static const char all[] = "(random-integer -9223372036854775808 9223372036854775807)";
    int negative = 0;
    int large = 0; /* far from zero */
    for (int i = 0; i < 1000; i++) {
        int64_t number = integer(context, all);
        negative += number < 0 ? 1 : 0;
        large += number > INT64_MAX / 2 || number < INT64_MIN / 2 ? 1 : 0;
    }
    CHECK(negative > 300 && negative < 700);
    CHECK(large > 300 && large < 700);
    CHECK(integer(context, "(random-integer 9223372036854775806 9223372036854775807)") ==
          INT64_MAX - 1);
    CHECK(integer(context, "(random-integer -9223372036854775808 -9223372036854775807)") ==
          INT64_MIN);

    /* Three quarters of 2^64. Without leaving numbers out, the first third would get half. */
    int first_third = 0;
    for (int i = 0; i < 6000; i++) {
        int64_t number =
            integer(context, "(random-integer -9223372036854775808 4611686018427387904)");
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
        CHECK(evaluate(context, "(random-float)", &result) &&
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
    CHECK(evaluate(context, "(random-buffer 1000)", &buffer) &&
          istle_get_buffer(context, buffer, &bytes, &length) == ISTLE_OK);
    CHECK(length == 1000);
    static const char zeros[40] = {0};
    for (size_t i = 0; i + sizeof zeros <= length; i += sizeof zeros) {
        CHECK(memcmp(bytes + i, zeros, sizeof zeros) != 0);
    }

    istle_value result;
    bool yes = false;
    CHECK(evaluate(context, "(= (random-buffer 16) (random-buffer 16))", &result) &&
          istle_get_boolean(context, result, &yes) == ISTLE_OK && !yes);
    CHECK(evaluate(context, "(= (random-buffer 0) (buffer))", &result) &&
          istle_get_boolean(context, result, &yes) == ISTLE_OK && yes);
    istle_context_destroy(context);
}

static void test_faults(void) {
    istle_context *context = start();
    static const char types[] =
        "t:1:1: random-integer: expected two integers, the start and the end";
    CHECK(faults(context, "(random-integer 10)", types));
    CHECK(faults(context, "(random-integer 0 1.5)", types));
    CHECK(faults(context, "(random-integer 0 1 2)", types));
    static const char order[] = "t:1:1: random-integer: expected an end after the start";
    CHECK(faults(context, "(random-integer 3 3)", order));
    CHECK(faults(context, "(random-integer 3 -3)", order));
    CHECK(faults(context, "(random-float 1)", "t:1:1: random-float: expected no arguments"));
    static const char size[] = "t:1:1: random-buffer: expected the number of bytes, zero or more";
    CHECK(faults(context, "(random-buffer)", size));
    CHECK(faults(context, "(random-buffer -1)", size));
    CHECK(faults(context, "(random-buffer 1.0)", size));
    CHECK(faults(context, "(random-buffer 1 2)", size));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_small_ranges);
    RUN(test_large_ranges);
    RUN(test_floats);
    RUN(test_buffers);
    RUN(test_faults);
    return test_report("randomness");
}
