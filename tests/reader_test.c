#include "internal.h"
#include "test.h"

#include <string.h>

/* Reads the source and compares the program, written back as a list, or the message of the fault.
 */
static bool reads_bytes(const char *source, size_t length, const char *expected) {
    istle_context *context = istle_context_create(NULL);
    struct node *program;
    bool same;
    if (core_read(context, core_intern(context, "t", 1), source, length, &program) == ISTLE_OK) {
        struct value text = core_to_text(core_list(program));
        same = strcmp(text.as.string->bytes, expected) == 0;
        if (!same) {
            fprintf(stderr, "read: %s\n", text.as.string->bytes);
        }
        core_release(context, text);
        core_release_object(context, program);
    } else {
        same = strcmp(istle_fault_message(context), expected) == 0;
        if (!same) {
            fprintf(stderr, "fault: %s\n", istle_fault_message(context));
        }
    }
    istle_context_destroy(context);
    return same;
}

static bool reads(const char *source, const char *expected) {
    return reads_bytes(source, strlen(source), expected);
}

static void test_atoms(void) {
    CHECK(reads("", "()"));
    CHECK(reads("nil true false", "(nil true false)"));
    CHECK(reads("nils true? - + empty? <= olá", "(nils true? - + empty? <= olá)"));
}

static void test_integers(void) {
    CHECK(reads("0 -0 007 42 -42", "(0 0 7 42 -42)"));
    CHECK(reads("9223372036854775807 -9223372036854775808",
                "(9223372036854775807 -9223372036854775808)"));
    CHECK(reads("9223372036854775808", "t:1:1: number does not fit in 64 bits"));
    CHECK(reads("-9223372036854775809", "t:1:1: number does not fit in 64 bits"));
    CHECK(reads("99999999999999999999999", "t:1:1: number does not fit in 64 bits"));
    CHECK(reads("12ab", "t:1:1: invalid number: 12ab"));
    CHECK(reads("+5", "t:1:1: invalid number: +5"));
}

static void test_floats(void) {
    CHECK(reads("1.5 -0.5 007.250 1e3 1.5e-3 -2e0", "(1.5 -0.5 7.25 1000.0 0.0015 -2.0)"));
    CHECK(reads("1e-400", "(0.0)"));
    CHECK(reads("1e400", "t:1:1: number does not fit in a float"));
    CHECK(reads("1.", "t:1:1: invalid number: 1."));
    CHECK(reads("1.e3", "t:1:1: invalid number: 1.e3"));
    CHECK(reads("1.5.2", "t:1:1: invalid number: 1.5.2"));
    CHECK(reads("1e", "t:1:1: invalid number: 1e"));
    CHECK(reads("1e-", "t:1:1: invalid number: 1e-"));
    CHECK(reads("1e+3", "t:1:1: invalid number: 1e+3"));
    CHECK(reads("1e2.5", "t:1:1: invalid number: 1e2.5"));
    CHECK(reads(".5", "t:1:1: unexpected character: ."));
}

static void test_keywords(void) {
    CHECK(reads(":a :empty? :olá :nil (:b)", "(:a :empty? :olá :nil (:b))"));
    CHECK(reads(" : a", "t:1:2: keyword has no name"));
    CHECK(reads(":", "t:1:1: keyword has no name"));
    CHECK(reads("::a", "t:1:1: keyword has no name"));
    CHECK(reads(":1a", "t:1:1: invalid keyword: :1a"));
    CHECK(reads(":a:b", "t:1:3: unexpected character: :"));
}

static void test_vectors(void) {
    CHECK(reads("[] [1 [a] (b [])]", "([] [1 [a] (b [])])"));
    CHECK(reads("'[a]", "((quote [a]))"));
    CHECK(reads("(a\n  [b", "t:2:3: vector is never closed"));
    CHECK(reads("[a)", "t:1:3: unexpected )"));
    CHECK(reads("(a]", "t:1:3: unexpected ]"));
    CHECK(reads("]", "t:1:1: unexpected ]"));
}

static istle_status status_of(const char *source) {
    istle_context *context = istle_context_create(NULL);
    struct node *program = NULL;
    istle_status status = core_read(context, NULL, source, strlen(source), &program);
    if (status == ISTLE_OK) {
        core_release_object(context, program);
    }
    istle_context_destroy(context);
    return status;
}

static void test_incomplete(void) {
    static const char *const incomplete[] = {"(",   "[",     "(a [b] ", "\"a", "\"a\\", "'",
                                             "('a", "' ; b", "[1 '",    "a (", "(\"a)"};
    for (size_t i = 0; i < sizeof incomplete / sizeof incomplete[0]; i++) {
        CHECK(status_of(incomplete[i]) == ISTLE_INCOMPLETE);
    }
    /* More text cannot help these. */
    static const char *const wrong[] = {")", "(]", "(')", "(1x", "(#", ":", "(\xFF"};
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        CHECK(status_of(wrong[i]) == ISTLE_FAULT);
    }
}

