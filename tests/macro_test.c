#include "internal.h"
#include "test.h"

#include <string.h>

/* Covers core/expand.c, core/pattern.c and core/template.c. */

#define UNLESS                                                                                     \
    "(define unless (macro (c (rest body)) (template (if (unquote c) nil (do (unquote-splicing "   \
    "body))))))\n"
#define OR "(define or (macro (a b) (template (let (v (unquote a)) (if v v (unquote b))))))\n"

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(const char *source, const char *expected) {
    istle_context *context = istle_context_create(NULL);
    istle_value result;
    const char *actual;
    size_t length;
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = fault_line(istle_fault_message(context));
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    CHECK(context->depth == 0);
    istle_context_destroy(context);
    return same;
}

static void test_definition(void) {
    CHECK(gives("(define m (macro () 1))", "nil"));
    CHECK(gives("(define m (macro () 1)) (m)", "1"));
    CHECK(gives("(define m (macro ())) [(m)]", "[nil]"));
    CHECK(gives("(define m (macro))", "t:1:1: macro: expected a list of parameters"));
    CHECK(gives("(define m (macro (a a)))", "t:1:1: macro: repeated parameter: a"));
    CHECK(gives("(macro () 1)", "t:1:1: macro: only allowed as the value of define"));
    CHECK(gives("(let (m (macro () 1)) m)", "t:1:9: macro: only allowed as the value of define"));
    CHECK(gives("(function () (define m (macro () 1))) ((function () (define m (macro () 1))))",
                "t:1:53: define: only allowed outside function and let"));
    CHECK(gives("(define m (macro () 1)) (list m)", "t:1:31: m is a macro, not a value"));
    CHECK(gives("(define m (macro () 1)) (define m 2) m", "2"));
    CHECK(gives("(define f (function () (m))) (define m (macro () 1)) (f)",
                "t:1:24: m is a macro, and was not defined before the whole expression"));
    CHECK(gives("(define f (function (m) (m 1))) (define m (macro () 1)) (f -)", "-1"));
}

static void test_expansion(void) {
    CHECK(gives(UNLESS "(expand (quote (unless a b c)))", "(if a nil (do b c))"));
    CHECK(gives(UNLESS "(expand (quote (f [(unless a b)])))", "(f [(if a nil (do b))])"));
    CHECK(gives(UNLESS "(expand (quote (quote (unless a b))))", "(quote (unless a b))"));
    CHECK(gives(UNLESS "(expand (quote (template ((unless a) (unquote (unless a b))))))",
                "(template ((unless a) (unquote (if a nil (do b)))))"));
    CHECK(gives(UNLESS "(expand (quote (unless a (unless b c))))",
                "(if a nil (do (if b nil (do c))))"));
    /* Local names hide macros only where they are visible. */
    CHECK(gives("(define m (macro () 1)) (expand (quote [(function (m) (m)) (m)]))",
                "[(function (m) (m)) 1]"));
    CHECK(gives("(define m (macro () 1)) (expand (quote (function (a (rest m)) (m))))",
                "(function (a (rest m)) (m))"));
    CHECK(gives("(define m (macro () 1)) (expand (quote [(let (a (m) m (m) b (m)) (m)) (m)]))",
                "[(let (a 1 m 1 b (m)) (m)) 1]"));
    /* Malformed code is left for the evaluator. */
    CHECK(gives(
        "(expand (quote ((let) (let x) (let (a)) (let (1 2)) (function) (function x) (quote) ())))",
        "((let) (let x) (let (a)) (let (1 2)) (function) (function x) (quote) ())"));
    CHECK(gives("(expand)", "t:1:1: expand: expected 1 argument, got 0"));
    CHECK(gives("(define m (macro () (quote (m)))) (m)",
                "t:1:35: in macro m: macro expansion is nested too deeply"));
    CHECK(gives("(define m (macro () (expand (quote (m))))) (m)",
                "t:1:21: macro expansion is nested too deeply"));
    CHECK(gives("(define deep (function (n form) (if (= n 0) form (deep (- n 1) (list form)))))"
                "(expand (deep 100000 1))",
                "t:1:79: macro expansion is nested too deeply"));
}

