#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and so does macOS */

#include "istle.h"
#include "test.h"
#include "use.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * Covers libraries/networking/, only with connections inside this machine. Nothing here ignores
 * SIGPIPE, so a write that raised it would end the test.
 */

istle_init istle_event_loop_init;
istle_init istle_clock_init;
istle_init istle_networking_init;
istle_init istle_prelude_init;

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

static const char definitions[] = "(define kind-of (function (value)"
                                  "  (if (error? value) (get (error-data value) :kind) value)))"
                                  "(define listener (networking/listen \"127.0.0.1\" 0))"
                                  "(define port (networking/listening-port listener))";

static istle_context *create_context(bool with_event_loop) {
    istle_context *context = istle_context_create(NULL);
    if (with_event_loop) {
        CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
    }
    CHECK(load_and_use(context, istle_clock_init, "clock") == ISTLE_OK);
    CHECK(load_and_use(context, istle_networking_init, "networking") == ISTLE_OK);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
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

/*
 * How many pipes are open, below a bound that no test reaches. A lookup keeps one end of a pipe;
 * the resolver of the system may keep sockets of its own open for good.
 */
static int open_pipes(void) {
    int count = 0;
    for (int descriptor = 0; descriptor < 1024; descriptor++) {
        struct stat status;
        if (fstat(descriptor, &status) == 0 && S_ISFIFO(status.st_mode)) {
            count++;
        }
    }
    return count;
}

static int pipes_at_start;

/*
 * A thread that looks a name up outlives the context that started it until the lookup ends, which
 * takes longer on a busy machine. Waits up to 30 seconds for those of the earlier tests to end, so
 * that only the pipes open when the tests started are left.
 */
static bool settle(void) {
    for (int i = 0; i < 3000 && open_pipes() != pipes_at_start; i++) {
        poll(NULL, 0, 10);
    }
    return open_pipes() == pipes_at_start;
}

/* --- The other side, with the functions of the system --- */

static struct sockaddr_in local_address(int port) {
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return address;
}

/* A client in C, connected to the listener of the program. */
static int connect_outside(istle_context *context) {
    istle_value value;
    int64_t port = 0;
    istle_scope scope = istle_scope_open(context);
    CHECK(istle_global_get(context, "port", &value) == ISTLE_OK &&
          istle_get_integer(context, value, &port) == ISTLE_OK);
    istle_scope_close(context, scope);
    int descriptor = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = local_address((int)port);
    CHECK(connect(descriptor, (struct sockaddr *)&address, sizeof address) == 0);
    return descriptor;
}

/* Closes it at once, so that the other side sees a failure instead of the end. */
static void reset(int descriptor) {
    const struct linger none = {.l_onoff = 1, .l_linger = 0};
    CHECK(setsockopt(descriptor, SOL_SOCKET, SO_LINGER, &none, sizeof none) == 0);
    close(descriptor);
}

/* --- Tests --- */

static void test_exchange(bool with_event_loop) {
    istle_context *context = create_context(with_event_loop);
    CHECK(
        gives(context, "(define client (networking/connect \"127.0.0.1\" port))", "<connection>"));
    CHECK(gives(context, "(define server (networking/accept listener))", "<connection>"));
    CHECK(gives(context, "(write client (buffer \"ping\"))", "(buffer)"));
    CHECK(gives(context, "(read server)", "(buffer \"ping\")"));
    CHECK(gives(context,
                "(define reader (start read client)) (clock/sleep 5) (write server (buffer 255))",
                "(buffer)"));
    CHECK(gives(context, "(wait reader)", "(buffer 255)"));
    /* What was written before closing still arrives. */
    CHECK(gives(context, "(write-all client (buffer \"bye\")) (close client) (read-all server)",
                "(buffer \"bye\")"));
    CHECK(gives(context, "(read server)", "nil"));
    CHECK(gives(context, "(read client)", "t:1:1: cannot read from a closed stream"));
    istle_context_destroy(context);
}

static void test_with_event_loop(void) { test_exchange(true); }

static void test_without_event_loop(void) { test_exchange(false); }

/* Two fibers use the same connection in opposite directions, with more than it can hold. */
static void test_both_directions(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define grow (function (bytes n)"
                "  (if (= n 0) bytes (grow (buffer bytes bytes) (- n 1)))))"
                "(define sent (grow (buffer \"0123456789abcdef\") 17))"
                "(define client (networking/connect \"127.0.0.1\" port))"
                "(define server (networking/accept listener))"
                "(define send (function (connection)"
                "  (do (try (write-all connection sent)) nil)))"
                "(define receive (function (connection received)"
                "  (if (< (length received) (length sent))"
                "    (receive connection (buffer received (try (read connection))))"
                "    (= received sent))))"
                "(define fibers [(start send client) (start send server)"
                "  (start receive client (buffer)) (start receive server (buffer))])"
                "(map (function (fiber) (wait fiber)) fibers)",
                "[nil nil true true]"));
    istle_context_destroy(context);
}

