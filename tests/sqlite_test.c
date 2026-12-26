#define _DEFAULT_SOURCE /* mkdtemp */
#define _DARWIN_C_SOURCE

#include "../libraries/sqlite/connection.h"

#include "istle.h"
#include "test.h"
#include "use.h"

#include <dirent.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Covers libraries/sqlite/. The tests run inside an empty directory of their own. */

istle_init istle_event_loop_init;
istle_init istle_clock_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_sqlite_init;

/* A statement that never ends, and one that gives the numbers from 1 to ?. */
#define ENDLESS                                                                                    \
    "\"with recursive c(x) as (select 1 union all select x + 1 from c) select count(*) from c\""
#define NUMBERS                                                                                    \
    "\"with recursive c(x) as (select 1 union all select x + 1 from c where x < ?) select x from " \
    "c\""

static istle_context *create_context(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_clock_init, "clock") == ISTLE_OK);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK);
    CHECK(load_and_use(context, istle_sqlite_init, "sqlite") == ISTLE_OK);
    return context;
}

/* Evaluates the source and compares the last value, as text, or the first line of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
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
    return same;
}

/* A context with a database in memory, as d, that has a table t with a column a. */
static istle_context *create_with_table(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define d (sqlite/open-database :memory))"
                "(sqlite/execute-statement d \"create table t (a unique)\")"
                "(define all (function (database)"
                "  (map (function (row) (get row \"a\"))"
                "    (sqlite/query-database database \"select a from t order by a\"))))"
                "(define add (function (database value)"
                "  (sqlite/execute-statement database \"insert into t values (?)\" [value])))"
                "nil",
                "nil"));
    return context;
}

static int count_files(void) {
    int count = 0;
    DIR *directory = opendir(".");
    CHECK(directory != NULL);
    while (directory != NULL && readdir(directory) != NULL) {
        count++;
    }
    if (directory != NULL) {
        closedir(directory);
    }
    return count - 2; /* without "." and ".." */
}

static int count_descriptors(void) {
    int count = 0;
    struct stat status;
    for (int i = 0; i < 256; i++) {
        count += fstat(i, &status) == 0;
    }
    return count;
}

static void test_values(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define d (sqlite/open-database :memory))"
                "(define same (function (value)"
                "  (get (first (sqlite/query-database d \"select ? as v\" [value])) \"v\")))"
                "[(same nil) (same true) (same false) (same -9223372036854775808) (same 1.0)"
                " (same \"\") (same \"\xc3\xa9\\\"\") (same (buffer)) (same (buffer 0 255 0))]",
                "[nil 1 0 -9223372036854775808 1.0 \"\" \"\xc3\xa9\\\"\" (buffer) "
                "(buffer 0 255 0)]"));
    CHECK(gives(context, "(= (same (string (buffer 97 0 98))) (string (buffer 97 0 98)))", "true"));
    CHECK(gives(context, "(sqlite/query-database d \"select ? as a\" (quote (1)))",
                "[(table \"a\" 1)]"));
    CHECK(gives(context,
                "(sqlite/query-database d \"select :a + :b + :a as sum\" (table :a 1 \"b\" 2))",
                "[(table \"sum\" 4)]"));
    CHECK(gives(context, "(sqlite/query-database d \"select 1 as a where 0\")", "[]"));
    CHECK(gives(context,
                "(let (rows (sqlite/query-database d \"select ?2 as a, ?1 as b\" [1 2]))"
                "  (= rows [(table \"a\" 2 \"b\" 1)]))",
                "true"));
    CHECK(gives(context, "(sqlite/query-database d \"select 9e999 as a\")",
                "(error :database-failed \"cannot read a row: a number is infinite\" "
                "(table :code 20))"));
    CHECK(gives(context, "(sqlite/query-database d \"select cast(x'ff' as text) as a\")",
                "(error :database-failed \"cannot read a row: a text is not valid UTF-8\" "
                "(table :code 20))"));
    CHECK(gives(context, "(sqlite/query-database d \"select 1 as a -- the end \")",
                "[(table \"a\" 1)]"));
    CHECK(gives(context, "(sqlite/query-database d \"select 1 as a; ; /* the end */ \")",
                "[(table \"a\" 1)]"));
    istle_context_destroy(context);
}

