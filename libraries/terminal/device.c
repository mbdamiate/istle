#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and macOS hides kqueue and SIGWINCH */

#include "device.h"

#include "istle.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#ifdef __linux__
#include <sys/epoll.h>
#else
#include <sys/event.h>
#endif

/*
 * What a signal needs is in static variables, since its handler receives nothing else. They change
 * only while no handler is installed, but for those that are atomic.
 */

#define LONGEST_WRITE 1000 /* milliseconds to wait for a terminal that does not take more */

static atomic_bool in_use;  /* whether somebody has the terminal */
static atomic_bool active;  /* whether its mode is ours now, and has to be restored */
static atomic_bool resized; /* since device_was_resized */
static atomic_bool lost;    /* since device_was_lost */
static bool whole_screen;
static int wake_descriptor = -1;
static pid_t owner; /* a process forked from it has nothing to restore */
static struct termios original;
static struct termios own;

/* Stops wrapping, so that a character wider than expected spoils only its line. */
static const char enter_screen[] = "\x1b[?1049h\x1b[?7l\x1b[?25l\x1b[0m\x1b[2J\x1b[H";
static const char leave_screen[] = "\x1b[?2026l\x1b[0m\x1b[?7h\x1b[?25h\x1b[?1049l";

/* --- What handlers of signals can call --- */

static void write_all(const char *bytes, size_t length) {
    size_t written = 0;
    while (written < length) {
        struct pollfd request = {.fd = STDOUT_FILENO, .events = POLLOUT};
        int ready = poll(&request, 1, LONGEST_WRITE);
        if (ready == 0 || (ready < 0 && errno != EINTR)) {
            return;
        }
        ssize_t count = ready < 0 ? 0 : write(STDOUT_FILENO, bytes + written, length - written);
        if (count < 0 && errno != EINTR && errno != EAGAIN) {
            return;
        }
        written += count > 0 ? (size_t)count : 0;
    }
}

static bool set_mode(const struct termios *mode) {
    int outcome;
    do {
        outcome = tcsetattr(STDIN_FILENO, TCSANOW, mode);
    } while (outcome != 0 && errno == EINTR);
    return outcome == 0;
}

/* In the background, this stops the process until it is back, as changing the terminal does. */
static bool enter(void) {
    if (!set_mode(&own)) {
        return false;
    }
    atomic_store(&active, true);
    if (whole_screen) {
        write_all(enter_screen, sizeof enter_screen - 1);
    }
    return true;
}

static void leave(void) {
    if (!atomic_exchange(&active, false) || getpid() != owner) {
        return;
    }
    /* Whoever ends in the background would be stopped here instead. */
    sigset_t output;
    sigset_t previous;
    sigemptyset(&output);
    sigaddset(&output, SIGTTOU);
    pthread_sigmask(SIG_BLOCK, &output, &previous);
    if (whole_screen) {
        write_all(leave_screen, sizeof leave_screen - 1);
    }
    set_mode(&original);
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
}

static void wake(void) {
    atomic_store(&resized, true);
    atomic_store(&lost, true);
    ssize_t written = write(wake_descriptor, "", 1);
    (void)written; /* a full pipe wakes too */
}

/* --- Signals --- */

/* Those that end the process, unless it chose otherwise. Defects in the program come first. */
static const int ending[] = {SIGABRT, SIGBUS,  SIGFPE,  SIGILL,  SIGSEGV, SIGSYS,
                             SIGTRAP, SIGALRM, SIGHUP,  SIGINT,  SIGPIPE, SIGQUIT,
                             SIGTERM, SIGUSR1, SIGUSR2, SIGXCPU, SIGXFSZ};

enum {
    ENDING_COUNT = sizeof ending / sizeof ending[0],
    DEFECT_COUNT = 7 /* the first ones */
};

static struct sigaction ending_before[ENDING_COUNT];
static bool is_installed[ENDING_COUNT];
static struct sigaction resize_before;
static struct sigaction suspend_before;
static struct sigaction continue_before;

static void call_previous(const struct sigaction *previous, int number, siginfo_t *information,
                          void *machine) {
    if ((previous->sa_flags & SA_SIGINFO) != 0) {
        previous->sa_sigaction(number, information, machine);
    } else if (previous->sa_handler != SIG_DFL && previous->sa_handler != SIG_IGN) {
        previous->sa_handler(number);
    }
}

