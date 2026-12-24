#include "istle.h"
#include "test.h"
#include "use.h"

#include <string.h>

/*
 * Covers libraries/command-line/ (ADR-061): the forms of options and arguments, their types, what
 * stands for those that are missing, the help, and the faults of each mistake in a description.
 */

istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_text_init;
istle_init istle_command_line_init;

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

/*
 * What the tests call: values gives the values of some names, since a table has no order, or the
 * message of the error; option and argument read with a command that has only that one.
 */
static const char helpers[] =
    "(define values-of (function (result names)"
    "  (if (error? result) (get (error-data result) :message)"
    "    (map (function (name) (get result name)) names))))"
    "(define full (table :name \"backup\" :options ["
    "  (table :name :retries :type :integer :default 3 :short \"r\")"
    "  (table :name :rate :type :float)"
    "  (table :name :format :choices [\"json\" \"text\"])"
    "  (table :name :tag :many true :short \"t\")"
    "  (table :name :verbose :type :boolean :short \"v\")]"
    "  :arguments [(table :name :source) (table :name :others :many true :optional true)]))"
    "(define read-full (function (names (rest arguments))"
    "  (values-of (command-line/parse-arguments full arguments) names)))"
    "(define option (function (item (rest arguments))"
    "  (values-of (command-line/parse-arguments (table :name \"x\" :options [(put item :name :o)]) "
    "arguments)"
    "    [:o])))"
    "(define argument (function (item (rest arguments))"
    "  (values-of (command-line/parse-arguments (table :name \"x\" :arguments [(put item :name "
    ":a)]) arguments)"
    "    [:a])))"
    "(define describe-option (function (item) (command-line/help (table :name \"x\" :options "
    "[item]))))"
    "(define describe-arguments (function ((rest items))"
    "  (command-line/help (table :name \"x\" :arguments items))))";

static istle_context *create_context(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK);
    CHECK(load_and_use(context, istle_text_init, "text") == ISTLE_OK);
    CHECK(load_and_use(context, istle_command_line_init, "command-line") == ISTLE_OK);
    CHECK(istle_evaluate(context, "helpers", helpers, sizeof helpers - 1, NULL) == ISTLE_OK);
    return context;
}

/* The library needs three others, but not system, and leaves only its two names. */
static void test_requirements(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_command_line_init) == ISTLE_FAULT);
    istle_context_destroy(context);
    context = create_context();
    CHECK(gives(context, "(type-of command-line/parse-arguments)", ":function"));
    CHECK(gives(context, "(type-of command-line/help)", ":function"));
    CHECK(gives(context, "value-of", "t:1:1: undefined name: value-of"));
    istle_context_destroy(context);
}

static void test_forms(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(read-full [:retries :source] \"--retries\" \"5\" \"a\")", "[5 \"a\"]"));
    CHECK(gives(context, "(read-full [:retries :source] \"a\" \"--retries=5\")", "[5 \"a\"]"));
    CHECK(gives(context, "(read-full [:retries :source] \"-r\" \"5\" \"a\")", "[5 \"a\"]"));
    /* An option takes the next text whatever it is. */
    CHECK(gives(context, "(read-full [:retries] \"a\" \"-r\" \"-5\")", "[-5]"));
    CHECK(gives(context, "(read-full [:tag] \"a\" \"-t\" \"--\" \"--tag\" \"--help\")",
                "[[\"--\" \"--help\"]]"));
    CHECK(gives(context, "(read-full [:tag] \"a\" \"--tag=a=b\" \"--tag=\")", "[[\"a=b\" \"\"]]"));
    /* After --, everything is an argument, and - alone always is. */
    CHECK(gives(context, "(read-full [:source :others :verbose] \"-\" \"--\" \"-v\" \"--\" \"-5\")",
                "[\"-\" [\"-v\" \"--\" \"-5\"] false]"));
    CHECK(gives(context, "(read-full [:source :others] \"\" \"é\")", "[\"\" [\"é\"]]"));
    /* Letters do not join, with each other or with a value. */
    CHECK(gives(context, "(read-full [] \"-vr\" \"5\")", "\"unknown option -vr\""));
    CHECK(gives(context, "(read-full [] \"-r5\")", "\"unknown option -r5\""));
    CHECK(gives(context, "(read-full [] \"-r=5\")", "\"unknown option -r=5\""));
    /* A list of arguments serves too. */
    CHECK(gives(context, "(get (command-line/parse-arguments full (quote (\"a\"))) :source)",
                "\"a\""));
    istle_context_destroy(context);
}