static void test_large_results(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define d (sqlite/open-database :memory))"
                "(define rows (sqlite/query-database d " NUMBERS " [50000]))"
                "[(length rows) (first rows) (get rows 4096) (get rows 49999)]",
                "[50000 (table \"x\" 1) (table \"x\" 4097) (table \"x\" 50000)]"));
    CHECK(gives(context,
                "(map (function (row) (length (get row \"b\")))"
                "  (sqlite/query-database d \"select zeroblob(1000000) as b union all "
                "select zeroblob(300000)\"))",
                "[1000000 300000]"));
    /* An error far into the rows, after some of them were handed over. */
    CHECK(gives(context,
                "(get (error-data (sqlite/query-database d"
                "  \"with recursive c(x) as (select 1 union all select x + 1 from c where x < 9999)"
                " select case x when 9000 then cast(x'ff' as text) else x end as y from c\")) "
                ":kind)",
                ":database-failed"));
    CHECK(gives(context,
                "(get (error-data (sqlite/query-database d"
                "  \"with recursive c(x) as (select 1 union all select x + 1 from c where x < 9999)"
                " select abs(case x when 9000 then -9223372036854775808 else x end) as y from "
                "c\")) :message)",
                "\"cannot run the statement: integer overflow\""));
    CHECK(gives(context, "(sqlite/query-database d \"select 1 as a\")", "[(table \"a\" 1)]"));
    istle_context_destroy(context);
}

static void test_changes(void) {
    istle_context *context = create_with_table();
    CHECK(gives(context,
                "[(sqlite/execute-statement d \"insert into t values (1), (2), (3)\")"
                " (sqlite/execute-statement d \"create table u (b)\")"
                " (sqlite/execute-statement d \"update t set a = a + 10 where a > 1\")"
                " (sqlite/execute-statement d \"update t set a = 0 where a > 100\")"
                " (sqlite/execute-statement d \"delete from t\")"
                " (sqlite/query-database d \"insert into t values (7) returning a + 1 as next\")]",
                "[3 0 2 0 3 [(table \"next\" 8)]]"));
    istle_context_destroy(context);
}

static void test_errors(void) {
    istle_context *context = create_with_table();
    CHECK(gives(context, "(add d 1)", "1"));
    CHECK(gives(context, "(add d 1)",
                "(error :constraint-failed \"cannot run the statement: UNIQUE constraint failed: "
                "t.a\" (table :code 2067))"));
    CHECK(gives(context, "(sqlite/query-database d \"select * from none\")",
                "(error :database-failed \"cannot run the statement: no such table: none\" "
                "(table :code 1))"));
    CHECK(gives(context, "(get (error-data (sqlite/query-database d \"selec\")) :kind)",
                ":database-failed"));
    CHECK(gives(
        context,
        "(sqlite/execute-statement d \"create table parent (id integer primary key)\")"
        "(sqlite/execute-statement d \"create table child (id references parent)\")"
        "(get (error-data (sqlite/execute-statement d \"insert into child values (1)\")) :kind)",
        ":constraint-failed"));
    CHECK(gives(context, "(sqlite/open-database \"none/file.db\")",
                "(error :database-failed \"cannot open none/file.db: unable to open database "
                "file\" (table :code 14))"));
    CHECK(
        gives(context, "(get (error-data (sqlite/open-database \"\")) :kind)", ":database-failed"));
    CHECK(gives(context, "(get (error-data (sqlite/open-database \".\")) :kind)",
                ":database-failed"));
    FILE *file = fopen("text", "wb");
    CHECK(file != NULL && fputs("This is not a database, but text that is long enough.", file) > 0);
    if (file != NULL) {
        fclose(file);
    }
    CHECK(gives(context, "(sqlite/open-database \"text\")",
                "(error :database-failed \"cannot open text: file is not a database\" "
                "(table :code 26))"));
    CHECK(unlink("text") == 0);
    CHECK(count_files() == 0);
    istle_context_destroy(context);
}

