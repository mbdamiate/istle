#include "istle.h"
#include "test.h"
#include "use.h"

#include <string.h>

/*
 * Covers libraries/isolation/ (ADR-056): what goes in and out, the limits, the errors and faults.
 */

istle_init istle_text_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_isolation_init;

static istle_context *create(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK);
    CHECK(load_and_use(context, istle_isolation_init, "isolation") == ISTLE_OK);
    return context;
}

/* Evaluates the source and compares the value, as text, or the first line of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = fault_line(istle_fault_message(context));
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "%s\n  got: %.500s\n", source, actual);
    }
    istle_scope_close(context, scope);
    return same;
}

/* Whether the code, isolated with the options, gives an error of the kind with this text in it. */
static bool stops(istle_context *context, const char *code, const char *options, const char *kind,
                  const char *text) {
    char source[512];
    istle_value result;
    istle_value key;
    istle_value found;
    istle_value code_value;
    const char *name = "no error";
    const char *shown = "";
    size_t length;
    istle_scope scope = istle_scope_open(context);
    CHECK(istle_string(context, code, strlen(code), &code_value) == ISTLE_OK);
    CHECK(istle_global_define(context, "code", code_value) == ISTLE_OK);
    snprintf(source, sizeof source, "(isolation/evaluate code (table %s))", options);
    if (istle_evaluate(context, "t", source, strlen(source), &result) != ISTLE_OK) {
        name = "a fault";
        shown = istle_fault_message(context);
    } else {
        istle_get_string(context, istle_to_text(context, result), &shown, &length);
        if (istle_type_of(result) == ISTLE_ERROR) {
            CHECK(istle_error_data(context, result, &result) == ISTLE_OK);
            CHECK(istle_keyword(context, "kind", &key) == ISTLE_OK);
            CHECK(istle_table_get(context, result, key, &found) == ISTLE_OK);
            CHECK(istle_get_keyword(context, found, &name) == ISTLE_OK);
        }
    }
    bool same = strcmp(name, kind) == 0 && strstr(shown, text) != NULL;
    if (!same) {
        fprintf(stderr, "%s\n  got: %s: %.500s\n", code, name, shown);
    }
    istle_scope_close(context, scope);
    return same;
}

/* Every type of data goes in and out as it is, keys included. */
static void test_data(void) {
    static const char *const data[] = {
        "nil",
        "true",
        "false",
        "0",
        "-9223372036854775808",
        "1.5",
        "-0.0",
        "5e-324",
        "\"\"",
        "\"é \\\" \\n\"",
        "(string (buffer 97 0 98))",
        "(buffer)",
        "(buffer 0 255 128)",
        ":name",
        "[]",
        "[[] [1 [2 [3]]]]",
        "(table)",
        "(table :a [1] \"b\" (table 1 nil) [2 3] false (table 1 2) (buffer 1))",
    };
    istle_context *context = create();
    for (size_t i = 0; i < sizeof data / sizeof data[0]; i++) {
        char source[512];
        snprintf(source, sizeof source,
                 "(define before %s)"
                 "(define after (isolation/evaluate \"[value (type-of value)]\""
                 "  (table :values (table :value before))))"
                 "(and (= before (get after 0)) (= (type-of before) (get after 1))"
                 "  (= (text/of [before]) (text/of [(get after 0)])))",
                 data[i]);
        CHECK(gives(context, source, "true"));
    }
    istle_context_destroy(context);
}

