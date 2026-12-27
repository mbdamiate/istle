#define _DEFAULT_SOURCE   /* glibc hides the terminal functions from -std=c11 */
#define _XOPEN_SOURCE 700 /* and these are for posix_openpt */
#define _DARWIN_C_SOURCE  /* macOS would otherwise hide TIOCSWINSZ */

#include "../libraries/terminal/keys.h"
#include "terminal_emulator.h"
#include "test.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/*
 * The terminal library in the istle executable, each time in a pseudo-terminal of its own. This
 * process keeps the inner side open, to see the mode in which a program left it.
 */

struct session {
    int terminal; /* the side of who types and looks */
    int inner;
    pid_t process; /* that of istle */
    pid_t shell;   /* that of its parent, which has the terminal while this one looks */
    int control;   /* a socket to the shell */
    struct termios before;
    char output[1 << 20]; /* since the last expectation was met */
    size_t length;
};

static struct session session;
static char executable[4096]; /* istle, next to this program */
static const char *program;   /* this one */
static char directory[64];
static char path[128]; /* of the program in Istle */

static void set_size(unsigned short columns, unsigned short rows) {
    struct winsize size = {.ws_row = rows, .ws_col = columns};
    CHECK(ioctl(session.terminal, TIOCSWINSZ, &size) == 0);
}

static bool open_terminal(void) {
    session.length = 0;
    session.terminal = posix_openpt(O_RDWR | O_NOCTTY);
    if (session.terminal < 0 || grantpt(session.terminal) != 0 || unlockpt(session.terminal) != 0) {
        return false;
    }
    session.inner = open(ptsname(session.terminal), O_RDWR | O_NOCTTY);
    if (session.inner < 0) {
        return false;
    }
    fcntl(session.terminal, F_SETFD, FD_CLOEXEC);
    fcntl(session.inner, F_SETFD, FD_CLOEXEC);
    set_size(EMULATOR_COLUMNS, EMULATOR_ROWS);
    return tcgetattr(session.inner, &session.before) == 0;
}

/*
 * The program can write the names of the libraries that the tests need, on the line it starts with.
 */
static bool write_program(const char *source) {
    FILE *file = fopen(path, "w");
    if (file == NULL) {
        return false;
    }
    fputs("(use clock) (use files) (use standard-streams print) (use system) (use terminal) ",
          file);
    fputs("(use sequences) (use text) ", file);
    fputs(source, file);
    return fclose(file) == 0;
}

/* Reads what there is within the time, in milliseconds. */
static bool receive(int time) {
    struct pollfd ready = {.fd = session.terminal, .events = POLLIN};
    size_t room = sizeof session.output - session.length - 1;
    ssize_t count = 0;
    if (room > 0 && poll(&ready, 1, time) == 1) {
        count = read(session.terminal, session.output + session.length, room);
    }
    session.length += count > 0 ? (size_t)count : 0;
    session.output[session.length] = '\0';
    return count > 0;
}

/*
 * What a shell does with a job in its terminal, for the command in the arguments: this program,
 * started again. It sends the process of the job and then each of its statuses, and goes on after
 * each one when it receives a byte. Nothing else could look at the mode of the terminal once the
 * job ended, since macOS takes the terminal away when the process that leads its session ends.
 */
static int run_shell(int control, char **command) {
    void (*hangup)(int) = signal(SIGHUP, SIG_IGN);
    signal(SIGTTOU, SIG_IGN);
    setsid();
    ioctl(STDIN_FILENO, TIOCSCTTY, 0);
    pid_t job = fork();
    if (job == 0) {
        setpgid(0, 0);
        tcsetpgrp(STDIN_FILENO, getpid());
        signal(SIGTTOU, SIG_DFL);
        signal(SIGHUP, hangup);
        signal(SIGINT, SIG_DFL); /* which a command in the background ignores */
        signal(SIGQUIT, SIG_DFL);
        close(control);
        execv(command[0], command);
        _exit(1);
    }
    int status = job;
    char byte;
    while (write(control, &status, sizeof status) == sizeof status &&
           waitpid(job, &status, WUNTRACED) == job) {
        tcsetpgrp(STDIN_FILENO, getpid());
        if (write(control, &status, sizeof status) != sizeof status ||
            read(control, &byte, 1) != 1) {
            break;
        }
        if (WIFSTOPPED(status)) {
            tcsetpgrp(STDIN_FILENO, job);
            kill(-job, SIGCONT);
        }
        status = job;
    }
    return 0;
}