static void test_patterns(void) {
    CHECK(gives("(expand (quote (let ([a b] v) a)))",
                "(let (whole.1 v a (take.element whole.1 0) b (take.element "
                "whole.1 1)) a)"));
    CHECK(gives("(expand (quote (function ((table :k a) (rest c)) a)))",
                "(function (whole.1 (rest c)) (let (a (take.value whole.1 :k)) a))"));
    /* Parts are names like any other, so they hide macros. */
    CHECK(gives("(define m (macro () 1)) (let ([m] [(function () 2)]) (m))", "2"));
    CHECK(gives("(define m (macro ([name value]) (template (let ((unquote name) (unquote value)) "
                "(unquote name))))) (m (x 3))",
                "3"));
    /* Templates give unique names to the parts, and the words of patterns keep their meaning. */
    CHECK(gives("(define m (macro (body) (template (let ([x (table :k y)] [1 (table :k 2)]) "
                "[x y (unquote body)])))) (let (x 8 y 9) (m [x y]))",
                "[1 2 [8 9]]"));
    CHECK(gives("(define m (macro (v) (template (let (rest 5 table 6 [a (rest b)] (unquote v)) "
                "[rest table a b])))) (m [1 2])",
                "[5 6 1 [2]]"));
    CHECK(gives("(define m (macro (v) (template (let (table 6 (table :k k) (unquote v)) "
                "[table k])))) (m (table :k 1))",
                "[6 1]"));
    CHECK(gives("(define m (macro (names v) (template (let ([(unquote-splicing names)] "
                "(unquote v)) (list (unquote-splicing names)))))) (m (a b) [1 2])",
                "(1 2)"));
    CHECK(gives("(define m (macro (parts v) (template (let ((table (unquote-splicing parts) :c c) "
                "(unquote v)) [a c])))) (m (:a a) (table :a 1 :c 2))",
                "[1 2]"));
    /* What expand gives can call the functions of patterns, which check their arguments. */
    CHECK(gives("(define call (macro ((rest arguments)) (prepend (first (get (get (expand (quote "
                "(let ([a] v) a))) 1) 3)) arguments))) (call)",
                "t:1:119: in macro call: pattern: expected 2 arguments, got 0"));
}

static void test_faults_in_patterns(void) {
    CHECK(gives("(let ([a] nil) a)", "t:1:8: pattern: expected a list or a vector, got nil"));
    CHECK(gives("(let ((table :a a) [1]) a)", "t:1:17: pattern: expected a table, got a vector"));
    CHECK(gives("(let ([] [1]) 1)", "t:1:1: pattern: expected at least one name"));
    CHECK(gives("(let ((table) 1) 1)", "t:1:1: pattern: expected at least one name"));
    CHECK(gives("(let ([a [b a]] [1 [2 3]]) a)", "t:1:1: pattern: repeated name: a"));
    CHECK(gives("(let ([a 1] [1 2]) a)", "t:1:1: expected a name, got an integer"));
    CHECK(gives("(let ([if] [1]) 1)", "t:1:1: if is a special form and cannot be redefined"));
    CHECK(gives("(let ([(rest a) b] [1]) a)",
                "t:1:1: pattern: (rest name) must be the last element"));
    CHECK(gives("(let ([(rest [a])] [1]) a)", "t:1:1: expected a name, got a vector"));
    CHECK(gives("(let ((table a b) 1) b)", "t:1:1: pattern: a key must be a keyword, a string, "
                                           "an integer or a boolean, got a symbol"));
    CHECK(gives("(let ((table :a) 1) 1)", "t:1:1: pattern: expected a name after each key"));
    CHECK(gives("(let ([a]) a)", "t:1:1: let: expected a list of names and values"));
    CHECK(gives("(loop ([a] [1]) (again 1 2))", "t:1:17: again: expected 1 value, got 2"));
    CHECK(gives("(function ([a b] a) a)", "t:1:1: function: repeated parameter: a"));
    CHECK(gives("(function ((rest a) [b]) a)",
                "t:1:1: function: (rest a) must be the last parameter"));
    CHECK(gives("(function ([a]) a) ((function ([a]) a))", "t:1:20: expected 1 argument, got 0"));
    CHECK(gives("(define [a] [1])", "t:1:1: expected a name, got a vector"));
    /* Code that never runs never faults. */
    CHECK(gives("(function () (let ([] 1) 1)) (if false (let ([a a] 1) 1) 2)", "2"));
    CHECK(
        gives("(define deep (function (n form) (if (= n 0) form (deep (- n 1) [form]))))"
              "(define m (macro () (template (let ((unquote (deep 100000 (quote a))) 1) 2)))) (m)",
              "t:1:153: in macro m: pattern is nested too deeply"));
}