static void test_types(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(option (table) \"--o\" \"5\")", "[\"5\"]"));
    CHECK(gives(context, "(option (table :type :float) \"--o\" \"3\")", "[3.0]"));
    CHECK(gives(context, "(option (table :type :float) \"--o\" \"-1.5e3\")", "[-1500.0]"));
    CHECK(gives(context, "(option (table :type :float) \"--o\" \"x\")",
                "\"--o needs a number, not \\\"x\\\"\""));
    CHECK(gives(context, "(option (table :type :integer) \"--o\" \"1.0\")",
                "\"--o needs an integer, not \\\"1.0\\\"\""));
    CHECK(gives(context, "(option (table :type :integer) \"--o\" \"9223372036854775808\")",
                "\"--o needs an integer, not \\\"9223372036854775808\\\"\""));
    CHECK(gives(context, "(option (table :type :boolean) \"--o\")", "[true]"));
    CHECK(gives(context, "(option (table :type :boolean) \"--o=true\")", "[true]"));
    CHECK(gives(context, "(option (table :type :boolean :default true) \"--o=false\")", "[false]"));
    CHECK(gives(context, "(option (table :type :boolean) \"--o=\")",
                "\"--o needs true or false, not \\\"\\\"\""));
    /* It never takes the next text. */
    CHECK(gives(context, "(read-full [:verbose :source] \"-v\" \"false\")", "[true \"false\"]"));
    CHECK(gives(context, "(argument (table :type :integer) \"7\")", "[7]"));
    CHECK(gives(context, "(argument (table :type :integer :many true) \"7\" \"x\")",
                "\"<a> needs an integer, not \\\"x\\\"\""));
    CHECK(gives(context, "(option (table :type :integer :choices [1 2]) \"--o\" \"2\")", "[2]"));
    CHECK(gives(context, "(option (table :type :integer :choices [1 2]) \"--o\" \"3\")",
                "\"--o needs one of 1, 2, not \\\"3\\\"\""));
    CHECK(gives(context, "(argument (table :choices (quote (\"a\" \"b\"))) \"c\")",
                "\"<a> needs one of a, b, not \\\"c\\\"\""));
    istle_context_destroy(context);
}

static void test_missing_and_repeated(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(read-full [:retries :rate :format :tag :verbose :others :help] \"a\")",
                "[3 nil nil [] false [] false]"));
    CHECK(gives(context, "(length (command-line/parse-arguments full [\"a\"]))", "8"));
    CHECK(gives(context, "(read-full [])", "\"<source> is required\""));
    CHECK(gives(context, "(argument (table :optional true))", "[nil]"));
    CHECK(gives(context, "(argument (table :default \"d\"))", "[\"d\"]"));
    CHECK(gives(context, "(argument (table :many true))", "\"<a> is required\""));
    CHECK(gives(context, "(argument (table :many true :default (quote (\"d\"))))", "[[\"d\"]]"));
    CHECK(gives(context, "(argument (table :many true :default [\"d\"]) \"e\")", "[[\"e\"]]"));
    CHECK(gives(context, "(option (table :required true))", "\"--o is required\""));
    CHECK(gives(context, "(option (table :many true :required true))", "\"--o is required\""));
    CHECK(gives(context, "(option (table :many true :type :integer) \"--o\" \"1\" \"--o=2\")",
                "[[1 2]]"));
    CHECK(gives(context, "(option (table) \"--o=1\" \"--o=1\")", "\"--o is given twice\""));
    CHECK(gives(context, "(read-full [] \"-v\" \"--verbose\")", "\"--verbose is given twice\""));
    CHECK(gives(context, "(option (table) \"--o\")", "\"--o needs a value\""));
    CHECK(gives(context, "(argument (table) \"a\" \"b\")", "\"unexpected argument \\\"b\\\"\""));
    istle_context_destroy(context);
}

