#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and so does macOS */

#include "istle.h"
#include "test.h"
#include "use.h"

#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

/*
 * Covers libraries/networking/paths.c and the functions over it, in a directory of its own. Nothing
 * here ignores SIGPIPE, so a write that raised it would end the test.
 */

istle_init istle_event_loop_init;
istle_init istle_clock_init;
istle_init istle_networking_init;
istle_init istle_prelude_init;

static char directory[] = "/tmp/istle-paths-XXXXXX";
static char path[64]; /* of the socket of most tests */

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

static void define_text(istle_context *context, const char *name, const char *text) {
    istle_value value;
    istle_scope scope = istle_scope_open(context);
    CHECK(istle_string(context, text, strlen(text), &value) == ISTLE_OK &&
          istle_global_define(context, name, value) == ISTLE_OK);
    istle_scope_close(context, scope);
}

/* A context without a listener yet. */
static istle_context *create_context(bool with_event_loop) {
    static const char definitions[] =
        "(define kind-of (function (value)"
        "  (if (error? value) (get (error-data value) :kind) value)))";
    istle_context *context = istle_context_create(NULL);
    if (with_event_loop) {
        CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
    }
    CHECK(load_and_use(context, istle_clock_init, "clock") == ISTLE_OK);
    CHECK(load_and_use(context, istle_networking_init, "networking") == ISTLE_OK);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(istle_evaluate(context, "t", definitions, strlen(definitions), NULL) == ISTLE_OK);
    define_text(context, "path", path);
    return context;
}

static istle_context *start(void) {
    istle_context *context = create_context(true);
    CHECK(gives(context, "(define listener (networking/listen-unix path))", "<listener>"));
    return context;
}

/* The lowest descriptor that is free, which tells whether another one is still open. */
static int next_descriptor(void) {
    int descriptor = dup(0);
    close(descriptor);
    return descriptor;
}

static bool exists(const char *name) {
    struct stat status;
    return lstat(name, &status) == 0;
}

static struct sockaddr_un to_address(const char *name, size_t length) {
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    memcpy(address.sun_path, name, length);
    return address;
}

/* A client in C, which has a path of its own if the name is not NULL. */
static int connect_outside(const char *name) {
    int descriptor = socket(AF_UNIX, SOCK_STREAM, 0);
    if (name != NULL) {
        struct sockaddr_un own = to_address(name, strlen(name));
        CHECK(bind(descriptor, (struct sockaddr *)&own, sizeof own) == 0);
    }
    struct sockaddr_un address = to_address(path, strlen(path));
    CHECK(connect(descriptor, (struct sockaddr *)&address, sizeof address) == 0);
    return descriptor;
}

/* A listener in C at the path. */
static int listen_outside(int backlog) {
    int descriptor = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un address = to_address(path, strlen(path));
    CHECK(bind(descriptor, (struct sockaddr *)&address, sizeof address) == 0);
    CHECK(listen(descriptor, backlog) == 0);
    return descriptor;
}

/* --- Tests --- */

static void test_exchange(bool with_event_loop) {
    istle_context *context = create_context(with_event_loop);
    CHECK(gives(context,
                "(define listener (networking/listen-unix path))"
                "(define accepting (start networking/accept listener)) (pause)"
                "(define client (networking/connect-unix path))"
                "(define server (wait accepting))"
                "[listener client server]",
                "[<listener> <connection> <connection>]"));
    CHECK(gives(context,
                "(write-all client (buffer \"ping\"))"
                "(define reader (start read client)) (pause)"
                "(define request (read server))"
                "(write-all server (buffer \"pong\"))"
                "[request (wait reader)]",
                "[(buffer \"ping\") (buffer \"pong\")]"));
    CHECK(gives(context,
                "(write-all client (buffer \"last\")) (networking/close-writing client)"
                "[(read server) (read server) (write-all server (buffer \"answer\")) (read client)"
                " (kind-of (write client (buffer 1)))]",
                "[(buffer \"last\") nil nil (buffer \"answer\") :connection-closed]"));
    istle_context_destroy(context);
}

static void test_with_event_loop(void) { test_exchange(true); }

static void test_without_event_loop(void) { test_exchange(false); }