static void test_match(void) {
    CHECK(gives("(expand (quote (match v [1 a] a other 2)))",
                "(let (whole.1 v) (if (fits.pattern whole.1 (quote [1 a])) "
                "(let (a (take.element whole.1 1)) a) (let (other whole.1) 2)))"));
    CHECK(gives("(expand (quote (match v (where [a] b) c)))",
                "(let (whole.1 v) (if (if (fits.pattern whole.1 (quote [a])) "
                "(let (a (take.element whole.1 0)) b)) (let (a (take.element "
                "whole.1 0)) c) "
                "(no.match whole.1)))"));
    CHECK(gives("(expand (quote (match v (error [1] [a]) a other other)))",
                "(let (whole.1 v) (if (fits.pattern whole.1 (quote (error [1] [a]))) "
                "(let (whole.2 (take.error whole.1 1) a (take.element whole.2 0)) a) "
                "(let (other whole.1) other)))"));
    /* A wrong one stays as it is. */
    CHECK(gives("(expand (quote (match v (or a) 1)))", "(match v (or a) 1)"));
    /* Names hide macros in results and conditions, but not in the value. */
    CHECK(gives("(define m (macro () 1)) (match m2 [m] 1)", "t:1:32: undefined name: m2"));
    CHECK(
        gives("(define m (macro () 1)) (match [(function () 2)] (where [m] (= (m) 2)) (m))", "2"));
    /* Templates give unique names to the parts, and the words of patterns keep their meaning. */
    CHECK(gives("(define m (macro (v body) (template (match (unquote v) (where [x (table :k y)] x) "
                "[x y (unquote body)] (error x) [x (unquote body)])))) "
                "(let (x 8 y 9) [(m [1 (table :k 2)] [x y]) (m (error :a \"b\") x)])",
                "[[1 2 [8 9]] [:a 8]]"));
    CHECK(gives("(define m (macro (v) (template (let (or 1 error 2 where 3 table 4 rest 5) "
                "(match (unquote v) (error (or :a :b)) error (where [a (rest b)] a) "
                "[or where rest b] (table) table))))) [(m (error :b \"\")) (m [1 2]) (m (table))]",
                "[2 [1 3 5 [2]] 4]"));
    CHECK(gives("(define m (macro (v (rest branches)) (template (match (unquote v) "
                "(unquote-splicing branches) other [:other other])))) [(m 1 1 :one) (m 2 1 :one)]",
                "[:one [:other 2]]"));
    /* What expand gives can call the functions of match, which check their arguments. */
    CHECK(gives(
        "(define call (macro ((rest arguments)) (prepend (first (get (get (expand (quote "
        "(match v 1 1))) 2) 1)) arguments))) [(call [1] []) (call 1 ()) (call 1 (quote (a b)))]",
        "[false false false]"));
    CHECK(gives("(define call (macro ((rest arguments)) (prepend (first (get (get (expand (quote "
                "(match v 1 1))) 2) 1)) arguments))) (call)",
                "t:1:117: in macro call: pattern: expected 2 arguments, got 0"));
}

