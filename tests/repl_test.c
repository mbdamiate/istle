#define _DEFAULT_SOURCE   /* glibc hides the terminal functions from -std=c11 */
#define _XOPEN_SOURCE 700 /* and these are for posix_openpt */
#define _DARWIN_C_SOURCE  /* macOS would otherwise hide TIOCSWINSZ */

#include "istle.h"
#include "test.h"

#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

/* Runs the REPL in a simulated terminal. Without a terminal it is tested by tests/lang.sh. */

istle_init istle_event_loop_init;
istle_init istle_standard_streams_init;
istle_init istle_repl_init;

struct session {
    int terminal;
    pid_t process;
    char output[65536]; /* since the last expectation was met */
    size_t length;
};

static const char *program;

static int run_repl(void) {
    istle_context *context = istle_context_create(NULL);
    bool passed = istle_plugin_load(context, istle_event_loop_init) == ISTLE_OK &&
                  istle_plugin_load(context, istle_standard_streams_init) == ISTLE_OK &&
                  istle_plugin_load(context, istle_repl_init) == ISTLE_OK &&
                  istle_evaluate(context, "t", "(repl)", 6, NULL) == ISTLE_OK;
    istle_context_destroy(context);
    return passed ? 0 : 1;
}

static bool start(struct session *session) {
    session->length = 0;
    session->terminal = posix_openpt(O_RDWR | O_NOCTTY);
    if (session->terminal < 0 || grantpt(session->terminal) != 0 ||
        unlockpt(session->terminal) != 0) {
        return false;
    }
    int inner = open(ptsname(session->terminal), O_RDWR | O_NOCTTY);
    /* With no size, linenoise would ask the terminal, and nothing here answers. */
    struct winsize size = {.ws_row = 24, .ws_col = 80};
    if (inner < 0 || ioctl(inner, TIOCSWINSZ, &size) != 0) {
        return false;
    }
    fflush(stdout);
    session->process = fork();
    if (session->process == 0) {
        setenv("TERM", "xterm", 1);
        dup2(inner, STDIN_FILENO);
        dup2(inner, STDOUT_FILENO);
        dup2(inner, STDERR_FILENO);
        close(inner);
        close(session->terminal);
        /* A fresh process, since after a fork the system libraries of macOS seem to leak. */
        execl(program, program, "inside", (char *)NULL);
        _exit(1);
    }
    close(inner);
    return session->process > 0;
}

/* Waits for the text to appear in the output, and forgets the output up to it. */
static bool expect(struct session *session, const char *text) {
    for (;;) {
        session->output[session->length] = '\0';
        char *found = strstr(session->output, text);
        if (found != NULL) {
            found += strlen(text);
            session->length -= (size_t)(found - session->output);
            memmove(session->output, found, session->length);
            return true;
        }
        struct pollfd ready = {.fd = session->terminal, .events = POLLIN};
        ssize_t count = 0;
        size_t room = sizeof session->output - session->length - 1;
        if (room > 0 && poll(&ready, 1, 10000) == 1) {
            count = read(session->terminal, session->output + session->length, room);
        }
        if (count <= 0) {
            fprintf(stderr, "waiting for %s, got: %s\n", text, session->output);
            return false;
        }
        session->length += (size_t)count;
    }
}

/* Types at a prompt. linenoise discards what is typed before it. */
static bool type(struct session *session, const char *prompt, const char *keys) {
    return expect(session, "\x1b[?2004h") && expect(session, prompt) &&
           write(session->terminal, keys, strlen(keys)) == (ssize_t)strlen(keys);
}

/* Whether the process ends well. Reading until then lets it finish writing. */
static bool ends(struct session *session) {
    ssize_t count;
    do {
        size_t room = sizeof session->output - session->length - 1;
        count = read(session->terminal, session->output + session->length, room);
        session->length += count > 0 ? (size_t)count : 0;
    } while (count > 0);
    session->output[session->length] = '\0';
    int status = -1;
    waitpid(session->process, &status, 0);
    close(session->terminal);
    bool succeeded = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (!succeeded) {
        fprintf(stderr, "the process ended with status %d: %s\n", status, session->output);
    }
    return succeeded;
}

#define CTRL_C "\x03"
#define CTRL_D "\x04"
#define UP "\x1b[A"

static struct session session;

static void test_lines(void) {
    CHECK(start(&session));
    CHECK(type(&session, "> ", "(define x 41)\r") && expect(&session, "\r\n41\r\n"));
    CHECK(type(&session, "> ", "(+ x\r"));
    CHECK(type(&session, ". ", "1)\r") && expect(&session, "\r\n42\r\n"));
    CHECK(type(&session, "> ", "missing\r"));
    CHECK(expect(&session, "repl:1:1: undefined name: missing\r\n"));
    CHECK(type(&session, "> ", UP UP UP UP "\r") && expect(&session, "\r\n41\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

static void test_cancel(void) {
    CHECK(start(&session));
    CHECK(type(&session, "> ", "(1 2\r"));
    CHECK(type(&session, ". ", "3" CTRL_C));
    CHECK(type(&session, "> ", "5\r") && expect(&session, "\r\n5\r\n"));
    CHECK(type(&session, "> ", CTRL_C));
    CHECK(type(&session, "> ", "[1\r"));
    CHECK(type(&session, ". ", CTRL_D));
    CHECK(expect(&session, "repl:1:1: vector is never closed\r\n"));
    CHECK(ends(&session));
}

/* A pasted text keeps its line breaks and is evaluated as a whole. */
static void test_paste(void) {
    CHECK(start(&session));
    CHECK(type(&session, "> ", "\x1b[200~(+ 1\r   2)\r(* 3 4)\x1b[201~\r"));
    CHECK(expect(&session, "\r\n12\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

/* Other fibers run and fault while a line is being edited, and the line survives. */
static void test_fibers(void) {
    CHECK(start(&session));
    CHECK(
        type(&session, "> ", "(define say (fn (n) (do (pause) (print \"fiber\" n) (first n))))\r"));
    CHECK(type(&session, "> ", "(start say 7)\r") && expect(&session, "<fiber>\r\n"));
    CHECK(expect(&session, "fiber 7\r\n"));
    CHECK(expect(&session, "first: expected a list or a vector, got an integer\r\n"));
    CHECK(expect(&session, "> ") && write(session.terminal, "(+ 1", 4) == 4);
    CHECK(expect(&session, "(+ 1") && write(session.terminal, " 2)\r", 4) == 4);
    CHECK(expect(&session, "\r\n3\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

int main(int argc, char **argv) {
    if (argc > 1) {
        return run_repl();
    }
    program = argv[0];
    RUN(test_lines);
    RUN(test_cancel);
    RUN(test_paste);
    RUN(test_fibers);
    return test_report("repl");
}
