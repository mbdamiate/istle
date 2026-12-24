#include "istle.h"
#include "test.h"
#include "use.h"

#include <stdio.h>
#include <string.h>

/*
 * Covers libraries/text-patterns/: what each piece accepts, which match wins, the names of parts,
 * strings and buffers, replacing, the faults of malformed patterns, and how the work grows. The
 * fuzzer compares it with a second engine, written in another way.
 */

istle_init istle_text_patterns_init;

/* Whether the expression evaluates to a value written as expected. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_scope scope = istle_scope_open(context);
    istle_value value;
    const char *actual = "";
    size_t length;
    if (istle_evaluate(context, "t", source, strlen(source), &value) != ISTLE_OK) {
        actual = istle_fault_message(context);
    } else {
        CHECK(istle_get_string(context, istle_to_text(context, value), &actual, &length) ==
              ISTLE_OK);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "%s\n  got: %.500s\n", source, actual);
    }
    istle_scope_close(context, scope);
    return same;
}

/* The library needs no other. */
static istle_context *create_context(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(load_and_use(context, istle_text_patterns_init, "text-patterns") == ISTLE_OK);
    return context;
}

/* Whether the first match in the text is this one, written as a list, or nil. */
static bool finds(istle_context *context, const char *pattern, const char *text,
                  const char *expected) {
    char source[600];
    snprintf(source, sizeof source,
             "(let (found (text-patterns/find %s %s))"
             "  (if found (list (get found :start) (get found :end) (get found :text))))",
             text, pattern);
    return gives(context, source, expected);
}

/* Whether the pattern accepts the whole text. */
static bool fits(istle_context *context, const char *pattern, const char *text) {
    char source[600];
    snprintf(source, sizeof source, "(if (text-patterns/match %s %s) true false)", text, pattern);
    return gives(context, source, "true");
}

static bool refuses(istle_context *context, const char *pattern, const char *text) {
    char source[600];
    snprintf(source, sizeof source, "(text-patterns/match %s %s)", text, pattern);
    return gives(context, source, "nil");
}

static void test_pieces(void) {
    istle_context *context = create_context();
    CHECK(finds(context, "\"na\"", "\"banana\"", "(2 4 \"na\")"));
    CHECK(finds(context, "\"x\"", "\"banana\"", "nil"));
    CHECK(finds(context, ":digit", "\"ab12\"", "(2 3 \"1\")"));
    CHECK(finds(context, ":letter", "\"1\xC3\xA9Z\"", "(3 4 \"Z\")"));
    CHECK(finds(context, ":space", "\"a\\tb\"", "(1 2 \"\\t\")"));
    CHECK(finds(context, "[:any :any]", "\"\xC3\xA9\\n\"", "(0 3 \"\xC3\xA9\\n\")"));
    CHECK(finds(context, "[\"c\" :end]", "\"cbc\"", "(2 3 \"c\")"));
    CHECK(finds(context, "[:start \"b\"]", "\"ab\"", "nil"));
    CHECK(finds(context, "(quote (\"a\" :digit))", "\"aa1\"", "(1 3 \"a1\")"));
    CHECK(finds(context, "[:or \"cat\" \"dog\"]", "\"hotdog\"", "(3 6 \"dog\")"));
    CHECK(finds(context, "[:one-or-more [:one-of \"_-\" :digit [:range \"a\" \"f\"]]]",
                "\"xyz-a_9g\"", "(3 7 \"-a_9\")"));
    CHECK(finds(context, "[:one-of [:range \"\xC3\xA0\" \"\xC3\xBF\"]]", "\"e\xC3\xA9\"",
                "(1 3 \"\xC3\xA9\")"));
    CHECK(finds(context, "[:one-or-more [:none-of \",\\n\"]]", "\",\xE6\x97\xA5\xF0\x9F\x99\x82,\"",
                "(1 8 \"\xE6\x97\xA5\xF0\x9F\x99\x82\")"));
    CHECK(finds(context, "[]", "\"ab\"", "(0 0 \"\")"));
    CHECK(finds(context, ":end", "\"ab\"", "(2 2 \"\")"));
    istle_context_destroy(context);
}