static void test_faults_in_match(void) {
    CHECK(gives("(match 5 1 2)", "t:1:1: match: no pattern for 5"));
    CHECK(gives("(match \"a\" [] 2)", "t:1:1: match: no pattern for \"a\""));
    CHECK(gives("(match [:line 3] [:box] 2)", "t:1:1: match: no pattern for [:line 3]"));
    CHECK(gives("(match)", "t:1:1: match: expected a value, then patterns and their results"));
    CHECK(gives("(match 1)", "t:1:1: match: expected a value, then patterns and their results"));
    CHECK(gives("(match 1 2)", "t:1:10: match: expected a result after each pattern"));
    CHECK(gives("(match 1 a 2 3 4)", "t:1:10: match: no value reaches the patterns after a"));
    CHECK(gives("(match 1 [a a] 2)", "t:1:10: pattern: repeated name: a"));
    CHECK(gives("(match 1 (or) 2)", "t:1:10: pattern: or expected at least one value"));
    CHECK(gives("(match 1 (or 1 [2]) 2)",
                "t:1:10: pattern: or expected only fixed values, such as numbers, strings and "
                "keywords, got a vector"));
    CHECK(gives("(match 1 (a b) 2)",
                "t:1:10: pattern: expected a name, a fixed value or a pattern, got a list"));
    CHECK(gives("(match 1 [(where a a)] 2)", "t:1:10: pattern: expected (where pattern condition), "
                                             "which cannot be inside another pattern"));
    CHECK(gives("(match 1 (where a) 2)", "t:1:10: pattern: expected (where pattern condition), "
                                         "which cannot be inside another pattern"));
    CHECK(gives("(match 1 (error) 2)", "t:1:10: pattern: expected (error kind message data), where "
                                       "the last two are optional"));
    CHECK(gives("(match 1 (table :a) 2)", "t:1:10: pattern: expected a pattern after each key"));
    CHECK(
        gives("(match 1 [(rest a) b] 2)", "t:1:10: pattern: (rest name) must be the last element"));
    CHECK(gives("(match 1 if 2)", "t:1:10: if is a special form and cannot be redefined"));
    CHECK(gives("(let (match 1) 2)", "t:1:1: match is a special form and cannot be redefined"));
    CHECK(gives("match", "t:1:1: match is a special form, not a value"));
    /* Only match has these patterns. */
    CHECK(gives("(let ((error a) 1) a)", "t:1:1: expected a name, got a list"));
    CHECK(gives("(let ([1] [1]) 1)", "t:1:1: expected a name, got an integer"));
    /* Code that never runs never faults, and a wrong match says so rather than again. */
    CHECK(gives("(if false (match) 2)", "2"));
    CHECK(gives("(loop (i 0) (match i a (again 1) b 2))",
                "t:1:22: match: no value reaches the patterns after a"));
    CHECK(gives("(loop (i 0) (match (again 1) a a))",
                "t:1:20: again: only allowed in tail position of loop"));
    CHECK(gives("(define deep (function (n form) (if (= n 0) form (deep (- n 1) [form]))))"
                "(define m (macro () (template (match 1 (unquote (deep 100000 1)) 2)))) (m)",
                "t:1:145: in macro m: pattern is nested too deeply"));
}