/* Receives a number from the shell. Reading the terminal meanwhile lets the job write. */
static bool receive_status(int *status) {
    struct pollfd ready = {.fd = session.control, .events = POLLIN};
    for (int i = 0; i < 4000; i++) {
        if (poll(&ready, 1, 0) == 1) {
            return read(session.control, status, sizeof *status) == sizeof *status;
        }
        receive(5);
    }
    return false;
}

static bool start_command(char *const *command) {
    int ends[2];
    if (!open_terminal() || socketpair(AF_UNIX, SOCK_STREAM, 0, ends) != 0) {
        return false;
    }
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    session.control = ends[0];
    char number[16];
    snprintf(number, sizeof number, "%d", ends[1]);
    char *arguments[12] = {(char *)program, "shell", number};
    for (size_t i = 0; command[i] != NULL && i < 8; i++) {
        arguments[i + 3] = command[i];
    }
    fflush(stdout);
    session.shell = fork();
    if (session.shell == 0) {
        dup2(session.inner, STDIN_FILENO);
        dup2(session.inner, STDOUT_FILENO);
        dup2(session.inner, STDERR_FILENO);
        execv(program, arguments);
        _exit(1);
    }
    close(ends[1]);
    int process = -1;
    bool started = receive_status(&process);
    session.process = process;
    return started;
}

static bool start(const char *source) {
    char *command[] = {executable, path, NULL};
    return write_program(source) && start_command(command);
}

/* Waits for the text to appear in the output, and forgets the output up to it. */
static bool expect(const char *text) {
    session.output[session.length] = '\0';
    for (;;) {
        char *found = strstr(session.output, text);
        if (found != NULL) {
            found += strlen(text);
            session.length -= (size_t)(found - session.output);
            memmove(session.output, found, session.length + 1);
            return true;
        }
        if (!receive(20000)) {
            fprintf(stderr, "waiting for %s, got: %s\n", text, session.output);
            return false;
        }
    }
}

static bool type_bytes(const char *keys, size_t length) {
    return write(session.terminal, keys, length) == (ssize_t)length;
}

static bool type(const char *keys) { return type_bytes(keys, strlen(keys)); }

/* Whether the terminal has the mode that it had at first. */
static bool is_restored(void) {
    struct termios now;
    if (tcgetattr(session.inner, &now) != 0) {
        return false;
    }
#ifdef PENDIN
    now.c_lflag &= ~(tcflag_t)PENDIN; /* macOS sets it when there are keys to read again */
#endif
    return now.c_iflag == session.before.c_iflag && now.c_oflag == session.before.c_oflag &&
           now.c_lflag == session.before.c_lflag && now.c_cflag == session.before.c_cflag &&
           memcmp(now.c_cc, session.before.c_cc, sizeof now.c_cc) == 0;
}

/* Waits for the end of the process, and gives its status as waitpid does. */
static int wait_end(void) {
    int status = -1;
    if (!receive_status(&status)) {
        fprintf(stderr, "the process did not end: %s\n", session.output);
        kill(session.process, SIGKILL);
        receive_status(&status);
        status = -1;
    }
    while (receive(0)) {
    }
    return status;
}

static void close_terminal(void) {
    close(session.control); /* which ends the shell */
    close(session.inner);
    close(session.terminal);
    waitpid(session.shell, NULL, 0);
}

/* Whether the program ends by itself with this status, leaving the terminal as it was. */
static bool ends_with(int expected) {
    int status = wait_end();
    bool passed = WIFEXITED(status) && WEXITSTATUS(status) == expected && is_restored();
    if (!passed) {
        fprintf(stderr, "ended with %x, restored: %d, output: %s\n", (unsigned)status,
                is_restored(), session.output);
    }
    close_terminal();
    return passed;
}

/* --- The bytes of keys --- */

struct sample {
    const char *bytes;
    const char *text; /* the name after a colon, or the character, after c, a and s for modifiers */
};

