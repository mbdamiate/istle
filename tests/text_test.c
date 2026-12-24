#include "istle.h"
#include "test.h"
#include "use.h"

#include <locale.h>
#include <string.h>

/* Covers libraries/text/: its faults, its limits and what it gives for large texts. */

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
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    return context;
}

/* Without the prelude too, as the library needs nothing else. */
static void test_alone(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    CHECK(gives(context, "(text/join (text/split \"a b\" \" \") \"-\")", "\"a-b\""));
    istle_context_destroy(context);
}

static void test_numbers(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(text/number \"0\")", "0"));
    CHECK(gives(context, "(text/number \"-0\")", "0"));
    CHECK(gives(context, "(text/number \"007\")", "7"));
    CHECK(gives(context, "(text/number \"-0.0\")", "-0.0"));
    CHECK(gives(context, "(text/number \"1e-400\")", "0.0"));
    CHECK(gives(context, "(text/number \"1.7976931348623157e308\")", "1.7976931348623157e308"));
    CHECK(gives(context, "(text/number \"-9223372036854775809\")",
                "(error :invalid-number \"the number does not fit in 64 bits\" "
                "(table :text \"-9223372036854775809\"))"));
    CHECK(gives(context, "(text/number \"1E3\")",
                "(error :invalid-number \"the text is not a number\" (table :text \"1E3\"))"));
    CHECK(gives(context, "(text/number \"1e+3\")",
                "(error :invalid-number \"the text is not a number\" (table :text \"1e+3\"))"));
    CHECK(gives(context, "(error? (text/number (string (buffer 49 0))))", "true"));
    CHECK(gives(context, "(text/number (buffer \"1\"))", "t:1:1: text/number: expected a string"));
    CHECK(gives(context, "(text/number)", "t:1:1: text/number: expected a string"));
    CHECK(gives(context, "(text/number \"1\" \"2\")", "t:1:1: text/number: expected a string"));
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
    CHECK(gives(context, "(text/number \"1.25\")", "1.25"));
    CHECK(gives(context, "(error? (text/number \"1,25\"))", "true"));
    istle_context_destroy(context);
    setlocale(LC_NUMERIC, "C");
}

static void test_slices(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(text/slice \"\" 0)", "\"\""));
    CHECK(gives(context, "(text/slice \"日本\" 3)", "\"本\""));
    CHECK(gives(context, "(text/slice \"日本\" 0 3)", "\"日\""));
    CHECK(gives(context, "(text/slice (buffer 228 65) 1)", "(buffer \"A\")"));
    CHECK(gives(context, "(text/slice (buffer \"日\") 1 2)", "(buffer 151)"));
    CHECK(gives(context, "(text/slice \"abc\" 4)",
                "t:1:1: text/slice: no position 4 in a text of length 3"));
    CHECK(gives(context, "(text/slice \"abc\" -1)",
                "t:1:1: text/slice: no position -1 in a text of length 3"));
    CHECK(gives(context, "(text/slice \"abc\" 0 9223372036854775807)",
                "t:1:1: text/slice: no position 9223372036854775807 in a text of length 3"));
    CHECK(gives(context, "(text/slice \"abc\" 2 1)",
                "t:1:1: text/slice: expected an end at or after the start"));
    CHECK(gives(context, "(text/slice \"日本\" 1)",
                "t:1:1: text/slice: position 1 is in the middle of a character"));
    CHECK(gives(context, "(text/slice \"日本\" 0 4)",
                "t:1:1: text/slice: position 4 is in the middle of a character"));
    CHECK(gives(context, "(text/slice \"abc\" 1.0)",
                "t:1:1: text/slice: expected an integer as the position"));
    CHECK(
        gives(context, "(text/slice [1 2] 0)", "t:1:1: text/slice: expected a string or a buffer"));
    CHECK(gives(context, "(text/slice \"abc\")",
                "t:1:1: text/slice: expected a text, a start and perhaps an end"));
    istle_context_destroy(context);
}

