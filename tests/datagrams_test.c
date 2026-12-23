#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and so does macOS */

#include "istle.h"
#include "test.h"

#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/*
 * Covers plugins/networking/datagrams.c, and host-addresses, only inside this machine. The system
 * may lose a datagram even there, but not the few that each test leaves waiting.
 */

istle_init istle_event_loop_init;
istle_init istle_clock_init;
istle_init istle_networking_init;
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
        fprintf(stderr, "got: %s\n", actual);
    }
    istle_scope_close(context, scope);
    return same;
}

/* A limit of 10 seconds stands for a datagram that has to arrive. */
static const char definitions[] =
    "(define kind-of (function (value)"
    "  (if (error? value) (get (error-data value) :kind) value)))"
    "(define bytes-of (function (value) (if (error? value) value (get value :bytes))))"
    "(define zeros (function (count) (loop (bytes (buffer 0))"
    "  (if (< (length bytes) count) (again (buffer bytes bytes)) (slice bytes 0 count)))))"
    "(define one (open-datagram-socket \"127.0.0.1\" 0))"
    "(define two (open-datagram-socket \"127.0.0.1\" 0))"
    "(define port-one (listening-port one))"
    "(define port-two (listening-port two))";

static istle_context *create_context(bool with_event_loop) {
    istle_context *context = istle_context_create(NULL);
    if (with_event_loop) {
        CHECK(istle_plugin_load(context, istle_event_loop_init) == ISTLE_OK);
    }
    CHECK(istle_plugin_load(context, istle_clock_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_networking_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_text_init) == ISTLE_OK);
    CHECK(istle_evaluate(context, "t", definitions, strlen(definitions), NULL) == ISTLE_OK);
    return context;
}

static istle_context *start(void) { return create_context(true); }

/* The lowest descriptor that is free, which tells whether another one is still open. */
static int next_descriptor(void) {
    int descriptor = dup(0);
    close(descriptor);
    return descriptor;
}

static bool has_ipv6(void) {
    int descriptor = socket(AF_INET6, SOCK_DGRAM, 0);
    struct sockaddr_in6 address = {.sin6_family = AF_INET6, .sin6_addr = IN6ADDR_LOOPBACK_INIT};
    bool available =
        descriptor >= 0 && bind(descriptor, (struct sockaddr *)&address, sizeof address) == 0;
    if (descriptor >= 0) {
        close(descriptor);
    }
    return available;
}

static void test_exchange(bool with_event_loop) {
    istle_context *context = create_context(with_event_loop);
    CHECK(gives(context, "one", "<datagram-socket>"));
    CHECK(gives(context,
                "(define receiver (start receive-datagram two)) (pause)"
                "(define sent (send-datagram one (buffer \"ping\") \"127.0.0.1\" port-two))"
                "(define got (wait receiver))"
                "[sent (= got (table :bytes (buffer \"ping\") :address \"127.0.0.1\""
                "                    :port port-one))]",
                "[nil true]"));
    /* The sender takes the answer. */
    CHECK(gives(context,
                "(send-datagram two (buffer 255 0) (get got :address) (get got :port))"
                "(bytes-of (receive-datagram one 10000))",
                "(buffer 255 0)"));
    istle_context_destroy(context);
}

static void test_with_event_loop(void) { test_exchange(true); }

static void test_without_event_loop(void) { test_exchange(false); }

