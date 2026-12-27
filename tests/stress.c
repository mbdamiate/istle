#define _DEFAULT_SOURCE   /* glibc hides parts of POSIX from -std=c11 */
#define _XOPEN_SOURCE 700 /* and these are for posix_openpt */
#define _DARWIN_C_SOURCE  /* and so does macOS */

#include "internal.h"
#include "test.h"
#include "use.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/*
 * Large loads, under the sanitizers, run by make stress. They check results and never times, which
 * are only shown.
 */

istle_init istle_event_loop_init;
istle_init istle_files_init;
istle_init istle_clock_init;
istle_init istle_randomness_init;
istle_init istle_networking_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_text_init;
istle_init istle_json_init;
istle_init istle_binary_init;
istle_init istle_text_patterns_init;
istle_init istle_cryptography_init;
istle_init istle_http_init;
istle_init istle_websockets_init;
istle_init istle_tls_init;
istle_init istle_system_init;
istle_init istle_sqlite_init;
istle_init istle_compression_init;
istle_init istle_terminal_init;

/* --- Helpers --- */

static istle_context *start(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK &&
          load_and_use(context, istle_files_init, "files") == ISTLE_OK &&
          load_and_use(context, istle_clock_init, "clock") == ISTLE_OK &&
          load_and_use(context, istle_randomness_init, "randomness") == ISTLE_OK &&
          load_and_use(context, istle_networking_init, "networking") == ISTLE_OK &&
          istle_library_load(context, istle_prelude_init) == ISTLE_OK &&
          load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK &&
          load_and_use(context, istle_text_init, "text") == ISTLE_OK &&
          load_and_use(context, istle_json_init, "json") == ISTLE_OK &&
          load_and_use(context, istle_binary_init, "binary") == ISTLE_OK &&
          load_and_use(context, istle_text_patterns_init, "text-patterns") == ISTLE_OK &&
          load_and_use(context, istle_cryptography_init, "cryptography") == ISTLE_OK &&
          load_and_use(context, istle_http_init, "http") == ISTLE_OK &&
          load_and_use(context, istle_websockets_init, "websockets") == ISTLE_OK &&
          load_and_use(context, istle_tls_init, "tls") == ISTLE_OK &&
          load_and_use(context, istle_system_init, "system") == ISTLE_OK &&
          load_and_use(context, istle_sqlite_init, "sqlite") == ISTLE_OK &&
          load_and_use(context, istle_compression_init, "compression") == ISTLE_OK &&
          load_and_use(context, istle_terminal_init, "terminal") == ISTLE_OK);
    return context;
}

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual = NULL;
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = istle_fault_message(context);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %.500s\n", actual);
    }
    istle_scope_close(context, scope);
    return same;
}

static uint32_t state = 1;

static uint32_t below(uint32_t limit) {
    state = state * 1103515245u + 12345u;
    return (state >> 8) % limit;
}

enum { MAX_DESCRIPTORS = 1024 };

static int count_descriptors(void) {
    int count = 0;
    for (int i = 0; i < MAX_DESCRIPTORS; i++) {
        count += fcntl(i, F_GETFD) >= 0 ? 1 : 0;
    }
    return count;
}

static void make_pipes(int count) {
    for (int i = 0; i < count; i++) {
        char name[16];
        snprintf(name, sizeof name, "pipe-%d", i);
        CHECK(mkfifo(name, 0666) == 0);
    }
}

static void delete_files(const char *prefix, int count) {
    for (int i = 0; i < count; i++) {
        char name[16];
        snprintf(name, sizeof name, "%s-%d", prefix, i);
        CHECK(unlink(name) == 0);
    }
}

static void write_pattern(const char *path, size_t size) {
    FILE *file = fopen(path, "wb");
    for (size_t i = 0; i < size; i++) {
        fputc((int)(i * 31 + i / 4096), file);
    }
    fclose(file);
}

static bool has_pattern(const char *path, size_t size) {
    FILE *file = fopen(path, "rb");
    bool same = file != NULL;
    for (size_t i = 0; same && i < size; i++) {
        same = fgetc(file) == (int)(i * 31 + i / 4096) % 256;
    }
    same = same && fgetc(file) == EOF;
    if (file != NULL) {
        fclose(file);
    }
    return same;
}

static const char definitions[] =
    "(define open-all (function (mode) (map (function (name) (files/open name mode)) names)))"
    "(define copy (function (from to)"
    "  (let (bytes (try (read from)))"
    "    (if bytes (do (try (write-all to bytes)) (copy from to)) (close to)))))";

/* Opens the first pipes in both directions, as the vectors ins and outs. */
static istle_context *start_with_pipes(int count) {
    istle_context *context = start();
    istle_value *names = istle_allocate((size_t)count * sizeof *names);
    for (int i = 0; i < count; i++) {
        char name[16];
        snprintf(name, sizeof name, "pipe-%d", i);
        CHECK(istle_string(context, name, strlen(name), &names[i]) == ISTLE_OK);
    }
    CHECK(istle_global_define(context, "names", istle_vector(context, (size_t)count, names)) ==
          ISTLE_OK);
    CHECK(istle_global_define(context, "count", istle_integer(context, count)) == ISTLE_OK);
    istle_free(names);
    CHECK(istle_evaluate(context, "t", definitions, strlen(definitions), NULL) == ISTLE_OK);
    /* Pipes open for writing only once they are open for reading. */
    CHECK(gives(context, "(define ins (open-all :read)) (define outs (open-all :write)) 1", "1"));
    return context;
}

/* --- Fibers --- */

static void test_timers(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define tick (function (n) (if (= n 0) 1"
                "  (do (clock/sleep (randomness/integer -2 20)) (tick (- n 1))))))"
                "(define fibers (map (function (n) (start tick 10)) (sequences/range 0 20000)))"
                "(reduce (function (total fiber) (+ total (wait fiber))) 0 fibers)",
                "20000"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
}

/* Every fiber waits for the one before it, and the first one for a timer. */
static void test_chain(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define link (function (previous) (+ 1 (wait previous))))"
                "(define first-link (start (function () (do (clock/sleep 20) 0))))"
                "(wait (reduce (function (previous n) (start link previous)) first-link "
                "(sequences/range 0 20000)))",
                "20000"));
    istle_context_destroy(context);
}

/* The bytes go through all the pipes, one after the other. */
static void test_pipeline(void) {
    enum { COUNT = 64, SIZE = 300000 };
    make_pipes(COUNT);
    write_pattern("input", SIZE);
    istle_context *context = start_with_pipes(COUNT);
    CHECK(gives(context,
                "(define stages (map (function (n) (start copy (get ins n) (get outs (+ n 1))))"
                "  (sequences/range 0 (- count 1))))"
                "(define source (start copy (files/open \"input\") (get outs 0)))"
                "(copy (get ins (- count 1)) (files/open \"output\" :write))"
                "[(wait source) (filter (function (stage) (wait stage)) stages)]",
                "[nil []]"));
    istle_context_destroy(context);
    CHECK(has_pattern("output", SIZE));
    CHECK(unlink("input") == 0 && unlink("output") == 0);
    delete_files("pipe", COUNT);
}