static void test_what_is_not_data(void) {
    static const char *const values[][2] = {
        {"(list 1)", "a list cannot be copied, but a vector can"},
        {"(quote name)", "a symbol cannot be copied"},
        {"(function () 1)", "a function cannot be copied"},
        {"+", "a function cannot be copied"},
        {"(cell 1)", "a cell cannot be copied"},
        {"(channel)", "a channel cannot be copied"},
        {"(start (function () 1))", "a fiber cannot be copied"},
        {"[[(error :kind \"text\")]]", "an error inside another value cannot be copied"},
        {"(table :a (cell 1))", "a cell cannot be copied"},
        {"(table (list 1) 2)", "a list cannot be copied"},
        {"(error :kind \"text\" (table :a (cell 1)))", "a cell cannot be copied"},
    };
    istle_context *context = create();
    for (size_t i = 0; i < sizeof values / sizeof values[0]; i++) {
        CHECK(stops(context, values[i][0], "", "invalid-result", values[i][1]));
    }
    CHECK(gives(context, "(isolation/evaluate \"1\" (table :values (table :a [(cell 1)])))",
                "t:1:1: isolation/evaluate: in the value of :a, a cell cannot be copied"));
    /* Copying recurs, so how deep a value goes has a limit. */
    CHECK(gives(context,
                "(length (isolation/evaluate"
                "  \"(loop (all [] i 1) (if (= i 512) all (again [all] (+ i 1))))\"))",
                "1"));
    static const char nested[] = "(loop (all [] i 1) (if (= i %d) all (again [all] (+ i 1))))";
    char source[256];
    snprintf(source, sizeof source, nested, 513);
    CHECK(stops(context, source, "", "invalid-result", "deeper than 512 levels"));
    snprintf(source, sizeof source, nested, 100000);
    CHECK(stops(context, source, "", "invalid-result", "deeper than 512 levels"));
    istle_context_destroy(context);
}

/* The code sees nothing of its caller but the values, and leaves nothing for it or for later. */
static void test_isolation(void) {
    static const char *const missing[] = {
        "(read-file \"/etc/hosts\")",
        "(networking/connect \"localhost\" 80)",
        "(system/start-process \"ls\")",
        "(clock/current-time)",
        "(randomness/buffer 8)",
        "(standard-streams/print 1)",
        "standard-streams/output",
        "(clock/sleep 1)",
        "(exit 0)",
        "program-arguments",
        "(isolation/evaluate \"1\")",
        "mine",
        "(system/environment-variable \"HOME\")",
    };
    istle_context *context = create();
    CHECK(gives(context, "(define mine 1)", "1"));
    for (size_t i = 0; i < sizeof missing / sizeof missing[0]; i++) {
        CHECK(stops(context, missing[i], "", "isolated-fault", "undefined name"));
    }
    CHECK(stops(context, "(use \"module\" name)", "", "isolated-fault", "no module reader"));
    CHECK(gives(context, "(isolation/evaluate \"(define mine 2) (define + -) (+ mine 1)\")", "1"));
    CHECK(gives(context, "(+ mine 1)", "2"));
    CHECK(gives(context, "(isolation/evaluate \"(+ 2 1)\")", "3"));
    istle_context_destroy(context);
}

static void test_libraries(void) {
    istle_context *context = create();
    CHECK(gives(context, "(isolation/evaluate \"(+ 1 2)\" (table :libraries []))", "3"));
    CHECK(stops(context, "(or 1 2)", ":libraries []", "isolated-fault", "undefined name: or"));
    CHECK(gives(context, "(isolation/evaluate \"(or 1 2)\" (table :libraries [:prelude :prelude]))",
                "1"));
    /* In any order, as those that others need are loaded first. */
    CHECK(
        gives(context,
              "(isolation/evaluate \"(use dates) (dates/text 0)\" (table :libraries [:dates :text "
              ":prelude]))",
              "\"1970-01-01T00:00:00.000Z\""));
    CHECK(gives(context, "(isolation/evaluate \"1\" (table :libraries [:dates]))",
                "t:1:1: isolation/evaluate: library dates needs prelude, which is not loaded"));
    CHECK(gives(context, "(isolation/evaluate \"1\" (table :libraries [:files]))",
                "t:1:1: isolation/evaluate: isolated code cannot have the library :files"));
    istle_context_destroy(context);
}