/* Two fibers use the same connection in opposite directions, with more than it can hold. */
static void test_both_directions(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define sent (loop (bytes (buffer \"0123456789abcdef\") n 16)"
                "  (if (= n 0) bytes (again (buffer bytes bytes) (- n 1)))))"
                "(define client (networking/connect-unix path)) (define server (networking/accept "
                "listener))"
                "(define receive-all (function (connection) (loop (received (buffer))"
                "  (if (< (length received) (length sent))"
                "    (again (buffer received (try (read connection)))) (= received sent)))))"
                "(define fibers [(start write-all client sent) (start write-all server sent)"
                "  (start receive-all client) (start receive-all server)])"
                "(map (function (fiber) (wait fiber)) fibers)",
                "[nil nil true true]"));
    istle_context_destroy(context);
}

/* What a client wrote is read even if it was gone before anybody accepted it. */
static void test_client_gone(void) {
    istle_context *context = start();
    int client = connect_outside(NULL);
    CHECK(write(client, "here", 4) == 4);
    close(client);
    CHECK(gives(context,
                "(define server (networking/accept listener))"
                "[(read server) (read server) (kind-of (write server (buffer 1)))]",
                "[(buffer \"here\") nil :connection-closed]"));
    istle_context_destroy(context);
}

/* The permissions come from the option, whatever those that the process gives to new files. */
static void test_access(void) {
    static const struct {
        const char *source;
        mode_t permissions;
    } cases[] = {{"(networking/listen-unix path)", 0600},
                 {"(networking/listen-unix path (table))", 0600},
                 {"(networking/listen-unix path (table :access :owner))", 0600},
                 {"(networking/listen-unix path (table :access :group))", 0660},
                 {"(networking/listen-unix path (table :access :everyone :limit 100))", 0666}};
    static const mode_t masks[] = {0, 022, 0777};
    mode_t previous = umask(0);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        for (size_t j = 0; j < sizeof masks / sizeof masks[0]; j++) {
            struct stat status = {0};
            umask(masks[j]);
            istle_context *context = create_context(true);
            istle_scope scope = istle_scope_open(context);
            istle_value listener;
            CHECK(istle_evaluate(context, "t", cases[i].source, strlen(cases[i].source),
                                 &listener) == ISTLE_OK);
            CHECK(lstat(path, &status) == 0 && S_ISSOCK(status.st_mode) &&
                  (status.st_mode & 0777) == cases[i].permissions);
            istle_scope_close(context, scope);
            CHECK(!exists(path)); /* released along with the scope */
            istle_context_destroy(context);
        }
    }
    umask(previous);
}

/* The file goes away with the listener, however that ends, but only its own. */
static void test_file(void) {
    istle_context *context = start();
    CHECK(exists(path));
    CHECK(gives(context, "(close listener)", "nil"));
    CHECK(!exists(path));
    CHECK(gives(
        context,
        "[(networking/accept listener) (close listener) (kind-of (networking/connect-unix path))]",
        "[nil nil :not-found]"));
    istle_context_destroy(context);

    context = start();
    istle_context_destroy(context);
    CHECK(!exists(path));

    /* Another program took the path meanwhile. */
    context = start();
    CHECK(unlink(path) == 0);
    int other = listen_outside(1);
    CHECK(gives(context, "(close listener)", "nil"));
    CHECK(exists(path));
    istle_context_destroy(context);
    close(other);
    CHECK(unlink(path) == 0);

    /* And here nobody did. */
    context = start();
    CHECK(unlink(path) == 0);
    CHECK(gives(context, "(close listener)", "nil"));
    istle_context_destroy(context);
}

/* A path that is taken stays as it is, whether something still listens there or not. */
static void test_taken(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define taken (error-data (networking/listen-unix path)))"
                "[(get taken :kind) (= (get taken :context) (table :path path))"
                " (= (get taken :message)"
                "    (string \"cannot listen on \" path \": Address already in use\"))"
                " (networking/connect-unix path)]",
                "[:address-in-use true true <connection>]"));
    istle_context_destroy(context);

    close(listen_outside(1)); /* its file stays, as that of a program that was killed */
    context = create_context(true);
    CHECK(
        gives(context,
              "[(kind-of (networking/listen-unix path)) (kind-of (networking/connect-unix path))]",
              "[:address-in-use :connection-refused]"));
    CHECK(exists(path));
    CHECK(unlink(path) == 0);
    CHECK(gives(context, "(networking/listen-unix path)", "<listener>"));
    istle_context_destroy(context);

    int file = open(path, O_CREAT | O_WRONLY, 0600);
    CHECK(write(file, "text", 4) == 4);
    close(file);
    context = create_context(true);
    CHECK(gives(context,
                "[(kind-of (networking/listen-unix path)) (error? (networking/connect-unix path))]",
                "[:address-in-use true]"));
    istle_context_destroy(context);
    struct stat status;
    CHECK(lstat(path, &status) == 0 && S_ISREG(status.st_mode) && status.st_size == 4);
    CHECK(unlink(path) == 0);
}

