#include "istle.h"
#include "test.h"

#include <locale.h>
#include <string.h>

/* Covers plugins/text/: its faults, its limits and what it gives for large texts. */

istle_init istle_prelude_init;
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
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_text_init) == ISTLE_OK);
    return context;
}

/* Without the prelude too, as the plugin needs nothing else. */
static void test_alone(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_text_init) == ISTLE_OK);
    CHECK(gives(context, "(join (split \"a b\" \" \") \"-\")", "\"a-b\""));
    istle_context_destroy(context);
}

static void test_numbers(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(number \"0\")", "0"));
    CHECK(gives(context, "(number \"-0\")", "0"));
    CHECK(gives(context, "(number \"007\")", "7"));
    CHECK(gives(context, "(number \"-0.0\")", "-0.0"));
    CHECK(gives(context, "(number \"1e-400\")", "0.0"));
    CHECK(gives(context, "(number \"1.7976931348623157e308\")", "1.7976931348623157e308"));
    CHECK(gives(context, "(number \"-9223372036854775809\")",
                "(error :invalid-number \"the number does not fit in 64 bits\" "
                "(table :text \"-9223372036854775809\"))"));
    CHECK(gives(context, "(number \"1E3\")",
                "(error :invalid-number \"the text is not a number\" (table :text \"1E3\"))"));
    CHECK(gives(context, "(number \"1e+3\")",
                "(error :invalid-number \"the text is not a number\" (table :text \"1e+3\"))"));
    CHECK(gives(context, "(error? (number (string (buffer 49 0))))", "true"));
    CHECK(gives(context, "(number (buffer \"1\"))", "t:1:1: number: expected a string"));
    CHECK(gives(context, "(number)", "t:1:1: number: expected a string"));
    CHECK(gives(context, "(number \"1\" \"2\")", "t:1:1: number: expected a string"));
    istle_context_destroy(context);
}

/* A locale with a decimal comma does not change how floats are read. */
static void test_numbers_in_any_locale(void) {
    static const char *const locales[] = {"de_DE.UTF-8", "pt_BR.UTF-8", "fr_FR.UTF-8"};
    const char *chosen = NULL;
    for (size_t i = 0; i < sizeof locales / sizeof locales[0] && chosen == NULL; i++) {
        chosen = setlocale(LC_NUMERIC, locales[i]);
    }
    istle_context *context = create_context();
    CHECK(gives(context, "(number \"1.25\")", "1.25"));
    CHECK(gives(context, "(error? (number \"1,25\"))", "true"));
    istle_context_destroy(context);
    setlocale(LC_NUMERIC, "C");
}

static void test_slices(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(slice \"\" 0)", "\"\""));
    CHECK(gives(context, "(slice \"日本\" 3)", "\"本\""));
    CHECK(gives(context, "(slice \"日本\" 0 3)", "\"日\""));
    CHECK(gives(context, "(slice (buffer 228 65) 1)", "(buffer \"A\")"));
    CHECK(gives(context, "(slice (buffer \"日\") 1 2)", "(buffer 151)"));
    CHECK(gives(context, "(slice \"abc\" 4)", "t:1:1: slice: no position 4 in a text of length 3"));
    CHECK(
        gives(context, "(slice \"abc\" -1)", "t:1:1: slice: no position -1 in a text of length 3"));
    CHECK(gives(context, "(slice \"abc\" 0 9223372036854775807)",
                "t:1:1: slice: no position 9223372036854775807 in a text of length 3"));
    CHECK(gives(context, "(slice \"abc\" 2 1)",
                "t:1:1: slice: expected an end at or after the start"));
    CHECK(gives(context, "(slice \"日本\" 1)",
                "t:1:1: slice: position 1 is in the middle of a character"));
    CHECK(gives(context, "(slice \"日本\" 0 4)",
                "t:1:1: slice: position 4 is in the middle of a character"));
    CHECK(
        gives(context, "(slice \"abc\" 1.0)", "t:1:1: slice: expected an integer as the position"));
    CHECK(gives(context, "(slice [1 2] 0)", "t:1:1: slice: expected a string or a buffer"));
    CHECK(gives(context, "(slice \"abc\")",
                "t:1:1: slice: expected a text, a start and perhaps an end"));
    istle_context_destroy(context);
}