static void test_strings(void) {
    CHECK(reads("\"\" \"a b\" \"olá\"", "(\"\" \"a b\" \"olá\")"));
    CHECK(reads("\"\\n\\t\\r\\\"\\\\\"", "(\"\\n\\t\\r\\\"\\\\\")"));
    CHECK(reads("\"a\nb\"", "(\"a\\nb\")"));
    CHECK(reads(" \"abc", "t:1:2: string is never closed"));
    CHECK(reads("\"abc\\\"", "t:1:1: string is never closed"));
    CHECK(reads("\"abc\\", "t:1:1: string is never closed"));
    CHECK(reads("\"ab\\q\"", "t:1:4: unknown escape in string"));
}

static void test_lists(void) {
    CHECK(reads("()", "(())"));
    CHECK(reads("(a (b c) ()) d", "((a (b c) ()) d)"));
    CHECK(reads("(a)(b)", "((a) (b))"));
    CHECK(reads("(a\n  (b", "t:2:3: list is never closed"));
    CHECK(reads("(a))", "t:1:4: unexpected )"));
}

static void test_quote(void) {
    CHECK(reads("'a '(b c) ''d", "((quote a) (quote (b c)) (quote (quote d)))"));
    CHECK(reads("'", "t:1:1: nothing to quote"));
    CHECK(reads("(a ')", "t:1:4: nothing to quote"));
}

static void test_comments(void) {
    CHECK(reads("; only a comment", "()"));
    CHECK(reads("a ; b\nc;d\r\n\te", "(a c e)"));
    CHECK(reads("';x\na", "((quote a))"));
}

static void test_reserved_syntax(void) {
    CHECK(reads("{a 1}", "t:1:1: unexpected character: {"));
    CHECK(reads("`a", "t:1:1: unexpected character: `"));
    CHECK(reads("(a, b)", "t:1:3: unexpected character: ,"));
    CHECK(reads("a:b", "t:1:2: unexpected character: :"));
    CHECK(reads("a\"b\"", "t:1:2: unexpected character: \""));
    CHECK(reads("\"a\"b", "t:1:4: unexpected character: b"));
    CHECK(reads("a'b", "t:1:2: unexpected character: '"));
    CHECK(reads_bytes("a\0", 2, "t:1:2: unexpected character with code 0"));
}

static void test_positions(void) {
    CHECK(reads("\n\n  \"olá\" #", "t:3:9: unexpected character: #"));
}

static void test_utf8(void) {
    CHECK(reads("a\n\xFF", "t:2:1: source is not valid UTF-8"));
    CHECK(reads("\xC0\x80", "t:1:1: source is not valid UTF-8"));     /* overlong */
    CHECK(reads("\xED\xA0\x80", "t:1:1: source is not valid UTF-8")); /* surrogate */
    CHECK(reads("\"\xE4\xB8", "t:1:2: source is not valid UTF-8"));   /* cut short */
}

static void test_depth(void) {
    char source[2 * CORE_MAX_READ_DEPTH + 3] = {0};
    memset(source, '(', CORE_MAX_READ_DEPTH);
    memset(source + CORE_MAX_READ_DEPTH, ')', CORE_MAX_READ_DEPTH);
    istle_context *context = istle_context_create(NULL);
    struct node *program;
    CHECK(core_read(context, NULL, source, strlen(source), &program) == ISTLE_OK);
    core_release_object(NULL, program);
    istle_context_destroy(context);

    memset(source, '[', CORE_MAX_READ_DEPTH + 1);
    CHECK(reads(source, "t:1:1001: code is nested too deeply"));

    memset(source, '\'', CORE_MAX_READ_DEPTH);
    source[CORE_MAX_READ_DEPTH] = 'a';
    source[CORE_MAX_READ_DEPTH + 1] = '\0';
    CHECK(reads(source, "t:1:1001: code is nested too deeply"));
}

int main(void) {
    RUN(test_atoms);
    RUN(test_integers);
    RUN(test_floats);
    RUN(test_keywords);
    RUN(test_vectors);
    RUN(test_incomplete);
    RUN(test_strings);
    RUN(test_lists);
    RUN(test_quote);
    RUN(test_comments);
    RUN(test_reserved_syntax);
    RUN(test_positions);
    RUN(test_utf8);
    RUN(test_depth);
    return test_report("reader");
}
