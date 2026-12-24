#define _DEFAULT_SOURCE   /* glibc hides the terminal functions from -std=c11 */
#define _XOPEN_SOURCE 700 /* and these are for posix_openpt */
#define _DARWIN_C_SOURCE  /* macOS would otherwise hide TIOCSWINSZ */

#include "istle.h"
#include "test.h"
#include "use.h"

#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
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
static char executable[4096]; /* istle, next to this program */
static char directory[64];    /* for the files of the tests */

/* Runs the REPL, with a history when it is given a path. */
static int run_repl(const char *history) {
    static const char uses[] = "(use standard-streams print) (use repl describe) ";
    char source[256];
    snprintf(source, sizeof source, "%s(repl/start)", uses);
    if (history != NULL) {
        snprintf(source, sizeof source, "%s(repl/start (table :history \"%s\"))", uses, history);
    }
    istle_context *context = istle_context_create(NULL);
    bool passed =
        istle_library_load(context, istle_event_loop_init) == ISTLE_OK &&
        load_and_use(context, istle_standard_streams_init, "standard-streams") == ISTLE_OK &&
        load_and_use(context, istle_repl_init, "repl") == ISTLE_OK &&
        istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK;
    istle_context_destroy(context);
    return passed ? 0 : 1;
}

static bool start_command(struct session *session, const char *kind, char *const *command) {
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
        setenv("TERM", kind, 1);
        dup2(inner, STDIN_FILENO);
        dup2(inner, STDOUT_FILENO);
        dup2(inner, STDERR_FILENO);
        close(inner);
        close(session->terminal);
        /* A fresh process, since after a fork the system libraries of macOS seem to leak. */
        execv(command[0], command);
        _exit(1);
    }
    close(inner);
    return session->process > 0;
}

static bool start(struct session *session, const char *kind) {
    char *command[] = {(char *)program, "inside", NULL};
    return start_command(session, kind, command);
}

static bool start_with_history(struct session *session, const char *path) {
    char *command[] = {(char *)program, "inside", (char *)path, NULL};
    return start_command(session, "xterm", command);
}