static void test_repetitions(void) {
    istle_context *context = create_context();
    CHECK(fits(context, "[\"a\" [:optional \"b\"]]", "\"a\""));
    CHECK(fits(context, "[\"a\" [:optional \"b\"]]", "\"ab\""));
    CHECK(refuses(context, "[\"a\" [:optional \"b\"]]", "\"abb\""));
    CHECK(fits(context, "[:zero-or-more \"ab\"]", "\"\""));
    CHECK(fits(context, "[:zero-or-more \"ab\"]", "\"abab\""));
    CHECK(refuses(context, "[:one-or-more \"ab\"]", "\"\""));
    CHECK(refuses(context, "[:one-or-more \"ab\"]", "\"aba\""));
    CHECK(refuses(context, "[:repeat 3 \"a\"]", "\"aa\""));
    CHECK(fits(context, "[:repeat 3 \"a\"]", "\"aaa\""));
    CHECK(refuses(context, "[:repeat 3 \"a\"]", "\"aaaa\""));
    CHECK(refuses(context, "[:repeat 1 3 \"a\"]", "\"\""));
    CHECK(fits(context, "[:repeat 1 3 \"a\"]", "\"aaa\""));
    CHECK(refuses(context, "[:repeat 1 3 \"a\"]", "\"aaaa\""));
    CHECK(fits(context, "[:repeat 0 \"a\"]", "\"\""));
    /* Pieces that accept nothing, repeated without end. */
    CHECK(fits(context, "[:zero-or-more [:zero-or-more \"a\"]]", "\"aaa\""));
    CHECK(fits(context, "[:one-or-more [:optional \"a\"]]", "\"\""));
    CHECK(finds(context, "[:zero-or-more [:or \"\" \"a\"]]", "\"aa\"", "(0 2 \"aa\")"));
    istle_context_destroy(context);
}

/* The leftmost match wins, then the first choice that works and the longest repetitions. */
static void test_preferences(void) {
    istle_context *context = create_context();
    CHECK(finds(context, "[:or \"b\" \"abc\"]", "\"abc\"", "(0 3 \"abc\")"));
    CHECK(finds(context, "[:or \"a\" \"ab\"]", "\"ab\"", "(0 1 \"a\")"));
    CHECK(fits(context, "[:or \"a\" \"ab\"]", "\"ab\""));
    CHECK(finds(context, "[[:or \"a\" \"ab\"] \"c\"]", "\"abc\"", "(0 3 \"abc\")"));
    CHECK(finds(context, "[\"<\" [:zero-or-more :any] \">\"]", "\"<a><b>\"", "(0 6 \"<a><b>\")"));
    CHECK(finds(context, "[\"<\" [:zero-or-more [:none-of \">\"]] \">\"]", "\"<a><b>\"",
                "(0 3 \"<a>\")"));
    istle_context_destroy(context);
}

static void test_names(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(= (text-patterns/match \"2026-12\" [[:name :year [:repeat 4 :digit]] \"-\""
                "  [:name :month [:repeat 2 :digit]]])"
                "  (table :start 0 :end 7 :text \"2026-12\""
                "    :parts (table :year \"2026\" :month \"12\")))",
                "true"));
    /* Only the names of the choice that was taken, and the last turn of a repetition. */
    CHECK(gives(context,
                "(get (text-patterns/find \"b\" [:or [:name :a \"a\"] [:name :b \"b\"]]) :parts)",
                "(table :b \"b\")"));
    CHECK(gives(context,
                "(get (text-patterns/find \"abc\" [:one-or-more [:name :last :letter]]) :parts)",
                "(table :last \"c\")"));
    CHECK(gives(context,
                "(get (text-patterns/find \"b\" [:or [:name :x \"a\"] [:name :x \"b\"]]) :parts)",
                "(table :x \"b\")"));
    CHECK(
        gives(context,
              "(= (get (text-patterns/find \"ab\" [:name :all [\"a\" [:name :rest :any]]]) :parts)"
              "  (table :all \"ab\" :rest \"b\"))",
              "true"));
    CHECK(gives(context, "(get (text-patterns/find \"a\" [\"a\" [:name :empty []]]) :parts)",
                "(table :empty \"\")"));
    /* A turn that fails leaves nothing behind. */
    CHECK(gives(context,
                "(get (text-patterns/find \"xyx\" [:one-or-more [[:name :x \"x\"] \"y\"]]) :parts)",
                "(table :x \"x\")"));
    istle_context_destroy(context);
}