/* Each one arrives by itself, even one without bytes, which is not an end. */
static void test_boundaries(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(each (function (text) (send-datagram one (buffer text) \"127.0.0.1\" port-two))"
                "  [\"a\" \"\" \"bcd\"])"
                "(map (function (n) (bytes-of (receive-datagram two 10000))) [1 2 3])",
                "[(buffer \"a\") (buffer) (buffer \"bcd\")]"));
    istle_context_destroy(context);
}

/* The largest arrives whole on every system, and one more byte is an error. */
static void test_sizes(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define try-size (function (size)"
                "  (let (sent (send-datagram one (zeros size) \"127.0.0.1\" port-two))"
                "    (if (error? sent) (kind-of sent)"
                "      (= (bytes-of (receive-datagram two 10000)) (zeros size))))))"
                "(map try-size [9216 9217 65507 65508 100000])",
                "[true true true :too-large :too-large]"));
    CHECK(gives(context,
                "(= (get (error-data (send-datagram one (zeros 65508) \"127.0.0.1\" 9)) :context)"
                "   (table :host \"127.0.0.1\" :port 9))",
                "true"));
    CHECK(gives(context,
                "(define connected (connect-datagram-socket \"127.0.0.1\" port-two))"
                "[(send-datagram connected (zeros 65507)) (kind-of (send-datagram connected (zeros "
                "65508))) (length (bytes-of (receive-datagram two 10000)))]",
                "[nil :too-large 65507]"));
    istle_context_destroy(context);
}

/* Skipped where there is no IPv6. */
static void test_ipv6(void) {
    if (!has_ipv6()) {
        return;
    }
    istle_context *context = start();
    CHECK(gives(context,
                "(define all (open-datagram-socket \"::\" 0))"
                "(define six (open-datagram-socket \"::1\" 0))"
                "(define port-all (listening-port all))"
                "(send-datagram six (buffer 6) \"::1\" port-all)"
                "(define from-six (receive-datagram all 10000))"
                "(send-datagram one (buffer 4) \"127.0.0.1\" port-all)"
                "(define from-four (receive-datagram all 10000))"
                "[(get from-six :address) (= (get from-six :port) (listening-port six))"
                " (get from-four :address) (= (get from-four :port) port-one)]",
                "[\"::1\" true \"127.0.0.1\" true]"));
    /* What came from IPv4 goes back to it, from a socket of IPv6. */
    CHECK(gives(context,
                "(send-datagram all (buffer \"back\") (get from-four :address)"
                "  (get from-four :port))"
                "(define back (receive-datagram one 10000))"
                "[(get back :bytes) (get back :address) (= (get back :port) port-all)]",
                "[(buffer \"back\") \"127.0.0.1\" true]"));
    CHECK(gives(context,
                "(define too-large (function (size host port)"
                "  (kind-of (send-datagram all (zeros size) host port))))"
                "[(too-large 65508 \"127.0.0.1\" port-one)"
                " (too-large 65528 \"::1\" (listening-port six))"
                " (send-datagram all (zeros 65527) \"::1\" (listening-port six))"
                " (length (bytes-of (receive-datagram six 10000)))]",
                "[:too-large :too-large nil 65527]"));
    CHECK(gives(context, "(kind-of (send-datagram one (buffer 1) \"::1\" 9))", ":invalid-address"));
    istle_context_destroy(context);
}

/* Only the address that it is connected to can talk to it. */
static void test_connected(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define client (connect-datagram-socket \"127.0.0.1\" port-one))"
                "(define port-client (listening-port client))"
                "(send-datagram two (buffer \"stranger\") \"127.0.0.1\" port-client)"
                "(send-datagram client (buffer \"question\"))"
                "(define question (receive-datagram one 10000))"
                "(send-datagram one (buffer \"answer\") \"127.0.0.1\" (get question :port))"
                "(define answer (receive-datagram client 10000))"
                "[(= (get question :port) port-client) (get answer :bytes) (get answer :address)"
                " (= (get answer :port) port-one) (kind-of (receive-datagram client 0))]",
                "[true (buffer \"answer\") \"127.0.0.1\" true :timed-out]"));
    /* It learns that nothing receives, and works again afterwards. */
    CHECK(gives(context,
                "(close one)"
                "(send-datagram client (buffer 1))"
                "[(kind-of (receive-datagram client 10000)) (kind-of (receive-datagram client 0))]",
                "[:connection-refused :timed-out]"));
    istle_context_destroy(context);
}