static void test_names(void) {
    istle_context *context = start();
    /* The lookup pauses only its own fiber. */
    CHECK(gives(
        context,
        "(define turns (start (function () (do (pause) :others-run))))"
        "(define local (networking/listen \"localhost\" 0))"
        "(define client (networking/connect \"localhost\" (networking/listening-port local) 60000))"
        "[(wait turns) client (networking/accept local)]",
        "[:others-run <connection> <connection>]"));
    /* A name reserved for this never exists. */
    CHECK(gives(context, "(kind-of (networking/connect \"nothing.invalid\" 80))", ":not-found"));
    CHECK(gives(context, "(kind-of (networking/listen \"nothing.invalid\" 0))", ":not-found"));
    CHECK(gives(context, "(get (error-data (networking/connect \"\" 80)) :message)",
                "\"cannot connect to  port 80: no host can have this name\""));
    CHECK(gives(context, "(kind-of (networking/connect (string (buffer 97 0 98)) 80))",
                ":not-found"));
    istle_context_destroy(context);
}

/* Skipped where there is no IPv6. */
static void test_ipv6(void) {
    int descriptor = socket(AF_INET6, SOCK_STREAM, 0);
    struct sockaddr_in6 address = {.sin6_family = AF_INET6, .sin6_addr = IN6ADDR_LOOPBACK_INIT};
    bool available =
        descriptor >= 0 && bind(descriptor, (struct sockaddr *)&address, sizeof address) == 0;
    if (descriptor >= 0) {
        close(descriptor);
    }
    if (!available) {
        return;
    }
    istle_context *context = start();
    CHECK(gives(context,
                "(define all (networking/listen \"::\" 0))"
                "(define clients [(networking/connect \"::1\" (networking/listening-port all))"
                "  (networking/connect \"127.0.0.1\" (networking/listening-port all))])"
                "[(networking/accept all) (networking/accept all)]",
                "[<connection> <connection>]"));
    istle_context_destroy(context);
}

/* The address of the other side, of a connection accepted and of one made, even once closed. */
static void test_remote_address(void) {
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define client (networking/connect \"localhost\" port))"
        "(define server (networking/accept listener))"
        "(define seen (networking/remote-address server))"
        "(close server)"
        "[(get seen :address) (> (get seen :port) 0) (= seen (networking/remote-address server))"
        " (= (networking/remote-address client) (table :address \"127.0.0.1\" :port port))]",
        "[\"127.0.0.1\" true true true]"));
    CHECK(gives(context, "(networking/remote-address listener)",
                "t:1:1: networking/remote-address: expected a resource of the type connection, got "
                "one of the "
                "type listener"));
    CHECK(gives(context, "(networking/remote-address)",
                "t:1:1: networking/remote-address: expected a connection"));
    istle_context_destroy(context);
}

static void test_errors(void) {
    istle_context *context = start();
    CHECK(
        gives(context,
              "(define context (get (error-data (networking/listen \"127.0.0.1\" port)) :context))"
              "[(kind-of (networking/listen \"127.0.0.1\" port)) (= context"
              "  (table :host \"127.0.0.1\" :port port))]",
              "[:address-in-use true]"));
    /* An address kept for documentation, which no machine has. */
    CHECK(gives(context, "(kind-of (networking/listen \"192.0.2.1\" 0))", ":listen-failed"));
    CHECK(gives(context, "(close listener) (kind-of (networking/connect \"127.0.0.1\" port))",
                ":connection-refused"));
    istle_context_destroy(context);
}