static void test_errors(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(command-line/parse-arguments full [\"--retries\" \"x\"])",
                "(error :invalid-arguments \"--retries needs an integer, not \\\"x\\\"\" (table "
                ":name :retries))"));
    CHECK(gives(context, "(command-line/parse-arguments full [\"--nope=1\"])",
                "(error :invalid-arguments \"unknown option --nope\" (table :text \"--nope\"))"));
    CHECK(
        gives(context, "(command-line/parse-arguments (table :name \"x\") [\"a\"])",
              "(error :invalid-arguments \"unexpected argument \\\"a\\\"\" (table :text \"a\"))"));
    /* The first problem is the one that shows. */
    CHECK(gives(context, "(read-full [] \"--one\" \"--two\" \"-r\")", "\"unknown option --one\""));
    CHECK(gives(context, "(read-full [] \"--=1\")", "\"unknown option --\""));
    CHECK(gives(context, "(read-full [] \"-é\")", "\"unknown option -é\""));
    istle_context_destroy(context);
}

static void test_help_option(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(command-line/parse-arguments full [\"--help\"])", "(table :help true)"));
    CHECK(gives(context, "(command-line/parse-arguments full [\"--nope\" \"-h\" \"--retries\"])",
                "(table :help true)"));
    CHECK(gives(context, "(read-full [:help :source] \"--\" \"--help\")", "[false \"--help\"]"));
    CHECK(gives(context, "(read-full [] \"--retries\" \"--help\")",
                "\"--retries needs an integer, not \\\"--help\\\"\""));
    CHECK(gives(context, "(read-full [] \"--help=yes\")", "\"--help takes no value\""));
    istle_context_destroy(context);
}

static void test_environment(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define read (function (item value (rest arguments))"
                "  (values-of (command-line/parse-arguments (table :name \"x\" :options [(put (put "
                "item :name :o)"
                "      :variable \"X_O\")]) arguments"
                "    (function (name) (if (= name \"X_O\") value nil))) [:o])))"
                "(read (table :type :integer :default 1) \"2\")",
                "[2]"));
    CHECK(gives(context, "(read (table :type :integer :default 1) \"2\" \"--o\" \"3\")", "[3]"));
    CHECK(gives(context, "(read (table :type :integer :default 1) nil)", "[1]"));
    CHECK(gives(context, "(read (table :type :integer :default 1) \"\")", "[1]"));
    CHECK(gives(context, "(read (table :required true) \"\")", "\"--o is required\""));
    CHECK(gives(context, "(read (table :required true) \"v\")", "[\"v\"]"));
    CHECK(gives(context, "(read (table :type :boolean :default true) \"false\")", "[false]"));
    CHECK(gives(context, "(read (table :type :boolean) \"1\")",
                "\"X_O needs true or false, not \\\"1\\\"\""));
    CHECK(gives(context, "(read (table :choices [\"a\"]) \"b\")",
                "\"X_O needs one of a, not \\\"b\\\"\""));
    CHECK(gives(context, "(read (table) (error :invalid-text \"not text\"))", "\"not text\""));
    CHECK(gives(context, "(read (table) 5)",
                "t:1:66: command-line/parse-arguments: the environment gave 5 for X_O, which is "
                "not a string"));
    CHECK(gives(context,
                "(command-line/parse-arguments (table :name \"x\""
                "  :options [(table :name :o :variable \"X_O\")]) [])",
                "t:1:1: command-line/parse-arguments: the option :o has a :variable, which needs a "
                "function that reads the environment as the third argument"));
    istle_context_destroy(context);
}