static const struct sample samples[] = {
    {"a", " a"},
    {"A", " A"},
    {" ", "  "},
    {"\xc3\xa9", " \xc3\xa9"},
    {"\xe6\xbc\xa2", " \xe6\xbc\xa2"},
    {"\xf0\x9f\x98\x80", " \xf0\x9f\x98\x80"},
    {"\r", " :enter"},
    {"\t", " :tab"},
    {"\x7f", " :backspace"},
    {"\b", " :backspace"},
    {"\x01", "c a"},
    {"\n", "c j"},
    {"\x1a", "c z"},
    {"\x1c", "c \\"},
    {"\x1f", "c _"},
    {"\x1b[A", " :up"},
    {"\x1bOA", " :up"},
    {"\x1b[B", " :down"},
    {"\x1b[C", " :right"},
    {"\x1bOD", " :left"},
    {"\x1b[1;2A", "s :up"},
    {"\x1b[1;3A", "a :up"},
    {"\x1b[1;5C", "c :right"},
    {"\x1b[1;8D", "cas :left"},
    {"\x1b[a", "s :up"},
    {"\x1bOd", "c :left"},
    {"\x1b[H", " :home"},
    {"\x1bOH", " :home"},
    {"\x1b[1~", " :home"},
    {"\x1b[7~", " :home"},
    {"\x1b[F", " :end"},
    {"\x1b[4~", " :end"},
    {"\x1b[8~", " :end"},
    {"\x1b[2~", " :insert"},
    {"\x1b[3~", " :delete"},
    {"\x1b[3;5~", "c :delete"},
    {"\x1b[3$", "s :delete"},
    {"\x1b[3^", "c :delete"},
    {"\x1b[5~", " :page-up"},
    {"\x1b[6~", " :page-down"},
    {"\x1b[Z", "s :tab"},
    {"\x1bOM", " :enter"},
    {"\x1bOP", " :f1"},
    {"\x1b[11~", " :f1"},
    {"\x1b[[A", " :f1"},
    {"\x1b[[E", " :f5"},
    {"\x1b[1;5S", "c :f4"},
    {"\x1b[15~", " :f5"},
    {"\x1b[21;2~", "s :f10"},
    {"\x1b[24~", " :f12"},
    {"\x1bx", "a x"},
    {"\x1b\xc3\xa9", "a \xc3\xa9"},
    {"\x1b\r", "a :enter"},
    {"\x1b\x01", "ca a"},
    {"\x1b\x1b[A", "a :up"},
};

enum { SAMPLE_COUNT = sizeof samples / sizeof samples[0] };

static const char *describe(const struct key *key) {
    static char text[40];
    snprintf(text, sizeof text, "%s%s%s %s%s", key->control ? "c" : "", key->alt ? "a" : "",
             key->shift ? "s" : "", key->name == NULL ? "" : ":",
             key->name == NULL ? key->text : key->name);
    return text;
}

static void test_samples(void) {
    for (size_t i = 0; i < SAMPLE_COUNT; i++) {
        struct key key;
        bool known;
        size_t length = strlen(samples[i].bytes);
        char bytes[40];
        snprintf(bytes, sizeof bytes, "%sz", samples[i].bytes);
        bool passed = key_read(bytes, length + 1, false, &key, &known) == length && known &&
                      strcmp(describe(&key), samples[i].text) == 0;
        /* Nothing is decided before all of it has come. */
        for (size_t part = 1; part < length; part++) {
            passed = passed && key_read(bytes, part, false, &key, &known) == 0;
        }
        if (!passed) {
            fprintf(stderr, "sample %zu, %s: got %s\n", i, samples[i].text, describe(&key));
        }
        CHECK(passed);
    }
}