/* As many copies at once as there are pipes. */
static void test_side_by_side(void) {
    enum { COUNT = 100, SIZE = 200000 };
    make_pipes(COUNT);
    write_pattern("input", SIZE);
    istle_context *context = start_with_pipes(COUNT);
    CHECK(
        gives(context,
              "(define writers (map (function (n) (start copy (files/open \"input\") (get outs n)))"
              "  (sequences/range 0 count)))"
              "(define readers (map (function (n) (start read-all (get ins n))) (sequences/range 0 "
              "count)))"
              "(define input (read-all (files/open \"input\")))"
              "[(length (filter (function (reader) (= (wait reader) input)) readers))"
              " (filter wait writers)]",
              "[100 []]"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
    CHECK(unlink("input") == 0);
    delete_files("pipe", COUNT);
}

static void test_large_copy(void) {
    enum { SIZE = 24 << 20 };
    make_pipes(1);
    write_pattern("input", SIZE);
    istle_context *context = start_with_pipes(1);
    CHECK(gives(context,
                "(define reader (start copy (get ins 0) (files/open \"output\" :write)))"
                "(write-all (get outs 0) (read-all (files/open \"input\")))"
                "(close (get outs 0)) (wait reader)",
                "nil"));
    istle_context_destroy(context);
    CHECK(has_pattern("output", SIZE));
    CHECK(unlink("input") == 0 && unlink("output") == 0);
    delete_files("pipe", 1);
}

/* --- Text --- */

/* A file of many lines, split, read as numbers and joined back. */
static void test_large_text(void) {
    enum { LINES = 300000 };
    FILE *file = fopen("numbers", "wb");
    for (int i = 0; i < LINES; i++) {
        fprintf(file, "%d\n", i * 3 - LINES);
    }
    fclose(file);
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define text (string (read-all (files/open \"numbers\"))))"
        "(define lines (text/split text \"\\n\"))"
        "(define numbers (map text/number (sequences/take (- (length lines) 1) lines)))"
        "(list (length numbers) (reduce + 0 numbers)"
        "  (= (text/join (map text/of numbers) \"\\n\") (text/slice text 0 (- (length text) 1)))"
        "  (text/position-of text \"\\n299999\\n\") (text/position-of text \"599997\\n\" 100))",
        "(300000 44999550000 true nil 2125918)"));
    istle_context_destroy(context);
    CHECK(unlink("numbers") == 0);
}

/* A text of many lines whose fields a pattern finds, and that it replaces by their own text. */
static void test_large_search(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define line (function (n) (string \"id=\" (text/of n) \"; name=\\\"Ã©\\\"\\n\")))"
                "(define text (text/join (map line (sequences/range 0 100000)) \"\"))"
                "(define field [\"id=\" [:name :id [:one-or-more :digit]] \";\"])"
                "(define found (text-patterns/find-all text field))"
                "(define id (function (one) (text/number (get (get one :parts) :id))))"
                "(list (length found) (reduce + 0 (map id found))"
                "  (= (text-patterns/replace text field (function (found) (get found :text))) text)"
                "  (= (length (text-patterns/replace text field \"\")) (- (length text) 888890)))",
                "(100000 4999950000 true true)"));
    istle_context_destroy(context);
}

/* A document of several megabytes, written as JSON and read back. */
static void test_large_json(void) {
    istle_context *context = start();
    CHECK(
        gives(context,
              "(define record (function (n) (table :id n :name (string \"user \" (text/of n))"
              "  :scores [n 1.5 -0.25] :tags [\"a\" \"b\\n\"] :active (= 0 (remainder n 2))"
              "  :note nil :address (table :city \"Recife\" :number n))))"
              "(define records (map record (sequences/range 0 60000)))"
              "(define text (json/of records))"
              "(define back (json/parse text))"
              "(list (> (length text) 8000000) (length back) (= (json/of back) text)"
              "  (get (get (get back 59999) \"address\") \"number\") (has? (get back 0) \"note\"))",
              "(true 60000 true 59999 true)"));
    istle_context_destroy(context);
}

/* Two hundred thousand records with checksums, written one by one and read back from one buffer. */
static void test_binary_records(void) {
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define format [:checksum :unsigned-32 :length :unsigned-32 :body [:buffer :length]])"
        "(define body (function (n) (buffer \"event number \" (text/of n))))"
        "(define record (function (n) (binary/of format"
        "  (table :checksum (binary/checksum (body n)) :body (body n)))))"
        "(define bytes (text/join (map record (sequences/range 0 200000)) (buffer)))"
        "(define read-records (function (bytes)"
        "  (loop (position 0 count 0)"
        "    (let (value (if (< position (length bytes)) (binary/parse format bytes position)))"
        "      (if (if (error? value) false (if value (= (get value :checksum) (binary/checksum "
        "(get "
        "value :body)))))"
        "        (again (+ position (binary/size format value)) (+ count 1))"
        "        (list position count))))))"
        "(list (length bytes) (read-records bytes)"
        "  (read-records (text/slice bytes 0 (- (length bytes) 1))))",
        "(5288890 (5288890 200000) (5288863 199999))"));
    CHECK(gives(context,
                "(define format [:count :unsigned-32 :numbers [:repeat :count :integer-64-little]])"
                "(define bytes (binary/of format (table :numbers (sequences/range 0 1000000))))"
                "(define value (binary/parse format bytes))"
                "(list (length bytes) (= (binary/of format value) bytes)"
                "  (get (get value :numbers) 999999))",
                "(8000004 true 999999)"));
    istle_context_destroy(context);
}

/* Closing a stream that many fibers wait for is a fault in each one of them. */
static void test_close(void) {
    enum { FIBERS = 2000 };
    make_pipes(1);
    istle_context *context = start_with_pipes(1);
    CHECK(gives(
        context,
        "(define in (get ins 0))"
        "(define readers (map (function (n) (start read in)) (sequences/range 0 2000)))"
        "(pause) (define sleeper (start (function () (do (clock/sleep 1) :awake)))) (close in) 1",
        "1"));
    int faults = 0;
    while (faults <= FIBERS && istle_run(context) != ISTLE_OK) {
        CHECK(strstr(istle_fault_message(context), "cannot read from a closed stream") != NULL);
        faults++;
    }
    CHECK(faults == FIBERS);
    CHECK(gives(context, "(wait sleeper)", ":awake"));
    istle_context_destroy(context);
    delete_files("pipe", 1);
}

/* --- Networking --- */

static const char server_definitions[] =
    "(define listener (networking/listen \"127.0.0.1\" 0))"
    "(define port (networking/listening-port listener))"
    "(define echo (function (connection)"
    "  (let (bytes (try (read connection)))"
    "    (if bytes (do (try (write-all connection bytes)) (echo connection)) nil))))"
    "(define serve (function ()"
    "  (let (connection (try (networking/accept listener)))"
    "    (if connection (do (start echo connection) (serve)) :closed))))"
    "(define server (start serve))";

