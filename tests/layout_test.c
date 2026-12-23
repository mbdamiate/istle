#include "../cli/layout.h"

#include "internal.h"
#include "test.h"

#include <string.h>

/* Lays out the source and compares the result, or the problem as "line:column: message". */
static bool gives_bytes(const char *source, size_t length, const char *expected) {
    size_t result_length;
    struct layout_problem problem;
    char *result = cli_layout(source, length, &result_length, &problem);
    char text[128];
    const char *actual = result;
    if (result == NULL) {
        snprintf(text, sizeof text, "%zu:%zu: %s", problem.line, problem.column, problem.message);
        actual = text;
        result_length = strlen(text);
    }
    bool same = result_length == strlen(expected) && memcmp(actual, expected, result_length) == 0;
    if (!same) {
        fprintf(stderr, "layout:\n%.*s\n", (int)result_length, actual);
    }
    istle_free(result);
    return same;
}

static bool gives(const char *source, const char *expected) {
    return gives_bytes(source, strlen(source), expected);
}

/* Whether the source is already in the layout. */
static bool stays(const char *source) { return gives(source, source); }

static void test_spaces(void) {
    CHECK(gives("", ""));
    CHECK(gives(" \n\t\r\n ", ""));
    CHECK(gives("1", "1\n"));
    CHECK(gives("\n\n( print   1\t2 )", "(print 1 2)\n"));
    CHECK(gives("(print\n  1\n)\n", "(print\n  1)\n"));
    CHECK(gives("(\n\n  print 1)", "(print 1)\n"));
    CHECK(gives("[ 1  2 ][ ]( )", "[1 2] [] ()\n"));
    CHECK(gives("(f(g)[1]\"a\"(h))", "(f (g) [1] \"a\" (h))\n"));
    CHECK(gives("(a)\r\n(b)\r\n", "(a)\n(b)\n"));
    CHECK(gives("1 2 :key -1.5e-3 olá", "1 2 :key -1.5e-3 olá\n"));
}

static void test_lines(void) {
    CHECK(gives("(a)\n\n\n\n(b)\n(c)\n\n\n", "(a)\n\n(b)\n(c)\n"));
    CHECK(gives("(do (a)\n\n\n (b)\n\n)", "(do (a)\n\n    (b))\n"));
    /* A line that is long, or two forms on one, stay. */
    CHECK(stays("(print 1) (print 2)\n"));
}

static void test_bodies(void) {
    CHECK(gives("(define f\n(function (x)\n(if x\n1\n2)))",
                "(define f\n  (function (x)\n    (if x\n      1\n      2)))\n"));
    CHECK(gives("(test \"a\"\n(b))", "(test \"a\"\n  (b))\n"));
    CHECK(gives("(property \"a\" (b\n(c)\nd (e))\n(f))",
                "(property \"a\" (b\n               (c)\n               d (e))\n  (f))\n"));
    CHECK(gives("(property \"a\"\n(b (c)\nd (e))\n(f))",
                "(property \"a\"\n  (b (c)\n   d (e))\n  (f))\n"));
    CHECK(gives("(match x\n1 2\ny z)", "(match x\n  1 2\n  y z)\n"));
    CHECK(gives("(use \"a\" b\nc)", "(use \"a\" b\n  c)\n"));
    CHECK(gives("(with-store path\n(function (s) s))", "(with-store path\n  (function (s) s))\n"));
    /* Only the prefix itself, and no other name that starts like a form. */
    CHECK(gives("(with- a\nb)", "(with- a\n       b)\n"));
    CHECK(gives("(iffy a\nb)", "(iffy a\n      b)\n"));
}

static void test_calls(void) {
    CHECK(gives("(print 1\n2)", "(print 1\n       2)\n"));
    CHECK(gives("(print\n1\n2)", "(print\n  1\n  2)\n"));
    CHECK(gives("(table :a 1\n:b 2)", "(table :a 1\n       :b 2)\n"));
    CHECK(gives("((f a) b\nc)", "((f a) b\n       c)\n"));
    CHECK(gives("((f a)\nb)", "((f a)\n  b)\n"));
    CHECK(gives("(f (g 1\n2)\n3)", "(f (g 1\n      2)\n   3)\n"));
    /* The first argument starts on the last line of what is called. */
    CHECK(gives("((function (x)\nx) 1\n2)", "((function (x)\n   x) 1\n  2)\n"));
    /* Columns count characters. */
    CHECK(gives("(olá 1\n2)", "(olá 1\n     2)\n"));
}

