#include "istle.h"
#include "test.h"
#include "use.h"

#include <locale.h>
#include <stdlib.h>
#include <string.h>

/* Covers libraries/json/: what RFC 8259 accepts and refuses, faults, limits and large documents. */

istle_init istle_prelude_init;
istle_init istle_json_init;
istle_init istle_text_init;

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = istle_fault_message(context);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "%s\n  got: %.500s\n", source, actual);
    }
    istle_scope_close(context, scope);
    return same;
}

static istle_context *create_context(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_json_init, "json") == ISTLE_OK);
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    return context;
}

/* Parses JSON given in C, and compares its value, as text, or the message of its error. */
static bool parses(istle_context *context, const char *json, size_t length, const char *expected) {
    istle_scope scope = istle_scope_open(context);
    CHECK(istle_global_define(context, "document", istle_buffer(context, json, length)) ==
          ISTLE_OK);
    istle_value result;
    const char *actual = "a fault";
    size_t actual_length;
    if (istle_evaluate(context, "t", "(json/parse document)", 21, &result) == ISTLE_OK) {
        if (istle_type_of(result) == ISTLE_ERROR) {
            istle_value data;
            istle_value key;
            CHECK(istle_error_data(context, result, &data) == ISTLE_OK &&
                  istle_keyword(context, "message", &key) == ISTLE_OK &&
                  istle_table_get(context, data, key, &result) == ISTLE_OK);
        } else {
            result = istle_to_text(context, result);
        }
        istle_get_string(context, result, &actual, &actual_length);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "%.*s\n  got: %.500s\n", (int)(length > 200 ? 200 : length), json, actual);
    }
    istle_scope_close(context, scope);
    return same;
}

#define PARSES(context, json, expected) parses(context, json, sizeof json - 1, expected)

/* Without the prelude too, as the library needs nothing else. */
static void test_alone(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(load_and_use(context, istle_json_init, "json") == ISTLE_OK);
    CHECK(gives(context, "(json/of (json/parse \"[1, {\\\"a\\\": null}]\"))",
                "\"[1,{\\\"a\\\":null}]\""));
    istle_context_destroy(context);
}

/* What RFC 8259 accepts, including the edges of its grammar. */
static void test_accepted(void) {
    istle_context *context = create_context();
    CHECK(PARSES(context, "null", "nil"));
    CHECK(PARSES(context, " [ ] ", "[]"));
    CHECK(PARSES(context, "{ }", "(table)"));
    CHECK(PARSES(context, "[[[[]]]]", "[[[[]]]]"));
    CHECK(PARSES(context, "[-0, 0.0, -0.0, 1E+2, 1e-2, 1.5E2]", "[0 0.0 -0.0 100.0 0.01 150.0]"));
    CHECK(PARSES(context, "[-9223372036854775808]", "[-9223372036854775808]"));
    CHECK(PARSES(context, "[1e-400]", "[0.0]"));
    CHECK(PARSES(context, "[\"\"]", "[\"\"]"));
    CHECK(gives(context, "(= (json/parse \"[\\\"\\\\u0000\\\"]\") [(string (buffer 0))])", "true"));
    CHECK(PARSES(context, "[\"\\u0041\\u00e9\\u20AC\\uD834\\uDD1E\"]",
                 "[\"A\xC3\xA9\xE2\x82\xAC\xF0\x9D\x84\x9E\"]"));
    CHECK(gives(context,
                "(= (json/parse \"\\\"\\\\b\\\\f\\\\n\\\\r\\\\t\\\\/\\\\\\\\\\\\\\\"\\\"\")"
                "   (string (buffer 8 12 10 13 9 47 92 34)))",
                "true"));
    CHECK(PARSES(context, "[\"\xF4\x8F\xBF\xBF\"]", "[\"\xF4\x8F\xBF\xBF\"]"));
    CHECK(
        gives(context,
              "(= (json/parse \"{\\\"\\\":1,\\\"a b\\\":[true]}\") (table \"\" 1 \"a b\" [true]))",
              "true"));
    istle_context_destroy(context);
}