/* What no key sends is skipped, and what is left when nothing else comes is still something. */
static void test_other_bytes(void) {
    static const struct {
        const char *bytes;
        size_t length;
        bool final;
        size_t taken;
        const char *text; /* NULL when it is not a key */
    } cases[] = {
        {"\x1b", 1, false, 0, NULL},          {"\x1b", 1, true, 1, " :escape"},
        {"\x1b\x1b", 2, true, 1, " :escape"}, {"\x1b\x1bx", 3, false, 1, " :escape"},
        {"\x1b[", 2, true, 2, "a ["},         {"\x1bO", 2, true, 2, "a O"},
        {"\x1b[1;", 4, true, 4, NULL},        {"\x1b[99~", 5, false, 5, NULL},
        {"\x1b[200~", 6, false, 6, NULL},     {"\x1b[1\x1b[A", 6, false, 3, NULL},
        {"\x1b[Mabc", 6, false, 3, NULL},     {"\x1bOz", 3, false, 3, NULL},
        {"\0", 1, false, 1, "c  "},           {"\xff", 1, false, 1, NULL},
        {"\x80", 1, false, 1, NULL},          {"\xc3", 1, false, 0, NULL},
        {"\xc3", 1, true, 1, NULL},           {"\xc3x", 2, false, 1, NULL},
        {"\xc2\x9b", 2, false, 2, NULL},      {"\xed\xa0\x80", 3, false, 1, NULL},
        {"\xe0\x80\x80", 3, false, 1, NULL},  {"\xf4\x90\x80\x80", 4, false, 1, NULL},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct key key;
        bool known;
        size_t taken = key_read(cases[i].bytes, cases[i].length, cases[i].final, &key, &known);
        bool passed = taken == cases[i].taken && known == (cases[i].text != NULL) &&
                      (!known || strcmp(describe(&key), cases[i].text) == 0);
        if (!passed) {
            fprintf(stderr, "case %zu: took %zu, known %d, %s\n", i, taken, known, describe(&key));
        }
        CHECK(passed);
    }
    char long_one[LONGEST_KEY * 2];
    memset(long_one, '1', sizeof long_one);
    memcpy(long_one, "\x1b[", 2);
    struct key key;
    bool known;
    CHECK(key_read(long_one, sizeof long_one, false, &key, &known) == LONGEST_KEY && !known);
}

/* --- Reading keys --- */

#define SHOW_KEY                                                                                   \
    "(define show (function (key) (print \"key\" (get key :key) (get key :control)"                \
    " (get key :alt) (get key :shift))))"
#define TAKE_KEYS "(terminal/take (function (terminal) (do (print \"ready\") "
#define KEYS_ONLY ")) (table :screen false))"

static void test_reading_keys(void) {
    CHECK(start(SHOW_KEY TAKE_KEYS
                "(loop () (let (key (terminal/read-key terminal)) (do (show key)"
                " (if (= (get key :key) \"q\") (length key) (again)))))" KEYS_ONLY
                "(print \"after\")"));
    CHECK(expect("ready\r\n"));
    CHECK(!is_restored());
    CHECK(type("a") && expect("key a false false false\r\n"));
    CHECK(type("\x1b[1;2A") && expect("key :up false false true\r\n"));
    CHECK(type("\x1b") && expect("key :escape false false false\r\n"));
    /* Several at once, with one that is unknown among them. */
    CHECK(type("x\x1b[99~\x1b[A\xc3\xa9\r"));
    CHECK(expect("key x false false false\r\nkey :up false false false\r\n"
                 "key \xc3\xa9 false false false\r\nkey :enter false false false\r\n"));
    CHECK(type("q") && expect("key q false false false\r\nafter\r\n"));
    CHECK(ends_with(0));
}

/*
 * A sequence that arrives in two parts is a single key even when the program only looks again long
 * after the first one. It waits for a file, which is made once the second part has been typed.
 */
static void test_late_reading(void) {
    char typed[160];
    char source[1024];
    snprintf(typed, sizeof typed, "%s/typed", directory);
    snprintf(source, sizeof source,
             SHOW_KEY TAKE_KEYS "(show (terminal/read-key terminal))"
                                "(loop () (do (clock/sleep 60)"
                                " (if (error? (files/open \"%s\" :read)) (again) nil)))"
                                "(show (terminal/read-key terminal))" KEYS_ONLY,
             typed);
    CHECK(start(source));
    CHECK(expect("ready\r\n") && type("x\x1b["));
    CHECK(expect("key x false false false\r\n") && type("B"));
    FILE *file = fopen(typed, "w");
    CHECK(file != NULL && fclose(file) == 0);
    CHECK(expect("key :down false false false\r\n"));
    CHECK(ends_with(0));
    remove(typed);
}

static void test_limits(void) {
    CHECK(start(SHOW_KEY TAKE_KEYS
                "(print (get (error-data (terminal/read-key terminal 0)) :kind))"
                "(print (get (error-data (terminal/read-key terminal 30)) :kind))"
                "(show (terminal/read-key terminal 20000))" KEYS_ONLY));
    CHECK(expect("ready\r\n:timed-out\r\n:timed-out\r\n") && type("k"));
    CHECK(expect("key k false false false\r\n"));
    CHECK(ends_with(0));
}