static void test_match_by_type(void) {
    /* The names go straight to the parts, as in the pattern inside. */
    CHECK(gives("(expand (quote (match v (type :integer n) n [(type :list [a])] a)))",
                "(let (whole.1 v) (if (fits.pattern whole.1 (quote (type :integer n))) "
                "(let (n whole.1) n) (if (fits.pattern whole.1 (quote [(type :list [a])])) "
                "(let (whole.2 (take.element whole.1 0) a (take.element whole.2 0)) a) "
                "(no.match whole.1))))"));
    CHECK(gives("(expand (quote (match v (type :nil) 1 (type (or :list :table) (type :list)) 2)))",
                "(let (whole.1 v) (if (fits.pattern whole.1 (quote (type :nil))) 1 "
                "(if (fits.pattern whole.1 (quote (type (or :list :table) (type :list)))) 2 "
                "(no.match whole.1))))"));
    CHECK(gives("(match [1 \"a\"] (type :list) 1 (type :vector [(type :string)]) 2 "
                "(type :vector [n (type :string s)]) [s n])",
                "[\"a\" 1]"));
    /* It never accepts every value, so other patterns can come after it. */
    CHECK(gives("(match 1.0 (type :integer n) n (type :float n) [n])", "[1.0]"));
    CHECK(gives("(match 1.0 (type (or :integer :string)) 1)", "t:1:1: match: no pattern for 1.0"));
    /* In templates, its names are unique, and its word and its types keep their meaning. */
    CHECK(gives("(define m (macro (v body) (template (match (unquote v) (type :integer n) "
                "[n (unquote body)] [(type (or :string :nil)) (type :list [n])] n "
                "(where (type :string n) (= n \"a\")) [n n (unquote body)])))) "
                "(let (n 8) [(m 1 n) (m \"a\" n) (m [nil (list 7)] n)])",
                "[[1 8] [\"a\" \"a\" 8] 7]"));
    CHECK(gives("(define m (macro (v types) (template (let (type 1 or 2) (match (unquote v) "
                "(type (or :list :table) or) [type or] (type (unquote types) type) [or type]))))) "
                "[(m (table) :nil) (m 5 (or :float :integer))]",
                "[[1 (table)] [2 5]]"));
    CHECK(gives("(define m (macro (v (rest parts)) (template (match (unquote v) "
                "(type (unquote-splicing parts)) 1 other 2)))) [(m 5 :integer) (m 5 :list a)]",
                "[1 2]"));
    /* The names of types are those of type-of. */
    CHECK(gives("(define name (function (v) (match v (type :nil) :nil (type :boolean) :boolean "
                "(type :integer) :integer (type :float) :float (type :string) :string "
                "(type :buffer) :buffer (type :symbol) :symbol (type :keyword) :keyword "
                "(type :list) :list (type :vector) :vector (type :table) :table "
                "(type :error) :error (type :function) :function (type :fiber) :fiber "
                "(type :cell) :cell (type :channel) :channel))) "
                "[(name nil) (name true) (name 1) (name 1.0) (name \"\") (name (buffer)) "
                "(name (quote a)) (name :a) (name ()) (name []) (name (table)) "
                "(name (error :a \"\")) (name first) (name (start list)) (name (cell 1)) "
                "(name (channel 1))]",
                "[:nil :boolean :integer :float :string :buffer :symbol :keyword :list :vector "
                ":table :error :function :fiber :cell :channel]"));
    /* What expand gives can call the function that compares with anything. */
    CHECK(
        gives("(define call (macro ((rest arguments)) (prepend (first (get (get (expand (quote "
              "(match v 1 1))) 2) 1)) arguments))) [(call 1 (quote (type))) "
              "(call 1 (quote (type 1))) (call 1 (quote (type ()))) (call 1 (quote (type (or 1)))) "
              "(call 1 (quote (type (or :list :integer) a)))]",
              "[false false false false true]"));
}