static void test_positions(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(position-of \"\" \"\")", "0"));
    CHECK(gives(context, "(position-of \"\" \"a\")", "nil"));
    CHECK(gives(context, "(position-of \"ab\" \"abc\")", "nil"));
    CHECK(gives(context, "(position-of \"aaab\" \"aab\")", "1"));
    CHECK(gives(context, "(position-of \"abab\" \"ab\" 1)", "2"));
    CHECK(gives(context, "(position-of \"abab\" \"ab\" 3)", "nil"));
    CHECK(gives(context, "(position-of (buffer 0 1 0 2) (buffer 0 2))", "2"));
    CHECK(gives(context, "(position-of \"日本\" \"本\")", "3"));
    CHECK(gives(context, "(position-of \"日本\" \"本\" 2)",
                "t:1:1: position-of: position 2 is in the middle of a character"));
    CHECK(gives(context, "(position-of \"abc\" \"a\" 4)",
                "t:1:1: position-of: no position 4 in a text of length 3"));
    CHECK(gives(context, "(position-of \"abc\" (buffer \"a\"))",
                "t:1:1: position-of: expected a string, as the text is one"));
    CHECK(gives(context, "(position-of (buffer \"abc\") \"a\")",
                "t:1:1: position-of: expected a buffer, as the text is one"));
    CHECK(gives(context, "(position-of \"abc\")",
                "t:1:1: position-of: expected a text, a piece and perhaps a start"));
    istle_context_destroy(context);
}

static void test_split_and_join(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(split \"a\" \"a\")", "[\"\" \"\"]"));
    CHECK(gives(context, "(split \"aaa\" \"aa\")", "[\"\" \"a\"]"));
    CHECK(gives(context, "(split (buffer) (buffer 0))", "[(buffer)]"));
    CHECK(gives(context, "(split \"abc\" \"\")",
                "t:1:1: split: expected a separator that is not empty"));
    CHECK(gives(context, "(split \"abc\" (buffer \",\"))",
                "t:1:1: split: expected a string, as the text is one"));
    CHECK(gives(context, "(split \"abc\")", "t:1:1: split: expected a text and a separator"));
    CHECK(gives(context, "(join (quote (\"a\" \"b\")) \"\")", "\"ab\""));
    CHECK(gives(context, "(join [\"a\"] \", \")", "\"a\""));
    CHECK(gives(context, "(join [\"a\" 1] \",\")",
                "t:1:1: join: expected pieces that are strings, as the separator is one"));
    CHECK(gives(context, "(join [\"a\"] (buffer))",
                "t:1:1: join: expected pieces that are buffers, as the separator is one"));
    CHECK(gives(context, "(join \"ab\" \",\")",
                "t:1:1: join: expected a list or a vector of pieces"));
    CHECK(gives(context, "(join [] 1)", "t:1:1: join: expected a string or a buffer"));
    CHECK(gives(context, "(join [])",
                "t:1:1: join: expected a list or a vector of pieces and a separator"));
    istle_context_destroy(context);
}

static void test_text_of(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(text-of \"a\\nb\")", "\"a\\nb\""));
    CHECK(gives(context, "(text-of (buffer \"a\"))", "\"(buffer \\\"a\\\")\""));
    CHECK(gives(context, "(text-of (quote name))", "\"name\""));
    CHECK(gives(context, "(text-of (error :a \"b\"))", "\"(error :a \\\"b\\\")\""));
    CHECK(gives(context, "(text-of -9223372036854775808)", "\"-9223372036854775808\""));
    CHECK(gives(context, "(text-of)", "t:1:1: text-of: expected one value"));
    istle_context_destroy(context);
}