/* Other fibers run while one waits for a key, and that one can be cancelled. */
static void test_fibers(void) {
    CHECK(start(
        SHOW_KEY TAKE_KEYS
        "(let (reader (start (function () (terminal/read-key terminal)))"
        "      other (start (function () (do (clock/sleep 20) (print \"other\")))))"
        "  (do (wait other) (cancel reader)"
        "      (print (get (error-data (wait reader)) :kind)) (show (terminal/read-key terminal))"
        /* Two that wait share the keys that come together. */
        "      (let (first-one (start (function () (terminal/read-key terminal)))"
        "            second-one (start (function () (terminal/read-key terminal))))"
        "        (do (clock/sleep 20) (print \"both\")"
        "            (print (= (wait first-one) (wait second-one)))))))" KEYS_ONLY));
    CHECK(expect("other\r\n:cancelled\r\n") && type("k"));
    CHECK(expect("key k false false false\r\nboth\r\n") && type("12") && expect("false\r\n"));
    CHECK(ends_with(0));
}

/* When whoever types goes away, there are no more keys. */
static void test_end_of_keys(void) {
    char report[160];
    char source[1024];
    snprintf(report, sizeof report, "%s/report", directory);
    snprintf(
        source, sizeof source,
        "(terminal/take (function (terminal) (do (print \"ready\") (let (key (terminal/read-key "
        "terminal) file (files/open \"%s\" :write)) (do (write file (buffer (text/of key))) (close "
        "file))))) (table :screen false))",
        report);
    signal(SIGHUP, SIG_IGN); /* which the program inherits */
    CHECK(start(source));
    signal(SIGHUP, SIG_DFL);
    CHECK(expect("ready\r\n"));
    close(session.inner);
    close(session.terminal);
    int status = -1;
    CHECK(read(session.control, &status, sizeof status) == sizeof status);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    close(session.control);
    waitpid(session.shell, NULL, 0);
    char text[16] = "";
    FILE *file = fopen(report, "r");
    CHECK(file != NULL && fgets(text, sizeof text, file) != NULL);
    if (file != NULL) {
        fclose(file);
    }
    CHECK(strcmp(text, "nil") == 0);
    remove(report);
}

/* --- Every way to end --- */

/* What a program shows when it leaves the whole screen. */
#define LEFT "\x1b[?1049l"
#define TAKE "(terminal/take (function (terminal) (do (terminal/draw-screen terminal [\"ready\"]) "

static void test_ends(void) {
    static const struct {
        const char *source;
        int status;
        const char *after; /* what is written once the terminal is back */
    } cases[] = {
        {TAKE "7))) (print \"after\")", 0, "after\r\n"},
        {TAKE "(exit 3))))", 3, ""},
        {TAKE "(first 1))))", 1, "first: expected a list or a vector, got an integer"},
        {TAKE "(error :mine \"told\"))))", 1, "told"},
        /* The fault of another fiber ends the program too. */
        {"(start (function () (do (clock/sleep 50) (first 1))))" TAKE
         "(terminal/read-key terminal))))",
         1, "first: expected a list or a vector, got an integer"},
        {TAKE "(start (function () (terminal/read-key terminal))) (first 1))))", 1,
         "first: expected"},
        {"(let (fiber (start (function () " TAKE
         "(terminal/read-key terminal))))))) (do (clock/sleep 50) (cancel fiber) (print \"after\") "
         "(clock/sleep 10)))",
         0, "after\r\n"},
        /* Even if another fiber still has the terminal. */
        {"(let (fiber (start (function () " TAKE
         "(start (function () (terminal/read-key terminal))) (terminal/read-key terminal)))))))"
         "  (do (clock/sleep 50) (cancel fiber) (print \"after\")))",
         1, "after\r\n"},
        {"(terminal/take (function (terminal) (first 1)) (table :interrupt false))", 1, "first:"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        CHECK(start(cases[i].source));
        CHECK(expect(LEFT) && expect(cases[i].after));
        CHECK(ends_with(cases[i].status));
    }
}

static void test_limits_of_programs(void) {
    static char *const options[][2] = {{"--steps", "200000"}, {"--time", "2000"}};
    for (size_t i = 0; i < 2; i++) {
        char *command[] = {executable, options[i][0], options[i][1], path, NULL};
        CHECK(write_program(TAKE "(loop () (again)))))") && start_command(command));
        CHECK(expect(LEFT) && expect("was reached"));
        CHECK(ends_with(1));
    }
}

static void test_signals(void) {
    static const int signals[] = {SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGABRT, SIGSEGV, SIGUSR1};
    for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++) {
        CHECK(start(TAKE "(terminal/read-key terminal))))"));
        CHECK(expect("ready") && !is_restored());
        CHECK(kill(session.process, signals[i]) == 0 && expect(LEFT));
        int status = wait_end();
        CHECK(is_restored());
        /* The sanitizers handle the signals of defects by themselves. */
        CHECK(signals[i] == SIGSEGV || (WIFSIGNALED(status) && WTERMSIG(status) == signals[i]));
        CHECK(!WIFEXITED(status) || WEXITSTATUS(status) != 0);
        close_terminal();
    }
}