static void test_faults_in_types(void) {
    CHECK(gives("(match 1 (type) 2)", "t:1:10: pattern: expected (type :integer pattern), where "
                                      "the last one is optional"));
    CHECK(gives("(match 1 (type :integer a b) 2)", "t:1:10: pattern: expected (type :integer "
                                                   "pattern), where the last one is optional"));
    CHECK(gives("(match 1 (type integer n) 2)",
                "t:1:10: pattern: expected a type, such as :integer, got a symbol"));
    CHECK(gives("(match 1 (type (:integer) n) 2)",
                "t:1:10: pattern: expected a type, such as :integer, got a list"));
    CHECK(gives("(match 1 (type (or) n) 2)", "t:1:10: pattern: or expected at least one type"));
    CHECK(gives("(match 1 (type (or :integer 1) n) 2)",
                "t:1:10: pattern: expected a type, such as :integer, got an integer"));
    /* A type that does not exist is a fault even when another pattern would fit. */
    CHECK(gives("(match 1 1 2 (type :number n) n)", "t:1:14: pattern: no type is called :number"));
    CHECK(gives("(match 1 (type (or :integer :sequence) n) n)",
                "t:1:10: pattern: no type is called :sequence"));
    CHECK(gives("(if false (match 1 (type :number n) n) 2)", "2"));
    CHECK(gives("(match 1 [a (type :integer a)] 2)", "t:1:10: pattern: repeated name: a"));
    CHECK(gives("(match 1 (type :integer if) 2)",
                "t:1:10: if is a special form and cannot be redefined"));
    CHECK(gives("(match 1 (type :integer (where a a)) 2)",
                "t:1:10: pattern: expected (where pattern condition), which cannot be inside "
                "another pattern"));
    CHECK(gives("(match 1 (or (type :integer)) 2)",
                "t:1:10: pattern: or expected only fixed values, such as numbers, strings and "
                "keywords, got a list"));
    /* Only match has it. */
    CHECK(gives("(let ((type :integer n) 1) n)", "t:1:1: expected a name, got a list"));
    CHECK(gives("(let ([(type :integer n)] [1]) n)", "t:1:1: expected a name, got a list"));
    CHECK(gives("(function ((type :integer n)) n)", "t:1:1: expected a name, got a list"));
    CHECK(gives("(define deep (function (n form) (if (= n 0) form (deep (- n 1) (list (quote type) "
                ":list form))))) (define m (macro () (template (match 1 (unquote (deep 100000 1)) "
                "2)))) (m)",
                "t:1:170: in macro m: pattern is nested too deeply"));
}

static void test_templates(void) {
    CHECK(gives("(template a)", "a"));
    CHECK(gives("(template (a (unquote (+ 1 2)) [b (unquote 4)] ()))", "(a 3 [b 4] ())"));
    CHECK(gives("(template ((unquote-splicing [1 2]) (unquote-splicing ()) [(unquote-splicing "
                "(quote (3 4)))]))",
                "(1 2 [3 4])"));
    CHECK(gives("(template (quote (a (unquote 1) (unquote-splicing [2]))))", "(quote (a 1 2))"));
    CHECK(gives("(template)", "t:1:1: template: expected one form"));
    CHECK(gives("(template (a (unquote)))", "t:1:14: unquote: expected one expression"));
    CHECK(gives("(template [a (unquote 1 2)])", "t:1:14: unquote: expected one expression"));
    CHECK(gives("(template (a (unquote missing)))", "t:1:23: undefined name: missing"));
    CHECK(gives("(template (a (unquote-splicing 1)))",
                "t:1:14: unquote-splicing: expected a list or a vector, got an integer"));
    CHECK(gives("(template (unquote-splicing [1]))",
                "t:1:1: unquote-splicing: only allowed inside a list or a vector"));
    CHECK(gives("(template (a (template b)))",
                "t:1:14: template: cannot be inside another template"));
    CHECK(gives("(unquote 1)", "t:1:1: unquote: only allowed inside template"));
    CHECK(gives("(unquote-splicing 1)", "t:1:1: unquote-splicing: only allowed inside template"));
    /* A gap can propagate an error. */
    CHECK(gives("((function () (template [(a (unquote (try (error :k \"m\"))))])))",
                "(error :k \"m\")"));
}