static void test_help_text(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(= (command-line/help (table :name \"backup\" :description \"Copies a directory.\""
                "  :options [(table :name :retries :type :integer :default 3 :short \"r\""
                "                   :variable \"RETRIES\" :description \"How many\nto try\")"
                "            (table :name :format :choices [\"json\" \"text\"] :default \"json\")"
                "            (table :name :key :required true)"
                "            (table :name :tag :many true :default [\"a\" \"b\"])"
                "            (table :name :verbose :type :boolean :default false)]"
                "  :arguments [(table :name :source :description \"What to copy\")"
                "              (table :name :others :many true :optional true)]))"
                "\"Usage: backup [options] <source> [<others>...]\n"
                "\n"
                "Copies a directory.\n"
                "\n"
                "Arguments:\n"
                "  <source>  What to copy\n"
                "  <others>\n"
                "\n"
                "Options:\n"
                "  -r, --retries <integer>  How many\n"
                "                           to try (default 3; or RETRIES)\n"
                "      --format <string>    (one of json, text; default \\\"json\\\")\n"
                "      --key <string>       (required)\n"
                "      --tag <string>       (default \\\"a\\\", \\\"b\\\"; can repeat)\n"
                "      --verbose\n"
                "  -h, --help               Shows this help\")",
                "true"));
    CHECK(gives(context,
                "(= (command-line/help (table :name \"x\")) \"Usage: x [options]\n\n"
                "Options:\n  -h, --help  Shows this help\")",
                "true"));
    istle_context_destroy(context);
}

/* Each mistake in a description is a fault that says where it is. */
static void test_description_faults(void) {
    static const struct {
        const char *item;
        const char *message;
    } options[] = {
        {"5", "an option must be a table, not 5"},
        {"(table :name :o :kind 1)", "an option cannot have :kind"},
        {"(table :name :o :optional true)", "an option cannot have :optional"},
        {"(table)", "the :name of each option must be a keyword without = and without - at its "
                    "start, not nil"},
        {"(table :name \"o\")", "the :name of each option must be a keyword without = and without "
                                "- at its start, not \"o\""},
        {"(table :name :a=b)", "the :name of each option must be a keyword without = and without "
                               "- at its start, not :a=b"},
        {"(table :name :help)", "the name :help is taken"},
        {"(table :name :o :type :number)", "the :type of the option :o must be one of :string, "
                                           ":integer, :float and :boolean, not :number"},
        {"(table :name :o :description 1)",
         "the :description of the option :o must be a string, not 1"},
        {"(table :name :o :many 1)", "the :many of the option :o must be true or false, not 1"},
        {"(table :name :o :short \"h\")", "the :short of the option :o must be a string with one "
                                          "letter from a to z or from A to Z, but h, not \"h\""},
        {"(table :name :o :short \"ab\")", "the :short of the option :o must be a string with one "
                                           "letter from a to z or from A to Z, but h, not \"ab\""},
        {"(table :name :o :choices [])", "the :choices of the option :o must be a sequence of "
                                         "values of the type :string, not []"},
        {"(table :name :o :choices [1])", "the :choices of the option :o must be a sequence of "
                                          "values of the type :string, not [1]"},
        {"(table :name :o :type :integer :default 1.0)",
         "the :default of the option :o must be a value that it accepts, not 1.0"},
        {"(table :name :o :choices [\"a\"] :default \"b\")",
         "the :default of the option :o must be a value that it accepts, not \"b\""},
        {"(table :name :o :many true :default \"b\")",
         "the :default of the option :o must be a sequence of values that it accepts, not \"b\""},
        {"(table :name :o :type :boolean :many true)",
         "the option :o is :boolean, and cannot have :many, :choices or :required"},
        {"(table :name :o :required true :default \"a\")",
         "the option :o cannot have both :required and :default"},
        {"(table :name :o :many true :variable \"V\")",
         "the option :o cannot have both :many and :variable"},
        {"(table :name :o :variable \"\")",
         "the :variable of the option :o must be a string that is not empty, not \"\""},
    };
    istle_context *context = create_context();
    for (size_t i = 0; i < sizeof options / sizeof options[0]; i++) {
        char source[256];
        char expected[256];
        snprintf(source, sizeof source, "(command-line/help (table :name \"x\" :options [%s]))",
                 options[i].item);
        snprintf(expected, sizeof expected, "t:1:1: command-line/help: %s", options[i].message);
        CHECK(gives(context, source, expected));
    }
    CHECK(gives(context, "(command-line/help 5)",
                "t:1:1: command-line/help: a command must be a table, not 5"));
    CHECK(gives(
        context, "(command-line/help (table))",
        "t:1:1: command-line/help: the :name of a command must be a string that is not empty, "
        "not nil"));
    CHECK(gives(context, "(command-line/help (table :name \"x\" :option []))",
                "t:1:1: command-line/help: a command cannot have :option"));
    CHECK(gives(context, "(command-line/help (table :name \"x\" :options 1))",
                "t:1:1: command-line/help: the :options of a command must be a sequence, not 1"));
    CHECK(gives(context,
                "(command-line/help (table :name \"x\" :options [(table :name :a)]"
                "  :arguments [(table :name :a)]))",
                "t:1:1: command-line/help: more than one item has the :name :a"));
    CHECK(gives(context,
                "(command-line/help (table :name \"x\" :options [(table :name :a :short \"a\")"
                "  (table :name :b :short \"a\")]))",
                "t:1:1: command-line/help: more than one item has the :short \"a\""));
    CHECK(gives(
        context,
        "(command-line/help (table :name \"x\" :arguments [(table :name :a :type :boolean)]))",
        "t:1:1: command-line/help: the argument :a cannot be :boolean, which is only for "
        "options"));
    CHECK(gives(context,
                "(command-line/help (table :name \"x\" :arguments [(table :name :a :many true)"
                "  (table :name :b)]))",
                "t:1:1: command-line/help: only the last argument can have :many"));
    CHECK(
        gives(context,
              "(command-line/help (table :name \"x\" :arguments [(table :name :a :optional true)"
              "  (table :name :b)]))",
              "t:1:1: command-line/help: the argument :b is required, and comes after one that is "
              "not"));
    istle_context_destroy(context);
}

static void test_call_faults(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(command-line/parse-arguments full \"a\")",
                "t:1:1: command-line/parse-arguments: the arguments must be a sequence of strings, "
                "not \"a\""));
    CHECK(gives(context, "(command-line/parse-arguments full [\"a\" 1])",
                "t:1:1: command-line/parse-arguments: the arguments must be a sequence of strings, "
                "not [\"a\" "
                "1]"));
    CHECK(gives(context, "(command-line/parse-arguments full [] 5)",
                "t:1:1: command-line/parse-arguments: expected a command, its arguments and "
                "perhaps a function "
                "that reads the environment"));
    CHECK(gives(context, "(command-line/parse-arguments full [] first first)",
                "t:1:1: command-line/parse-arguments: expected a command, its arguments and "
                "perhaps a function "
                "that reads the environment"));
    istle_context_destroy(context);
}

/* The time grows with the number of arguments only. */
static void test_many_arguments(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(let (texts (map (function (i) (if (= (remainder i 2) 0) \"--tag=a\" \"b\"))"
                "                 (sequences/range 0 20000))"
                "      result (command-line/parse-arguments full texts))"
                "  [(length (get result :tag)) (length (get result :others))])",
                "[10000 9999]"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_requirements);
    RUN(test_forms);
    RUN(test_types);
    RUN(test_missing_and_repeated);
    RUN(test_errors);
    RUN(test_help_option);
    RUN(test_environment);
    RUN(test_help_text);
    RUN(test_description_faults);
    RUN(test_call_faults);
    RUN(test_many_arguments);
    return test_report("command_line");
}