/* What RFC 8259 refuses: each one is an error, never a fault or a crash. */
static void test_refused(void) {
    istle_context *context = create_context();
    CHECK(PARSES(context, "", "expected a value"));
    CHECK(PARSES(context, "   ", "expected a value"));
    CHECK(PARSES(context, "[", "expected a value"));
    CHECK(PARSES(context, "{", "expected a string as the key"));
    CHECK(PARSES(context, "{\"a\":1,}", "expected a string as the key"));
    CHECK(PARSES(context, "{\"a\"}", "expected : after the key"));
    /* With values read already, which nothing takes: at the end of the test, none is left. */
    CHECK(PARSES(context, "[\"b\",{\"a\":[\"c\"],\"d\" 1}]", "expected : after the key"));
    CHECK(PARSES(context, "{\"a\":\"b\",\"a\":\"c\",\"a\":}", "expected a value"));
    CHECK(PARSES(context, "{\"a\":[\"b\"]} 1", "expected nothing after the value"));
    CHECK(PARSES(context, "{\"a\":}", "expected a value"));
    CHECK(PARSES(context, "{'a(quote :1})", "expected a string as the key"));
    CHECK(PARSES(context, "[1 2]", "expected , or ] in an array"));
    CHECK(PARSES(context, "{\"a\":1 \"b\":2}", "expected , or } in an object"));
    CHECK(PARSES(context, "[1,,2]", "expected a value"));
    CHECK(PARSES(context, "[True]", "expected a value"));
    CHECK(PARSES(context, "[NaN]", "expected a value"));
    CHECK(PARSES(context, "[Infinity]", "expected a value"));
    CHECK(PARSES(context, "[.5]", "expected a value"));
    CHECK(PARSES(context, "[0x10]", "expected , or ] in an array"));
    CHECK(PARSES(context, "[-01]", "a number cannot start with 0"));
    CHECK(PARSES(context, "[1.e3]", "expected a digit"));
    CHECK(PARSES(context, "[1e]", "expected a digit"));
    CHECK(PARSES(context, "[1e+]", "expected a digit"));
    CHECK(PARSES(context, "[- 1]", "expected a digit"));
    CHECK(PARSES(context, "[\"\\u12\"]", "expected four hexadecimal digits after \\u"));
    CHECK(
        PARSES(context, "[\"\\uD834\\u0041\"]", "the first half of a surrogate pair comes alone"));
    CHECK(PARSES(context, "[\"\\uD834x\"]", "the first half of a surrogate pair comes alone"));
    CHECK(PARSES(context, "[\"\\", "the string has no end"));
    CHECK(PARSES(context, "[\"a\nb\"]", "a control character must be escaped in a string"));
    CHECK(PARSES(context, "[\"\x7F\"]", "[\"\x7F\"]"));           /* DEL needs no escape */
    CHECK(PARSES(context, "\xEF\xBB\xBF[]", "expected a value")); /* no byte order mark */
    CHECK(PARSES(context, "[1]\0", "expected nothing after the value"));
    CHECK(PARSES(context, "[\"\xC0\xAF\"]", "the text is not valid UTF-8"));         /* overlong */
    CHECK(PARSES(context, "[\"\xED\xA0\x80\"]", "the text is not valid UTF-8"));     /* surrogate */
    CHECK(PARSES(context, "[\"\xF4\x90\x80\x80\"]", "the text is not valid UTF-8")); /* too high */
    CHECK(PARSES(context, "[\"\xE2\x82\"]", "the text is not valid UTF-8"));         /* cut */
    CHECK(PARSES(context, "[\"\xE2\x82", "the text is not valid UTF-8"));
    CHECK(PARSES(context, "[18446744073709551616]", "the number does not fit in 64 bits"));
    CHECK(PARSES(context, "[-1e309]", "the number does not fit in a float"));
    istle_context_destroy(context);
}