static void test_unique_names(void) {
    CHECK(gives(OR "(let (v 5) (or false v))", "5"));
    CHECK(gives("(template (do v (let (v 1 w v) (f v w)) (quote v)))",
                "(do v.1 (let (v.1 1 w.2 v.1) (f v.1 w.2)) (quote v))"));
    CHECK(gives("(template (function (a (rest rest)) (rest a)))",
                "(function (a.1 (rest rest.2)) (rest.2 a.1))"));
    /* Gaps and what they bring keep their names. */
    CHECK(gives("(let (p (quote (v))) (template (let ((unquote (quote v)) 1 a v) (function "
                "(unquote p) v))))",
                "(let (v 1 a.1 v) (function (v) v))"));
    CHECK(gives("(template (let ((unquote-splicing (quote (x 1))) a x) a))",
                "(let (x 1 a.1 x) a.1)"));
    CHECK(
        gives("(template (function ((unquote-splicing (quote (x y)))) x))", "(function (x y) x)"));
    CHECK(gives("(template (function (unquote-splicing [(quote (x)) (quote x)])))",
                "(function (x) x)"));
    CHECK(gives("(template (define v 1))", "(define v 1)"));
    CHECK(gives("[(unique-symbol (quote a)) (unique-symbol (quote a)) (unique-symbol "
                "(unique-symbol (quote b)))]",
                "[a.1 a.2 b.4]"));
    CHECK(gives("(= (unique-symbol (quote a)) (unique-symbol (quote a)))", "false"));
    CHECK(gives("(unique-symbol \"a\")", "t:1:1: unique-symbol: expected a symbol, got a string"));
    CHECK(gives("a.1", "t:1:2: unexpected character: ."));
}

static void test_positions(void) {
    /* Code of the caller keeps its positions. */
    CHECK(gives(UNLESS "(unless false\n  (first 1))",
                "t:3:3: first: expected a list or a vector, got an integer"));
    CHECK(gives(UNLESS "(unless\n (first 1))",
                "t:3:3: first: expected a list or a vector, got an integer"));
    CHECK(gives(UNLESS "(unless [1\n missing])", "t:3:2: undefined name: missing"));
    /* Code of the macro has the position of the call. */
    CHECK(gives("(define m (macro (x) (template (first (unquote x)))))\n (m 1)",
                "t:2:2: in macro m: first: expected a list or a vector, got an integer"));
    CHECK(gives("(define m (macro () (quote (list [(first 1)]))))\n (m)",
                "t:2:2: in macro m: first: expected a list or a vector, got an integer"));
    CHECK(gives(UNLESS "(unless missing 1)", "t:2:1: in macro unless: undefined name: missing"));
    /* When a macro uses another, the one in the source counts. */
    CHECK(gives(
        "(define a (macro () (quote (first 1)))) (define b (macro () (quote (list (a)))))\n(b)",
        "t:2:1: in macro b: first: expected a list or a vector, got an integer"));
    CHECK(gives("(define f (macro (x) (template (list (unquote x)))))"
                "(define a (macro () (quote (first 1))))\n(f\n (a))",
                "t:3:3: in macro a: first: expected a list or a vector, got an integer"));
}

static void test_misuse(void) {
    CHECK(gives(UNLESS "(list (unless))", "t:2:7: unless: expected at least 1 argument, got 0"));
    CHECK(gives(OR "(function () (or 1))", "t:2:14: or: expected 2 arguments, got 1"));
    CHECK(gives("(define m (macro (x) (error :invalid-form \"no pairs\")))\n(function () (m 1))",
                "t:2:14: in macro m: uncaught error: (error :invalid-form \"no pairs\")"));
    CHECK(gives("(define m (macro (x) (try (error :a \"b\")) 1))\n(m 1)",
                "t:2:1: in macro m: uncaught error: (error :a \"b\")"));
    /* A defect in the macro itself is where it is. */
    CHECK(gives("(define m (macro (x)\n (first x)))\n(m 1)",
                "t:2:2: first: expected a list or a vector, got an integer"));
}