static void test_faults(void) {
    static const char *const cases[][2] = {
        {"(sqlite/open-database)", "sqlite/open-database: expected a path and maybe options"},
        {"(sqlite/open-database 1)", "sqlite/open-database: expected a path, a string, or :memory"},
        {"(sqlite/open-database :disk)",
         "sqlite/open-database: expected a path, a string, or :memory"},
        {"(sqlite/open-database (string (buffer 97 0)))",
         "sqlite/open-database: a path cannot have a null byte"},
        {"(sqlite/open-database :memory 1)", "sqlite/open-database: expected a table of options"},
        {"(sqlite/open-database :memory (table :modes :read))",
         "sqlite/open-database: the options are :mode and :busy-limit"},
        {"(sqlite/open-database :memory (table \"mode\" :read))",
         "sqlite/open-database: the options are :mode and :busy-limit"},
        {"(sqlite/open-database :memory (table :mode \"read\"))",
         "sqlite/open-database: the mode is :read or :write"},
        {"(sqlite/open-database :memory (table :busy-limit -1))",
         "sqlite/open-database: expected milliseconds, 0 or more, as :busy-limit"},
        {"(sqlite/query-database d)",
         "sqlite/query-database: expected a database, a statement and maybe parameters"},
        {"(sqlite/query-database 1 \"select 1\")",
         "sqlite/query-database: expected a database or a transaction"},
        {"(sqlite/query-database d :select)",
         "sqlite/query-database: expected a statement, a string"},
        {"(sqlite/query-database d (string (buffer 97 0)))",
         "sqlite/query-database: a statement cannot have a null byte"},
        {"(sqlite/query-database d \"\")", "sqlite/query-database: expected a statement, got none"},
        {"(sqlite/query-database d \"-- nothing\")",
         "sqlite/query-database: expected a statement, got none"},
        {"(sqlite/query-database d \"select 1; select 2\")",
         "sqlite/query-database: expected a single statement"},
        {"(sqlite/query-database d \"select 1; nonsense\")",
         "sqlite/query-database: expected a single statement"},
        {"(sqlite/query-database d \"select 1 as a, 2 as a\")",
         "sqlite/query-database: two columns are named a: rename one with as"},
        {"(sqlite/query-database d \"delete from t\")",
         "sqlite/query-database: the statement gives no rows, so it is for "
         "sqlite/execute-statement"},
        {"(sqlite/execute-statement d \"select 1\")",
         "sqlite/execute-statement: the statement gives rows, so it is for sqlite/query-database"},
        {"(sqlite/query-database d \"select 1\" 1)",
         "sqlite/query-database: expected a vector or a table of parameters"},
        {"(sqlite/query-database d \"select ?\")",
         "sqlite/query-database: expected 1 values for the parameters, got 0"},
        {"(sqlite/query-database d \"select 1\" [1])",
         "sqlite/query-database: expected 0 values for the parameters, got 1"},
        {"(sqlite/query-database d \"select ?\" [:a])",
         "sqlite/query-database: a parameter is nil, a boolean, a number, a string or a buffer"},
        {"(sqlite/query-database d \"select ?\" [[1]])",
         "sqlite/query-database: a parameter is nil, a boolean, a number, a string or a buffer"},
        {"(sqlite/query-database d \"select :a\" (table 1 1))",
         "sqlite/query-database: the name of a parameter is a keyword or a string"},
        {"(sqlite/query-database d \"select :a\" [1])",
         "sqlite/query-database: the statement has parameters with names, which take a table"},
        {"(sqlite/query-database d \"select :a, ?\" (table :a 1))",
         "sqlite/query-database: the statement has parameters without a name, which take a vector"},
        {"(sqlite/query-database d \"select :a\" (table :a 1 :b 2))",
         "sqlite/query-database: the statement has no parameter named b"},
        {"(sqlite/query-database d \"select :a, :b\" (table :a 1))",
         "sqlite/query-database: there is no value for the parameter :b"},
        {"(sqlite/execute-statement d \"begin\")",
         "sqlite/execute-statement: transactions start and end with sqlite/run-transaction"},
        {"(sqlite/execute-statement d \"savepoint s\")",
         "sqlite/execute-statement: transactions start and end with sqlite/run-transaction"},
        {"(sqlite/run-transaction d (function (t) (sqlite/execute-statement t \"commit\")))",
         "sqlite/execute-statement: transactions start and end with sqlite/run-transaction"},
        {"(sqlite/run-transaction 1 add)", "sqlite/run-transaction: expected a database"},
        {"(sqlite/run-transaction d 1)",
         "sqlite/run-transaction: expected a function that receives the transaction"},
        {"(sqlite/run-transaction d (function (t) (sqlite/run-transaction t add)))",
         "sqlite/run-transaction: expected a database"},
        {"(sqlite/query-database (sqlite/run-transaction d (function (t) t)) \"select 1\")",
         "sqlite/query-database: the transaction has ended"},
        {"(do (close d) (sqlite/query-database d \"select 1\"))",
         "sqlite/query-database: the database is closed"},
        {"(do (close d) (sqlite/run-transaction d add))",
         "sqlite/run-transaction: the database is closed"},
        {"(read d)", "cannot read from the stream database"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        istle_context *context = create_with_table();
        istle_value result;
        CHECK(istle_evaluate(context, NULL, cases[i][0], strlen(cases[i][0]), &result) ==
              ISTLE_FAULT);
        const char *message = fault_line(istle_fault_message(context));
        if (strcmp(message, cases[i][1]) != 0) {
            test_failures++;
            fprintf(stderr, "%s\n  gives %s\n", cases[i][0], message);
        }
        istle_context_destroy(context);
    }
}

static void test_transactions(void) {
    istle_context *context = create_with_table();
    CHECK(
        gives(context,
              "(sqlite/run-transaction d (function (t) (do (add t 1) (add t 2) [:kept (all t)])))",
              "[:kept [1 2]]"));
    CHECK(gives(
        context,
        "[(sqlite/run-transaction d (function (t) (do (add t 3) (error :no \"no\")))) (all d)]",
        "[(error :no \"no\") [1 2]]"));
    /* An error of a statement, passed on, undoes what came before it. */
    CHECK(gives(context,
                "[(get (error-data (sqlite/run-transaction d (function (t)"
                "   (do (try (add t 3)) (try (add t 1)) :no)))) :kind)"
                " (all d)]",
                "[:constraint-failed [1 2]]"));
    /* Savepoints work inside. */
    CHECK(gives(context,
                "(sqlite/run-transaction d (function (t) (do"
                "  (sqlite/execute-statement t \"savepoint s\")"
                "  (add t 9)"
                "  (sqlite/execute-statement t \"rollback to s\")"
                "  (add t 3))))"
                "(all d)",
                "[1 2 3]"));
    /* A constraint that is only checked at the end makes the commit fail, and undoes it all. */
    CHECK(gives(context,
                "(sqlite/execute-statement d \"create table parent (id integer primary key)\")"
                "(sqlite/execute-statement d \"create table child (id references parent deferrable "
                "initially deferred)\")"
                "[(sqlite/run-transaction d (function (t)"
                "   (sqlite/execute-statement t \"insert into child values (1)\")))"
                " (sqlite/query-database d \"select * from child\")]",
                "[(error :constraint-failed \"cannot commit the transaction: FOREIGN KEY "
                "constraint failed\" (table :code 787)) []]"));
    /* A failure that makes SQLite undo the transaction leaves nothing for what comes after it. */
    CHECK(gives(
        context,
        "[(sqlite/run-transaction d (function (t) (do"
        "   (add t 4)"
        "   (let (unused-outcome (sqlite/execute-statement t \"insert or rollback into t values "
        "(1)\")) nil)"
        "   (let (unused-outcome (add t 5)) :kept))))"
        " (all d)]",
        "[(error :database-failed \"cannot commit the transaction: an earlier failure "
        "undid the transaction\" (table :code 4)) [1 2 3]]"));
    istle_context_destroy(context);
}

/* The others wait for the end of a transaction, and fibers that have it can share it. */
static void test_turns(void) {
    istle_context *context = create_with_table();
    CHECK(gives(context,
                "(define ready (channel 1))"
                "(define reader (start (function () (do (receive ready) (all d)))))"
                "(sqlite/run-transaction d (function (t) (do"
                "  (send ready :go)"
                "  (let (inside (start (function () (add t 1))))"
                "    (do (clock/sleep 20) (add t 2) (wait inside) (clock/sleep 20))))))"
                "(wait reader)",
                "[1 2]"));
    CHECK(gives(context,
                "(define transfers (map (function (i) (start (function ()"
                "  (sqlite/run-transaction d (function (t)"
                "    (sqlite/execute-statement t \"update t set a = (select max(a) from t) + 1 "
                "where a = (select max(a) from t)\"))))))"
                "  (sequences/range 0 50)))"
                "(reduce + 0 (map wait transfers))",
                "50"));
    CHECK(gives(context, "(all d)", "[1 52]"));
    istle_context_destroy(context);
}

static void test_cancelling(void) {
    istle_context *context = create_with_table();
    CHECK(gives(context,
                "(define endless (function () (sqlite/query-database d " ENDLESS ")))"
                "(define slow (start endless))"
                "(define waiting (start (function () (add d 1))))"
                "(define kind (function (result) (get (error-data result) :kind)))"
                "[(kind (wait slow 20)) (do (clock/sleep 1) (cancel slow)) (kind (wait slow))"
                " (wait waiting) (all d)]",
                "[:timed-out nil :cancelled 1 [1]]"));
    /* One that waits for its turn never runs. */
    CHECK(gives(context,
                "(define slow (start endless))"
                "(define waiting (start (function () (add d 2))))"
                "(clock/sleep 5) (cancel waiting) (cancel slow)"
                "(all d)",
                "[1]"));
    /* In the middle of a transaction, and in the middle of a statement of one. */
    CHECK(gives(context,
                "(define halfway (start (function ()"
                "  (sqlite/run-transaction d (function (t) (do (add t 2) (clock/sleep 100000)))))))"
                "(clock/sleep 20) (cancel halfway) (all d)",
                "[1]"));
    CHECK(gives(
        context,
        "(define halfway (start (function ()"
        "  (sqlite/run-transaction d (function (t) (do (add t 2) (sqlite/query-database t " ENDLESS
        ")))))))"
        "(clock/sleep 20) (cancel halfway) (all d)",
        "[1]"));
    /* While it waits to start, and at any moment from its start to its end. */
    CHECK(
        gives(context,
              "(define slow (start endless))"
              "(define halfway (start (function () (sqlite/run-transaction d (function (t) (add t "
              "2))))))"
              "(clock/sleep 5) (cancel halfway) (cancel slow) (all d)",
              "[1]"));
    CHECK(gives(context,
                "(loop (turns 0) (when (< turns 60) (do"
                "  (let (fiber (start (function () (error? (sqlite/run-transaction d (function (t)"
                "          (do (add t 5) (error :no \"no\"))))))))"
                "    (do (loop (left turns) (when (> left 0) (do (pause) (again (- left 1)))))"
                "      (cancel fiber)))"
                "  (again (+ turns 1)))))"
                "(all d)",
                "[1]"));
    /* A large result that nobody takes. */
    CHECK(gives(context,
                "(define large (start (function () (sqlite/query-database d " NUMBERS
                " [100000000]))))"
                "(clock/sleep 20) (cancel large) (all d)",
                "[1]"));
    istle_context_destroy(context);
}

/* A fault in the middle of a transaction undoes it, and the database goes on (ADR-084). */
static void test_supervised(void) {
    istle_context *context = create_with_table();
    CHECK(gives(context,
                "(define failing (start-supervised (function ()"
                "  (sqlite/run-transaction d (function (t) (do (add t 2) (first 1)))))))"
                "(define waiting (start (function () (add d 1))))"
                "[(get (error-data (wait failing)) :kind) (wait waiting) (all d)]",
                "[:faulted 1 [1]]"));
    CHECK(gives(context, "(sqlite/run-transaction d (function (t) (add t 3))) (all d)", "[1 3]"));
    istle_context_destroy(context);
}

#ifndef __APPLE__ /* whose SQLite has no automatic extensions, which reach the database here */
static struct job *submit(struct connection *connection, enum job_kind kind, int64_t transaction,
                          const char *source) {
    struct job *job = job_create(kind, transaction);
    if (source != NULL) {
        job->source_length = strlen(source);
        job->source = istle_allocate(job->source_length + 1);
        memcpy(job->source, source, job->source_length + 1);
    }
    connection_submit(connection, job);
    return job;
}

static bool succeeds(struct connection *connection, struct job *job) {
    struct cells rows = {0};
    while (connection_check(connection, job, &rows) != JOB_ENDED) {
        usleep(10);
    }
    bool success = job->outcome == JOB_SUCCEEDED;
    cells_release(&rows);
    job_free(job);
    return success;
}

/* Stops the thread of a connection inside its rollback, until the test has given up the job. */
static atomic_bool is_rolling_back;
static atomic_bool is_given_up;

static int stop_in_rollback(unsigned event, void *data, void *statement, void *source) {
    (void)event;
    (void)data;
    (void)source;
    if (strcmp(sqlite3_sql(statement), "rollback") == 0) {
        atomic_store(&is_rolling_back, true);
        while (!atomic_load(&is_given_up)) {
            usleep(100);
        }
    }
    return 0;
}

static int watch_statements(sqlite3 *database, char **message, const void *functions) {
    (void)message;
    (void)functions;
    return sqlite3_trace_v2(database, SQLITE_TRACE_STMT, stop_in_rollback, NULL);
}

static void give_up_in_rollback(enum job_kind kind) {
    enum { LONGEST_WAIT = 100000 }; /* in tenths of a millisecond */
    struct connection *connection = connection_create(NULL, false, 0);
    CHECK(connection != NULL);
    CHECK(succeeds(connection, submit(connection, JOB_OPEN, 0, NULL)));
    CHECK(succeeds(connection, submit(connection, JOB_STATEMENT, 0,
                                      "create table t (a primary key, b references t (a) "
                                      "deferrable initially deferred)")));
    int64_t number = connection_new_transaction(connection);
    CHECK(succeeds(connection, submit(connection, JOB_BEGIN, number, NULL)));
    CHECK(succeeds(connection,
                   submit(connection, JOB_STATEMENT, number, "insert into t values (5, 6)")));
    atomic_store(&is_rolling_back, false);
    atomic_store(&is_given_up, false);
    struct job *job = submit(connection, kind, number, NULL);
    for (int i = 0; i < LONGEST_WAIT && !atomic_load(&is_rolling_back); i++) {
        usleep(100);
    }
    CHECK(atomic_load(&is_rolling_back));
    connection_abandon(connection, job);
    atomic_store(&is_given_up, true);
    /* A transaction left open would not let another start, and the row fits only once. */
    number = connection_new_transaction(connection);
    CHECK(succeeds(connection, submit(connection, JOB_BEGIN, number, NULL)));
    CHECK(succeeds(connection,
                   submit(connection, JOB_STATEMENT, number, "insert into t values (5, 5)")));
    CHECK(succeeds(connection, submit(connection, JOB_COMMIT, number, NULL)));
    connection_release(connection);
}

/* Giving up a job never stops its rollback. A commit has one when it fails, as for a foreign key.
 */
static void test_giving_up_a_rollback(void) {
    CHECK(sqlite3_auto_extension((void (*)(void))watch_statements) == SQLITE_OK);
    give_up_in_rollback(JOB_ROLLBACK);
    give_up_in_rollback(JOB_COMMIT);
    sqlite3_cancel_auto_extension((void (*)(void))watch_statements);
}
#endif

static void test_closing(void) {
    istle_context *context = create_with_table();
    CHECK(gives(
        context,
        "(define before (start (function () (sqlite/query-database d " NUMBERS " [20000]))))"
        "(define during (start (function ()"
        "  (sqlite/run-transaction d (function (t) (do (add t 1) (clock/sleep 20) (all t)))))))"
        "(clock/sleep 1)"
        "[(close d) (length (wait before)) (wait during) (close d)]",
        "[nil 20000 [1] nil]"));
    istle_context_destroy(context);
    /* Contexts that go away while a statement runs, or a transaction, wait for neither. */
    static const char *const busy[] = {"(start (function () (sqlite/query-database d " ENDLESS
                                       ")))",
                                       "(start (function () (sqlite/run-transaction d (function (t)"
                                       "  (do (add t 1) (clock/sleep 100000))))))"};
    for (size_t i = 0; i < sizeof busy / sizeof busy[0]; i++) {
        context = create_with_table();
        CHECK(istle_evaluate(context, "t", busy[i], strlen(busy[i]), NULL) == ISTLE_OK);
        CHECK(gives(context, "(clock/sleep 20)", "nil"));
        istle_context_destroy(context);
    }
}

static void test_files(void) {
    int before = count_descriptors();
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define d (sqlite/open-database \"file.db\"))"
                "(sqlite/execute-statement d \"create table t (a)\")"
                "(sqlite/execute-statement d \"insert into t values (1)\")"
                "(define mode (sqlite/query-database d \"pragma journal_mode\"))"
                "(define other (sqlite/open-database \"file.db\" (table :mode :read)))"
                "[mode (sqlite/query-database other \"select * from t\") (close d) (close other)]",
                "[[(table \"journal_mode\" \"wal\")] [(table \"a\" 1)] nil nil]"));
    CHECK(count_files() == 1); /* the files of the log are gone */
    /* To read, with the log gone. It cannot write, whatever it tries. */
    CHECK(gives(
        context,
        "(define r (sqlite/open-database \"file.db\" (table :mode :read)))"
        "[(sqlite/query-database r \"select * from t\")"
        " (sqlite/run-transaction r (function (t) (sqlite/query-database t \"select a from t\")))"
        " (sqlite/execute-statement r \"delete from t\")]",
        "[[(table \"a\" 1)] [(table \"a\" 1)] (error :database-failed \"cannot run the "
        "statement: attempt to write a readonly database\" (table :code 8))]"));
    CHECK(gives(context, "(sqlite/execute-statement r \"pragma query_only = off\")",
                "t:1:1: sqlite/execute-statement: the database was opened only to read"));
    CHECK(gives(context,
                "(get (error-data (sqlite/open-database \"none.db\" (table :mode :read))) :kind)",
                ":database-failed"));
    CHECK(gives(context, "(close r)", "nil"));
    CHECK(count_files() == 1);
    /* Names that mean something else to SQLite are only names here. */
    CHECK(gives(context,
                "(map (function (path) (let (d (sqlite/open-database path)) (do"
                "  (sqlite/execute-statement d \"create table t (a)\") (close d))))"
                "  [\":memory:\" \"file:x?mode=memory\"])",
                "[nil nil]"));
    CHECK(unlink(":memory:") == 0 && unlink("file:x?mode=memory") == 0 && unlink("file.db") == 0);
    CHECK(count_files() == 0);
    istle_context_destroy(context);
    CHECK(count_descriptors() == before);
}