/* The longest that the system takes works, and one more byte is an error. */
static void test_long_paths(void) {
    char name[sizeof((struct sockaddr_un *)0)->sun_path + 1];
    size_t length = strlen(directory);
    memset(name, 'x', sizeof name);
    memcpy(name, directory, length);
    name[length] = '/';
    name[sizeof name - 1] = '\0';
    istle_context *context = create_context(true);
    define_text(context, "too-long", name);
    CHECK(gives(
        context,
        "[(kind-of (networking/listen-unix too-long)) (kind-of (networking/connect-unix too-long))"
        " (kind-of (networking/listen-unix \"\")) (kind-of (networking/connect-unix \"\"))"
        " (kind-of (networking/connect-unix (string (buffer 97 0 98))))]",
        "[:invalid-path :invalid-path :invalid-path :invalid-path :invalid-path]"));
    CHECK(gives(context,
                "(get (error-data (networking/listen-unix (string (buffer 0 97)))) :message)",
                "\"cannot listen on : a path cannot have a null byte\""));
    name[sizeof name - 2] = '\0';
    define_text(context, "longest", name);
    CHECK(gives(context,
                "(define listener (networking/listen-unix longest))"
                "(define client (networking/connect-unix longest))"
                "[client (networking/accept listener) (= (networking/remote-address client) (table "
                ":path longest))]",
                "[<connection> <connection> true]"));
    CHECK(exists(name));
    CHECK(gives(context, "(close listener)", "nil"));
    CHECK(!exists(name));
    istle_context_destroy(context);
}

static void test_errors(void) {
    istle_context *context = create_context(true);
    CHECK(gives(context,
                "[(kind-of (networking/connect-unix path)) (kind-of (networking/listen-unix "
                "(string path \"/none/x\")))]",
                "[:not-found :not-found]"));
    if (geteuid() != 0) { /* whom nothing is denied */
        CHECK(gives(context, "(define listener (networking/listen-unix path))", "<listener>"));
        CHECK(chmod(path, 0) == 0);
        CHECK(gives(context, "(kind-of (networking/connect-unix path))", ":permission-denied"));
        CHECK(chmod(directory, 0500) == 0);
        CHECK(gives(context, "(kind-of (networking/listen-unix (string path \"2\")))",
                    ":permission-denied"));
        CHECK(chmod(directory, 0700) == 0);
    }
    istle_context_destroy(context);
}

static void test_remote_address(void) {
    char own[80];
    istle_context *context = start();
    CHECK(gives(context,
                "(define client (networking/connect-unix path))"
                "[(= (networking/remote-address client) (table :path path))"
                " (networking/remote-address (networking/accept listener))]",
                "[true (table)]"));
    snprintf(own, sizeof own, "%s/client", directory);
    define_text(context, "own", own);
    int client = connect_outside(own);
    CHECK(gives(context,
                "(= (networking/remote-address (networking/accept listener)) (table :path own))",
                "true"));
    close(client);
    CHECK(unlink(own) == 0);
#ifdef __linux__
    /* Bytes that are no text, and a name without a file. macOS has neither. */
    snprintf(own, sizeof own, "%s/\xff", directory);
    client = connect_outside(own);
    CHECK(gives(context, "(networking/remote-address (networking/accept listener))", "(table)"));
    close(client);
    CHECK(unlink(own) == 0);
    client = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un hidden = to_address("\0istle-paths-test", 17);
    CHECK(bind(client, (struct sockaddr *)&hidden, sizeof hidden) == 0);
    struct sockaddr_un address = to_address(path, strlen(path));
    CHECK(connect(client, (struct sockaddr *)&address, sizeof address) == 0);
    CHECK(gives(context, "(networking/remote-address (networking/accept listener))", "(table)"));
    close(client);
#endif
    istle_context_destroy(context);
}

static void test_time_limits(void) {
    istle_context *context = create_context(true);
    CHECK(gives(context,
                "(define listener (networking/listen-unix path (table :limit 50)))"
                "(define client (networking/connect-unix path 50))"
                "(define server (networking/accept listener))"
                "[(kind-of (read client)) (kind-of (read server))]",
                "[:timed-out :timed-out]"));
    istle_context_destroy(context);
}