/* Runs istle itself. */
static bool start_executable(struct session *session) {
    char *command[] = {executable, NULL};
    return start_command(session, "xterm", command);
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
    CHECK(start(&session, "xterm"));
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
    CHECK(start(&session, "xterm"));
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
    CHECK(start(&session, "xterm"));
    CHECK(type(&session, "> ", "\x1b[200~(+ 1\r   2)\r(* 3 4)\x1b[201~\r"));
    CHECK(expect(&session, "\r\n12\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

/* Other fibers run and fault while a line is being edited, and the line survives. */
static void test_fibers(void) {
    CHECK(start(&session, "xterm"));
    CHECK(type(&session, "> ",
               "(define say (function (n) (do (pause) (print \"fiber\" n) (first n))))\r"));
    CHECK(type(&session, "> ", "(start say 7)\r") && expect(&session, "<fiber>\r\n"));
    CHECK(expect(&session, "fiber 7\r\n"));
    CHECK(expect(&session, "first: expected a list or a vector, got an integer\r\n"));
    CHECK(expect(&session, "> ") && write(session.terminal, "(+ 1", 4) == 4);
    CHECK(expect(&session, "(+ 1") && write(session.terminal, " 2)\r", 4) == 4);
    CHECK(expect(&session, "\r\n3\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

/* A terminal too simple for editing still gets prompts. Its lines come from standard-streams/input.
 */
static void test_simple_terminal(void) {
    CHECK(start(&session, "dumb"));
    CHECK(expect(&session, "> ") && write(session.terminal, "(+ 1\n", 5) == 5);
    CHECK(expect(&session, ". ") && write(session.terminal, "2)\n", 3) == 3);
    CHECK(expect(&session, "3\r\n> "));
    /* Fibers go on, and fault, while it waits for a line. */
    static const char fault[] = "(start (function () (do (pause) (pause) (first 1))))\n";
    CHECK(write(session.terminal, fault, strlen(fault)) == (ssize_t)strlen(fault));
    CHECK(expect(&session, "first: expected a list or a vector, got an integer\r\n"));
    CHECK(write(session.terminal, "4\n", 2) == 2 && expect(&session, "\r\n4\r\n"));
    CHECK(expect(&session, "> ") && write(session.terminal, CTRL_D, 1) == 1);
    CHECK(ends(&session));
}

/* Runs the REPL without a terminal. Gives its exit status, or -1. */
static int run_with(int input, int output) {
    fflush(stdout);
    pid_t process = fork();
    if (process == 0) {
        dup2(input, STDIN_FILENO);
        dup2(output, STDOUT_FILENO);
        execl(program, program, "inside", (char *)NULL);
        _exit(1);
    }
    int status = -1;
    waitpid(process, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Without a way to read or to write, the session ends with an error. */
static void test_useless_streams(void) {
    int unreadable = open("/dev/null", O_WRONLY);
    int unwritable = open("/dev/null", O_RDONLY);
    CHECK(run_with(unwritable, unreadable) == 0); /* nothing to read, nothing to write */
    CHECK(run_with(unreadable, unreadable) == 1);
    int ends[2];
    CHECK(pipe(ends) == 0 && write(ends[1], "1\n2\n", 4) == 4);
    close(ends[1]);
    CHECK(run_with(ends[0], unwritable) == 1);
    close(ends[0]);
    close(unreadable);
    close(unwritable);
}

/* --- Completing (ADR-051) --- */

#define TAB "\t"

static void test_completing(void) {
    CHECK(start(&session, "xterm"));
    CHECK(type(&session, "> ", "(do (define zebra-two 22) (define zebra-one 11))\r"));
    CHECK(type(&session, "> ", "zeb" TAB "\r") && expect(&session, "\r\n11\r\n"));
    CHECK(type(&session, "> ", "(+ 1 zeb" TAB TAB ")\r") && expect(&session, "\r\n23\r\n"));
    /* After the last one comes what was typed. */
    CHECK(type(&session, "> ", "zeb" TAB TAB TAB "\r"));
    CHECK(expect(&session, "undefined name: zeb\r\n"));
    CHECK(type(&session, "> ", "zebra-one" TAB "\r") && expect(&session, "\r\n11\r\n"));
    CHECK(type(&session, "> ", "[zebra-one zebra-t" TAB "]\r"));
    CHECK(expect(&session, "\r\n[11 22]\r\n"));
    /* Special forms and macros too. */
    CHECK(type(&session, "> ", "(documenta" TAB " missing)\r"));
    CHECK(expect(&session, "undefined name: missing\r\n"));
    CHECK(type(&session, "> ", "(descr" TAB " zebra-one)\r"));
    CHECK(expect(&session, "\r\nzebra-one\r\nIt has no documentation.\r\nnil\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

static void test_nothing_to_complete(void) {
    CHECK(start(&session, "xterm"));
    CHECK(type(&session, "> ", "(define zebra 11)\r"));
    CHECK(type(&session, "> ", TAB "(+ 1 " TAB "1)\r") && expect(&session, "\r\n2\r\n"));
    CHECK(type(&session, "> ", "\"zeb" TAB "\"\r") && expect(&session, "\r\n\"zeb\"\r\n"));
    CHECK(type(&session, "> ", "\"a\\\"zeb" TAB "\"\r"));
    CHECK(expect(&session, "\r\n\"a\\\"zeb\"\r\n"));
    CHECK(type(&session, "> ", "7 ; zeb" TAB "\r") && expect(&session, "\r\n7\r\n"));
    CHECK(type(&session, "> ", UP "\r") && expect(&session, "7 ; zeb") &&
          expect(&session, "\r\n7\r\n"));
    /* A string that an earlier line left open. */
    CHECK(type(&session, "> ", "(list \"a ; b\r"));
    CHECK(type(&session, ". ", "zeb" TAB "\" ze" TAB ")\r"));
    CHECK(expect(&session, "\r\n(\"a ; b\\nzeb\" 11)\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

/* Lines around the size of the first buffer of linenoise, which a completion can pass. */
static void test_completing_long_lines(void) {
    CHECK(start(&session, "xterm"));
    CHECK(type(&session, "> ", "(define zebra-with-a-long-name 11)\r"));
    for (size_t length = 4070; length <= 4100; length += 6) {
        static char keys[4200];
        memset(keys, ' ', length);
        keys[length] = '\0';
        /* Pasted, so that the line is drawn only once. */
        CHECK(type(&session, "> ", "\x1b[200~"));
        for (size_t sent = 0; sent < length; sent += 512) {
            size_t piece = length - sent < 512 ? length - sent : 512;
            CHECK(write(session.terminal, keys + sent, piece) == (ssize_t)piece);
        }
        static const char end[] = "\x1b[201~zeb" TAB "\r";
        CHECK(write(session.terminal, end, strlen(end)) == (ssize_t)strlen(end));
        CHECK(expect(&session, "\r\n11\r\n"));
    }
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

static void test_pasted_tabs(void) {
    CHECK(start(&session, "xterm"));
    CHECK(type(&session, "> ", "(define zebra 11)\r"));
    CHECK(type(&session, "> ", "\x1b[200~\t(list\tzebra\t\"zeb\tra\")\x1b[201~\r"));
    CHECK(expect(&session, "\r\n(11 \"zeb\\tra\")\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

/* --- History (ADR-051) --- */

static const char *path_of(const char *name) {
    static char path[128];
    snprintf(path, sizeof path, "%s/%s", directory, name);
    return path;
}

static bool write_file(const char *path, const char *text) {
    FILE *file = fopen(path, "w");
    return file != NULL && fputs(text, file) >= 0 && fclose(file) == 0;
}

static char contents[65536];

static const char *read_file(const char *path) {
    FILE *file = fopen(path, "r");
    size_t length = file == NULL ? 0 : fread(contents, 1, sizeof contents - 1, file);
    contents[length] = '\0';
    if (file != NULL) {
        fclose(file);
    }
    return contents;
}

static bool is_private(const char *path) {
    struct stat status;
    return stat(path, &status) == 0 && (status.st_mode & 0777) == 0600;
}

static void test_history(void) {
    const char *path = path_of("history");
    CHECK(start_with_history(&session, path));
    CHECK(type(&session, "> ", "(+ 1 1)\r") && expect(&session, "\r\n2\r\n"));
    /* It is on the disk already. A blank line and a repeated one are not entries. */
    CHECK(strcmp(read_file(path), "(+ 1 1)\n") == 0);
    CHECK(is_private(path));
    CHECK(type(&session, "> ", "\r"));
    CHECK(type(&session, "> ", "(+ 1 1)\r") && expect(&session, "\r\n2\r\n"));
    CHECK(type(&session, "> ", "\x1b[200~(+ 2\r 3)\x1b[201~\r") && expect(&session, "\r\n5\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
    CHECK(strcmp(read_file(path), "(+ 1 1)\n(+ 2\r 3)\n") == 0);
    CHECK(start_with_history(&session, path));
    CHECK(type(&session, "> ", UP "\r") && expect(&session, "\r\n5\r\n"));
    CHECK(type(&session, "> ", UP UP "\r") && expect(&session, "\r\n2\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

/* A file that others could read becomes private, and one without a last line break is whole. */
static void test_history_of_others(void) {
    const char *path = path_of("open");
    CHECK(write_file(path, "(+ 4 4)") && chmod(path, 0644) == 0);
    CHECK(start_with_history(&session, path));
    CHECK(type(&session, "> ", UP "\r") && expect(&session, "\r\n8\r\n"));
    CHECK(type(&session, "> ", "9\r") && expect(&session, "\r\n9\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
    CHECK(is_private(path));
}

static void test_two_sessions(void) {
    static struct session other;
    const char *path = path_of("shared");
    CHECK(start_with_history(&session, path) && start_with_history(&other, path));
    CHECK(type(&session, "> ", "1\r") && expect(&session, "\r\n1\r\n"));
    CHECK(type(&other, "> ", "2\r") && expect(&other, "\r\n2\r\n"));
    CHECK(type(&session, "> ", "3\r") && expect(&session, "\r\n3\r\n"));
    CHECK(type(&session, "> ", CTRL_D) && type(&other, "> ", CTRL_D));
    CHECK(ends(&session) && ends(&other));
    CHECK(strcmp(read_file(path), "1\n2\n3\n") == 0);
}

static void test_long_history(void) {
    const char *path = path_of("long");
    static char text[65536];
    size_t length = 0;
    for (int i = 1; i <= 1003; i++) {
        length += (size_t)snprintf(text + length, sizeof text - length, "%d\n", i);
    }
    CHECK(write_file(path, text));
    CHECK(start_with_history(&session, path));
    CHECK(type(&session, "> ", "5000\r") && expect(&session, "\r\n5000\r\n"));
    /* Cut when it was opened, and not at each entry. */
    CHECK(strncmp(read_file(path), "4\n5\n", 4) == 0);
    CHECK(strstr(contents, "\n1003\n5000\n") != NULL);
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
    CHECK(is_private(path));
}

/* What it cannot use is reported once, and the session goes on. */
static void test_useless_history(void) {
    CHECK(start_with_history(&session, directory)); /* a directory */
    CHECK(expect(&session, "repl/start: cannot use the history in "));
    CHECK(expect(&session, "Is a directory\r\n"));
    CHECK(type(&session, "> ", "(+ 1 1)\r") && expect(&session, "\r\n2\r\n"));
    CHECK(type(&session, "> ", "(+ 1 2)\r") && expect(&session, "\r\n3\r\n"));
    CHECK(type(&session, "> ", UP UP "\r") && expect(&session, "\r\n2\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
    CHECK(strstr(session.output, "cannot use") == NULL);

    /* An empty history, until the first entry has nowhere to go. */
    CHECK(start_with_history(&session, path_of("missing/history")));
    CHECK(type(&session, "> ", "(+ 1 1)\r"));
    CHECK(expect(&session, "repl/start: cannot use the history in "));
    CHECK(expect(&session, "No such file or directory\r\n"));
    CHECK(expect(&session, "2\r\n"));
    CHECK(type(&session, "> ", "(+ 1 2)\r") && expect(&session, "\r\n3\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

/* The reader has no escape for a null byte, so the path comes from C. */
static void test_invalid_path(void) {
    static const char source[] = "(get (error-data (repl/start (table :history path))) :kind)";
    istle_context *context = istle_context_create(NULL);
    istle_value value;
    CHECK(load_and_use(context, istle_repl_init, "repl") == ISTLE_OK);
    CHECK(istle_string(context, "a\0b", 3, &value) == ISTLE_OK &&
          istle_global_define(context, "path", value) == ISTLE_OK);
    CHECK(istle_evaluate(context, "t", source, strlen(source), &value) == ISTLE_OK);
    const char *kind = "";
    CHECK(istle_get_keyword(context, value, &kind) == ISTLE_OK &&
          strcmp(kind, "invalid-path") == 0);
    istle_context_destroy(context);
}

/* A terminal too simple for editing has no history to keep. */
static void test_history_without_editing(void) {
    char *command[] = {(char *)program, "inside", (char *)path_of("simple"), NULL};
    CHECK(start_command(&session, "dumb", command));
    CHECK(expect(&session, "> ") && write(session.terminal, "4\n", 2) == 2);
    CHECK(expect(&session, "\r\n4\r\n> ") && write(session.terminal, CTRL_D, 1) == 1);
    CHECK(ends(&session));
    CHECK(access(path_of("simple"), F_OK) != 0);
}

/* The executable: ~/.istle-history, or what ISTLE_HISTORY says. */
static void test_history_of_the_executable(void) {
    setenv("HOME", directory, 1);
    unsetenv("ISTLE_HISTORY");
    CHECK(start_executable(&session));
    CHECK(type(&session, "> ", "(+ 1 1)\r") && expect(&session, "\r\n2\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
    CHECK(strcmp(read_file(path_of(".istle-history")), "(+ 1 1)\n") == 0);

    /* A path is any text, which the code that starts the REPL has as a string. */
    setenv("ISTLE_HISTORY", path_of("a \"quoted\" \\ name"), 1);
    CHECK(start_executable(&session));
    CHECK(type(&session, "> ", "(+ 1 2)\r") && expect(&session, "\r\n3\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
    CHECK(strcmp(read_file(path_of("a \"quoted\" \\ name")), "(+ 1 2)\n") == 0);

    setenv("ISTLE_HISTORY", "\xff", 1);
    CHECK(start_executable(&session));
    CHECK(expect(&session, "istle: the path of the history is not valid UTF-8\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));

    setenv("ISTLE_HISTORY", "", 1);
    CHECK(start_executable(&session));
    CHECK(type(&session, "> ", "(+ 1 3)\r") && expect(&session, "\r\n4\r\n"));
    CHECK(type(&session, "> ", UP "\r") && expect(&session, "\r\n4\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
    CHECK(strcmp(read_file(path_of(".istle-history")), "(+ 1 1)\n") == 0);

    unsetenv("ISTLE_HISTORY");
    unsetenv("HOME");
    CHECK(start_executable(&session));
    CHECK(type(&session, "> ", "(+ 1 4)\r") && expect(&session, "\r\n5\r\n"));
    CHECK(type(&session, "> ", CTRL_D));
    CHECK(ends(&session));
}

/* Removes the directory of the tests and the files that they made in it. */
static void remove_files(void) {
    static const char *const names[] = {"history", "open",           "shared",
                                        "long",    ".istle-history", "a \"quoted\" \\ name"};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        CHECK(unlink(path_of(names[i])) == 0);
    }
    CHECK(rmdir(directory) == 0);
}

int main(int argc, char **argv) {
    if (argc > 1) {
        return run_repl(argc > 2 ? argv[2] : NULL);
    }
    program = argv[0];
    const char *slash = strrchr(program, '/');
    snprintf(executable, sizeof executable, "%.*sistle",
             slash == NULL ? 0 : (int)(slash - program + 1), program);
    snprintf(directory, sizeof directory, "/tmp/istle-repl-XXXXXX");
    if (mkdtemp(directory) == NULL) {
        perror("mkdtemp");
        return 1;
    }
    /* No test may touch the history of who runs it. */
    setenv("HOME", directory, 1);
    RUN(test_lines);
    RUN(test_cancel);
    RUN(test_paste);
    RUN(test_fibers);
    RUN(test_simple_terminal);
    RUN(test_useless_streams);
    RUN(test_completing);
    RUN(test_nothing_to_complete);
    RUN(test_completing_long_lines);
    RUN(test_pasted_tabs);
    RUN(test_history);
    RUN(test_history_of_others);
    RUN(test_two_sessions);
    RUN(test_long_history);
    RUN(test_useless_history);
    RUN(test_invalid_path);
    RUN(test_history_without_editing);
    RUN(test_history_of_the_executable);
    remove_files();
    return test_report("repl");
}