/* Restores the terminal and lets the signal do what it would have done. */
static void end(int number, siginfo_t *information, void *machine) {
    (void)information;
    (void)machine;
    int error = errno;
    leave();
    for (size_t i = 0; i < ENDING_COUNT; i++) {
        if (ending[i] == number) {
            sigaction(number, &ending_before[i], NULL);
            raise(number); /* waits until this returns, to where the first one came */
        }
    }
    errno = error;
}

static void resize(int number, siginfo_t *information, void *machine) {
    int error = errno;
    wake();
    call_previous(&resize_before, number, information, machine);
    errno = error;
}

static void come_back(void) {
    if (atomic_load(&in_use) && getpid() == owner) {
        enter();
        wake();
    }
}

/* Ctrl-Z, or a signal that asks for the same. */
static void suspend(int number, siginfo_t *information, void *machine) {
    (void)information;
    (void)machine;
    int error = errno;
    leave();
    struct sigaction handler;
    sigset_t signals;
    sigset_t previous;
    sigaction(number, &suspend_before, &handler);
    sigemptyset(&signals);
    sigaddset(&signals, number);
    raise(number);
    pthread_sigmask(SIG_UNBLOCK, &signals, &previous); /* it stops here */
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    sigaction(number, &handler, NULL);
    /* The signal that woke it comes next, unless it could not stop, as without a shell. */
    sigpending(&signals);
    if (!sigismember(&signals, SIGCONT)) {
        come_back();
    }
    errno = error;
}

/* After a stop that no handler sees, whoever had the terminal meanwhile changed it. */
static void resume(int number, siginfo_t *information, void *machine) {
    int error = errno;
    come_back();
    call_previous(&continue_before, number, information, machine);
    errno = error;
}

static void install(int number, void (*handler)(int, siginfo_t *, void *),
                    struct sigaction *previous) {
    struct sigaction action = {.sa_sigaction = handler,
                               .sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK};
    sigfillset(&action.sa_mask);
    sigaction(number, &action, previous);
}

static bool is_default(const struct sigaction *action) {
    return (action->sa_flags & SA_SIGINFO) == 0 && action->sa_handler == SIG_DFL;
}

/* Those whose handler, of the owner of the program, ends the process afterwards. */
static bool ends_later[ENDING_COUNT];

void istle_terminal_ends_with(int number) {
    for (size_t i = 0; i < ENDING_COUNT; i++) {
        ends_later[i] = ends_later[i] || ending[i] == number;
    }
}

/*
 * A signal that the program ignores or handles stays as it is, since it may not end the process,
 * unless istle_terminal_ends_with says that it does. Those of defects always do, so whoever handles
 * them comes after.
 */
static void install_all(void) {
    for (size_t i = 0; i < ENDING_COUNT; i++) {
        sigaction(ending[i], NULL, &ending_before[i]);
        bool is_ignored =
            (ending_before[i].sa_flags & SA_SIGINFO) == 0 && ending_before[i].sa_handler == SIG_IGN;
        is_installed[i] =
            is_default(&ending_before[i]) || (!is_ignored && (i < DEFECT_COUNT || ends_later[i]));
        if (is_installed[i]) {
            install(ending[i], end, &ending_before[i]);
        }
    }
    install(SIGWINCH, resize, &resize_before);
    install(SIGCONT, resume, &continue_before);
    sigaction(SIGTSTP, NULL, &suspend_before);
    if (is_default(&suspend_before)) {
        install(SIGTSTP, suspend, &suspend_before);
    }
}

static void uninstall_all(void) {
    for (size_t i = 0; i < ENDING_COUNT; i++) {
        if (is_installed[i]) {
            sigaction(ending[i], &ending_before[i], NULL);
        }
    }
    sigaction(SIGWINCH, &resize_before, NULL);
    sigaction(SIGCONT, &continue_before, NULL);
    sigaction(SIGTSTP, &suspend_before, NULL);
}

/* --- Waiting for keys and signals at once --- */

#ifdef __linux__

static int open_queue(void) { return epoll_create1(EPOLL_CLOEXEC); }

static bool watch(int queue, int descriptor) {
    struct epoll_event event = {.events = EPOLLIN, .data.fd = descriptor};
    return epoll_ctl(queue, EPOLL_CTL_ADD, descriptor, &event) == 0;
}

#else

static int open_queue(void) {
    int queue = kqueue();
    if (queue >= 0) {
        fcntl(queue, F_SETFD, FD_CLOEXEC);
    }
    return queue;
}