/* Nesting stops at 512 levels, however deep the text goes. */
static void test_depth(void) {
    istle_context *context = create_context();
    enum { DEEP = 100000 };
    char *json = malloc(2 * DEEP);
    memset(json, '[', DEEP);
    memset(json + DEEP, ']', DEEP);
    CHECK(parses(context, json, 2 * DEEP, "arrays and objects nest deeper than 512 levels"));
    char *limit = malloc(2 * 512 + 1); /* 512 levels are fine, and read as they are written */
    memcpy(limit, json + DEEP - 512, 2 * 512);
    limit[2 * 512] = '\0';
    CHECK(parses(context, limit, 2 * 512, limit));
    free(limit);
    memset(json, '{', DEEP); /* an object where a key belongs */
    CHECK(parses(context, json, 2 * DEEP, "expected a string as the key"));
    free(json);

    /* Writing a value nested 100,000 levels deep is a fault. */
    istle_scope scope = istle_scope_open(context);
    istle_value value = istle_vector(context, 0, NULL);
    for (int i = 0; i < DEEP; i++) {
        value = istle_vector(context, 1, &value);
    }
    CHECK(istle_global_define(context, "deep", value) == ISTLE_OK);
    istle_scope_close(context, scope);
    CHECK(gives(context, "(json/of deep)",
                "t:1:1: json/of: arrays and objects nest deeper than 512 levels"));
    CHECK(gives(
        context,
        "(define nest (function (value count) (if (= count 0) value (nest [value] (- count 1)))))"
        "(= (json/parse (json/of (nest [] 511))) (nest [] 511))",
        "true"));
    CHECK(gives(context, "(json/of (nest [] 512))",
                "t:1:1: json/of: arrays and objects nest deeper than 512 levels"));
    istle_context_destroy(context);
}

static void test_writing(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(json/of (table \"b\" 1 \"a\" 2 \"ab\" 3 \"\" 4 :B 5))",
                "\"{\\\"\\\":4,\\\"B\\\":5,\\\"a\\\":2,\\\"ab\\\":3,\\\"b\\\":1}\""));
    CHECK(gives(context, "(json/of (string (buffer 1 31 127)))",
                "\"\\\"\\\\u0001\\\\u001f\x7F\\\"\""));
    CHECK(gives(context, "(json/of [0.1 -0.0 1e300 123456789012345680000.0 0.0001 0.00001])",
                "\"[0.1,-0.0,1e300,1.2345678901234568e20,0.0001,1e-5]\""));
    CHECK(gives(context, "(json/of -9223372036854775808)", "\"-9223372036854775808\""));
    CHECK(gives(context, "(json/of (table :a 1 \"a\" 2))",
                "t:1:1: json/of: the key \"a\" is both a keyword and a string"));
    CHECK(gives(
        context, "(json/of (table 1 2))",
        "t:1:1: json/of: cannot write an integer as a key; keys must be strings or keywords"));
    CHECK(
        gives(context, "(json/of (table (quote a) 2))",
              "t:1:1: json/of: cannot write a symbol as a key; keys must be strings or keywords"));
    CHECK(gives(context, "(json/of (buffer \"a\"))",
                "t:1:1: json/of: cannot write a buffer as JSON"));
    CHECK(gives(context, "(json/of [(quote a)])", "t:1:1: json/of: cannot write a symbol as JSON"));
    CHECK(gives(context, "(json/of (cell 1))", "t:1:1: json/of: cannot write a cell as JSON"));
    CHECK(gives(context, "(json/of (channel))", "t:1:1: json/of: cannot write a channel as JSON"));
    CHECK(gives(context, "(json/of (error :e \"m\"))",
                "t:1:1: json/of: cannot write an error as JSON"));
    CHECK(gives(context, "(json/of)", "t:1:1: json/of: expected one value"));
    CHECK(gives(context, "(json/of 1 2)", "t:1:1: json/of: expected one value"));
    CHECK(gives(context, "(json/parse 1)", "t:1:1: json/parse: expected a string or a buffer"));
    CHECK(gives(context, "(json/parse \"1\" \"2\")",
                "t:1:1: json/parse: expected a string or a buffer"));
    istle_context_destroy(context);
}