/* The report of a profile (ADR-086) comes once the terminal is back, and then the signal. */
static void test_signals_of_profiles(void) {
    static const int signals[] = {SIGINT, SIGTERM};
    for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++) {
        char *command[] = {executable, "profile", path, NULL};
        CHECK(write_program(TAKE "(terminal/read-key terminal))))") && start_command(command));
        CHECK(expect("ready") && !is_restored());
        CHECK(kill(session.process, signals[i]) == 0 && expect(LEFT) && expect("Profile of"));
        int status = wait_end();
        CHECK(WIFSIGNALED(status) && WTERMSIG(status) == signals[i] && is_restored());
        close_terminal();
    }
}

static void test_interrupt(void) {
    CHECK(start(TAKE "(terminal/read-key terminal))))"));
    CHECK(expect("ready") && type("\x03") && expect(LEFT));
    int status = wait_end();
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGINT && is_restored());
    close_terminal();
    CHECK(start(SHOW_KEY
                "(terminal/take (function (terminal) (do (print \"ready\")"
                " (show (terminal/read-key terminal)) (show (terminal/read-key terminal))))"
                " (table :screen false :interrupt false))"));
    CHECK(expect("ready\r\n") && type("\x03\x1a"));
    CHECK(expect("key c true false false\r\nkey z true false false\r\n"));
    CHECK(ends_with(0));
}

static void test_suspend(void) {
    CHECK(start(TAKE "(let (key (terminal/read-key terminal)) (do"
                     "  (terminal/draw-screen terminal [(text/of (get key :key))])"
                     "  (terminal/read-key terminal))))))"));
    CHECK(expect("ready") && type("\x1a") && expect(LEFT));
    int status = -1;
    CHECK(receive_status(&status) && WIFSTOPPED(status) && WSTOPSIG(status) == SIGTSTP);
    CHECK(is_restored());
    /* Back, everything is drawn again, and the program is told as if the size had changed. */
    CHECK(write(session.control, "", 1) == 1);
    CHECK(receive_status(&status) && status == session.process);
    CHECK(expect("\x1b[?1049h") && expect(":resized") && !is_restored());
    /* A stop that the program cannot see. The shell wakes it, which it does see. */
    CHECK(kill(session.process, SIGSTOP) == 0);
    CHECK(receive_status(&status) && WIFSTOPPED(status));
    CHECK(tcsetattr(session.inner, TCSANOW, &session.before) == 0);
    CHECK(write(session.control, "", 1) == 1 && receive_status(&status));
    CHECK(expect(LEFT));
    CHECK(ends_with(0));
}

/* --- The screen --- */

/* Applies what came up to the end of a drawing to the emulator. */
static bool show(struct emulator *emulator) {
    static const char end[] = "\x1b[?2026l";
    char *found;
    while ((found = strstr(session.output, end)) == NULL) {
        if (!receive(20000)) {
            fprintf(stderr, "no drawing came: %s\n", session.output);
            return false;
        }
    }
    size_t length = (size_t)(found - session.output) + sizeof end - 1;
    emulator_write(emulator, session.output, length);
    session.length -= length;
    memmove(session.output, session.output + length, session.length + 1);
    return !emulator->failed;
}