static void test_elements(void) {
    CHECK(gives("[1\n2\n[3\n4]]", "[1\n 2\n [3\n  4]]\n"));
    CHECK(gives("(quote (1\n2))", "(quote (1\n        2))\n"));
    CHECK(gives("(-1 2\n3)", "(-1 2\n 3)\n"));
    CHECK(gives("(:a 2\n3)", "(:a 2\n 3)\n"));
    CHECK(gives("(let (a 1\nb (f 2\n3))\na)", "(let (a 1\n      b (f 2\n           3))\n  a)\n"));
    CHECK(gives("(loop (if 1\nb 2)\nif)", "(loop (if 1\n       b 2)\n  if)\n"));
    CHECK(gives("(function (a b\nc)\na)", "(function (a b\n           c)\n  a)\n"));
    CHECK(gives("(let ([a\nb] c)\na)", "(let ([a\n       b] c)\n  a)\n"));
}

static void test_comments(void) {
    CHECK(gives(";a  \n   ; b\t\n(f)   ;   c", ";a\n; b\n(f) ;   c\n"));
    CHECK(gives("(f 1;a\n2)", "(f 1 ;a\n   2)\n"));
    CHECK(gives("(define x\n;why\n1)", "(define x\n  ;why\n  1)\n"));
    /* The closing parenthesis cannot join a comment. */
    CHECK(gives("(f 1 ; a\n)", "(f 1 ; a\n   )\n"));
    CHECK(gives("(f 1\n\n; a\n\n)", "(f 1\n\n   ; a\n   )\n"));
    CHECK(gives("(\n; a\nf\n1)", "(; a\n f\n  1)\n"));
    CHECK(gives("(f) ; )(\"", "(f) ; )(\"\n"));
    CHECK(gives("(f) ;", "(f) ;\n"));
}

static void test_strings(void) {
    CHECK(gives("(f   \"a  ;( \\\" \\\\\"  1)", "(f \"a  ;( \\\" \\\\\" 1)\n"));
    /* The lines of a string stay, and what follows it counts from its last one. */
    CHECK(gives("(define f\n\"One.  \n\n      Two.\"\n1)",
                "(define f\n  \"One.  \n\n      Two.\"\n  1)\n"));
    CHECK(gives("(f \"a\nbc\" (g 1\n2))", "(f \"a\nbc\" (g 1\n       2))\n"));
}

static void test_problems(void) {
    CHECK(gives("(a\n  (b", "2:3: list is never closed"));
    CHECK(gives("[1", "1:1: vector is never closed"));
    CHECK(gives("é \"a", "1:3: string is never closed"));
    CHECK(gives("\"a\\\"", "1:1: string is never closed"));
    CHECK(gives("(a))", "1:4: unexpected )"));
    CHECK(gives("(a]", "1:3: unexpected ]"));
    CHECK(gives("(quote 'x)", "1:8: unexpected character: '"));
    CHECK(gives("a\"b\"", "1:2: unexpected character: \""));
    CHECK(gives("a.b", "1:2: unexpected character: ."));
    CHECK(gives("a:b", "1:2: unexpected character: :"));
    CHECK(gives_bytes("(a\0b)", 5, "1:3: unexpected character with code 0"));
    CHECK(gives("; a\n; \xFF", "2:3: source is not valid UTF-8"));
    CHECK(gives("\xC0\x80", "1:1: source is not valid UTF-8"));
    CHECK(gives("\xED\xA0\x80", "1:1: source is not valid UTF-8"));
    CHECK(gives("\xF0\x9F\x98", "1:1: source is not valid UTF-8"));
    CHECK(gives("\"\xF0\x9F\x98\x80\"", "\"\xF0\x9F\x98\x80\"\n"));
    /* What only the reader refuses passes through. */
    CHECK(gives("( 12ab \"\\q\" )", "(12ab \"\\q\")\n"));
}

static void test_depth(void) {
    char source[2 * CORE_MAX_READ_DEPTH + 8];
    memset(source, '[', CORE_MAX_READ_DEPTH + 1);
    memset(source + CORE_MAX_READ_DEPTH + 1, ']', CORE_MAX_READ_DEPTH + 1);
    strcpy(source + 2 * CORE_MAX_READ_DEPTH + 2, "\n");
    CHECK(gives(source, "1:1001: code is nested too deeply"));
    memset(source + CORE_MAX_READ_DEPTH, ']', CORE_MAX_READ_DEPTH);
    strcpy(source + 2 * CORE_MAX_READ_DEPTH, "\n");
    CHECK(stays(source));
}

int main(void) {
    RUN(test_spaces);
    RUN(test_lines);
    RUN(test_bodies);
    RUN(test_calls);
    RUN(test_elements);
    RUN(test_comments);
    RUN(test_strings);
    RUN(test_problems);
    RUN(test_depth);
    return test_report("layout");
}