static void test_positions(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(text/position-of \"\" \"\")", "0"));
    CHECK(gives(context, "(text/position-of \"\" \"a\")", "nil"));
    CHECK(gives(context, "(text/position-of \"ab\" \"abc\")", "nil"));
    CHECK(gives(context, "(text/position-of \"aaab\" \"aab\")", "1"));
    CHECK(gives(context, "(text/position-of \"abab\" \"ab\" 1)", "2"));
    CHECK(gives(context, "(text/position-of \"abab\" \"ab\" 3)", "nil"));
    CHECK(gives(context, "(text/position-of (buffer 0 1 0 2) (buffer 0 2))", "2"));
    CHECK(gives(context, "(text/position-of \"日本\" \"本\")", "3"));
    CHECK(gives(context, "(text/position-of \"日本\" \"本\" 2)",
                "t:1:1: text/position-of: position 2 is in the middle of a character"));
    CHECK(gives(context, "(text/position-of \"abc\" \"a\" 4)",
                "t:1:1: text/position-of: no position 4 in a text of length 3"));
    CHECK(gives(context, "(text/position-of \"abc\" (buffer \"a\"))",
                "t:1:1: text/position-of: expected a string, as the text is one"));
    CHECK(gives(context, "(text/position-of (buffer \"abc\") \"a\")",
                "t:1:1: text/position-of: expected a buffer, as the text is one"));
    CHECK(gives(context, "(text/position-of \"abc\")",
                "t:1:1: text/position-of: expected a text, a piece and perhaps a start"));
    istle_context_destroy(context);
}

static void test_split_and_join(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(text/split \"a\" \"a\")", "[\"\" \"\"]"));
    CHECK(gives(context, "(text/split \"aaa\" \"aa\")", "[\"\" \"a\"]"));
    CHECK(gives(context, "(text/split (buffer) (buffer 0))", "[(buffer)]"));
    CHECK(gives(context, "(text/split \"abc\" \"\")",
                "t:1:1: text/split: expected a separator that is not empty"));
    CHECK(gives(context, "(text/split \"abc\" (buffer \",\"))",
                "t:1:1: text/split: expected a string, as the text is one"));
    CHECK(gives(context, "(text/split \"abc\")",
                "t:1:1: text/split: expected a text and a separator"));
    CHECK(gives(context, "(text/join (quote (\"a\" \"b\")) \"\")", "\"ab\""));
    CHECK(gives(context, "(text/join [\"a\"] \", \")", "\"a\""));
    CHECK(gives(context, "(text/join [\"a\" 1] \",\")",
                "t:1:1: text/join: expected pieces that are strings, as the separator is one"));
    CHECK(gives(context, "(text/join [\"a\"] (buffer))",
                "t:1:1: text/join: expected pieces that are buffers, as the separator is one"));
    CHECK(gives(context, "(text/join \"ab\" \",\")",
                "t:1:1: text/join: expected a list or a vector of pieces"));
    CHECK(gives(context, "(text/join [] 1)", "t:1:1: text/join: expected a string or a buffer"));
    CHECK(gives(context, "(text/join [])",
                "t:1:1: text/join: expected a list or a vector of pieces and a separator"));
    istle_context_destroy(context);
}

static void test_text_of(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(text/of \"a\\nb\")", "\"a\\nb\""));
    CHECK(gives(context, "(text/of (buffer \"a\"))", "\"(buffer \\\"a\\\")\""));
    CHECK(gives(context, "(text/of (quote name))", "\"name\""));
    CHECK(gives(context, "(text/of (error :a \"b\"))", "\"(error :a \\\"b\\\")\""));
    CHECK(gives(context, "(text/of -9223372036854775808)", "\"-9223372036854775808\""));
    CHECK(gives(context, "(text/of)", "t:1:1: text/of: expected one value"));
    istle_context_destroy(context);
}

static void test_case(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(text/upper-case \"az AZ 09 @[`{\")", "\"AZ AZ 09 @[`{\""));
    CHECK(gives(context, "(text/lower-case \"az AZ 09 @[`{\")", "\"az az 09 @[`{\""));
    CHECK(gives(context, "(text/upper-case \"café ÿ\")", "\"CAFé ÿ\""));
    CHECK(gives(context, "(text/lower-case (buffer \"ÀB\" 255))", "(buffer 195 128 98 255)"));
    CHECK(gives(context, "(text/upper-case \"\")", "\"\""));
    CHECK(gives(context, "(text/upper-case (buffer))", "(buffer)"));
    CHECK(gives(context, "(text/upper-case (quote a))",
                "t:1:1: text/upper-case: expected a string or a buffer"));
    CHECK(gives(context, "(text/lower-case \"a\" \"b\")",
                "t:1:1: text/lower-case: expected a string or a buffer"));
    istle_context_destroy(context);
}