/* Many clients at once, over and over, each with both ends in this process. */
static void test_connections(void) {
    int before = count_descriptors();
    istle_context *context = start();
    CHECK(istle_evaluate(context, "t", server_definitions, strlen(server_definitions), NULL) ==
          ISTLE_OK);
    CHECK(
        gives(context,
              "(define talk (function (connection n)"
              "  (if (= n 0) (close connection)"
              "    (let (sent (randomness/buffer 100))"
              "      (do (try (write-all connection sent))"
              "        (if (= sent (try (read connection))) (talk connection (- n 1)) :wrong))))))"
              "(define client (function (n) (if (= n 0) nil"
              "  (do (try (talk (try (networking/connect \"127.0.0.1\" port 60000)) 5)) (client (- "
              "n 1))))))"
              "(define clients (map (function (n) (start client 20)) (sequences/range 0 100)))"
              "(define results (map (function (client) (wait client)) clients))"
              "(close listener)"
              "[(filter (function (result) result) results) (wait server)]",
              "[[] :closed]"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
    CHECK(count_descriptors() == before);
}

/* Much more than the buffers of the system take, in both directions of each connection. */
static void test_large_connections(void) {
    istle_context *context = start();
    CHECK(istle_evaluate(context, "t", server_definitions, strlen(server_definitions), NULL) ==
          ISTLE_OK);
    CHECK(gives(context,
                "(define sent (randomness/buffer 3000000))"
                "(define receive (function (connection received)"
                "  (if (< (length received) 3000000)"
                "    (receive connection (buffer received (try (read connection))))"
                "    (= received sent))))"
                "(define client (function ()"
                "  (let (connection (try (networking/connect \"127.0.0.1\" port))"
                "        writer (start write-all connection sent)"
                "        same (try (receive connection (buffer))))"
                "    (do (try (wait writer)) (close connection) same))))"
                "(define clients (map (function (n) (start client)) (sequences/range 0 4)))"
                "(define results (map (function (client) (wait client)) clients))"
                "(close listener)"
                "results",
                "[true true true true]"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
}

/*
 * Contexts that end while names are still being looked up and connections being made. The threads
 * take a moment to end, and the system may keep a few descriptors to look up the next names, so
 * this runs after the tests that count them.
 */
static void test_abandoned_connections(void) {
    enum { KEPT = 8 };
    int before = count_descriptors();
    for (int i = 0; i < 100; i++) {
        istle_context *context = start();
        CHECK(gives(context,
                    "(define listener (networking/listen \"127.0.0.1\" 0))"
                    "(define port (networking/listening-port listener))"
                    "(start networking/accept listener)"
                    "(each (function (n) (start networking/connect \"localhost\" port)) "
                    "(sequences/range 0 5))"
                    "(each (function (n) (start networking/connect \"127.0.0.1\" port 1000)) "
                    "(sequences/range 0 5))"
                    "(pause) 1",
                    "1"));
        istle_context_destroy(context);
    }
    for (int i = 0; i < 1000 && count_descriptors() > before + KEPT; i++) {
        poll(NULL, 0, 10);
    }
    CHECK(count_descriptors() <= before + KEPT);
}

/*
 * Many clients of one datagram socket at once, each with a socket of its own. A datagram may be
 * lost, even here, so whoever gets no answer asks again.
 */
static void test_datagrams(void) {
    int before = count_descriptors();
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define server (networking/open-datagram-socket \"127.0.0.1\" 0))"
        "(define port (networking/listening-port server))"
        "(define serve (function () (let (got (try (networking/receive-datagram server)))"
        "  (if got (do (try (networking/send-datagram server (get got :bytes) (get got :address)"
        "                                  (get got :port))) (serve)) :closed))))"
        "(define server-fiber (start serve))"
        "(define ask (function (socket bytes)"
        "  (do (try (networking/send-datagram socket bytes))"
        "    (let (got (networking/receive-datagram socket 1000))"
        "      (if (error? got) (ask socket bytes)"
        "        (if (= (get got :bytes) bytes) nil (ask socket bytes)))))))"
        "(define client (function ()"
        "  (let (socket (try (networking/connect-datagram-socket \"127.0.0.1\" port)))"
        "    (loop (n 50) (if (= n 0) (close socket)"
        "      (do (try (ask socket (randomness/buffer (randomness/integer 0 2000)))) (again (- n "
        "1))))))))"
        "(define clients (map (function (n) (start client)) (sequences/range 0 100)))"
        "(define results (map (function (client) (wait client)) clients))"
        "(close server)"
        "[(filter (function (result) result) results) (wait server-fiber)]",
        "[[] :closed]"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
    CHECK(count_descriptors() == before);
}

/* The same load as for TCP, over a Unix socket. On macOS, a listener without room refuses. */
static void test_unix_sockets(void) {
    int before = count_descriptors();
    istle_context *context = start();
    CHECK(
        gives(context,
              "(define path \"stress.socket\")"
              "(define listener (networking/listen-unix path))"
              "(define echo (function (connection)"
              "  (let (bytes (try (read connection)))"
              "    (if bytes (do (try (write-all connection bytes)) (echo connection)) nil))))"
              "(define serve (function ()"
              "  (let (connection (try (networking/accept listener)))"
              "    (if connection (do (start echo connection) (serve)) :closed))))"
              "(define server (start serve))"
              "(define reach (function ()"
              "  (let (connection (networking/connect-unix path))"
              "    (match connection"
              "      (error :connection-refused) (do (clock/sleep 1) (reach))"
              "      other connection))))"
              "(define talk (function (connection n)"
              "  (if (= n 0) (close connection)"
              "    (let (sent (randomness/buffer 100))"
              "      (do (try (write-all connection sent))"
              "        (if (= sent (try (read connection))) (talk connection (- n 1)) :wrong))))))"
              "(define client (function (n) (if (= n 0) nil"
              "  (do (try (talk (try (reach)) 5)) (client (- n 1))))))"
              "(define clients (map (function (n) (start client 20)) (sequences/range 0 300)))"
              "(define results (map (function (client) (wait client)) clients))"
              "(close listener)"
              "[(filter (function (result) result) results) (wait server) (files/exists? path)]",
              "[[] :closed false]"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
    CHECK(count_descriptors() == before);
}

/* --- Channels --- */

/* Values pass through a long chain of fibers, each one adding 1, with and without room. */
static void test_channel_chain(void) {
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define stage (function (from to) (loop () (let (value (receive from))"
        "  (if (error? value) (close to) (do (send to (+ value 1)) (again)))))))"
        "(define chain (function (capacity) (let (head (channel capacity))"
        "  (loop (from head n 500)"
        "    (if (= n 0) [head from]"
        "      (let (to (channel capacity)) (do (start stage from to) (again to (- n 1)))))))))"
        "(define feed (function (to n) (do (each (function (i) (send to i)) (sequences/range 0 n)) "
        "(close "
        "to))))"
        "(define total (function (from) (loop (sum 0 count 0) (let (value (receive from))"
        "  (if (error? value) [sum count] (again (+ sum value) (+ count 1)))))))"
        "(map (function (capacity) (let (ends (chain capacity))"
        "  (do (start feed (first ends) 200) (total (get ends 1)))))"
        "  [0 1 50])",
        "[[119900 200] [119900 200] [119900 200]]"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
}

/* Many senders share one channel and a cell, and every value arrives once. */
static void test_channel_crowd(void) {
    istle_context *context = start();
    CHECK(
        gives(context,
              "(define sent (cell 0))"
              "(define shared (channel 3))"
              "(define produce (function (n) (each (function (i) (do (send shared i)"
              "  (set-cell sent (+ (cell-value sent) 1)))) (sequences/range 0 n))))"
              "(define producers (map (function (n) (start produce 50)) (sequences/range 0 2000)))"
              "(define consumer (start (function () (loop (sum 0 count 0)"
              "  (if (= count 100000) sum (again (+ sum (receive shared)) (+ count 1)))))))"
              "(each wait producers)"
              "[(wait consumer) (cell-value sent)]",
              "[2450000 100000]"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
}

/*
 * Fibers that give up on channels at random, by a limit of time or because they are cancelled. Each
 * value that was sent is received once, by a fiber that ends.
 */
static void test_channel_limits(void) {
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define channels (map (function (n) (channel n)) (sequences/range 0 4)))"
        "(define sent (cell 0)) (define received (cell 0))"
        "(define add (function (total n) (set-cell total (+ (cell-value total) n))))"
        "(define produce (function (n) (each (function (i)"
        "  (unless (error? (send (get channels (randomness/integer 0 4)) i (randomness/integer 0 "
        "3)))"
        "    (add sent i))) (sequences/range 0 n))))"
        "(define take (function (received-one) (unless (error? received-one)"
        "  (add received (get received-one 1)))))"
        "(define consume (function (n) (each (function (i)"
        "  (take (receive-any (randomness/shuffle channels) (randomness/integer 0 3)))) "
        "(sequences/range 0 n))))"
        "(define producers (map (function (n) (start produce 100)) (sequences/range 0 300)))"
        "(define consumers (map (function (n) (start consume 100)) (sequences/range 0 300)))"
        /* Some of these end with a value before they are cancelled. */
        "(define doomed (function () (let (fibers (map (function (n)"
        "  (start receive-any channels)) (sequences/range 0 20))) (do (pause) (each cancel fibers)"
        "  (each (function (fiber) (take (wait fiber))) fibers)))))"
        "(each (function (n) (doomed)) (sequences/range 0 200))"
        "(each wait producers) (each wait consumers)"
        "(define drain (function () (loop () (let (left (receive-any channels 0))"
        "  (if (error? left) nil (do (take left) (again)))))))"
        "(drain)"
        "(= (cell-value sent) (cell-value received))",
        "true"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
}

/* Fibers left waiting in channels that hold each other, when the context ends. */
static void test_abandoned_channels(void) {
    for (int turns = 0; turns < 5; turns++) {
        istle_context *context = start();
        CHECK(gives(
            context,
            "(define channels (map (function (n) (channel (randomness/integer 0 3))) "
            "(sequences/range 0 100)))"
            "(define pick (function () (get channels (randomness/integer 0 100))))"
            "(define cells (map (function (n) (cell channels)) (sequences/range 0 100)))"
            "(define actions [(function () (send (pick) (pick))) (function () (receive (pick)))"
            "  (function () (send (pick) cells 1000)) (function () (receive-any channels 1000))"
            "  (function () (set-cell (get cells 0) (pick)))])"
            "(define all (map (function (n) (start (get actions (randomness/integer 0 5))))"
            "  (sequences/range 0 3000)))"
            "1",
            "1"));
        for (int i = 0; i < turns; i++) {
            CHECK(gives(context, "(pause)", "nil"));
        }
        istle_context_destroy(context);
    }
}

/*
 * Fibers that fault with files, pipes, timers and channels in their hands, deep in calls, again and
 * again in one context, which ends each round with what it had before.
 */
static void test_faulting_fibers(void) {
    make_pipes(1);
    istle_context *context = start_with_pipes(1);
    CHECK(gives(context,
                "(define deep (function (n action) (if (= n 0) (action)"
                "  (list n (deep (- n 1) action) [(string \"after\" \" it\")]))))"
                "(define jobs (channel 10))"
                "(define actions [(function () (first 1))"
                "  (function () (let (file (files/open \"held\" :write))"
                "    (do (write file (buffer \"x\")) (pause) (first file))))"
                "  (function () (do (clock/sleep 1) (/ 1 0)))"
                "  (function () (do (send jobs [1 2 3]) (receive jobs) (pause) (first :none)))"
                "  (function () (let (reader (start read (get ins 0)))"
                "    (let (late (wait reader 1)) (do (cancel reader) (first late)))))"
                "  (function () (first (wait (start-supervised deep 5 (function () (/ 1 0))))))"
                "  (function () (deep 200000 pause))])"
                "(define round (function ()"
                "  (let (all (map (function (n) (start-supervised deep (randomness/integer 0 60)"
                "      (get actions (if (= n 0) 6 (randomness/integer 0 6)))))"
                "      (sequences/range 0 1000)))"
                "    (length (filter (function (f) (= (get (error-data (wait f)) :kind) :faulted))"
                "      all)))))"
                "(round)",
                "1000"));
    int descriptors = count_descriptors();
    int64_t used = core_memory_in_use(context);
    for (int i = 0; i < 10; i++) {
        CHECK(gives(context, "(round)", "1000"));
        CHECK(istle_run(context) == ISTLE_OK);
        CHECK(count_descriptors() == descriptors);
        CHECK(core_memory_in_use(context) < used + 65536);
    }
    istle_context_destroy(context);
    delete_files("pipe", 1);
    CHECK(unlink("held") == 0);
}

/* --- Contexts --- */

/* Fibers in the middle of everything that can be waited for, deep in calls, when all ends. */
static void test_abandoned_fibers(void) {
    make_pipes(2);
    int before = count_descriptors();
    for (int turns = 0; turns < 5; turns++) {
        istle_context *context = start_with_pipes(2);
        CHECK(gives(
            context,
            "(define deep (function (n action) (if (= n 0) (action)"
            "  (list n (deep (- n 1) action) [(string \"after\" \" it\")]))))"
            "(define grow (function (bytes n) (if (= n 0) bytes (grow (buffer bytes bytes)"
            "  (- n 1)))))"
            "(define large (grow (buffer \"0123456789abcdef\") 14))"
            "(define sleeper (start deep 10 (function () (clock/sleep 1000000))))"
            "(define actions [(function () (clock/sleep 1000000)) (function () (read (get ins 0)))"
            "  (function () (write-all (get outs 1) large)) (function () (wait sleeper)) pause"
            "  (function () (map (function (n) (do (pause) n)) (sequences/range 0 100)))])"
            "(define all (map (function (n) (start deep (randomness/integer 0 60)"
            "  (get actions (randomness/integer 0 6)))) (sequences/range 0 2000)))"
            "1",
            "1"));
        for (int i = 0; i < turns; i++) {
            CHECK(gives(context, "(pause)", "nil"));
        }
        istle_context_destroy(context);
        CHECK(count_descriptors() == before);
    }
    delete_files("pipe", 2);
}

static void test_many_contexts(void) {
    int before = count_descriptors();
    for (int i = 0; i < 1000; i++) {
        istle_context *context = start();
        CHECK(gives(context,
                    "(define file (files/open \"data\" :write))"
                    "(define other (start (function () (do (write-all file (buffer \"text\")) "
                    "  (pause) (read-all (files/open \"data\"))))))"
                    "(start (function () (clock/sleep 1000000)))"
                    "(sequences/sort < (map (function (n) (string \"n\" (buffer (- 122 n)))) "
                    "(sequences/range 0 20)))"
                    "(wait other)",
                    "(buffer \"text\")"));
        CHECK(gives(context, "(first (wait 1))", "t:1:8: wait: expected a fiber, got an integer"));
        istle_context_destroy(context);
        CHECK(count_descriptors() == before);
    }
    CHECK(unlink("data") == 0);
}

/* --- Collections against simple models --- */

enum { KEYS = 40000, TABLE_STEPS = 3000000, SNAPSHOTS = 4 };

/* Of the values that the tests of tables and vectors make. */
static istle_context *context;

/* A different kind of key for each remainder, all with memory of their own. */
static struct value make_key(uint32_t key) {
    char text[32];
    int length = snprintf(text, sizeof text, "key %u", key);
    struct string *string = core_string_new(context, (size_t)length);
    memcpy(string->bytes, text, (size_t)length);
    switch (key % 4) {
    case 0:
        core_release_object(context, string);
        return core_integer((int64_t)key << 30);
    case 1:
        return core_string(string);
    case 2:
        return core_buffer(string);
    default:
        return core_vector(core_vector_append(
            context, core_vector_append(context, core_vector_new(context), core_string(string)),
            core_integer(key)));
    }
}

static bool table_matches(const struct table *table, const int64_t *model) {
    size_t expected = 0;
    for (uint32_t i = 0; i < KEYS; i++) {
        struct value key = make_key(i);
        const struct value *value = core_table_get(context, table, key);
        core_release(context, key);
        expected += model[i] >= 0 ? 1 : 0;
        if (value == NULL ? model[i] >= 0 : value->as.vector->length != (size_t)model[i]) {
            return false;
        }
    }
    size_t walked = 0;
    struct table_cursor cursor = core_table_cursor(table);
    struct pair pair;
    while (core_table_next(&cursor, &pair)) {
        walked++;
    }
    return walked == expected && table->length == expected;
}

static void test_table(void) {
    static int64_t models[SNAPSHOTS + 1][KEYS]; /* the length of each value, or -1 */
    struct table *tables[SNAPSHOTS];
    int64_t *model = models[SNAPSHOTS];
    context = istle_context_create(NULL);
    struct table *table = core_table_new(context);
    for (size_t i = 0; i < KEYS; i++) {
        model[i] = -1;
    }
    for (int step = 0; step < TABLE_STEPS; step++) {
        if (step % (TABLE_STEPS / SNAPSHOTS) == TABLE_STEPS / SNAPSHOTS / 2) {
            int snapshot = step / (TABLE_STEPS / SNAPSHOTS);
            core_retain_object(table);
            tables[snapshot] = table;
            memcpy(models[snapshot], model, sizeof models[snapshot]);
        }
        uint32_t index = below(KEYS);
        struct value key = make_key(index);
        /* Grows in the first half and shrinks in the second. */
        if (below(4) < (step < TABLE_STEPS / 2 ? 3u : 1u)) {
            struct vector *value = core_vector_new(context);
            int64_t length = below(3);
            for (int64_t i = 0; i < length; i++) {
                value = core_vector_append(context, value, core_retain(key));
            }
            table = core_table_put(context, table, key, core_vector(value));
            model[index] = length;
        } else {
            table = core_table_remove(context, table, key);
            model[index] = -1;
            core_release(context, key);
        }
    }
    CHECK(table_matches(table, model));
    core_release_object(context, table);
    for (size_t i = 0; i < SNAPSHOTS; i++) { /* the later changes did not touch them */
        CHECK(table_matches(tables[i], models[i]));
        core_release_object(context, tables[i]);
    }
    istle_context_destroy(context);
}

enum { VECTOR_STEPS = 3000000 };

/* The items that a vector should have are those of an array, from an offset on. */
struct vector_model {
    struct vector *vector;
    int64_t *items;
    size_t start;
    size_t end;
};

static bool vector_matches(const struct vector_model *model) {
    if (model->vector->length != model->end - model->start) {
        return false;
    }
    struct vector_cursor cursor = core_vector_cursor(model->vector);
    for (size_t i = model->start; i < model->end; i++) {
        const struct value *item = core_vector_next(&cursor);
        struct value same = core_vector_get(model->vector, i - model->start);
        if (item == NULL || item->as.integer != model->items[i] ||
            same.as.integer != model->items[i]) {
            return false;
        }
    }
    return core_vector_next(&cursor) == NULL;
}

static void test_vector(void) {
    const size_t size = VECTOR_STEPS * sizeof(int64_t);
    context = istle_context_create(NULL);
    struct vector_model model = {.vector = core_vector_new(context), .items = istle_allocate(size)};
    struct vector_model snapshots[SNAPSHOTS];
    for (int step = 0; step < VECTOR_STEPS; step++) {
        if (step % (VECTOR_STEPS / SNAPSHOTS) == VECTOR_STEPS / SNAPSHOTS / 2) {
            struct vector_model *snapshot = &snapshots[step / (VECTOR_STEPS / SNAPSHOTS)];
            *snapshot = model;
            core_retain_object(model.vector);
            snapshot->items = istle_allocate(size);
            memcpy(snapshot->items, model.items, model.end * sizeof(int64_t));
        }
        uint32_t choice = below(8);
        size_t length = model.end - model.start;
        if (choice < 4 || length == 0) {
            model.items[model.end++] = step;
            model.vector = core_vector_append(context, model.vector, core_integer(step));
        } else if (choice < 7) {
            size_t index = below((uint32_t)length);
            model.items[model.start + index] = step;
            model.vector = core_vector_put(context, model.vector, index, core_integer(step));
        } else {
            struct vector *rest = core_vector_rest(context, model.vector);
            core_release_object(context, model.vector);
            model.vector = rest;
            model.start++;
        }
    }
    CHECK(vector_matches(&model));
    core_release_object(context, model.vector);
    istle_free(model.items);
    for (size_t i = 0; i < SNAPSHOTS; i++) {
        CHECK(vector_matches(&snapshots[i]));
        core_release_object(context, snapshots[i].vector);
        istle_free(snapshots[i].items);
    }
    istle_context_destroy(context);
}

/* --- The run --- */

/* --- Modules --- */

enum { CHAIN_LENGTH = 1000, MODULE_NAMES = 20000 };

/*
 * Module m<i> uses m<i + 1>, up to the end of the chain, and the module many defines many names.
 * Each source is made when it is read.
 */
static istle_status read_generated(istle_context *context, const char *path, void *data,
                                   istle_value *source) {
    int *reads = data;
    char *text = NULL;
    size_t length = 0;
    int index;
    char rest;
    if (strcmp(path, "many.ist") == 0) {
        size_t capacity = (size_t)MODULE_NAMES * 64 + 64;
        text = istle_allocate(capacity);
        length = (size_t)snprintf(text, capacity, "(export total)\n");
        for (int i = 0; i < MODULE_NAMES; i++) {
            length += (size_t)snprintf(text + length, capacity - length,
                                       "(define name-%d (function () %d))\n", i, i % 3);
        }
        length += (size_t)snprintf(text + length, capacity - length, "(define total (+");
        for (int i = 0; i < MODULE_NAMES; i++) {
            length += (size_t)snprintf(text + length, capacity - length, " (name-%d)", i);
        }
        length += (size_t)snprintf(text + length, capacity - length, "))\n");
    } else if (sscanf(path, "chain/m%d.is%c", &index, &rest) == 2 && rest == 't') {
        text = istle_allocate(128);
        if (index + 1 < CHAIN_LENGTH) {
            length = (size_t)snprintf(text, 128,
                                      "(export depth-%d) (use \"m%d\" depth-%d)"
                                      " (define depth-%d (+ 1 depth-%d))",
                                      index, index + 1, index + 1, index, index + 1);
        } else {
            length =
                (size_t)snprintf(text, 128, "(export depth-%d) (define depth-%d 1)", index, index);
        }
    } else {
        return istle_fault(context, "no such module");
    }
    (*reads)++;
    *source = istle_buffer(context, text, length);
    istle_free(text);
    return ISTLE_OK;
}

/* A long chain of modules, and a module with many names, each loaded once. */
static void test_modules(void) {
    istle_context *context = start();
    int reads = 0;
    istle_set_module_reader(context, read_generated, &reads);
    CHECK(gives(context, "(use \"chain/m0\" depth-0) depth-0", "1000"));
    CHECK(gives(context, "(use \"chain/m500\" depth-500) depth-500", "500"));
    CHECK(gives(context, "(use \"many\" total) total", "19999"));
    CHECK(reads == CHAIN_LENGTH + 1);
    istle_context_destroy(context);
}

/*
 * Thousands of requests to http/serve: clients that each send many on one connection, the last of
 * which closes it, others through http/request, and a body of several megabytes. Those of
 * http/request go a few at a time, since macOS refuses connections beyond a backlog of 128.
 */
static void test_http(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define listener (networking/listen \"127.0.0.1\" 0 10000))"
                "(define server"
                "  (start http/serve listener"
                "         (function (request)"
                "           (table :status 200"
                "                  :body (buffer (get request :path) (get request :body))))"
                "         (table :body-limit 4000000)))"
                "(define port (networking/listening-port listener))"
                "(define request-of"
                "  (function (i last)"
                "    (string \"POST /\" (text/of i) \" HTTP/1.1\\r\\nContent-Length: 1\\r\\n\""
                "            (if last \"Connection: close\\r\\n\" \"\") \"\\r\\nx\")))"
                "(define client"
                "  (function ()"
                "    (let (connection (try (networking/connect \"127.0.0.1\" port 10000)))"
                "      (try (write-all connection"
                "             (buffer (text/join (map (function (i) (request-of i (= i 99))) "
                "(sequences/range 0 100))"
                "                           \"\"))))"
                "      (let (answer (string (try (read-all connection))))"
                "        (close connection)"
                "        (list (- (length (text/split answer \"HTTP/1.1 200 OK\")) 1)"
                "              (> (length (text/split answer \"/99x\")) 1))))))"
                "(define clients (map (function (i) (start client)) (sequences/range 0 30)))"
                "(define answers (map wait clients))"
                "(define ask"
                "  (function (i)"
                "    (get (http/request (table :url (string \"http://127.0.0.1:\" (text/of port)"
                "                                         \"/\" (text/of i))))"
                "         :status)))"
                "(define asked"
                "  (map (function (i) (start (function () (map ask (sequences/range 0 20))))) "
                "(sequences/range 0 10)))"
                "(define statuses (reduce sequences/concatenate [] (map wait asked)))"
                "(define large (buffer (text/join (map (function (i) \"0123456789\") "
                "(sequences/range 0 300000)) \"\")))"
                "(define echoed"
                "  (http/request (table :url (string \"http://127.0.0.1:\" (text/of port) \"/big\")"
                "                       :method \"PUT\" :body large)))"
                "(close listener)"
                "(list (= answers (map (function (i) (quote (100 true))) (sequences/range 0 30)))"
                "      (= statuses (map (function (i) 200) (sequences/range 0 200)))"
                "      (length (get echoed :body))"
                "      (wait server))",
                "(true true 3000004 nil)"));
    istle_context_destroy(context);
}

/*
 * A server whose handlers fault in a third of the requests: before the answer, with an answer that
 * is not valid, while the body goes and in conversations over WebSocket. The others get their
 * answers, each fault is reported, and each round ends with the memory and the descriptors of
 * before.
 */
static void test_http_faults(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define reported (cell 0))"
                "(define closed (files/open \"held\" :write))"
                "(close closed)"
                "(define talk (function (websocket)"
                "  (loop () (let (message (try (websockets/receive-message websocket)))"
                "    (when message (do"
                "      (websockets/send-message websocket (text/of (/ 6 (length message))))"
                "      (again)))))))"
                "(define listener (networking/listen \"127.0.0.1\" 0 10000))"
                "(define server (start http/serve listener"
                "  (function (request)"
                "    (match (get request :path)"
                "      \"/0\" (let (file (files/open \"held\" :write)) (do (pause) (first file)))"
                "      \"/3\" (table :status :none)"
                "      \"/6\" (table :status 200 :body closed)"
                "      \"/talk\" (websockets/accept request talk)"
                "      path (do (pause) (table :status 200 :body path))))"
                "  (table :report (function (failure request)"
                "    (set-cell reported (+ (cell-value reported) 1))))))"
                "(define address (string \"127.0.0.1:\" (text/of (networking/listening-port "
                "listener))))"
                "(define ask (function (i)"
                "  (let (path (string \"/\" (text/of (remainder i 9)))"
                "        response (http/request (table :url (string \"http://\" address path)"
                "                                      :body (buffer \"some data\"))))"
                "    (match response"
                "      (error :invalid-http) (= path \"/6\")"
                "      (table :status 500) (or (= path \"/0\") (= path \"/3\"))"
                "      (table :status 200 :body body) (= (string body) path)"
                "      other false))))"
                "(define converse (function (i)"
                "  (let (websocket (try (websockets/open (string \"ws://\" address \"/talk\"))))"
                "    (do (websockets/send-message websocket \"abc\")"
                "        (let (answer (websockets/receive-message websocket))"
                "          (do (websockets/send-message websocket \"\")"
                "              (let (end (websockets/receive-message websocket))"
                "                (and (= answer \"2.0\")"
                "                     (= (get (get (error-data end) :context) :code) 1011)))))))))"
                "(define round (function ()"
                "  (let (all (map (function (n) (start (function ()"
                "              (let (answers (map ask (sequences/range (* n 45) (* (+ n 1) 45))))"
                "                (append answers (converse n))))))"
                "            (sequences/range 0 20))"
                "        right (filter (function (right) right)"
                "                      (reduce sequences/concatenate [] (map wait all))))"
                "    (do (clock/sleep 50)"
                "        (let (count (cell-value reported))"
                "          (do (set-cell reported 0) [(length right) count]))))))"
                "(round)",
                "[920 320]"));
    int descriptors = count_descriptors();
    int64_t used = core_memory_in_use(context);
    for (int i = 0; i < 10; i++) {
        CHECK(gives(context, "(round)", "[920 320]"));
        CHECK(count_descriptors() == descriptors);
        CHECK(core_memory_in_use(context) < used + 65536);
    }
    CHECK(gives(context, "(close listener) (wait server)", "nil"));
    istle_context_destroy(context);
    CHECK(unlink("held") == 0);
}

/*
 * Bodies of 300 MB as streams, sent to a server and received from it, by a context that cannot use
 * more than 32 MiB. Then many transfers that are cancelled in the middle, which leave nothing open.
 */
static void test_http_streams(void) {
    istle_context *context = start();
    FILE *file = fopen("body", "wb");
    CHECK(file != NULL && ftruncate(fileno(file), 300000000) == 0 && fclose(file) == 0);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 32 * 1024 * 1024) == ISTLE_OK);
    CHECK(
        gives(context,
              "(define count-bytes"
              "  (function (stream)"
              "    (loop (total 0)"
              "      (let (bytes (try (read stream)))"
              "        (if bytes (again (+ total (length bytes))) total)))))"
              "(define listener (networking/listen \"127.0.0.1\" 0 30000))"
              "(define server"
              "  (start http/serve listener"
              "         (function (request)"
              "           (table :status 200"
              "                  :body (if (= (get request :method) \"PUT\")"
              "                          (text/of (try (count-bytes (get request :body))))"
              "                          (files/open \"body\" :read))))"
              "         (table :stream true)))"
              "(define url (string \"http://127.0.0.1:\" (text/of (networking/listening-port "
              "listener)) \"/\"))"
              "(define sent"
              "  (http/request (table :url url :method \"PUT\" :body (files/open \"body\" :read))))"
              "(define received (http/request (table :url url :stream true)))"
              "(define total (count-bytes (get received :body)))"
              "(close (get received :body))"
              "[(string (get sent :body)) total]",
              "[\"300000000\" 300000000]"));
    int before = count_descriptors();
    CHECK(
        gives(context,
              "(define transfers"
              "  (map (function (i)"
              "         (start http/request"
              "                (table :url url :method \"PUT\" :body (files/open \"body\" :read))))"
              "       (sequences/range 0 50)))"
              "(clock/sleep 100)"
              "(each cancel transfers)"
              "(clock/sleep 100)",
              "nil"));
    CHECK(count_descriptors() == before);
    CHECK(gives(context, "(close listener) (wait server)", "nil"));
    istle_context_destroy(context);
    CHECK(unlink("body") == 0);
}

/*
 * Thousands of requests by a few fibers that share connections, which stay as few as the fibers and
 * leave nothing open. Then a form with a file of 300 MB, read from the disk and received in parts
 * by a context that cannot use more than 32 MiB: one that is counted, and one that is skipped.
 */
static void test_http_reuse(void) {
    static const char head[] = "--b\r\nContent-Disposition: form-data; name=\"file\"\r\n\r\n";
    static const char tail[] = "\r\n--b--\r\n";
    enum { FILE_SIZE = 300000000 };
    istle_context *context = start();
    int before = count_descriptors();
    CHECK(gives(context,
                "(define ports (cell (table)))"
                "(define listener (networking/listen \"127.0.0.1\" 0 30000))"
                "(define server"
                "  (start http/serve listener"
                "         (function (request)"
                "           (do"
                "             (set-cell ports (put (cell-value ports) (get request :port) true))"
                "             (table :status 200 :body (get request :path))))))"
                "(define base (string \"http://127.0.0.1:\""
                "                     (text/of (networking/listening-port listener)) \"/\"))"
                "(define pool (http/connections))"
                "(define ask"
                "  (function (i)"
                "    (= (string (get (http/request (table :url (string base (text/of i))"
                "                                         :connections pool)) :body))"
                "       (string \"/\" (text/of i)))))"
                "(define fibers"
                "  (map (function (i) (start (function () (map ask (sequences/range 0 500)))))"
                "       (sequences/range 0 10)))"
                "(define answers (reduce sequences/concatenate [] (map wait fibers)))"
                "(close pool)"
                "(close listener)"
                "(wait server)"
                "[(length (filter (function (good) good) answers))"
                " (<= (length (keys (cell-value ports))) 10)]",
                "[5000 true]"));
    CHECK(gives(context, "(clock/sleep 100)", "nil"));
    CHECK(count_descriptors() == before);
    FILE *file = fopen("form", "wb");
    CHECK(file != NULL && fwrite(head, 1, sizeof head - 1, file) == sizeof head - 1 &&
          fseek(file, FILE_SIZE, SEEK_CUR) == 0 &&
          fwrite(tail, 1, sizeof tail - 1, file) == sizeof tail - 1 && fclose(file) == 0);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 32 * 1024 * 1024) == ISTLE_OK);
    CHECK(gives(
        context,
        "(define count-bytes"
        "  (function (stream)"
        "    (loop (total 0)"
        "      (let (bytes (try (read stream)))"
        "        (if bytes (again (+ total (length bytes))) total)))))"
        "(define listener (networking/listen \"127.0.0.1\" 0 30000))"
        "(define server"
        "  (start http/serve listener"
        "         (function (request)"
        "           (table :status 200"
        "                  :body (text/of (try (http/receive-parts request"
        "                                        (function (part)"
        "                                          (if (= (get request :path) \"/count\")"
        "                                            (count-bytes (get part :body))"
        "                                            (get part :name))))))))"
        "         (table :stream true)))"
        "(define send-form"
        "  (function (path)"
        "    (string (get (http/request"
        "                   (table :url (string \"http://127.0.0.1:\""
        "                                       (text/of (networking/listening-port listener))"
        "                                       path)"
        "                          :method \"POST\""
        "                          :headers (table \"content-type\""
        "                                          \"multipart/form-data; boundary=b\")"
        "                          :body (files/open \"form\" :read)))"
        "                 :body))))"
        "(define sent [(send-form \"/count\") (send-form \"/skip\")])"
        "(close listener)"
        "(wait server)"
        "sent",
        "[\"[300000000]\" \"[\\\"file\\\"]\"]"));
    istle_context_destroy(context);
    CHECK(unlink("form") == 0);
}

/*
 * A hundred websockets open at once, each with several fibers that send, a message of 60 MB in each
 * direction, and many that are cancelled in the middle, which leave nothing open.
 */
static void test_websockets(void) {
    istle_context *context = start();
    int before = count_descriptors();
    CHECK(gives(
        context,
        "(define echo"
        "  (function (websocket)"
        "    (let (message (try (websockets/receive-message websocket)))"
        "      (if (= message nil)"
        "        nil"
        "        (do (try (websockets/send-message websocket message)) (echo websocket))))))"
        "(define listener (networking/listen \"127.0.0.1\" 0 30000))"
        "(define server"
        "  (start http/serve listener"
        "         (function (request)"
        "           (websockets/accept request echo (table :message-limit 60000000)))))"
        "(define url (string \"ws://127.0.0.1:\" (text/of (networking/listening-port listener)) "
        "\"/\"))"
        "(define client"
        "  (function ()"
        "    (let (websocket (try (websockets/open url))"
        "          senders (map (function (i)"
        "                         (start (function ()"
        "                                  (each (function (j)"
        "                                          (try (websockets/send-message websocket "
        "(text/of j))))"
        "                                        (sequences/range 0 20)))))"
        "                       (sequences/range 0 5))"
        "          total (reduce (function (total i)"
        "                          (+ total (try (text/number"
        "                                          (try (websockets/receive-message websocket))))))"
        "                        0 (sequences/range 0 100)))"
        "      (do (each wait senders) (websockets/close websocket) total))))"
        "(define clients (map (function (i) (do (clock/sleep 2) (start client))) (sequences/range "
        "0 100)))"
        "(define totals (map wait clients))"
        "(define large"
        "  (loop (bytes (buffer \"0123456789\") i 0)"
        "    (if (< (length bytes) 60000000)"
        "      (again (buffer bytes bytes) 0)"
        "      (text/slice bytes 0 60000000))))"
        "(define websocket (websockets/open url))"
        "(websockets/send-message websocket large)"
        "(define same (= (websockets/receive-message websocket) large))"
        "(websockets/close websocket)"
        "[(= totals (map (function (i) 950) (sequences/range 0 100))) same]",
        "[true true]"));
    CHECK(gives(context,
                "(define piece (text/slice large 0 5000000))"
                "(define broken"
                "  (map (function (i)"
                "         (do (clock/sleep 2)"
                "             (start (function ()"
                "                      (let (websocket (try (websockets/open url)))"
                "                        (loop () (try (websockets/send-message websocket piece)) "
                "(again)))))))"
                "       (sequences/range 0 50)))"
                "(clock/sleep 100)"
                "(each cancel broken)"
                "(define broken nil)"
                "(close listener)"
                "(wait server)",
                "nil"));
    /* The server finds out that they are gone once it has read what they sent. */
    for (int i = 0; i < 300 && count_descriptors() != before; i++) {
        CHECK(gives(context, "(clock/sleep 100)", "nil"));
    }
    CHECK(count_descriptors() == before);
    istle_context_destroy(context);
}

/* The root of the repository, where the certificates of tests/tls are. */
static char root[1024];

/*
 * Hundreds of TLS connections open at once, each of which sends and receives before any of them
 * closes, then requests over https to http/serve. Clients connect one at a time, with a pause, so
 * that the backlog of macOS refuses none. The first server waits until all of them connected, which
 * can take long, so servers have no limit of time. A client that fails reports why, since the
 * program waits for a result from each.
 */
static void test_tls(void) {
    istle_context *context = start();
    char definitions[2048];
    snprintf(definitions, sizeof definitions,
             "(define certificates (table :certificate \"%s/tests/tls/server.pem\""
             "                            :key \"%s/tests/tls/server-key.pem\"))"
             "(define trusted (table :trust \"%s/tests/tls/authority.pem\"))",
             root, root, root);
    CHECK(istle_evaluate(context, "t", definitions, strlen(definitions), NULL) == ISTLE_OK);
    CHECK(gives(
        context,
        "(define listener (networking/listen \"127.0.0.1\" 0))"
        "(define port (networking/listening-port listener))"
        "(define echo"
        "  (function (connection)"
        "    (let (secure (try (tls/server connection certificates))"
        "          got (try (read secure))"
        "          sent (try (write-all secure got))"
        "          after (read secure))"
        "      (close secure)"
        "      after)))"
        "(define server"
        "  (start (function ()"
        "    (loop (servers [])"
        "      (let (connection (try (networking/accept listener)))"
        "        (if connection"
        "          (again (append servers (start echo connection)))"
        "          (map wait servers)))))))"
        "(define results (channel))"
        "(define release (channel))"
        "(define exchange"
        "  (function (connection i)"
        "    (let (secure (try (tls/client connection \"localhost\" trusted))"
        "          message (buffer \"ping \" (text/of i))"
        "          sent (try (write-all secure message))"
        "          answer (try (read secure)))"
        "      (if (= answer message) secure (error :wrong-answer \"not what was sent\")))))"
        "(define client"
        "  (function (connection i)"
        "    (let (outcome (exchange connection i)"
        "          reported (send results (if (error? outcome) (text/of outcome) true))"
        "          released (receive release))"
        "      (if (error? outcome) nil (close outcome)))))"
        "(define total 300)"
        "(define clients"
        "  (map (function (i)"
        "         (let (connection (try (networking/connect \"127.0.0.1\" port 30000)))"
        "           (clock/sleep 2)"
        "           (start client connection i)))"
        "       (sequences/range 0 total)))"
        "(define answers (map (function (i) (receive results)) (sequences/range 0 total)))"
        "(close release)"
        "(define ended (map wait clients))"
        "(close listener)"
        "(define web-listener (networking/listen \"127.0.0.1\" 0 30000))"
        "(define web"
        "  (start http/serve web-listener"
        "         (function (request) (table :status 200 :body (get request :path)))"
        "         (table :tls certificates)))"
        "(define base (string \"https://localhost:\" (text/of (networking/listening-port "
        "web-listener))))"
        "(define ask"
        "  (function (i)"
        "    (let (path (string \"/\" (text/of i))"
        "          response (try (http/request (table :url (string base path)"
        "                                             :trust (get trusted :trust)))))"
        "      (= (string (get response :body)) path))))"
        "(define asked"
        "  (map (function (i) (start (function () (map ask (sequences/range 0 10))))) "
        "(sequences/range 0 10)))"
        "(define statuses (reduce sequences/concatenate [] (map wait asked)))"
        "(close web-listener)"
        "(list (filter (function (answer) (not (= answer true))) answers)"
        "      (error? ended)"
        "      (let (served (wait server))"
        "        (if (error? served) served (length (filter (function (after) after) served))))"
        "      (length (filter (function (same) same) statuses))"
        "      (wait web))",
        "([] false 0 100 nil)"));
    istle_context_destroy(context);
}

/* Many children at once, each echoing what it receives through cat, and then none left. */
static void test_processes(void) {
    int before = count_descriptors();
    istle_context *context = start();
    CHECK(gives(context,
                "(define echo (function (n)"
                "  (let (child (try (system/start-process \"cat\"))"
                "        sent (randomness/buffer (* 1000 n))"
                "        writer (start (function () (do (try (write-all (get child :input) sent))"
                "                                 (close (get child :input)))))"
                "        received (try (read-all (get child :output))))"
                "    (and (= received sent) (= nil (wait writer))"
                "         (= 0 (system/wait-process (get child :process)))))))"
                "(define round (function ()"
                "  (filter (function (same) (not same))"
                "    (map wait (map (function (n) (start echo n)) (sequences/range 0 150))))))"
                "[(round) (round) (round)]",
                "[[] [] []]"));
    /* Children that never end, stopped and left behind. */
    CHECK(gives(
        context,
        "(let (children (map (function (n) (try (system/start-process \"sleep\" [\"100\"]))) "
        "(sequences/range "
        "0 200)))"
        "  (do (each (function (child) (system/stop-process (get child :process) :force)) children)"
        "      (length children)))",
        "200"));
    usleep(500000);
    CHECK(gives(context, "(system/wait-process (get (system/start-process \"true\") :process))",
                "0"));
    CHECK(waitpid(-1, NULL, WNOHANG) < 0);
    istle_context_destroy(context);
    CHECK(count_descriptors() == before);
}

/*
 * A log that many fibers write to at once, each one waiting for the disk, while others cut a second
 * file, write at its positions and leave in the middle of a wait.
 */
static void test_durable_log(void) {
    int before = count_descriptors();
    istle_context *context = start();
    CHECK(gives(context,
                "(define log (files/open \"log\" :append))"
                "(define save (function (n) (do (try (write-all log (buffer (text/of n) \"\\n\")))"
                "  (files/persist log))))"
                "(define writer (function (n) (do (each (function (i) (save (+ (* n 20) i))) "
                "(sequences/range 0 20)) n)))"
                "(define writers (map (function (n) (start writer n)) (sequences/range 0 500)))"
                "(define errors (filter (function (fiber) (error? (wait fiber))) writers))"
                "(length errors)",
                "0"));
    CHECK(gives(context,
                "(define lines (text/split (string (read-all (files/open \"log\"))) \"\\n\"))"
                "(define numbers (sequences/sort < (map text/number (filter (function (line) (not "
                "(empty? line))) "
                "lines))))"
                "(= numbers (sequences/range 0 10000))",
                "true"));
    CHECK(
        gives(context,
              "(define pages (files/open \"pages\" :create)) (close pages)"
              "(define pages (files/open \"pages\" :update))"
              "(define page (function (n) (do (files/write-at pages (* n 8) (buffer \"page\" 0 0 0 "
              "(remainder n 256))) (files/persist pages))))"
              "(define fibers (map (function (n) (start page n)) (sequences/range 0 2000)))"
              "(pause)"
              "(each (function (n) (cancel (get fibers n))) (sequences/range 0 1000))"
              "(each wait (map (function (n) (get fibers n)) (sequences/range 1000 2000)))"
              "(define right? (function (n) (= (files/read-at pages (* n 8) 8)"
              "  (buffer \"page\" 0 0 0 (remainder n 256)))))"
              "[(length (filter right? (sequences/range 0 2000))) (files/resize pages 4000)"
              " (get (files/details \"pages\") :size)]",
              "[2000 nil 4000]"));
    istle_context_destroy(context);
    for (int i = 0; i < 3000 && count_descriptors() != before; i++) {
        usleep(10000);
    }
    CHECK(count_descriptors() == before);
    CHECK(unlink("log") == 0 && unlink("pages") == 0);
}

/*
 * A process that keeps exchanging a directory of the tree and a symbolic link to one outside, while
 * the tree is deleted again and again. Whatever each deletion says, what is outside stays.
 */
static void test_changing_trees(void) {
    enum { FILES = 200 };
    CHECK(mkdir("outside", 0777) == 0);
    for (int i = 0; i < FILES; i++) {
        char path[64];
        snprintf(path, sizeof path, "outside/%d", i);
        CHECK(close(open(path, O_WRONLY | O_CREAT, 0666)) == 0);
    }
    pid_t child = fork();
    if (child == 0) {
        alarm(300); /* it ends even if nobody stops it */
        for (;;) {
            if (symlink("../outside", "link") == 0 || access("tree", F_OK) == 0) {
                rename("tree/a", "aside");
                rename("link", "tree/a");
                rename("tree/a", "link");
                rename("aside", "tree/a");
            }
        }
    }
    CHECK(child > 0);
    istle_context *context = start();
    CHECK(gives(context,
                "(define touch (function (path)"
                "  (let (file (files/open path :write)) (unless (error? file) (close file)))))"
                "(define round (function (unused-round)"
                "  (let (created (files/create-directories \"tree/a\")"
                "        touched"
                "  (map (function (i) (touch (string \"tree/a/new-\" (text/of i))))"
                "       (sequences/range 0 20))"
                "        deleted [(files/delete-tree \"tree\") (files/delete-tree \"aside\")])"
                "    nil)))"
                "(map round (sequences/range 0 300))"
                "(define old? (function (name) (not (= (text/position-of name \"new-\") 0))))"
                "(length (filter old? (files/list-directory \"outside\")))",
                "200"));
    CHECK(kill(child, SIGKILL) == 0 && waitpid(child, NULL, 0) == child);
    /* The directory can be left with the name of the link, when that was deleted with the tree. */
    CHECK(gives(context,
                "(define left [(files/delete-tree \"tree\") (files/delete-tree \"aside\")"
                "  (files/delete-tree \"outside\") (files/delete-tree \"link\")"
                "  (files/delete \"link\")])"
                "(files/list-directory \".\")",
                "[]"));
    istle_context_destroy(context);
}

/*
 * A thousand fibers that share a connection, each with transactions of its own, a third of which
 * are undone and another third cancelled, while others read through connections of their own.
 */
static void test_databases(void) {
    int before = count_descriptors();
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define d (sqlite/open-database \"file.db\"))"
        "(sqlite/execute-statement d \"create table accounts (id integer primary key, amount "
        "integer)\")"
        "(each (function (i) (sqlite/execute-statement d \"insert into accounts values (?, 1000)\" "
        "[i])) (sequences/range 0 10))"
        "(define total (function (database) (get (first (sqlite/query-database database \"select "
        "sum(amount) as n from accounts\")) \"n\")))"
        "(define move (function (i) (sqlite/run-transaction d (function (t) (do"
        "  (sqlite/execute-statement t \"update accounts set amount = amount - 1 where id = ?\" "
        "[(remainder i 10)])"
        "  (when (= (remainder i 3) 1) (pause))"
        "  (sqlite/execute-statement t \"update accounts set amount = amount + 1 where id = ?\" "
        "[(remainder (+ i 1) 10)])"
        "  (if (= (remainder i 3) 0) (error :undone \"no\") i))))))"
        "(define reader (function (i) (let (own (sqlite/open-database \"file.db\" (table :mode "
        ":read)))"
        "  (loop (left 20) (if (= left 0) (close own)"
        "    (if (= (total own) 10000) (again (- left 1)) (fault \"half of a "
        "transaction\")))))))"
        "(define readers (map (function (i) (start reader i)) (sequences/range 0 8)))"
        "(define movers (map (function (i) (start move i)) (sequences/range 0 1000)))"
        "(clock/sleep 5)"
        "(each (function (i) (when (= (remainder i 3) 1) (cancel (get movers i)))) "
        "(sequences/range 0 1000))"
        "(define kept (filter (function (fiber) (not (error? (wait fiber)))) movers))"
        "(each wait readers)"
        "[(>= (length kept) 333) (total d)]",
        "[true 10000]"));
    CHECK(gives(
        context,
        "(sqlite/execute-statement d \"create table numbers (n, text)\")"
        "(sqlite/run-transaction d (function (t) (each (function (n) (sqlite/execute-statement t "
        "\"insert into numbers values (?, ?)\" [n (text/of n)])) (sequences/range 0 20000))))"
        "(define rows (sqlite/query-database d \"select a.n as n, b.text as text from numbers a "
        "join (select text from numbers limit 10) b\"))"
        "[(length rows) (close d)]",
        "[200000 nil]"));
    istle_context_destroy(context);
    CHECK(count_descriptors() == before);
    CHECK(unlink("file.db") == 0);
}

/*
 * 70 MiB go into a compressed file, from one format to the other and back, with a limit of 16 MiB
 * for the values.
 */
static void test_compression(void) {
    int before = count_descriptors();
    istle_context *context = start();
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 16 * 1024 * 1024) == ISTLE_OK);
    CHECK(gives(context,
                "(define piece (reduce (function (all i) (buffer all (cryptography/digest :sha-512 "
                "(text/of i))"
                "  \"some text that repeats\")) (buffer) (sequences/range 0 700)))"
                "(define pump (function (from to) (let (bytes (try (read from)))"
                "  (if (= bytes nil) (close to) (do (try (write-all to bytes)) (pump from to))))))"
                "(define pack (function (format count) (let (file (files/open \"packed\" :write)"
                "    writer (compression/writer file format))"
                "  (do (loop (left count) (when (> left 0) (do (try (write-all writer piece))"
                "        (again (- left 1)))))"
                "    (try (close writer))))))"
                "(define count-bytes (function (format)"
                "  (let (reader (compression/reader (files/open \"packed\") format))"
                "    (loop (count 0) (let (bytes (try (read reader)))"
                "      (if (= bytes nil) (do (close reader) count)"
                "        (again (+ count (length bytes)))))))))"
                "(define repack (function (from to)"
                "  (do (pump (compression/reader (files/open \"packed\") from)"
                "        (compression/writer (files/open \"again\" :write) to))"
                "    (files/rename \"again\" \"packed\"))))"
                "(define all (function (count)"
                "  (do (pack :gzip count) (repack :gzip :zstd) (repack :zstd :gzip)"
                "    (= (count-bytes :gzip) (* count (length piece))))))"
                "(all 1200)",
                "true"));
    istle_context_destroy(context);
    CHECK(count_descriptors() == before);
    CHECK(unlink("packed") == 0);
}

