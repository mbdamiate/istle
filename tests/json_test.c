#include "istle.h"
#include "test.h"

#include <locale.h>
#include <stdlib.h>
#include <string.h>

/* Covers plugins/json/: what RFC 8259 accepts and refuses, faults, limits and large documents. */

istle_init istle_prelude_init;
istle_init istle_json_init;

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
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_json_init) == ISTLE_OK);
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
    if (istle_evaluate(context, "t", "(parse-json document)", 21, &result) == ISTLE_OK) {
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

/* Without the prelude too, as the plugin needs nothing else. */
static void test_alone(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_json_init) == ISTLE_OK);
    CHECK(gives(context, "(json-of (parse-json \"[1, {\\\"a\\\": null}]\"))",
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
    CHECK(gives(context, "(= (parse-json \"[\\\"\\\\u0000\\\"]\") [(string (buffer 0))])", "true"));
    CHECK(PARSES(context, "[\"\\u0041\\u00e9\\u20AC\\uD834\\uDD1E\"]",
                 "[\"A\xC3\xA9\xE2\x82\xAC\xF0\x9D\x84\x9E\"]"));
    CHECK(gives(context,
                "(= (parse-json \"\\\"\\\\b\\\\f\\\\n\\\\r\\\\t\\\\/\\\\\\\\\\\\\\\"\\\"\")"
                "   (string (buffer 8 12 10 13 9 47 92 34)))",
                "true"));
    CHECK(PARSES(context, "[\"\xF4\x8F\xBF\xBF\"]", "[\"\xF4\x8F\xBF\xBF\"]"));
    CHECK(
        gives(context,
              "(= (parse-json \"{\\\"\\\":1,\\\"a b\\\":[true]}\") (table \"\" 1 \"a b\" [true]))",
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
    CHECK(gives(context, "(json-of deep)",
                "t:1:1: json-of: arrays and objects nest deeper than 512 levels"));
    CHECK(gives(
        context,
        "(define nest (function (value count) (if (= count 0) value (nest [value] (- count 1)))))"
        "(= (parse-json (json-of (nest [] 511))) (nest [] 511))",
        "true"));
    CHECK(gives(context, "(json-of (nest [] 512))",
                "t:1:1: json-of: arrays and objects nest deeper than 512 levels"));
    istle_context_destroy(context);
}

static void test_writing(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(json-of (table \"b\" 1 \"a\" 2 \"ab\" 3 \"\" 4 :B 5))",
                "\"{\\\"\\\":4,\\\"B\\\":5,\\\"a\\\":2,\\\"ab\\\":3,\\\"b\\\":1}\""));
    CHECK(gives(context, "(json-of (string (buffer 1 31 127)))",
                "\"\\\"\\\\u0001\\\\u001f\x7F\\\"\""));
    CHECK(gives(context, "(json-of [0.1 -0.0 1e300 123456789012345680000.0 0.0001 0.00001])",
                "\"[0.1,-0.0,1e300,1.2345678901234568e20,0.0001,1e-5]\""));
    CHECK(gives(context, "(json-of -9223372036854775808)", "\"-9223372036854775808\""));
    CHECK(gives(context, "(json-of (table :a 1 \"a\" 2))",
                "t:1:1: json-of: the key \"a\" is both a keyword and a string"));
    CHECK(gives(
        context, "(json-of (table 1 2))",
        "t:1:1: json-of: cannot write an integer as a key; keys must be strings or keywords"));
    CHECK(
        gives(context, "(json-of (table (quote a) 2))",
              "t:1:1: json-of: cannot write a symbol as a key; keys must be strings or keywords"));
    CHECK(gives(context, "(json-of (buffer \"a\"))",
                "t:1:1: json-of: cannot write a buffer as JSON"));
    CHECK(gives(context, "(json-of [(quote a)])", "t:1:1: json-of: cannot write a symbol as JSON"));
    CHECK(gives(context, "(json-of (cell 1))", "t:1:1: json-of: cannot write a cell as JSON"));
    CHECK(gives(context, "(json-of (channel))", "t:1:1: json-of: cannot write a channel as JSON"));
    CHECK(gives(context, "(json-of (error :e \"m\"))",
                "t:1:1: json-of: cannot write an error as JSON"));
    CHECK(gives(context, "(json-of)", "t:1:1: json-of: expected one value"));
    CHECK(gives(context, "(json-of 1 2)", "t:1:1: json-of: expected one value"));
    CHECK(gives(context, "(parse-json 1)", "t:1:1: parse-json: expected a string or a buffer"));
    CHECK(gives(context, "(parse-json \"1\" \"2\")",
                "t:1:1: parse-json: expected a string or a buffer"));
    istle_context_destroy(context);
}

/* Every float reads back as the same float, and every integer as the same integer. */
static void test_numbers_back(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define same? (function (number) (= (parse-json (json-of number)) number)))"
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
    CHECK(gives(context, "(parse-json \"1.25\")", "1.25"));
    CHECK(gives(context, "(json-of 1.25)", "\"1.25\""));
    istle_context_destroy(context);
    setlocale(LC_NUMERIC, "C");
}

int main(void) {
    RUN(test_alone);
    RUN(test_accepted);
    RUN(test_refused);
    RUN(test_depth);
    RUN(test_writing);
    RUN(test_numbers_back);
    RUN(test_any_locale);
    return test_report("json");
}