static void test_drawing(void) {
    static struct emulator emulator;
    emulator_start(&emulator);
    unsetenv("NO_COLOR");
    CHECK(start("(terminal/take (function (terminal) (do"
                "  (terminal/draw-screen terminal [[\"Count: \" (table :text \"1\" :color :green "
                ":bold true)]"
                "    \"\" \"a\\tb\x1b"
                "c\\nd\" (quote (\"x\" \"y\"))] (table :cursor [2 1]))"
                "  (terminal/read-key terminal)"
                "  (terminal/draw-screen terminal [[\"Count: \" (table :text \"2\" :color :green "
                ":bold true)]])"
                "  (terminal/read-key terminal)"
                "  (terminal/draw-screen terminal [\"\xe6\xbc\xa2\xe5\xad\x97 e\xcc\x81\" "
                "\"0123456789012345678901234567890123456789more\"])"
                "  (terminal/read-key terminal)"
                "  (terminal/draw-screen terminal [\"same\"] (table :redraw true))"
                "  (terminal/read-key terminal))))"));
    CHECK(show(&emulator));
    CHECK(emulator.is_whole && emulator.shows_cursor && emulator.row == 1 && emulator.column == 2);
    CHECK(strcmp(emulator_row(&emulator, 0), "Count: 1") == 0);
    CHECK(strcmp(emulator.cells[0][7].style, ";1;32") == 0);
    CHECK(emulator.cells[0][6].style[0] == '\0' && emulator.cells[0][8].style[0] == '\0');
    CHECK(strcmp(emulator_row(&emulator, 1), "") == 0);
    CHECK(strcmp(emulator_row(&emulator, 2), "a bcd") == 0);
    CHECK(strcmp(emulator_row(&emulator, 3), "xy") == 0);
    /* Only what changed is written. */
    CHECK(type(" ") && expect("\x1b[1;8H\x1b[0;1;32m2\x1b[0m"));
    emulator_start(&emulator);
    CHECK(show(&emulator));
    CHECK(type(" ") && show(&emulator));
    CHECK(strcmp(emulator_row(&emulator, 0), "\xe6\xbc\xa2\xe5\xad\x97 e\xcc\x81") == 0);
    CHECK(strcmp(emulator.cells[0][2].text, "\xe5\xad\x97") == 0);
    CHECK(strcmp(emulator_row(&emulator, 1), "0123456789012345678901234567890123456789") == 0);
    CHECK(type(" ") && expect("\x1b[2J") && expect("same"));
    CHECK(type(" ") && expect(LEFT));
    CHECK(ends_with(0));
}

static void test_resize(void) {
    CHECK(start("(print (terminal/size))"
                "(terminal/take (function (terminal) (do (terminal/draw-screen terminal [\"one\"])"
                "  (let (key (terminal/read-key terminal)) (terminal/draw-screen terminal ["
                "    (string (text/of (get key :key)) (text/of (get (terminal/size) :columns)))]))"
                "  (terminal/read-key terminal))))"));
    CHECK(expect("one"));
    set_size(100, 30);
    CHECK(expect("\x1b[2J") && expect(":resized100") && type("q") && expect(LEFT));
    CHECK(ends_with(0));
}

/* One that is cancelled while it draws leaves a screen that the next one draws in full. */
static void test_cancelled_drawing(void) {
    CHECK(start(
        "(define wide (text/join (map (function (i) \"abcdefghij\") (sequences/range 0 30)) \"\"))"
        "(define many (map (function (i) wide) (sequences/range 0 200)))"
        "(terminal/take (function (terminal) (let ("
        "    first-one (start (function () (terminal/draw-screen terminal many)))"
        "    second-one (start (function () (terminal/draw-screen terminal [\"second\"]))))"
        "  (do (clock/sleep 100) (cancel first-one) (wait second-one)"
        "      (terminal/draw-screen terminal [\"third\"]) (terminal/read-key terminal)))))"));
    set_size(300, 200);
    CHECK(expect("abc"));
    usleep(300000); /* nobody reads, so the first one cannot go on */
    CHECK(expect("second") && expect("third") && type("q") && expect(LEFT));
    CHECK(ends_with(0));
}