static void test_limits(void) {
    istle_context *context = create();
    static const char endless[] = "(loop () (again))";
    static const char growing[] = "(loop (all [1]) (again (append all all)))";
    /* Even without asking for any. */
    CHECK(stops(context, endless, "", "limit-reached", "the limit of steps was reached"));
    CHECK(stops(context, growing, "", "limit-reached", "the limit of memory was reached"));
    CHECK(stops(context, "(define f (function (n) (+ 1 (f n)))) (f 1)", "", "limit-reached",
                "nested too deeply"));
    CHECK(stops(context, "(+ 1 (+ 1 1))", ":steps 1", "limit-reached", "steps"));
    CHECK(stops(context, "1", ":memory 1", "limit-reached", "memory"));
    CHECK(stops(context, "1", ":memory 1 :values (table :a 1)", "limit-reached", "memory"));
    /* Fibers that go on after the last expression. */
    CHECK(stops(context, "(start (function () (loop () (do (pause) (again))))) 1", ":steps 5000",
                "limit-reached", "steps"));
    /* What is small only because it shares its parts, on its way out and in. */
    static const char shared[] = "(loop (all [1] i 0) (if (= i 60) all (again [all all] (+ i 1))))";
    CHECK(stops(context, shared, "", "limit-reached", "memory"));
    CHECK(stops(context, shared, ":steps 5000", "limit-reached", "steps"));
    CHECK(stops(context,
                "(let (text (loop (all \"abcdefgh\" i 0) (if (= i 20) all"
                "                   (again (string all all) (+ i 1)))))"
                "  (loop (all [] i 0) (if (= i 1000) all (again (append all text) (+ i 1)))))",
                "", "limit-reached", "memory"));
    CHECK(gives(context,
                "(define shared (loop (all [1] i 0) (if (= i 60) all (again [all all] (+ i 1)))))"
                "(get (get (error-data (isolation/evaluate \"1\""
                "  (table :values (table :a shared)))) :context) :limit)",
                ":memory"));
    CHECK(
        gives(context,
              "(get (get (error-data (isolation/evaluate \"(loop () (again))\")) :context) :limit)",
              ":steps"));
    istle_context_destroy(context);
}

/* What is given to isolated code comes from the limits of its caller, before it runs. */
static void test_limits_of_the_caller(void) {
    istle_context *context = create();
    istle_limit limit;
    static const char call[] = "(isolation/evaluate \"1\" (table :steps 400 :memory 1000000))";
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 1000) == ISTLE_OK);
    CHECK(gives(context, call, "1"));
    CHECK(gives(context, call, "1"));
    CHECK(gives(context, call, "t:1:1: the limit of steps was reached"));
    CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_STEPS);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 0) == ISTLE_OK);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 16 << 20) == ISTLE_OK);
    CHECK(gives(context, call, "1"));
    CHECK(gives(context, "(isolation/evaluate \"1\")", "t:1:1: the limit of memory was reached"));
    CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_MEMORY);
    CHECK(gives(context, call, "1"));
    /* The largest limits there are fit when the caller has none. */
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 0) == ISTLE_OK);
    CHECK(gives(context,
                "(isolation/evaluate \"1\""
                "  (table :steps 1000000000000000 :memory 1000000000000000))",
                "1"));
    istle_context_destroy(context);
}

static void test_errors(void) {
    istle_context *context = create();
    CHECK(stops(context, "(first 1)", "", "isolated-fault", "isolated:1:1: "));
    CHECK(stops(context, "(first 1)", ":name \"rule.ist\"", "isolated-fault", "rule.ist:1:1: "));
    CHECK(stops(context, "(+ 1", "", "isolated-fault", "list is never closed"));
    CHECK(stops(context, ")", "", "isolated-fault", "isolated:1:1: "));
    CHECK(stops(context, "(error :a \"b\") 1", "", "isolated-fault", "b"));
    CHECK(stops(context, "(start (function () (fault \"late\"))) 1", "", "isolated-fault", "late"));
    CHECK(stops(context, "(receive (channel))", "", "isolated-fault", "every fiber waits"));
    CHECK(stops(context, "(receive (channel) 10)", "", "isolated-fault", "event loop"));
    CHECK(gives(context,
                "(get (error-data (isolation/evaluate (buffer \"\\\"\" 255 \"\\\"\"))) :kind)",
                ":isolated-fault"));
    /* An error of the code passes for none of the function. */
    CHECK(stops(context, "(error :limit-reached \"fake\" (table :a 1))", "", "isolated-error",
                "fake"));
    CHECK(gives(context,
                "(= (get (error-data (isolation/evaluate \"(error :a \\\"b\\\" (table :c 1))\"))"
                "        :context)"
                "   (table :kind :a :message \"b\" :context (table :c 1)))",
                "true"));
    istle_context_destroy(context);
}