enum { STRESS_KEYS = 20000 };

/* Counts keys and draws a screen that is always new, while another fiber counts too. */
static int count_keys(int inner) {
    static const char source[] =
        "(terminal/take (function (terminal)"
        "  (let (ticker (start (function () (loop () (do (clock/sleep 1) (again))))))"
        "    (loop (count 0)"
        "      (let (key (get (terminal/read-key terminal) :key))"
        "        (if (= key \"q\")"
        "          (do (cancel ticker) count)"
        "          (do"
        "            (terminal/draw-screen terminal (map (function (row)"
        "              [(text/of (+ count row)) (table :text \"x\" :color (remainder count 256))])"
        "              (sequences/range 0 24)))"
        "            (again (if (= key (text/of (remainder count 10))) (+ count 1) "
        "-1000000)))))))))";
    char expected[16];
    dup2(inner, STDIN_FILENO);
    dup2(inner, STDOUT_FILENO);
    setenv("TERM", "xterm", 1);
    istle_context *context = start();
    snprintf(expected, sizeof expected, "%d", STRESS_KEYS);
    bool passed = istle_limit_set(context, ISTLE_LIMIT_MEMORY, 8 * 1024 * 1024) == ISTLE_OK &&
                  gives(context, source, expected);
    istle_context_destroy(context);
    return passed && test_failures == 0 ? 0 : 1;
}