static void test_no_color(void) {
    static const struct {
        const char *refusal;
        const char *colors;
        const char *expected;
    } cases[] = {
        {NULL, "truecolor", "\x1b[0;1;38;2;255;128;0;48;5;200ma\x1b[0m\r\n"},
        {NULL, NULL, "\x1b[0;1;38;5;208;48;5;200ma\x1b[0m\r\n"},
        {"", NULL, "\x1b[0;1;38;5;208;48;5;200ma\x1b[0m\r\n"},
        {"1", "truecolor", "\x1b[0;1ma\x1b[0m\r\n"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        cases[i].refusal == NULL ? unsetenv("NO_COLOR") : setenv("NO_COLOR", cases[i].refusal, 1);
        cases[i].colors == NULL ? unsetenv("COLORTERM") : setenv("COLORTERM", cases[i].colors, 1);
        CHECK(start(
            "(print (terminal/styled-text [(table :text \"a\" :color \"#ff8000\" :background 200"
            " :bold true)]))"));
        CHECK(expect(cases[i].expected));
        CHECK(ends_with(0));
    }
    unsetenv("NO_COLOR");
    unsetenv("COLORTERM");
}

/* --- Who else has the terminal --- */

static void test_in_use(void) {
    CHECK(start("(terminal/take (function (terminal) (print (get (error-data"
                "  (terminal/take (function (other) other))) :kind))) (table :screen false))"
                "(terminal/take (function (terminal) (print \"again\")) (table :screen false))"));
    CHECK(expect(":terminal-in-use\r\nagain\r\n"));
    CHECK(ends_with(0));
}

static void test_simple_terminal(void) {
    setenv("TERM", "dumb", 1);
    CHECK(start("(print (get (error-data (terminal/take (function (terminal) terminal))) :kind)"
                "  (terminal/take (function (terminal) 5) (table :screen false))"
                "  (terminal/styled-text [(table :text \"plain\" :color :red)]))"));
    setenv("TERM", "xterm-256color", 1);
    CHECK(expect(":not-a-terminal 5 plain\r\n"));
    CHECK(ends_with(0));
}

/* Once the action ends, the terminal cannot be used. */
static void test_given_back(void) {
    static const char *const uses[] = {"(terminal/read-key kept)",
                                       "(terminal/draw-screen kept [])"};
    for (size_t i = 0; i < 2; i++) {
        char source[256];
        snprintf(source, sizeof source,
                 "(define kept (terminal/take (function (terminal) terminal))) %s", uses[i]);
        CHECK(start(source));
        CHECK(expect("the terminal was already given back"));
        CHECK(ends_with(1));
    }
}

static void test_repl(void) {
    char *command[] = {executable, NULL};
    CHECK(start_command(command));
    CHECK(expect("> ") && type("(use clock) (use terminal)\r") && expect("nil\r\n"));
    CHECK(expect("> ") && type("(terminal/take (function (terminal) (do (print \"in\")"
                               " (terminal/read-key terminal))) (table :screen false))\r"));
    CHECK(expect("\r\nin\r\n") && type("k") && expect(":key \"k\""));
    /* A fiber that wants it while a line is edited does not get it. */
    CHECK(expect("> ") && type("(start (function () (do (clock/sleep 100) (print (get (error-data"
                               " (terminal/take (function (terminal) 1))) :kind)))))\r"));
    CHECK(expect(":terminal-in-use"));
    CHECK(type("(+ 20 3)\r") && expect("23\r\n"));
    CHECK(expect("> ") && type("(terminal/take (function (terminal) (first 1)))\r"));
    CHECK(expect(LEFT) && expect("first: expected"));
    CHECK(expect("> ") && type("\x04"));
    CHECK(ends_with(0));
}

int main(int argc, char **argv) {
    program = argv[0];
    if (argc > 3) {
        /*
         * Without looking for leaks: to look, the sanitizer stops the process with a signal, and
         * the hangup of a terminal that closes at that moment sends SIGCONT, which undoes it for
         * good.
         */
        _exit(run_shell(atoi(argv[2]), argv + 3));
    }
    const char *slash = strrchr(program, '/');
    snprintf(executable, sizeof executable, "%.*sistle",
             slash == NULL ? 0 : (int)(slash - program + 1), program);
    snprintf(directory, sizeof directory, "/tmp/istle-terminal-XXXXXX");
    if (mkdtemp(directory) == NULL) {
        perror("mkdtemp");
        return 1;
    }
    snprintf(path, sizeof path, "%s/program.ist", directory);
    setenv("ISTLE_HISTORY", "", 1);
    setenv("TERM", "xterm-256color", 1);
    unsetenv("NO_COLOR");
    unsetenv("COLORTERM");
    RUN(test_samples);
    RUN(test_other_bytes);
    RUN(test_reading_keys);
    RUN(test_late_reading);
    RUN(test_limits);
    RUN(test_fibers);
    RUN(test_end_of_keys);
    RUN(test_ends);
    RUN(test_limits_of_programs);
    RUN(test_signals);
    RUN(test_signals_of_profiles);
    RUN(test_interrupt);
    RUN(test_suspend);
    RUN(test_drawing);
    RUN(test_resize);
    RUN(test_cancelled_drawing);
    RUN(test_no_color);
    RUN(test_in_use);
    RUN(test_simple_terminal);
    RUN(test_given_back);
    RUN(test_repl);
    remove(path);
    rmdir(directory);
    return test_report("terminal");
}