static void test_faults(void) {
    static const char *const calls[][2] = {
        {"(isolation/evaluate)", "expected a source and, optionally, options"},
        {"(isolation/evaluate \"1\" (table) 1)", "expected a source and, optionally, options"},
        {"(isolation/evaluate 1)", "the source must be a string or a buffer"},
        {"(isolation/evaluate (quote (+ 1 2)))", "the source must be a string or a buffer"},
        {"(isolation/evaluate \"1\" nil)", "expected the options in a table"},
        {"(isolation/evaluate \"1\" (table \"steps\" 1))", "the options must be keywords"},
        {"(isolation/evaluate \"1\" (table :step 1))", "there is no option :step"},
        {"(isolation/evaluate \"1\" (table :steps 0))",
         "the :steps must be an integer from 1 to 1,000,000,000,000,000"},
        {"(isolation/evaluate \"1\" (table :steps 1.5))",
         "the :steps must be an integer from 1 to 1,000,000,000,000,000"},
        {"(isolation/evaluate \"1\" (table :memory -1))",
         "the :memory must be an integer from 1 to 1,000,000,000,000,000"},
        {"(isolation/evaluate \"1\" (table :memory 1000000000000001))",
         "the :memory must be an integer from 1 to 1,000,000,000,000,000"},
        {"(isolation/evaluate \"1\" (table :name :a))",
         "the :name must be a string without null bytes"},
        {"(isolation/evaluate \"1\" (table :name (string (buffer 97 0))))",
         "the :name must be a string without null bytes"},
        {"(isolation/evaluate \"1\" (table :values [1]))", "the :values must be a table"},
        {"(isolation/evaluate \"1\" (table :values (table \"a\" 1)))",
         "the keys of the :values must be keywords"},
        {"(isolation/evaluate \"1\" (table :values (table :if 1)))",
         "cannot define a value with the name: if"},
        {"(isolation/evaluate \"1\" (table :libraries :text))",
         "the :libraries must be a vector of keywords"},
        {"(isolation/evaluate \"1\" (table :libraries [\"text\"]))",
         "the :libraries must be keywords"},
    };
    istle_context *context = create();
    for (size_t i = 0; i < sizeof calls / sizeof calls[0]; i++) {
        char expected[256];
        snprintf(expected, sizeof expected, "t:1:1: isolation/evaluate: %s", calls[i][1]);
        CHECK(gives(context, calls[i][0], expected));
    }
    istle_context_destroy(context);
}

/* The fibers of the caller wait while the code runs, and go on afterwards. */
static void test_fibers(void) {
    istle_context *context = create();
    CHECK(gives(context,
                "(define turns (cell 0))"
                "(define other (start (function () (do (pause) (set-cell turns 1)))))"
                "(pause)"
                "(define during (isolation/evaluate \"(pause) (wait (start + 1 2))\"))"
                "(define seen (cell-value turns))"
                "(wait other)"
                "[during seen (cell-value turns)]",
                "[3 0 1]"));
    CHECK(gives(context,
                "(define both (map (function (n) (start isolation/evaluate (text/of n))) [1 2]))"
                "(map wait both)",
                "[1 2]"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_data);
    RUN(test_what_is_not_data);
    RUN(test_isolation);
    RUN(test_libraries);
    RUN(test_limits);
    RUN(test_limits_of_the_caller);
    RUN(test_errors);
    RUN(test_faults);
    RUN(test_fibers);
    return test_report("isolation");
}