/* The other side disappears, while this one reads and while it writes. */
static void test_reset(void) {
    istle_context *context = start();
    int client = connect_outside(context);
    CHECK(gives(context, "(define server (networking/accept listener))", "<connection>"));
    CHECK(gives(context, "(define reader (start read server)) (pause) 1", "1"));
    reset(client);
    CHECK(gives(context, "(kind-of (wait reader))", ":connection-closed"));
    CHECK(gives(context, "(close server)", "nil"));

    client = connect_outside(context);
    CHECK(gives(context, "(define server (networking/accept listener))", "<connection>"));
    close(client);
    CHECK(
        gives(context,
              "(define write-forever (function ()"
              "  (do (try (write-all server (buffer \"more\"))) (clock/sleep 1) (write-forever))))"
              "(kind-of (write-forever))",
              ":connection-closed"));
    CHECK(gives(context, "(kind-of (write server (buffer 1)))", ":connection-closed"));
    istle_context_destroy(context);
}

/* A client that is gone before it is accepted does no harm to the listener. */
static void test_reset_before_accept(void) {
    istle_context *context = start();
    reset(connect_outside(context));
    int client = connect_outside(context);
    CHECK(write(client, "here", 4) == 4);
    CHECK(gives(context,
                "(define find (function ()"
                "  (let (bytes (read (try (networking/accept listener))))"
                "    (if (error? bytes) (find) bytes))))"
                "(find)",
                "(buffer \"here\")"));
    close(client);
    istle_context_destroy(context);
}

static void test_time_limits(void) {
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define grow (function (bytes n)"
        "  (if (= n 0) bytes (grow (buffer bytes bytes) (- n 1)))))"
        "(define large (grow (buffer \"0123456789abcdef\") 20))"
        "(define took (function (action) (let (before (clock/running-time) kind (kind-of (action)))"
        "  [kind (within? 50 (- (clock/running-time) before) 10000)])))"
        "(define within? (function (low value high) (and (not (< value low)) (< value high))))"
        "(define limited (networking/listen \"127.0.0.1\" 0 50))"
        "(define client (networking/connect \"127.0.0.1\" (networking/listening-port limited) 50))"
        "(define server (networking/accept limited)) 1",
        "1"));
    CHECK(gives(context, "(took (function () (read client)))", "[:timed-out true]"));
    CHECK(gives(context, "(took (function () (read server)))", "[:timed-out true]"));
    CHECK(gives(context, "(took (function () (write-all client large)))", "[:timed-out true]"));
    /* Each wait has the whole limit, and the connection still works after one ran out. */
    CHECK(gives(
        context,
        "(define slow (networking/connect \"127.0.0.1\" (networking/listening-port limited) 400))"
        "(define other (networking/accept limited))"
        "(define writer (start (function () (each (function (n)"
        "  (do (clock/sleep 150) (write other (buffer 255 n)))) [1 2 3 4]))))"
        "(define bytes (map (function (n) (read slow)) [1 2 3 4]))"
        "(wait writer) bytes",
        "[(buffer 255 1) (buffer 255 2) (buffer 255 3) (buffer 255 4)]"));
    CHECK(istle_run(context) == ISTLE_OK);
    istle_context_destroy(context);
}

#ifdef __linux__
static int get_port(int descriptor) {
    struct sockaddr_in address;
    socklen_t size = sizeof address;
    CHECK(getsockname(descriptor, (struct sockaddr *)&address, &size) == 0);
    return ntohs(address.sin_port);
}

static void define_port(istle_context *context, const char *name, int port) {
    istle_scope scope = istle_scope_open(context);
    CHECK(istle_global_define(context, name, istle_integer(context, port)) == ISTLE_OK);
    istle_scope_close(context, scope);
}

/* A listener in C, whose port gets the name other-port. */
static int listen_outside(istle_context *context, int backlog) {
    int descriptor = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = local_address(0);
    CHECK(bind(descriptor, (struct sockaddr *)&address, sizeof address) == 0);
    CHECK(listen(descriptor, backlog) == 0);
    define_port(context, "other-port", get_port(descriptor));
    return descriptor;
}

/*
 * Once its queue is full, a server that accepts nobody leaves the others without an answer. macOS
 * refuses them instead.
 */
static void test_connect_time_limit(void) {
    istle_context *context = start();
    int listener = listen_outside(context, 1);
    CHECK(gives(context,
                "(define try-many (function (n connections)"
                "  (let (connection (networking/connect \"127.0.0.1\" other-port 200))"
                "    (go-on connection n connections))))"
                "(define go-on (function (connection n connections)"
                "  (if (or (error? connection) (= n 0)) (kind-of connection)"
                "    (try-many (- n 1) (append connections connection)))))"
                "(try-many 50 [])",
                ":timed-out"));
    close(listener);
    istle_context_destroy(context);
}
#endif