static void test_busy(void) {
    istle_context *context = create_context();
    sqlite3 *other;
    CHECK(gives(context,
                "(define d (sqlite/open-database \"busy.db\" (table :busy-limit 30)))"
                "(define patient (sqlite/open-database \"busy.db\"))"
                "(sqlite/execute-statement d \"create table t (a)\")",
                "0"));
    CHECK(sqlite3_open("busy.db", &other) == SQLITE_OK);
    CHECK(sqlite3_exec(other, "begin immediate", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(gives(context, "(sqlite/execute-statement d \"insert into t values (1)\")",
                "(error :database-busy \"cannot run the statement: database is locked\" "
                "(table :code 5))"));
    CHECK(gives(context, "(sqlite/run-transaction d (function (t) 1))",
                "(error :database-busy \"cannot start a transaction: database is locked\" "
                "(table :code 5))"));
    CHECK(gives(context, "(sqlite/query-database d \"select * from t\")", "[]"));
    /* The others go on while one waits, which can be cancelled, and succeeds once it can. */
    CHECK(gives(
        context,
        "(define insert (function () (sqlite/execute-statement patient \"insert into t values "
        "(2)\")))"
        "(define waiting (start insert))"
        "(clock/sleep 60)"
        "(define again-waiting (start insert))"
        "(cancel waiting)"
        "(clock/sleep 20)",
        "nil"));
    CHECK(sqlite3_exec(other, "commit", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(gives(context, "[(wait again-waiting) (sqlite/query-database d \"select * from t\")]",
                "[1 [(table \"a\" 2)]]"));
    CHECK(sqlite3_close(other) == SQLITE_OK);
    istle_context_destroy(context);
    CHECK(unlink("busy.db") == 0);
    CHECK(count_files() == 0);
}

static void test_limits(void) {
    istle_context *context = create_context();
    istle_limit limit;
    CHECK(gives(context,
                "(define d (sqlite/open-database :memory)) (close (sqlite/open-database :memory))",
                "nil"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 10000) == ISTLE_OK);
    CHECK(gives(context, "(length (sqlite/query-database d " NUMBERS " [5000]))", "5000"));
    CHECK(gives(context, "(length (sqlite/query-database d " NUMBERS " [100000000]))",
                "t:1:9: the limit of steps was reached"));
    CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_STEPS);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 0) == ISTLE_OK);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 8 << 20) == ISTLE_OK);
    CHECK(gives(context, "(length (sqlite/query-database d " NUMBERS " [100000000]))",
                "t:1:9: the limit of memory was reached"));
    CHECK(gives(context, "(sqlite/query-database d \"select zeroblob(100000000) as b\")",
                "t:1:1: the limit of memory was reached"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 0) == ISTLE_OK);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_TIME, 50) == ISTLE_OK);
    CHECK(istle_evaluate(context, "t", "(sqlite/query-database d " ENDLESS ")",
                         strlen("(sqlite/query-database d " ENDLESS ")"), NULL) == ISTLE_FAULT);
    CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_TIME);
    istle_context_destroy(context);
}