static void test_case(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(upper-case \"az AZ 09 @[`{\")", "\"AZ AZ 09 @[`{\""));
    CHECK(gives(context, "(lower-case \"az AZ 09 @[`{\")", "\"az az 09 @[`{\""));
    CHECK(gives(context, "(upper-case \"café ÿ\")", "\"CAFé ÿ\""));
    CHECK(gives(context, "(lower-case (buffer \"ÀB\" 255))", "(buffer 195 128 98 255)"));
    CHECK(gives(context, "(upper-case \"\")", "\"\""));
    CHECK(gives(context, "(upper-case (buffer))", "(buffer)"));
    CHECK(gives(context, "(upper-case (quote a))",
                "t:1:1: upper-case: expected a string or a buffer"));
    CHECK(gives(context, "(lower-case \"a\" \"b\")",
                "t:1:1: lower-case: expected a string or a buffer"));
    istle_context_destroy(context);
}

static void test_trim(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(trim \" \\t\\n\\r a b \\n\")", "\"a b\""));
    CHECK(gives(context, "(trim (buffer 12 11 97 12 11))", "(buffer \"a\")"));
    CHECK(gives(context, "(trim \" \\t \")", "\"\""));
    CHECK(gives(context, "(trim \"\")", "\"\""));
    CHECK(gives(context, "(trim \"a\")", "\"a\""));
    /* A space that is not ASCII stays. */
    CHECK(gives(context,
                "(trim \" \xc2\xa0"
                "a\xc2\xa0 \")",
                "\"\xc2\xa0"
                "a\xc2\xa0\""));
    CHECK(gives(context, "(trim 1)", "t:1:1: trim: expected a string or a buffer"));
    istle_context_destroy(context);
}

static void test_replace(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(replace \"aaa\" \"aa\" \"b\")", "\"ba\""));
    CHECK(gives(context, "(replace \"a,b,,c\" \",\" \", \")", "\"a, b, , c\""));
    CHECK(gives(context, "(replace \"abc\" \"x\" \"y\")", "\"abc\""));
    CHECK(gives(context, "(replace \"abc\" \"abc\" \"\")", "\"\""));
    CHECK(gives(context, "(replace \"olá olá\" \"á\" \"a\")", "\"ola ola\""));
    CHECK(gives(context, "(replace \"x\" \"x\" \"xx\")", "\"xx\""));
    CHECK(gives(context, "(replace (buffer 255 97 255) (buffer 255) (buffer 98 99))",
                "(buffer \"bcabc\")"));
    CHECK(gives(context, "(replace \"a\" \"\" \"b\")",
                "t:1:1: replace: expected a piece that is not empty"));
    CHECK(gives(context, "(replace \"a\" (buffer \"a\") \"b\")",
                "t:1:1: replace: expected a string, as the text is one"));
    CHECK(gives(context, "(replace (buffer \"a\") (buffer \"a\") \"b\")",
                "t:1:1: replace: expected a buffer, as the text is one"));
    CHECK(gives(context, "(replace \"a\" \"a\")",
                "t:1:1: replace: expected a text, a piece and a replacement"));
    istle_context_destroy(context);
}

/* Large texts, with many parts, take one pass. */
static void test_large_texts(void) {
    istle_context *context = create_context();
    CHECK(gives(
        context,
        "(define grow (function (text times) (if (= times 0) text (grow (join [text text] \",\") "
        "(- times 1)))))"
        "(define large (grow \"ab\" 17))"
        "(list (length large) (length (split large \",\")) (position-of large \"x\")"
        " (position-of large \"b,ab\" 393213) (length (join (split large \",\") \"\")))",
        "(393215 131072 nil nil 262144)"));
    CHECK(gives(context,
                "(let (replaced (replace large \",\" \"<>\"))"
                " (list (length replaced) (length (split replaced \"<>\"))"
                " (length (trim (upper-case (replace large \"ab\" \" \"))))))",
                "(524286 131072 262141)"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_alone);
    RUN(test_numbers);
    RUN(test_numbers_in_any_locale);
    RUN(test_slices);
    RUN(test_positions);
    RUN(test_split_and_join);
    RUN(test_text_of);
    RUN(test_case);
    RUN(test_trim);
    RUN(test_replace);
    RUN(test_large_texts);
    return test_report("text");
}