/* Keys that come as fast as they are taken all arrive, in order. */
static void test_terminal(void) {
    int terminal = posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(terminal >= 0 && grantpt(terminal) == 0 && unlockpt(terminal) == 0);
    int inner = open(ptsname(terminal), O_RDWR | O_NOCTTY);
    CHECK(inner >= 0);
    fflush(NULL);
    pid_t process = fork();
    if (process == 0) {
        close(terminal);
        test_failures = 0; /* those of the tests before */
        exit(count_keys(inner));
    }
    static char output[1 << 16];
    int sent = -1; /* until the program has the terminal and shows something */
    struct pollfd ready = {.fd = terminal};
    int status = -1;
    while (waitpid(process, &status, WNOHANG) == 0) {
        ready.events = (short)(POLLIN | (sent >= 0 && sent <= STRESS_KEYS ? POLLOUT : 0));
        if (poll(&ready, 1, 100) <= 0) {
            continue;
        }
        if ((ready.revents & POLLIN) != 0 && read(terminal, output, sizeof output) > 0 &&
            sent < 0) {
            sent = 0;
        }
        if ((ready.revents & POLLOUT) != 0 && sent >= 0 && sent <= STRESS_KEYS) {
            char key = (char)(sent == STRESS_KEYS ? 'q' : '0' + sent % 10);
            sent += write(terminal, &key, 1) == 1 ? 1 : 0;
        }
    }
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    close(inner);
    close(terminal);
}