static void test_rest_parameters(void) {
    CHECK(gives("((function ((rest all)) all))", "()"));
    CHECK(gives("((function (a (rest all)) all) 1 2 3)", "(2 3)"));
    CHECK(gives("((function (a b (rest all)) all) 1)",
                "t:1:1: expected at least 2 arguments, got 1"));
    CHECK(gives("((function ((rest all)) all) 1 missing)", "t:1:32: undefined name: missing"));
    CHECK(
        gives("(function ((rest a) b) 1)", "t:1:1: function: (rest a) must be the last parameter"));
    CHECK(gives("(function (a (rest a)) 1)", "t:1:1: function: repeated parameter: a"));
    CHECK(gives("(function ((rest a b)) 1)", "t:1:1: expected a name, got a list"));
    CHECK(gives("(function ((rest 1)) 1)", "t:1:1: expected a name, got an integer"));
    CHECK(
        gives("(function ((rest let)) 1)", "t:1:1: let is a special form and cannot be redefined"));
}

static void test_public_api(void) {
    istle_context *context = istle_context_create(NULL);
    const char *source = "(define m (macro () 1))";
    istle_value result;
    CHECK(istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK);
    CHECK(istle_global_get(context, "m", &result) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(context), "m is a macro, not a value") == 0);
    CHECK(istle_global_define(context, "m", istle_integer(context, 1)) == ISTLE_OK);
    CHECK(istle_global_get(context, "m", &result) == ISTLE_OK);
    istle_context_destroy(context);
}

/* A fault deep in a form lets go of the parts already made. */
static void test_faults_inside_forms(void) {
    static const char *const forms[] = {
        "(let (a (list 1 2) b (broken)) a)", "(let (a 1) (list a) (broken))",
        "(function (a) (list a) (broken))",  "(if 1 [2 (broken)])",
        "(define x (do 1 (broken)))",
    };
    for (size_t i = 0; i < sizeof forms / sizeof forms[0]; i++) {
        char source[256];
        snprintf(source, sizeof source, "(define broken (macro () (error :k \"no\"))) %s",
                 forms[i]);
        istle_context *context = istle_context_create(NULL);
        CHECK(istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_FAULT);
        CHECK(strstr(istle_fault_message(context), "in macro broken: uncaught error: ") != NULL);
        istle_context_destroy(context);
    }
    static const char fault[] = "unquote-splicing: expected a list or a vector, got an integer";
    static const char *const templates[] = {
        "(template (function ((unquote-splicing 1)) a))",
        "(template (function (a) a [(unquote-splicing 1)]))",
        "(template (let (a (unquote-splicing 1)) a))",
        "(template (do a (b (unquote-splicing 1))))",
    };
    for (size_t i = 0; i < sizeof templates / sizeof templates[0]; i++) {
        istle_context *context = istle_context_create(NULL);
        CHECK(istle_evaluate(context, "t", templates[i], strlen(templates[i]), NULL) ==
              ISTLE_FAULT);
        CHECK(strstr(istle_fault_message(context), fault) != NULL);
        istle_context_destroy(context);
    }
}

int main(void) {
    RUN(test_definition);
    RUN(test_expansion);
    RUN(test_patterns);
    RUN(test_faults_in_patterns);
    RUN(test_match);
    RUN(test_faults_in_match);
    RUN(test_match_by_type);
    RUN(test_faults_in_types);
    RUN(test_templates);
    RUN(test_unique_names);
    RUN(test_positions);
    RUN(test_misuse);
    RUN(test_rest_parameters);
    RUN(test_public_api);
    RUN(test_faults_inside_forms);
    return test_report("macro");
}