static void test_positions(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(get (text-patterns/find \"banana\" \"an\" 2) :start)", "3"));
    CHECK(gives(context, "(text-patterns/find \"banana\" \"b\" 1)", "nil"));
    CHECK(gives(context, "(get (text-patterns/find \"ab\" [] 2) :start)", "2"));
    /* The start is that of the text, wherever the search begins. */
    CHECK(gives(context, "(text-patterns/find \"aa\" [:start \"a\"] 1)", "nil"));
    CHECK(gives(context, "(text-patterns/find \"ab\" \"a\" 3)",
                "t:1:1: text-patterns/find: no position 3 in a text of length 2"));
    CHECK(gives(context, "(text-patterns/find \"ab\" \"a\" -1)",
                "t:1:1: text-patterns/find: no position -1 in a text of length 2"));
    CHECK(gives(context, "(text-patterns/find \"\xC3\xA9\" \"a\" 1)",
                "t:1:1: text-patterns/find: position 1 is in the middle of a character"));
    CHECK(gives(context, "(text-patterns/find \"ab\" \"a\" 1.0)",
                "t:1:1: text-patterns/find: expected an integer as the position"));
    istle_context_destroy(context);
}

static void test_buffers(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(get (text-patterns/find (buffer 97 255 2) [:none-of \"a\"]) :text)",
                "(buffer 255)"));
    CHECK(gives(context, "(get (text-patterns/find (buffer 1 255 2) [(buffer 255) :any]) :start)",
                "1"));
    CHECK(gives(context, "(get (text-patterns/find (buffer \"\xC3\xA9\") :any) :end)", "1"));
    CHECK(gives(context, "(get (text-patterns/find (buffer \"a\xC3\xA9\") \"\xC3\xA9\") :start)",
                "1"));
    CHECK(gives(context, "(get (text-patterns/find (buffer \"k=v\") [:name :key :letter]) :parts)",
                "(table :key (buffer \"k\"))"));
    CHECK(gives(context, "(text-patterns/find \"a\" (buffer \"a\"))",
                "t:1:1: text-patterns/find: a pattern for a string cannot have buffers"));
    CHECK(gives(context, "(text-patterns/find (buffer \"a\") [:one-of \"\xC3\xA9\"])",
                "t:1:1: text-patterns/find: a set for a buffer can only have ASCII characters"));
    istle_context_destroy(context);
}

static void test_all(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(length (text-patterns/find-all \"aaaa\" \"aa\"))", "2"));
    CHECK(gives(context, "(text-patterns/find-all \"b\" \"a\")", "[]"));
    CHECK(gives(context,
                "(= (text-patterns/find-all \"a-b\" :letter)"
                "  [(table :start 0 :end 1 :text \"a\" :parts (table))"
                "    (table :start 2 :end 3 :text \"b\" :parts (table))])",
                "true"));
    CHECK(gives(context, "(length (text-patterns/find-all \"aaa\" [:start \"a\"]))", "1"));
    CHECK(gives(context, "(text-patterns/find-all \"a\" [:optional \"a\"])",
                "t:1:1: text-patterns/find-all: the pattern can accept an empty text"));
    CHECK(gives(context, "(text-patterns/find-all \"a\" :end)",
                "t:1:1: text-patterns/find-all: the pattern can accept an empty text"));
    istle_context_destroy(context);
}

static void test_replacing(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(text-patterns/replace \"a1b22\" [:one-or-more :digit] \"#\")",
                "\"a#b#\""));
    CHECK(gives(context, "(text-patterns/replace \"abc\" \"x\" \"#\")", "\"abc\""));
    CHECK(gives(context, "(text-patterns/replace \"\" \"x\" \"#\")", "\"\""));
    CHECK(gives(context, "(text-patterns/replace \"aaa\" \"a\" \"\")", "\"\""));
    CHECK(gives(context, "(text-patterns/replace \"a\" \"a\" \"$1\\\\1\")", "\"$1\\\\1\""));
    CHECK(gives(context,
                "(= (text-patterns/replace (buffer \"a b\") :space (buffer 0)) (buffer 97 0 98))",
                "true"));
    CHECK(gives(context,
                "(text-patterns/replace \"x=1, y=2\" [[:name :k :letter] \"=\" [:name :v :digit]]"
                "  (function ((table :parts (table :k k :v v))) (string v \"=\" k)))",
                "\"1=x, 2=y\""));
    CHECK(
        gives(context, "(text-patterns/replace \"abc\" \"x\" (function (found) nil))", "\"abc\""));
    /* The program can give its own meaning to the names that the library uses. */
    CHECK(gives(context,
                "(do (define find-all nil)"
                "  (text-patterns/replace \"ab\" \"b\" (function (found) \"c\")))",
                "\"ac\""));
    /* An error that the function gives is the result. */
    CHECK(gives(context,
                "(text-patterns/replace \"a1\" :digit (function (found) (error :refused \"no\")))",
                "(error :refused \"no\")"));
    CHECK(gives(context, "(text-patterns/replace \"a\" \"a\" (function (found) 1))",
                "t:1:1: text-patterns/replace: expected the function to give a string, as the text "
                "is one"));
    CHECK(gives(
        context, "(text-patterns/replace (buffer \"a\") \"a\" \"b\")",
        "t:1:1: text-patterns/replace: expected as replacement a function or a buffer, as the text "
        "is one"));
    CHECK(gives(context, "(text-patterns/replace \"a\" [:zero-or-more \"a\"] \"b\")",
                "t:1:1: text-patterns/replace: the pattern can accept an empty text"));
    istle_context_destroy(context);
}