/* Every float reads back as the same float, and every integer as the same integer. */
static void test_numbers_back(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define same? (function (number) (= (json/parse (json/of number)) number)))"
                "(and (same? 0.1) (same? 5e-324) (same? 1.7976931348623157e308) (same? -2.5)"
                "     (same? 1.0) (same? 9223372036854775807) (same? -9223372036854775808))",
                "true"));
    istle_context_destroy(context);
}

/* A locale with a decimal comma does not change how floats are read or written. */
static void test_any_locale(void) {
    static const char *const locales[] = {"de_DE.UTF-8", "pt_BR.UTF-8", "fr_FR.UTF-8"};
    const char *chosen = NULL;
    for (size_t i = 0; i < sizeof locales / sizeof locales[0] && chosen == NULL; i++) {
        chosen = setlocale(LC_NUMERIC, locales[i]);
    }
    istle_context *context = create_context();
    CHECK(gives(context, "(json/parse \"1.25\")", "1.25"));
    CHECK(gives(context, "(json/of 1.25)", "\"1.25\""));
    istle_context_destroy(context);
    setlocale(LC_NUMERIC, "C");
}

/* Reads JSON made in C, or gives NULL and shows why. The value lives in the scope of the caller. */
static istle_value read_json(istle_context *context, const char *json, size_t length) {
    istle_value result;
    if (istle_global_define(context, "document", istle_buffer(context, json, length)) != ISTLE_OK ||
        istle_evaluate(context, "t", "(json/parse document)", 21, &result) != ISTLE_OK ||
        istle_type_of(result) == ISTLE_ERROR) {
        fprintf(stderr, "cannot read: %.*s\n", (int)(length > 200 ? 200 : length), json);
        return NULL;
    }
    return result;
}

/* The scan looks at eight bytes at a time, so what ends it is tried at each place of them. */
static void test_every_place(void) {
    static const struct {
        const char *json;
        const char *text;
    } pieces[] = {
        {"\\\"", "\""},
        {"\\\\", "\\"},
        {"\\n", "\n"},
        {"\\u0001", "\x01"},
        {" ", " "},
        {"!", "!"},
        {"#", "#"},
        {"[", "["},
        {"]", "]"},
        {"\x7F", "\x7F"},
        {"", ""},
        {"\xC3\xA9", "\xC3\xA9"},
        {"\xF0\x9D\x84\x9E", "\xF0\x9D\x84\x9E"},
    };
    istle_context *context = create_context();
    bool same = true;
    for (size_t i = 0; i < sizeof pieces / sizeof pieces[0]; i++) {
        for (int before = 0; before < 20; before++) {
            for (int after = 0; after < 10; after++) {
                static const char filler[] = "abcdefghijklmnopqrst";
                istle_scope scope = istle_scope_open(context);
                char json[80];
                char text[80];
                int json_length = snprintf(json, sizeof json, "\"%.*s%s%.*s\"", before, filler,
                                           pieces[i].json, after, filler);
                int text_length = snprintf(text, sizeof text, "%.*s%s%.*s", before, filler,
                                           pieces[i].text, after, filler);
                istle_value value = read_json(context, json, (size_t)json_length);
                istle_value back = NULL;
                const char *bytes = "";
                size_t length = 0;
                same = same && value != NULL &&
                       istle_get_string(context, value, &bytes, &length) == ISTLE_OK &&
                       length == (size_t)text_length && memcmp(bytes, text, length) == 0;
                same = same && istle_global_define(context, "value", value) == ISTLE_OK &&
                       istle_evaluate(context, "t", "(json/of value)", 15, &back) == ISTLE_OK &&
                       istle_get_string(context, back, &bytes, &length) == ISTLE_OK &&
                       length == (size_t)json_length && memcmp(bytes, json, length) == 0;
                istle_scope_close(context, scope);
            }
        }
    }
    CHECK(same);

    /* The position of what is not valid is exact at each place too. */
    for (int before = 0; before < 20; before++) {
        char source[160];
        char expected[80];
        snprintf(source, sizeof source,
                 "(get (get (error-data (json/parse (string \"\\\"%.*s\" (string (buffer 10)) "
                 "\"b\\\"\"))) :context) :position)",
                 before, "aaaaaaaaaaaaaaaaaaaaaaaa");
        snprintf(expected, sizeof expected, "%d", before + 1);
        CHECK(gives(context, source, expected));
    }
    istle_context_destroy(context);
}