static void test_limits(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define before (running-time))"
                "(define outcome (receive-datagram one 50))"
                "(define took (- (running-time) before))"
                "[(kind-of outcome) (not (< took 50)) (kind-of (receive-datagram one 0))]",
                "[:timed-out true :timed-out]"));
    /* With 0, what is already there is received. */
    CHECK(gives(context,
                "(send-datagram two (buffer 7) \"127.0.0.1\" port-one)"
                "(define waited (receive-datagram one 10000))"
                "(send-datagram two (buffer 254) \"127.0.0.1\" port-one)"
                "(loop () (let (got (receive-datagram one 0))"
                "  (if (error? got) (do (sleep 1) (again)) (bytes-of got))))",
                "(buffer 254)"));
    /* The others run meanwhile. */
    CHECK(gives(context,
                "(define other (start (function () (do (sleep 5) :ran))))"
                "[(kind-of (receive-datagram one 60)) (wait other 0)]",
                "[:timed-out :ran]"));
    istle_context_destroy(context);
}

/* Closing ends every wait, those in progress and those to come, as for a listener. */
static void test_close(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define waiting [(start receive-datagram one) (start receive-datagram one 60000)])"
                "(pause) (close one)"
                "[(map (function (fiber) (wait fiber)) waiting) (receive-datagram one)"
                " (close one) (= (listening-port one) port-one)]",
                "[[nil nil] nil nil true]"));
    CHECK(gives(context, "(send-datagram one (buffer 1) \"127.0.0.1\" 9)",
                "t:1:1: send-datagram: the socket is closed"));
    istle_context_destroy(context);
}

static void test_cancel(void) {
    istle_context *context = start();
    int used = next_descriptor();
    CHECK(gives(context,
                "(define waiting (start (function ()"
                "  (receive-datagram (open-datagram-socket \"127.0.0.1\" 0)))))"
                "(define kept (start receive-datagram one))"
                "(pause) (cancel waiting) (cancel kept)"
                "[(kind-of (wait waiting)) (kind-of (wait kept))]",
                "[:cancelled :cancelled]"));
    CHECK(next_descriptor() == used);
    /* The socket still receives, and no datagram goes to a fiber that is gone. */
    CHECK(gives(context,
                "(send-datagram two (buffer 253) \"127.0.0.1\" port-one)"
                "(bytes-of (receive-datagram one 10000))",
                "(buffer 253)"));
    istle_context_destroy(context);
}

static void test_errors(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "[(kind-of (open-datagram-socket \"127.0.0.1\" port-one))"
                " (kind-of (open-datagram-socket \"192.0.2.1\" 0))"
                " (kind-of (open-datagram-socket \"nothing.invalid\" 0))"
                " (kind-of (connect-datagram-socket \"\" 9))]",
                "[:address-in-use :open-failed :not-found :not-found]"));
    CHECK(gives(context,
                "(map (function (host) (kind-of (send-datagram one (buffer 1) host 9)))"
                "  [\"localhost\" \"\" \"127.0.0.1 \" \"300.0.0.1\" (string (buffer 49 0 49))])",
                "[:invalid-address :invalid-address :invalid-address :invalid-address "
                ":invalid-address]"));
    /* Broadcast is left out, and the system refuses it. */
    CHECK(gives(context, "(kind-of (send-datagram one (buffer 1) \"255.255.255.255\" 9))",
                ":permission-denied") ||
          gives(context, "(kind-of (send-datagram one (buffer 1) \"255.255.255.255\" 9))",
                ":unreachable") ||
          gives(context, "(kind-of (send-datagram one (buffer 1) \"255.255.255.255\" 9))",
                ":send-failed"));
    istle_context_destroy(context);
}

static void test_names(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define local (open-datagram-socket \"localhost\" 0))"
                "(define client (connect-datagram-socket \"localhost\" (listening-port local)))"
                "[local client]",
                "[<datagram-socket> <datagram-socket>]"));
    CHECK(gives(context,
                "(define addresses (host-addresses \"localhost\"))"
                "[(> (length addresses) 0)"
                " (= (length (filter (function (address)"
                "      (or (= address \"127.0.0.1\") (= address \"::1\"))) addresses)) 0)]",
                "[true false]"));
    /* Numbers come back as they are, without looking anything up, and only once. */
    CHECK(gives(context,
                "[(host-addresses \"127.0.0.1\") (host-addresses \"0:0:0:0:0:0:0:1\")"
                " (kind-of (host-addresses \"nothing.invalid\")) (kind-of (host-addresses \"\"))]",
                "[[\"127.0.0.1\"] [\"::1\"] :not-found :not-found]"));
    CHECK(gives(context, "(get (error-data (host-addresses (string (buffer 97 0 98)))) :message)",
                "\"cannot find the addresses of a: no host can have this name\""));
    CHECK(
        gives(context, "(get (error-data (host-addresses \"\")) :context)", "(table :host \"\")"));
    istle_context_destroy(context);
}