/* Whether searching with the pattern is a fault with this problem. */
static bool faults(istle_context *context, const char *pattern, const char *problem) {
    char source[600];
    char expected[600];
    snprintf(source, sizeof source, "(text-patterns/find \"text\" %s)", pattern);
    snprintf(expected, sizeof expected, "t:1:1: text-patterns/find: %s", problem);
    return gives(context, source, expected);
}

/* A pattern can have 64 names, and no more. */
static void test_many_names(istle_context *context) {
    static const char problem[] = "t:1:1: text-patterns/match: a pattern can have at most 64 names";
    for (int count = 64; count <= 65; count++) {
        char source[2000] = "(text-patterns/match \"\" [";
        for (int i = 0; i < count; i++) {
            size_t length = strlen(source);
            snprintf(source + length, sizeof source - length, "[:name :n%d []]", i);
        }
        size_t length = strlen(source);
        snprintf(source + length, sizeof source - length, "])");
        istle_status status = istle_evaluate(context, "t", source, strlen(source), NULL);
        CHECK(status == (count == 64 ? ISTLE_OK : ISTLE_FAULT));
        CHECK(status == ISTLE_OK || strcmp(istle_fault_message(context), problem) == 0);
    }
}

static void test_faults(void) {
    static const char set[] = "a set has strings, :digit, :letter, :space and [:range first last]";
    static const char range[] = "expected [:range first last], with two characters in order";
    static const char repeat[] = "expected [:repeat times piece] or [:repeat least most piece], "
                                 "with integers in order";
    static const char large[] = "the pattern is too large, with its repetitions";
    istle_context *context = create_context();
    CHECK(faults(context, "1", "a pattern has strings, keywords and vectors"));
    CHECK(faults(context, "[\"a\" nil]", "a pattern has strings, keywords and vectors"));
    CHECK(faults(context, ":digits", "no piece of a pattern is called :digits"));
    CHECK(faults(context, "[:one-off \"a\"]", "no piece of a pattern is called :one-off"));
    CHECK(faults(context, "[:or]", "[:or piece ...] needs at least one piece"));
    CHECK(faults(context, "[:one-of]", "a set needs at least one character"));
    CHECK(faults(context, "[:none-of \"\"]", "a set needs at least one character"));
    CHECK(faults(context, "[:one-of :any]", set));
    CHECK(faults(context, "[:one-of 1]", set));
    CHECK(faults(context, "[:one-of []]", range));
    CHECK(faults(context, "[:one-of [:range \"b\" \"a\"]]", range));
    CHECK(faults(context, "[:one-of [:range \"ab\" \"c\"]]", range));
    CHECK(faults(context, "[:one-of [:range \"a\"]]", range));
    CHECK(faults(context, "[:optional]", "expected [:optional piece]"));
    CHECK(faults(context, "[:one-or-more \"a\" \"b\"]", "expected [:one-or-more piece]"));
    CHECK(faults(context, "[:repeat \"a\"]", repeat));
    CHECK(faults(context, "[:repeat -1 \"a\"]", repeat));
    CHECK(faults(context, "[:repeat 3 1 \"a\"]", repeat));
    CHECK(faults(context, "[:repeat 1.0 \"a\"]", repeat));
    CHECK(faults(context, "[:name \"a\" \"b\"]", "expected [:name keyword piece]"));
    CHECK(faults(context, "[:name :a]", "expected [:name keyword piece]"));
    CHECK(faults(context, "[:name :a [:name :a \"b\"]]", "the name :a is inside itself"));
    CHECK(faults(context, "[:repeat 9223372036854775807 \"a\"]", large));
    CHECK(faults(context, "[:repeat 9223372036854775807 []]", large));
    CHECK(faults(context, "[:repeat 200 [:repeat 200 \"a\"]]", large));
    /* A small value whose pieces are shared stands for an enormous one. */
    CHECK(faults(context, "(loop (i 0 p []) (if (= i 60) p (again (+ i 1) [p p])))", large));
    CHECK(faults(context, "(loop (i 0 p \"a\") (if (= i 600) p (again (+ i 1) [p])))",
                 "the pieces of the pattern nest deeper than 512 levels"));
    test_many_names(context);
    CHECK(gives(context, "(text-patterns/find 1 \"a\")",
                "t:1:1: text-patterns/find: expected a string or a buffer"));
    CHECK(gives(context, "(text-patterns/match \"a\")",
                "t:1:1: text-patterns/match: expected a text and a pattern"));
    istle_context_destroy(context);
}