/* The short way to read a number and the long one meet at 18 digits, and at 2^53 in floats. */
static void test_edges_of_numbers(void) {
    istle_context *context = create_context();
    CHECK(PARSES(context, "[999999999999999999, -999999999999999999]",
                 "[999999999999999999 -999999999999999999]"));
    CHECK(PARSES(context, "[1000000000000000000, -1000000000000000000]",
                 "[1000000000000000000 -1000000000000000000]"));
    CHECK(PARSES(context, "[9223372036854775807]", "[9223372036854775807]"));
    CHECK(PARSES(context, "[9223372036854775808]", "the number does not fit in 64 bits"));
    CHECK(PARSES(context, "[-9223372036854775809]", "the number does not fit in 64 bits"));
    CHECK(
        PARSES(context, "[100000000000000000000000000000]", "the number does not fit in 64 bits"));
    CHECK(PARSES(context, "[18446744073709551617.0]", "[1.8446744073709552e19]"));
    CHECK(PARSES(context, "[0.000000000000000000000000000001]", "[1e-30]"));
    CHECK(PARSES(context, "-0.0", "-0.0"));
    CHECK(PARSES(context, "7", "7"));
    CHECK(PARSES(context, "7.5", "7.5"));

    static const char *const floats[] = {
        "9007199254740991.0",
        "9007199254740992.0",
        "9007199254740993.0",
        "900719925474099.3",
        "0.9007199254740993",
        "0.30000000000000004",
        "0.12345678901234567",
        "0.123456789012345678",
        "0.1234567890123456789",
        "123456789012345678.5",
        "1.7976931348623157",
        "179769313486231570.0",
        "8.5e15",
        "2.2250738585072011e-308",
        "4.35",
        "0.000001",
    };
    for (size_t i = 0; i < sizeof floats / sizeof floats[0]; i++) {
        istle_scope scope = istle_scope_open(context);
        istle_value value = read_json(context, floats[i], strlen(floats[i]));
        double number = 0;
        CHECK(value != NULL && istle_get_float(context, value, &number) == ISTLE_OK &&
              number == strtod(floats[i], NULL));
        istle_scope_close(context, scope);
    }
    istle_context_destroy(context);
}

/* Keys that repeat share a string, and those that would take its place still read as themselves. */
static void test_repeated_keys(void) {
    istle_context *context = create_context();
    CHECK(PARSES(context, "{\"a\":1,\"a\":2}", "(table \"a\" 2)"));
    CHECK(PARSES(context, "{\"a\":1,\"\\u0061\":2}", "(table \"a\" 2)"));
    CHECK(PARSES(context, "[{\"\":1},{\"\":2}]", "[(table \"\" 1) (table \"\" 2)]"));
    /* The same length and ends, so the same place among the known ones. */
    CHECK(PARSES(context, "[{\"axb\":1},{\"ayb\":2},{\"axb\":3},{\"ayb\":4}]",
                 "[(table \"axb\" 1) (table \"ayb\" 2) (table \"axb\" 3) (table \"ayb\" 4)]"));
    CHECK(PARSES(context, "[{\"a1234567b\":1},{\"a1234568b\":2}]",
                 "[(table \"a1234567b\" 1) (table \"a1234568b\" 2)]"));
    CHECK(PARSES(context, "[{\"key\":\"key\"},{\"key\":{\"key\":[\"key\"]}}]",
                 "[(table \"key\" \"key\") (table \"key\" (table \"key\" [\"key\"]))]"));
    CHECK(gives(context,
                "(define shaped (function (i) (table (string \"key \" (text/of (remainder i 100)))"
                "  i \"same\" (string \"key \" (text/of i)))))"
                "(define shapes (loop (all [] i 0) (if (= i 1000) all"
                "  (again (append all (shaped i)) (+ i 1)))))"
                "(= (json/parse (json/of shapes)) shapes)",
                "true"));
    istle_context_destroy(context);
}