/* Without an event loop, a fiber that waits tries again and again. */
static void test_without_event_loop(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(load_and_use(context, istle_sqlite_init, "sqlite") == ISTLE_OK);
    CHECK(gives(context,
                "(define d (sqlite/open-database :memory))"
                "[(sqlite/query-database d \"select 1 as a\") (close d)]",
                "[[(table \"a\" 1)] nil]"));
    istle_context_destroy(context);
}

static void *use_context(void *data) {
    (void)data;
    istle_context *context = create_with_table();
    CHECK(gives(context, "(length (map (function (i) (add d i)) (sequences/range 0 300)))", "300"));
    istle_context_destroy(context);
    return NULL;
}

static void test_contexts_in_threads(void) {
    pthread_t threads[4];
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 64 << 20); /* the sanitizers make frames larger */
    for (size_t i = 0; i < 4; i++) {
        CHECK(pthread_create(&threads[i], &attributes, use_context, NULL) == 0);
    }
    for (size_t i = 0; i < 4; i++) {
        pthread_join(threads[i], NULL);
    }
    pthread_attr_destroy(&attributes);
}

int main(void) {
    char directory[] = "/tmp/istle-sqlite-XXXXXX";
    if (mkdtemp(directory) == NULL || chdir(directory) != 0) {
        perror("sqlite: cannot use a temporary directory");
        return 1;
    }
    RUN(test_values);
    RUN(test_large_results);
    RUN(test_changes);
    RUN(test_errors);
    RUN(test_faults);
    RUN(test_transactions);
    RUN(test_turns);
    RUN(test_cancelling);
    RUN(test_supervised);
#ifndef __APPLE__
    RUN(test_giving_up_a_rollback);
#endif
    RUN(test_closing);
    RUN(test_files);
    RUN(test_busy);
    RUN(test_limits);
    RUN(test_without_event_loop);
    RUN(test_contexts_in_threads);
    CHECK(chdir("/") == 0 && rmdir(directory) == 0); /* each test leaves it empty */
    return test_report("sqlite");
}