static void test_faults(void) {
    istle_context *context = start();
    static const struct {
        const char *source;
        const char *message;
    } faults[] = {
        {"(open-datagram-socket \"a\")", "t:1:1: open-datagram-socket: expected a host and a port"},
        {"(open-datagram-socket \"a\" 1 1)",
         "t:1:1: open-datagram-socket: expected a host and a port"},
        {"(open-datagram-socket \"a\" 65536)",
         "t:1:1: open-datagram-socket: expected a port from 0 to 65535"},
        {"(connect-datagram-socket \"a\" 0)",
         "t:1:1: connect-datagram-socket: expected a port from 1 to 65535"},
        {"(connect-datagram-socket 1 1)",
         "t:1:1: connect-datagram-socket: expected a string, got an integer"},
        {"(send-datagram one)",
         "t:1:1: send-datagram: expected a datagram socket, a buffer and, unless it is connected, "
         "a host and a port"},
        {"(send-datagram one \"text\" \"127.0.0.1\" 9)",
         "t:1:1: send-datagram: expected a buffer, got a string"},
        {"(send-datagram one (buffer) \"127.0.0.1\" 0)",
         "t:1:1: send-datagram: expected a port from 1 to 65535"},
        {"(send-datagram one (buffer))",
         "t:1:1: send-datagram: a socket that is not connected needs a host and a port"},
        {"(do (define client (connect-datagram-socket \"127.0.0.1\" 9)) 1)", "1"},
        {"(send-datagram client (buffer) \"127.0.0.1\" 9)",
         "t:1:1: send-datagram: a connected socket takes no host and no port"},
        {"(receive-datagram)",
         "t:1:1: receive-datagram: expected a datagram socket and, optionally, a limit of time"},
        {"(receive-datagram one -1)",
         "t:1:1: receive-datagram: expected a limit that is not negative"},
        {"(receive-datagram 1)",
         "t:1:1: receive-datagram: expected a resource of the type datagram-socket, got an "
         "integer"},
        {"(accept one)",
         "t:1:1: accept: expected a resource of the type listener, got one of the type "
         "datagram-socket"},
        {"(read one)", "t:1:1: cannot read from the stream datagram-socket"},
        {"(host-addresses)", "t:1:1: host-addresses: expected a host"},
        {"(host-addresses 1)", "t:1:1: host-addresses: expected a string, got an integer"},
    };
    for (size_t i = 0; i < sizeof faults / sizeof faults[0]; i++) {
        CHECK(gives(context, faults[i].source, faults[i].message));
    }
    istle_context_destroy(context);
}

static void test_release(void) {
    int before = next_descriptor();
    istle_context *context = start();
    int used = next_descriptor();
    CHECK(gives(context, "(do (open-datagram-socket \"127.0.0.1\" 0) nil)", "nil"));
    CHECK(next_descriptor() == used);
    CHECK(gives(context, "(start receive-datagram one) (pause) 1", "1"));
    istle_context_destroy(context);
    CHECK(next_descriptor() == before);
}

int main(void) {
    RUN(test_with_event_loop);
    RUN(test_without_event_loop);
    RUN(test_boundaries);
    RUN(test_sizes);
    RUN(test_ipv6);
    RUN(test_connected);
    RUN(test_limits);
    RUN(test_close);
    RUN(test_cancel);
    RUN(test_errors);
    RUN(test_faults);
    RUN(test_release);
    RUN(test_names); /* last, since the thread of a lookup keeps descriptors for a while */
    return test_report("datagrams");
}