/* Elements and pairs that go beyond the memory they start in, inside others that did not end. */
static void test_growing(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define wide (function (count) (loop (value (table) i 0) (if (= i count) value"
                "  (again (put value (text/of i) [i (text/of i)]) (+ i 1))))))"
                "(define nested (function (depth) (if (= depth 0) (wide 40)"
                "  (put (put (wide depth) \"5x\" (nested (- depth 1))) \"zz\" [(wide 3) depth]))))"
                "(define value (nested 24))"
                "(define text (json/of value))"
                "(list (= (json/parse text) value) (= (json/of (json/parse text)) text))",
                "(true true)"));
    for (int count = 0; count < 70; count++) { /* sorted in both ways, and read back */
        char source[200];
        snprintf(source, sizeof source,
                 "(let (value (wide %d)) (and (= (json/parse (json/of value)) value)"
                 "  (= (json/of [value [] value]) (json/of (list value (list) value)))))",
                 count);
        CHECK(gives(context, source, "true"));
    }
    CHECK(gives(context, "(json/of (table \"b\" 1 \"aaaaaaaab\" 2 \"aaaaaaaa\" 3 \"aaaaaaaaa\" 4))",
                "\"{\\\"aaaaaaaa\\\":3,\\\"aaaaaaaaa\\\":4,\\\"aaaaaaaab\\\":2,\\\"b\\\":1}\""));
    CHECK(gives(context, "(json/of (table (string \"a\" (string (buffer 0))) 1 \"a\" 2))",
                "\"{\\\"a\\\":2,\\\"a\\\\u0000\\\":1}\""));
    /* Errors and faults with much in progress. */
    CHECK(gives(context, "(error? (json/parse (text/slice text 0 (- (length text) 1))))", "true"));
    CHECK(gives(context, "(json/of (put value \"zzz\" (quote a)))",
                "t:1:1: json/of: cannot write a symbol as JSON"));
    CHECK(gives(context, "(json/of (put value \"zzz\" (table 1 2)))",
                "t:1:1: json/of: cannot write an integer as a key; keys must be strings or "
                "keywords"));
    istle_context_destroy(context);
}

/* Documents that go beyond a limit, which stops them without losing the context. */
static void test_limits(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define many (loop (all [] i 0) (if (= i 20000) all"
                "  (again (append all (table \"id\" i \"name\" (text/of i))) (+ i 1)))))"
                "(define text (json/of many)) (length many)",
                "20000"));
    static const char *const sources[] = {"(json/parse text)", "(json/of many)"};
    for (size_t i = 0; i < 2; i++) {
        istle_limit reached;
        CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 10000) == ISTLE_OK);
        CHECK(gives(context, sources[i], "t:1:1: the limit of steps was reached"));
        CHECK(istle_limit_reached(context, &reached) && reached == ISTLE_LIMIT_STEPS);
        CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 0) == ISTLE_OK);
    }
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 9 * 1024 * 1024) == ISTLE_OK);
    CHECK(gives(context, "(length (json/parse text))", "t:1:9: the limit of memory was reached"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 0) == ISTLE_OK);
    CHECK(gives(context, "(= (json/parse text) many)", "true"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_alone);
    RUN(test_accepted);
    RUN(test_refused);
    RUN(test_depth);
    RUN(test_writing);
    RUN(test_numbers_back);
    RUN(test_any_locale);
    RUN(test_every_place);
    RUN(test_edges_of_numbers);
    RUN(test_repeated_keys);
    RUN(test_growing);
    RUN(test_limits);
    return test_report("json");
}