/* The other side reads the end, and can still answer. */
static void test_close_writing(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define read-all (function (connection received)"
                "  (let (bytes (try (read connection)))"
                "    (if bytes (read-all connection (buffer received bytes)) received))))"
                "(define server (start (function ()"
                "  (let (connection (try (networking/accept listener))"
                "        request (try (read-all connection (buffer))))"
                "    (write-all connection (buffer \"got \" (string request)))"
                "    (close connection)))))"
                "(define client (networking/connect \"127.0.0.1\" port))"
                "(write-all client (buffer \"hello\"))"
                "[(networking/close-writing client) (networking/close-writing client)"
                " (string (read-all client (buffer))) (kind-of (write client (buffer 1)))"
                " (close client) (networking/close-writing client) (wait server)]",
                "[nil nil \"got hello\" :connection-closed nil nil nil]"));

    /* With the functions of the system on the other side. */
    int outside = connect_outside(context);
    CHECK(
        gives(context,
              "(define accepted (networking/accept listener)) (networking/close-writing accepted)",
              "nil"));
    char byte;
    CHECK(recv(outside, &byte, 1, 0) == 0);
    CHECK(send(outside, "x", 1, 0) == 1);
    CHECK(gives(context, "(read accepted)", "(buffer \"x\")"));
    close(outside);

    CHECK(gives(context, "(networking/close-writing)",
                "t:1:1: networking/close-writing: expected a connection"));
    CHECK(gives(context, "(networking/close-writing listener)",
                "t:1:1: networking/close-writing: expected a resource of the type connection, got "
                "one of the "
                "type listener"));
    istle_context_destroy(context);
}

/*
 * What a cancelled fiber held is released, even a lookup that goes on in its thread (ADR-035). A
 * lookup can end before connect first waits for it, and Linux then connects at once, which leaves
 * nothing to cancel. So several start: each is cancelled or connected, and not all can be so fast.
 */
static void test_cancel(void) {
    CHECK(settle());
    istle_context *context = start();
    int used = next_descriptor();
    CHECK(
        gives(context,
              "(define reader (start (function () (read (networking/connect \"127.0.0.1\" port)))))"
              "(define lookers (map (function (n)"
              "  (start (function () (networking/connect \"localhost\" port)))) [1 2 3 4 5 6 7 8]))"
              "(define acceptor (start (function () (networking/accept (networking/listen "
              "\"127.0.0.1\" 0)))))"
              "(pause)"
              "(each cancel lookers)"
              "(define cancelled (filter (function (looker) (let (outcome (wait looker))"
              "  (or (= (kind-of outcome) :cancelled) (do (close outcome) false)))) lookers))"
              "[(cancel acceptor) (kind-of (wait reader 20)) (cancel reader)"
              " (kind-of (wait reader)) (> (length cancelled) 0) (kind-of (wait acceptor))]",
              "[nil :timed-out nil :cancelled true :cancelled]"));
    CHECK(next_descriptor() == used);
    istle_context_destroy(context);
    CHECK(settle());
}

/* Closing the listener ends every accept, those that wait and those to come. */
static void test_close_listener(void) {
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define waiting [(start networking/accept listener) (start networking/accept listener)])"
        "(pause) (close listener)"
        "[(map (function (fiber) (wait fiber)) waiting) (networking/accept listener) (close "
        "listener)]",
        "[[nil nil] nil nil]"));
    CHECK(gives(context, "(= port (networking/listening-port listener))", "true"));
    /* A connection is another matter. */
    CHECK(
        gives(context,
              "(define other (networking/listen \"127.0.0.1\" 0))"
              "(define client (networking/connect \"127.0.0.1\" (networking/listening-port other)))"
              "(define reader (start read client)) (pause) (close client) (wait reader)",
              "t:1:146: cannot read from a closed stream"));
    istle_context_destroy(context);
}