#ifdef __linux__
/* A listener without room makes the others wait. macOS refuses them instead. */
static void test_full_listener(void) {
    enum { MOST = 16 };
    int clients[MOST];
    int count = 0;
    int listener = listen_outside(1);
    struct sockaddr_un address = to_address(path, strlen(path));
    bool full = false;
    while (!full && count < MOST) {
        clients[count] = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
        full = connect(clients[count], (struct sockaddr *)&address, sizeof address) != 0;
        count++;
    }
    CHECK(full);
    istle_context *context = create_context(true);
    CHECK(gives(context, "(kind-of (networking/connect-unix path 50))", ":timed-out"));
    CHECK(gives(context,
                "(define waiting (start networking/connect-unix path))"
                "(define cancelled (start networking/connect-unix path))"
                "(kind-of (wait waiting 50))",
                ":timed-out"));
    int accepted = accept(listener, NULL, NULL);
    CHECK(accepted >= 0);
    CHECK(gives(context,
                "(cancel cancelled) (define outcome (wait cancelled))"
                "[(wait waiting) (or (= (kind-of outcome) :cancelled) (not (error? outcome)))]",
                "[<connection> true]"));
    istle_context_destroy(context);
    close(accepted);
    for (int i = 0; i < count; i++) {
        close(clients[i]);
    }
    close(listener);
    CHECK(unlink(path) == 0);
}
#endif

/* Closing a listener or cancelling a fiber ends its wait, and frees what only it held. */
static void test_close_and_cancel(void) {
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define waiting [(start networking/accept listener) (start networking/accept listener)])"
        "(pause) (close listener) (map (function (fiber) (wait fiber)) waiting)",
        "[nil nil]"));
    int used = next_descriptor();
    CHECK(gives(
        context,
        "(define acceptor (start (function () (networking/accept (networking/listen-unix path)))))"
        "(pause) (cancel acceptor) (kind-of (wait acceptor))",
        ":cancelled"));
    CHECK(next_descriptor() == used);
    CHECK(!exists(path));
    istle_context_destroy(context);
}

static void test_faults(void) {
    istle_context *context = start();
    static const struct {
        const char *source;
        const char *message;
    } faults[] = {
        {"(networking/connect-unix)",
         "t:1:1: networking/connect-unix: expected a path and, optionally, a limit of time"},
        {"(networking/connect-unix 1)",
         "t:1:1: networking/connect-unix: expected a string, got an integer"},
        {"(networking/connect-unix path 0)",
         "t:1:1: networking/connect-unix: expected a limit of at least 1 millisecond"},
        {"(networking/listen-unix)",
         "t:1:1: networking/listen-unix: expected a path and, optionally, options"},
        {"(networking/listen-unix path 5)",
         "t:1:1: networking/listen-unix: expected a table, got an integer"},
        {"(networking/listen-unix path (table :limit 0))",
         "t:1:1: networking/listen-unix: expected a limit of at least 1 millisecond"},
        {"(networking/listen-unix path (table :limit \"1\"))",
         "t:1:1: networking/listen-unix: expected an integer, got a string"},
        {"(networking/listen-unix path (table :access 384))",
         "t:1:1: networking/listen-unix: expected the option :access to be :owner, :group or "
         ":everyone"},
        {"(networking/listen-unix path (table :mode :owner))",
         "t:1:1: networking/listen-unix: expected only the options :limit and :access"},
        {"(networking/listen-unix path (table \"limit\" 5))",
         "t:1:1: networking/listen-unix: expected only the options :limit and :access"},
        {"(networking/listening-port listener)",
         "t:1:1: networking/listening-port: a listener at a path has no port"},
    };
    for (size_t i = 0; i < sizeof faults / sizeof faults[0]; i++) {
        CHECK(gives(context, faults[i].source, faults[i].message));
    }
    istle_context_destroy(context);
}

int main(void) {
    if (mkdtemp(directory) == NULL) {
        return 1;
    }
    snprintf(path, sizeof path, "%s/socket", directory);
    int before = next_descriptor();
    RUN(test_with_event_loop);
    RUN(test_without_event_loop);
    RUN(test_both_directions);
    RUN(test_client_gone);
    RUN(test_access);
    RUN(test_file);
    RUN(test_taken);
    RUN(test_long_paths);
    RUN(test_errors);
    RUN(test_remote_address);
    RUN(test_time_limits);
#ifdef __linux__
    RUN(test_full_listener);
#endif
    RUN(test_close_and_cancel);
    RUN(test_faults);
    CHECK(next_descriptor() == before);
    CHECK(rmdir(directory) == 0); /* every file is gone */
    return test_report("paths");
}