/* Whether a search in a text of this many letters ends within so many steps for each thousand. */
static bool ends_within(const char *pattern, int letters, int64_t steps) {
    istle_context *context = create_context();
    char source[600];
    snprintf(source, sizeof source,
             "(define text (loop (i 1 t \"a\") (if (< i %d)"
             " (again (* i 2) (string t t)) t)))",
             letters);
    CHECK(istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, steps * letters / 1000 + 100) == ISTLE_OK);
    snprintf(source, sizeof source, "(text-patterns/match text %s)", pattern);
    bool ends = gives(context, source, "nil");
    istle_context_destroy(context);
    return ends;
}

/* Patterns that take exponential time in engines that go back: here it grows with the text. */
static void test_growth(void) {
    static const char *const patterns[] = {
        "[[:zero-or-more [:zero-or-more \"a\"]] \"b\"]",
        "[[:one-or-more [:or \"a\" \"aa\"]] \"b\"]",
        "[[:one-or-more [[:one-or-more \"a\"] [:optional \"a\"]]] \"b\"]",
        "[[:repeat 20 [:optional \"a\"]] [:repeat 20 \"a\"] [:zero-or-more :letter] \"b\"]",
    };
    for (size_t i = 0; i < sizeof patterns / sizeof patterns[0]; i++) {
        for (int letters = 1024; letters <= 65536; letters *= 8) {
            CHECK(ends_within(patterns[i], letters, 3000));
        }
    }
}

/* A search stops at a limit in the middle, and gives its memory back. */
static void test_limits(void) {
    static const char search[] =
        "(text-patterns/find-all text [:or [[:zero-or-more :letter] \"b\"] \"a\"])";
    static const char all[] = "(text-patterns/find-all text \"a\")";
    istle_context *context = create_context();
    istle_limit limit;
    CHECK(gives(context,
                "(length (define text (loop (i 0 t \"a\") (if (< i 14)"
                " (again (+ i 1) (string t t)) t))))",
                "16384"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 100000) == ISTLE_OK);
    CHECK(istle_evaluate(context, "t", search, strlen(search), NULL) == ISTLE_FAULT);
    CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_STEPS);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 0) == ISTLE_OK);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 300000) == ISTLE_OK);
    CHECK(istle_evaluate(context, "t", all, strlen(all), NULL) == ISTLE_FAULT);
    CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_MEMORY);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_pieces);
    RUN(test_repetitions);
    RUN(test_preferences);
    RUN(test_names);
    RUN(test_positions);
    RUN(test_buffers);
    RUN(test_all);
    RUN(test_replacing);
    RUN(test_faults);
    RUN(test_growth);
    RUN(test_limits);
    return test_report("text_patterns");
}