static void test_faults(void) {
    istle_context *context = start();
    CHECK(gives(
        context, "(networking/connect \"a\")",
        "t:1:1: networking/connect: expected a host, a port and, optionally, a limit of time"));
    CHECK(gives(
        context, "(networking/listen \"a\" 1 2 3)",
        "t:1:1: networking/listen: expected a host, a port and, optionally, a limit of time"));
    CHECK(gives(context, "(networking/connect 1 1)",
                "t:1:1: networking/connect: expected a string, got an integer"));
    CHECK(gives(context, "(networking/connect \"a\" \"1\")",
                "t:1:1: networking/connect: expected an integer, got a string"));
    CHECK(gives(context, "(networking/connect \"a\" 1 1.5)",
                "t:1:1: networking/connect: expected an integer, got a float"));
    CHECK(gives(context, "(networking/connect \"a\" 0)",
                "t:1:1: networking/connect: expected a port from 1 to 65535"));
    CHECK(gives(context, "(networking/listen \"a\" -1)",
                "t:1:1: networking/listen: expected a port from 0 to 65535"));
    CHECK(gives(context, "(networking/listen \"a\" 65536)",
                "t:1:1: networking/listen: expected a port from 0 to 65535"));
    CHECK(gives(context, "(networking/connect \"a\" 1 0)",
                "t:1:1: networking/connect: expected a limit of at least 1 millisecond"));
    CHECK(gives(context, "(networking/accept)", "t:1:1: networking/accept: expected a listener"));
    CHECK(gives(
        context, "(networking/accept 1)",
        "t:1:1: networking/accept: expected a resource of the type listener, got an integer"));
    CHECK(gives(context, "(networking/listening-port)",
                "t:1:1: networking/listening-port: expected a listener"));
    CHECK(gives(
        context, "(networking/listening-port nil)",
        "t:1:1: networking/listening-port: expected a resource of the type listener, got nil"));
    CHECK(gives(context, "(read listener)", "t:1:1: cannot read from the stream listener"));
    CHECK(gives(context, "(write listener (buffer 1))",
                "t:1:1: cannot write to the stream listener"));
    istle_context_destroy(context);
}

/* Whatever nothing refers to anymore is closed, and so is all that is left in the end. */
static void test_release(void) {
    CHECK(settle());
    int before = next_descriptor();
    istle_context *context = start();
    int used = next_descriptor();
    CHECK(gives(
        context,
        "(do (networking/connect \"127.0.0.1\" port) (networking/listen \"127.0.0.1\" 0) nil)",
        "nil"));
    CHECK(next_descriptor() == used);
    CHECK(gives(context,
                "(define client (networking/connect \"127.0.0.1\" port))"
                "(start networking/accept (networking/listen \"127.0.0.1\" 0)) (start read client)"
                "(start networking/connect \"localhost\" port) (start networking/connect "
                "\"127.0.0.1\" port)"
                "(pause) 1",
                "1"));
    istle_context_destroy(context);
    CHECK(settle());
    CHECK(next_descriptor() == before);
}

/* A lookup of an earlier test that ended now would free a descriptor below the limit. */
static void test_descriptor_limit(void) {
    CHECK(settle());
    istle_context *context = start();
    int client = connect_outside(context);
    struct rlimit previous;
    CHECK(getrlimit(RLIMIT_NOFILE, &previous) == 0);
    struct rlimit changed = {.rlim_cur = (rlim_t)next_descriptor(), .rlim_max = previous.rlim_max};
    CHECK(setrlimit(RLIMIT_NOFILE, &changed) == 0);
    CHECK(gives(context, "(kind-of (networking/accept listener))", ":accept-failed"));
    CHECK(gives(context, "(kind-of (networking/connect \"127.0.0.1\" port))", ":connect-failed"));
    CHECK(gives(context, "(kind-of (networking/connect \"localhost\" port))", ":connect-failed"));
    CHECK(gives(context, "(kind-of (networking/listen \"127.0.0.1\" 0))", ":listen-failed"));
    CHECK(setrlimit(RLIMIT_NOFILE, &previous) == 0);
    /* The listener still works. macOS has already dropped the connection that did not fit. */
    int other = connect_outside(context);
    CHECK(gives(context, "(networking/accept listener)", "<connection>"));
    close(client);
    close(other);
    istle_context_destroy(context);
}

int main(void) {
    pipes_at_start = open_pipes();
    RUN(test_with_event_loop);
    RUN(test_without_event_loop);
    RUN(test_both_directions);
    RUN(test_names);
    RUN(test_ipv6);
    RUN(test_remote_address);
    RUN(test_errors);
    RUN(test_reset);
    RUN(test_reset_before_accept);
    RUN(test_time_limits);
#ifdef __linux__
    RUN(test_connect_time_limit);
#endif
    RUN(test_close_listener);
    RUN(test_close_writing);
    RUN(test_cancel);
    RUN(test_faults);
    RUN(test_release);
    RUN(test_descriptor_limit);
    return test_report("networking");
}