static bool watch(int queue, int descriptor) {
    struct kevent event;
    EV_SET(&event, (uintptr_t)descriptor, EVFILT_READ, EV_ADD, 0, 0, NULL);
    return kevent(queue, &event, 1, NULL, 0, NULL) == 0;
}

#endif

static bool open_device(struct device *device) {
    *device = (struct device){.queue = open_queue(), .wake = {-1, -1}};
    if (device->queue < 0 || pipe(device->wake) != 0) {
        return false;
    }
    for (int i = 0; i < 2; i++) {
        fcntl(device->wake[i], F_SETFD, FD_CLOEXEC);
        fcntl(device->wake[i], F_SETFL, fcntl(device->wake[i], F_GETFL) | O_NONBLOCK);
    }
    return watch(device->queue, STDIN_FILENO) && watch(device->queue, device->wake[0]);
}

void device_close(struct device *device) {
    int descriptors[] = {device->queue, device->wake[0], device->wake[1]};
    for (size_t i = 0; i < 3; i++) {
        if (descriptors[i] >= 0) {
            close(descriptors[i]);
        }
    }
}

/* --- Taking and giving back --- */

static bool understands_sequences(void) {
    const char *kind = getenv("TERM");
    return kind != NULL && kind[0] != '\0' && strcmp(kind, "dumb") != 0;
}

bool device_shows_styles(void) { return isatty(STDOUT_FILENO) && understands_sequences(); }

bool device_size(size_t *columns, size_t *rows) {
    struct winsize size;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) != 0 || size.ws_col == 0 || size.ws_row == 0) {
        return false;
    }
    *columns = size.ws_col;
    *rows = size.ws_row;
    return true;
}

/* Keys as they are pressed, without showing them. Lines written still return to the margin. */
static void choose_mode(bool interrupt) {
    own = original;
    own.c_iflag &= ~(tcflag_t)(BRKINT | ICRNL | IGNCR | INLCR | ISTRIP | IXON);
    own.c_lflag &= ~(tcflag_t)(ECHO | ICANON | IEXTEN);
    if (!interrupt) {
        own.c_lflag &= ~(tcflag_t)ISIG;
    }
    own.c_cc[VMIN] = 1;
    own.c_cc[VTIME] = 0;
}

static pthread_once_t exit_once = PTHREAD_ONCE_INIT;

static void restore_at_exit(void) { atexit(leave); }

static enum take_outcome take(struct device *device, bool screen, bool interrupt) {
    if (tcgetattr(STDIN_FILENO, &original) != 0) {
        return DEVICE_FAILED;
    }
    if ((original.c_lflag & ICANON) == 0) {
        return DEVICE_IN_USE; /* by something else, such as the line editing of the REPL */
    }
    if (!open_device(device)) {
        int error = errno;
        device_close(device);
        errno = error;
        return DEVICE_FAILED;
    }
    choose_mode(interrupt);
    whole_screen = screen;
    wake_descriptor = device->wake[1];
    owner = getpid();
    atomic_store(&resized, false);
    atomic_store(&lost, true);
    pthread_once(&exit_once, restore_at_exit);
    install_all();
    if (enter()) {
        return DEVICE_TAKEN;
    }
    int error = errno;
    uninstall_all();
    device_close(device);
    errno = error;
    return DEVICE_FAILED;
}

enum take_outcome device_take(struct device *device, bool screen, bool interrupt) {
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) || (screen && !understands_sequences())) {
        return DEVICE_NO_TERMINAL;
    }
    if (atomic_exchange(&in_use, true)) {
        return DEVICE_IN_USE;
    }
    enum take_outcome outcome = take(device, screen, interrupt);
    if (outcome != DEVICE_TAKEN) {
        atomic_store(&in_use, false);
    }
    return outcome;
}

void device_give_back(struct device *device) {
    leave();
    uninstall_all();
    /* Between both, a signal may have taken it again. */
    leave();
    ssize_t written = write(device->wake[1], "", 1);
    (void)written; /* a full pipe wakes too */
    wake_descriptor = -1;
    atomic_store(&in_use, false);
}

bool device_was_resized(struct device *device) {
    char bytes[64];
    while (read(device->wake[0], bytes, sizeof bytes) > 0) {
    }
    return atomic_exchange(&resized, false);
}

bool device_was_lost(void) { return atomic_exchange(&lost, false); }