static void test_trim(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(text/trim \" \\t\\n\\r a b \\n\")", "\"a b\""));
    CHECK(gives(context, "(text/trim (buffer 12 11 97 12 11))", "(buffer \"a\")"));
    CHECK(gives(context, "(text/trim \" \\t \")", "\"\""));
    CHECK(gives(context, "(text/trim \"\")", "\"\""));
    CHECK(gives(context, "(text/trim \"a\")", "\"a\""));
    /* A space that is not ASCII stays. */
    CHECK(gives(context,
                "(text/trim \" \xc2\xa0"
                "a\xc2\xa0 \")",
                "\"\xc2\xa0"
                "a\xc2\xa0\""));
    CHECK(gives(context, "(text/trim 1)", "t:1:1: text/trim: expected a string or a buffer"));
    istle_context_destroy(context);
}

static void test_replace(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(text/replace \"aaa\" \"aa\" \"b\")", "\"ba\""));
    CHECK(gives(context, "(text/replace \"a,b,,c\" \",\" \", \")", "\"a, b, , c\""));
    CHECK(gives(context, "(text/replace \"abc\" \"x\" \"y\")", "\"abc\""));
    CHECK(gives(context, "(text/replace \"abc\" \"abc\" \"\")", "\"\""));
    CHECK(gives(context, "(text/replace \"olá olá\" \"á\" \"a\")", "\"ola ola\""));
    CHECK(gives(context, "(text/replace \"x\" \"x\" \"xx\")", "\"xx\""));
    CHECK(gives(context, "(text/replace (buffer 255 97 255) (buffer 255) (buffer 98 99))",
                "(buffer \"bcabc\")"));
    CHECK(gives(context, "(text/replace \"a\" \"\" \"b\")",
                "t:1:1: text/replace: expected a piece that is not empty"));
    CHECK(gives(context, "(text/replace \"a\" (buffer \"a\") \"b\")",
                "t:1:1: text/replace: expected a string, as the text is one"));
    CHECK(gives(context, "(text/replace (buffer \"a\") (buffer \"a\") \"b\")",
                "t:1:1: text/replace: expected a buffer, as the text is one"));
    CHECK(gives(context, "(text/replace \"a\" \"a\")",
                "t:1:1: text/replace: expected a text, a piece and a replacement"));
    istle_context_destroy(context);
}

/* Large texts, with many parts, take one pass. */
static void test_large_texts(void) {
    istle_context *context = create_context();
    CHECK(gives(
        context,
        "(define grow (function (text times) (if (= times 0) text (grow (text/join [text text] "
        "\",\") "
        "(- times 1)))))"
        "(define large (grow \"ab\" 17))"
        "(list (length large) (length (text/split large \",\")) (text/position-of large \"x\")"
        " (text/position-of large \"b,ab\" 393213) (length (text/join (text/split large \",\") "
        "\"\")))",
        "(393215 131072 nil nil 262144)"));
    CHECK(gives(context,
                "(let (replaced (text/replace large \",\" \"<>\"))"
                " (list (length replaced) (length (text/split replaced \"<>\"))"
                " (length (text/trim (text/upper-case (text/replace large \"ab\" \" \"))))))",
                "(524286 131072 262141)"));
    istle_context_destroy(context);
}

/* A limit in the middle of a split, which gives back the parts that it made. */
static void test_limits(void) {
    istle_context *context = create_context();
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 20) == ISTLE_OK);
    CHECK(gives(context,
                "(text/split \"a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,r,s,t,u,v,w,x,y,z\" \",\")",
                "t:1:1: the limit of steps was reached"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 0) == ISTLE_OK);
    CHECK(gives(context, "(text/split \"a,b\" \",\")", "[\"a\" \"b\"]"));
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
    RUN(test_limits);
    return test_report("text");
}