#define RUN_SHOWING_TIME(test)                                                                     \
    do {                                                                                           \
        time_t before = time(NULL);                                                                \
        RUN(test);                                                                                 \
        printf("stress: %s took %d s\n", #test, (int)(time(NULL) - before));                       \
        fflush(stdout);                                                                            \
    } while (0)

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    struct rlimit files; /* macOS starts with 256 descriptors */
    if (getrlimit(RLIMIT_NOFILE, &files) == 0 && files.rlim_cur < MAX_DESCRIPTORS) {
        files.rlim_cur = files.rlim_max < MAX_DESCRIPTORS ? files.rlim_max : MAX_DESCRIPTORS;
        setrlimit(RLIMIT_NOFILE, &files);
    }
    if (getcwd(root, sizeof root) == NULL) {
        perror("stress: cannot find the current directory");
        return 1;
    }
    if (access("tests/tls/server.pem", R_OK) != 0) {
        fprintf(stderr, "stress: run it from the root of the repository, not from %s\n", root);
        return 1;
    }
    char directory[] = "/tmp/istle-stress-XXXXXX";
    if (mkdtemp(directory) == NULL || chdir(directory) != 0) {
        perror("stress: cannot use a temporary directory");
        return 1;
    }
    RUN_SHOWING_TIME(test_timers);
    RUN_SHOWING_TIME(test_chain);
    RUN_SHOWING_TIME(test_pipeline);
    RUN_SHOWING_TIME(test_side_by_side);
    RUN_SHOWING_TIME(test_large_copy);
    RUN_SHOWING_TIME(test_close);
    RUN_SHOWING_TIME(test_large_text);
    RUN_SHOWING_TIME(test_large_search);
    RUN_SHOWING_TIME(test_large_json);
    RUN_SHOWING_TIME(test_binary_records);
    RUN_SHOWING_TIME(test_connections);
    RUN_SHOWING_TIME(test_large_connections);
    RUN_SHOWING_TIME(test_datagrams);
    RUN_SHOWING_TIME(test_unix_sockets);
    RUN_SHOWING_TIME(test_channel_chain);
    RUN_SHOWING_TIME(test_channel_crowd);
    RUN_SHOWING_TIME(test_channel_limits);
    RUN_SHOWING_TIME(test_abandoned_channels);
    RUN_SHOWING_TIME(test_abandoned_fibers);
    RUN_SHOWING_TIME(test_faulting_fibers);
    RUN_SHOWING_TIME(test_many_contexts);
    RUN_SHOWING_TIME(test_abandoned_connections);
    RUN_SHOWING_TIME(test_table);
    RUN_SHOWING_TIME(test_vector);
    RUN_SHOWING_TIME(test_modules);
    RUN_SHOWING_TIME(test_http);
    RUN_SHOWING_TIME(test_http_faults);
    RUN_SHOWING_TIME(test_http_streams);
    RUN_SHOWING_TIME(test_http_reuse);
    RUN_SHOWING_TIME(test_websockets);
    RUN_SHOWING_TIME(test_tls);
    RUN_SHOWING_TIME(test_processes);
    RUN_SHOWING_TIME(test_durable_log);
    RUN_SHOWING_TIME(test_changing_trees);
    RUN_SHOWING_TIME(test_databases);
    RUN_SHOWING_TIME(test_compression);
    RUN_SHOWING_TIME(test_terminal);
    CHECK(rmdir(directory) == 0); /* each test leaves it empty */
    return test_report("stress");
}
