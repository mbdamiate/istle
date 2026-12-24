#define _GNU_SOURCE      /* glibc declares posix_spawn_file_actions_addchdir_np only with it */
#define _DEFAULT_SOURCE  /* and hides other parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and macOS hides posix_spawn_file_actions_addchdir_np */

#include "istle.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * The system plugin: child processes, with a stream for each of their standard streams, and the
 * environment of the process (ADR-030).
 *
 * No handler of SIGCHLD is installed, since signals belong to whoever embeds Istle. A fiber that
 * waits for a child asks the system again after waits that grow up to LONGEST_WAIT.
 */

extern char **environ;

enum {
    FIRST_WAIT = 1,   /* in milliseconds */
    LONGEST_WAIT = 50 /* in milliseconds */
};

/* --- Children left behind --- */

/*
 * The children that nothing referred to anymore before they ended. They belong to the process, not
 * to a context, since they outlive it.
 */
static pthread_mutex_t left_behind_lock = PTHREAD_MUTEX_INITIALIZER;
static pid_t *left_behind;
static size_t left_behind_count;
static size_t left_behind_capacity;

/* Reaps the children left behind that have ended. */
static void reap_left_behind(void) {
    pthread_mutex_lock(&left_behind_lock);
    size_t kept = 0;
    for (size_t i = 0; i < left_behind_count; i++) {
        pid_t outcome = waitpid(left_behind[i], NULL, WNOHANG);
        if (outcome == 0 || (outcome < 0 && errno == EINTR)) {
            left_behind[kept++] = left_behind[i];
        }
    }
    left_behind_count = kept;
    pthread_mutex_unlock(&left_behind_lock);
}

static void leave_behind(pid_t child) {
    pthread_mutex_lock(&left_behind_lock);
    if (left_behind_count == left_behind_capacity) {
        left_behind_capacity = left_behind_capacity == 0 ? 16 : left_behind_capacity * 2;
        left_behind = istle_reallocate(left_behind, left_behind_capacity * sizeof *left_behind);
    }
    left_behind[left_behind_count++] = child;
    pthread_mutex_unlock(&left_behind_lock);
}

/* --- Processes --- */

struct process {
    pid_t pid;
    bool ended; /* and reaped */
    int status; /* once it has ended */
};

/* The exit status, or 128 plus the number of the signal that ended the child, as shells give. */
static int exit_status(int outcome) {
    if (WIFEXITED(outcome)) {
        return WEXITSTATUS(outcome);
    }
    return WIFSIGNALED(outcome) ? 128 + WTERMSIG(outcome) : 128;
}

/* Asks whether the child has ended, and reaps it if so. False if the system cannot tell. */
static bool check_ended(struct process *process) {
    if (process->ended) {
        return true;
    }
    int outcome;
    pid_t answer;
    do {
        answer = waitpid(process->pid, &outcome, WNOHANG);
    } while (answer < 0 && errno == EINTR);
    if (answer == process->pid) {
        process->ended = true;
        process->status = exit_status(outcome);
    }
    return answer >= 0;
}

static void release_process(void *data) {
    struct process *process = data;
    if (check_ended(process) && !process->ended) {
        leave_behind(process->pid);
    }
    istle_free(process);
}

static const istle_resource_type process_type = {.name = "process", .release = release_process};

/* --- Streams --- */

struct pipe_end {
    int descriptor; /* -1 once closed */
    char *program;  /* for the errors */
    const char *name;
};

static istle_status stream_error(istle_context *context, const struct pipe_end *end, int failure,
                                 const char *kind, const char *action,
                                 istle_stream_answer *answer) {
    static const char format[] = "cannot %s the %s of %s: %s";
    const char *reason = strerror(failure);
    size_t size =
        sizeof format + strlen(action) + strlen(end->name) + strlen(end->program) + strlen(reason);
    char *message = istle_allocate(size);
    snprintf(message, size, format, action, end->name, end->program, reason);
    answer->state = ISTLE_STREAM_ERROR;
    istle_status status = istle_error(context, kind, message, NULL, &answer->error);
    istle_free(message);
    return status;
}

static bool should_wait(int failure) {
    return failure == EINTR || failure == EAGAIN || failure == EWOULDBLOCK;
}

static istle_status read_pipe(istle_context *context, void *data, char *bytes, size_t capacity,
                              istle_stream_answer *answer) {
    const struct pipe_end *end = data;
    ssize_t count = read(end->descriptor, bytes, capacity);
    if (count > 0) {
        answer->count = (size_t)count;
    } else if (count == 0) {
        answer->state = ISTLE_STREAM_END;
    } else if (should_wait(errno)) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait.descriptor = end->descriptor;
    } else {
        return stream_error(context, end, errno, "read-failed", "read", answer);
    }
    return ISTLE_OK;
}

/*
 * Writes without SIGPIPE, which would end the process when the child has closed its input, and
 * without changing how the process handles it: the signal is blocked in this thread meanwhile, and
 * taken if the write raised it.
 */
static ssize_t write_without_signal(int descriptor, const char *bytes, size_t length) {
    sigset_t pipe_signal;
    sigset_t previous;
    sigset_t pending;
    sigemptyset(&pipe_signal);
    sigaddset(&pipe_signal, SIGPIPE);
    sigpending(&pending);
    bool was_pending = sigismember(&pending, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_signal, &previous);
    ssize_t count = write(descriptor, bytes, length);
    int failure = errno;
    if (count < 0 && failure == EPIPE && !was_pending) {
        sigpending(&pending);
        if (sigismember(&pending, SIGPIPE)) {
            int taken;
            sigwait(&pipe_signal, &taken);
        }
    }
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    errno = failure;
    return count;
}

static istle_status write_pipe(istle_context *context, void *data, const char *bytes, size_t length,
                               istle_stream_answer *answer) {
    enum { LARGEST_WRITE = 1 << 30 }; /* macOS refuses more than INT_MAX */
    const struct pipe_end *end = data;
    ssize_t count = write_without_signal(end->descriptor, bytes,
                                         length < LARGEST_WRITE ? length : LARGEST_WRITE);
    if (count > 0) {
        answer->count = (size_t)count;
    } else if (count < 0 && should_wait(errno)) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait = (istle_wait){.descriptor = end->descriptor, .writing = true};
    } else {
        return stream_error(context, end, count < 0 ? errno : EIO, "write-failed", "write", answer);
    }
    return ISTLE_OK;
}

static istle_status close_pipe(istle_context *context, void *data, istle_stream_answer *answer) {
    struct pipe_end *end = data;
    int outcome = close(end->descriptor);
    end->descriptor = -1; /* even after a failure, the descriptor is gone */
    if (outcome != 0 && errno != EINTR) {
        return stream_error(context, end, errno, "close-failed", "close", answer);
    }
    return ISTLE_OK;
}

static void release_pipe(void *data) {
    struct pipe_end *end = data;
    if (end->descriptor >= 0) {
        close(end->descriptor);
    }
    istle_free(end->program);
    istle_free(end);
}

static const istle_stream_operations input_operations = {.write = write_pipe, .close = close_pipe};
static const istle_stream_operations output_operations = {.read = read_pipe, .close = close_pipe};

static const istle_resource_type input_type = {
    .name = "process-input", .release = release_pipe, .stream = &input_operations};
static const istle_resource_type output_type = {
    .name = "process-output", .release = release_pipe, .stream = &output_operations};
static const istle_resource_type error_type = {
    .name = "process-error", .release = release_pipe, .stream = &output_operations};

static istle_value pipe_stream(istle_context *context, const istle_resource_type *type,
                               int descriptor, const char *program, const char *name) {
    struct pipe_end *end = istle_allocate(sizeof *end);
    size_t size = strlen(program) + 1;
    *end =
        (struct pipe_end){.descriptor = descriptor, .program = istle_allocate(size), .name = name};
    memcpy(end->program, program, size);
    return istle_resource(context, type, end);
}

/* --- Starting a child --- */

/* Adds the name of the function to the latest fault. */
static istle_status fault_in(istle_context *context, const char *function) {
    char message[128];
    snprintf(message, sizeof message, "%s: %s", function, istle_fault_message(context));
    return istle_fault(context, message);
}

/* Creates an error whose context has one pair, such as :program "sort". */
static istle_status error_with(istle_context *context, const char *kind, const char *message,
                               const char *key, istle_value value, istle_value *result) {
    istle_value pair[2] = {NULL, value};
    if (istle_keyword(context, key, &pair[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_error(context, kind, message, istle_table(context, 1, pair), result);
}

/* What system/start-process received, as C strings, all of them owned by the values. */
struct start {
    const char *program;
    const char **arguments;   /* the program first, then NULL at the end */
    const char *directory;    /* NULL for that of the process */
    char **environment;       /* NULL for that of the process; owned, each string too */
    size_t environment_count; /* of strings */
};

static void free_start(struct start *start) {
    istle_free(start->arguments);
    for (size_t i = 0; i < start->environment_count; i++) {
        istle_free(start->environment[i]);
    }
    istle_free(start->environment);
}

/*
 * Gets a string, faulting if the value is not one. *has_null tells whether a null byte would cut it
 * short.
 */
static istle_status get_text(istle_context *context, istle_value value, const char **text,
                             bool *has_null) {
    size_t length;
    if (istle_get_string(context, value, text, &length) != ISTLE_OK) {
        return fault_in(context, "system/start-process");
    }
    *has_null = strlen(*text) != length;
    return ISTLE_OK;
}

static istle_status read_arguments(istle_context *context, istle_value sequence,
                                   struct start *start, istle_value *result) {
    size_t count;
    istle_value *elements;
    if (istle_get_elements(context, sequence, &count, &elements) != ISTLE_OK) {
        return istle_fault(context,
                           "system/start-process: expected the arguments in a list or a vector");
    }
    start->arguments = istle_allocate((count + 2) * sizeof *start->arguments);
    start->arguments[0] = start->program;
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && status == ISTLE_OK && istle_type_of(*result) == ISTLE_NIL;
         i++) {
        bool has_null = false;
        status = get_text(context, elements[i], &start->arguments[i + 1], &has_null);
        if (status == ISTLE_OK && has_null) {
            status = error_with(context, "invalid-argument", "an argument cannot have a null byte",
                                "argument", elements[i], result);
        }
    }
    start->arguments[count + 1] = NULL;
    istle_free(elements);
    return status;
}

static istle_status read_environment(istle_context *context, istle_value table, struct start *start,
                                     istle_value *result) {
    size_t pair_count;
    istle_value *pairs;
    if (istle_get_pairs(context, table, &pair_count, &pairs) != ISTLE_OK) {
        return istle_fault(context, "system/start-process: expected the :environment in a table");
    }
    start->environment = istle_allocate((pair_count + 1) * sizeof *start->environment);
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < pair_count && status == ISTLE_OK && istle_type_of(*result) == ISTLE_NIL;
         i++) {
        const char *name;
        const char *value;
        bool name_has_null = false;
        bool value_has_null = false;
        status = get_text(context, pairs[2 * i], &name, &name_has_null);
        if (status == ISTLE_OK) {
            status = get_text(context, pairs[2 * i + 1], &value, &value_has_null);
        }
        if (status != ISTLE_OK) {
            break;
        }
        if (name_has_null || value_has_null || *name == '\0' || strchr(name, '=') != NULL) {
            status = error_with(context, "invalid-argument",
                                "a variable needs a name without = and no null bytes", "variable",
                                pairs[2 * i], result);
            break;
        }
        size_t size = strlen(name) + strlen(value) + 2;
        char *variable = istle_allocate(size);
        snprintf(variable, size, "%s=%s", name, value);
        start->environment[start->environment_count++] = variable;
    }
    start->environment[start->environment_count] = NULL;
    istle_free(pairs);
    return status;
}

static istle_status read_options(istle_context *context, istle_value options, struct start *start,
                                 istle_value *result) {
    if (istle_type_of(options) != ISTLE_TABLE) {
        return istle_fault(context, "system/start-process: expected the options in a table");
    }
    istle_value key;
    istle_value value;
    if (istle_keyword(context, "directory", &key) != ISTLE_OK ||
        istle_table_get(context, options, key, &value) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_type_of(value) != ISTLE_NIL) {
        bool has_null = false;
        if (get_text(context, value, &start->directory, &has_null) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (has_null) {
            return error_with(context, "invalid-path", "a path cannot have a null byte", "path",
                              value, result);
        }
    }
    if (istle_keyword(context, "environment", &key) != ISTLE_OK ||
        istle_table_get(context, options, key, &value) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_type_of(value) != ISTLE_NIL) {
        return read_environment(context, value, start, result);
    }
    return ISTLE_OK;
}

/* Creates a pipe whose ends are closed in children, and gives false with errno set if it cannot. */
static bool create_pipe(int ends[2]) {
    if (pipe(ends) != 0) {
        return false;
    }
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    return true;
}

static void close_pipes(int pipes[3][2]) {
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 2; j++) {
            if (pipes[i][j] >= 0) {
                close(pipes[i][j]);
            }
        }
    }
}

/* Starts the child, or gives the number of the error. */
static int spawn(const struct start *start, int pipes[3][2], pid_t *pid) {
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    int failure = posix_spawn_file_actions_init(&actions);
    if (failure != 0) {
        return failure;
    }
    failure = posix_spawnattr_init(&attributes);
    if (failure != 0) {
        posix_spawn_file_actions_destroy(&actions);
        return failure;
    }
    /* The child reads from the first pipe and writes to the others. */
    for (int i = 0; i < 3 && failure == 0; i++) {
        failure = posix_spawn_file_actions_adddup2(&actions, pipes[i][i == 0 ? 0 : 1], i);
    }
    if (failure == 0 && start->directory != NULL) {
/* macOS 26 renames it, as POSIX 2024 does, but the older systems that CI runs have only this one.
 */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        failure = posix_spawn_file_actions_addchdir_np(&actions, start->directory);
#pragma GCC diagnostic pop
    }
    /* The child starts with no signal blocked and SIGPIPE as the system has it. */
    sigset_t signals;
    sigemptyset(&signals);
    if (failure == 0) {
        failure = posix_spawnattr_setsigmask(&attributes, &signals);
    }
    sigaddset(&signals, SIGPIPE);
    if (failure == 0) {
        failure = posix_spawnattr_setsigdefault(&attributes, &signals);
    }
    if (failure == 0) {
        failure =
            posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    }
    if (failure == 0) {
        failure = posix_spawnp(pid, start->program, &actions, &attributes,
                               (char *const *)start->arguments,
                               start->environment != NULL ? start->environment : environ);
    }
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    return failure;
}

static istle_status start_error(istle_context *context, istle_value program, int failure,
                                istle_value *result) {
    const char *kind = "start-failed";
    if (failure == ENOENT || failure == ENOTDIR) {
        kind = "not-found";
    } else if (failure == EACCES || failure == EPERM) {
        kind = "permission-denied";
    }
    const char *name;
    size_t length;
    if (istle_get_string(context, program, &name, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    static const char format[] = "cannot start %s: %s";
    const char *reason = strerror(failure);
    size_t size = sizeof format + length + strlen(reason);
    char *message = istle_allocate(size);
    snprintf(message, size, format, name, reason);
    istle_status status = error_with(context, kind, message, "program", program, result);
    istle_free(message);
    return status;
}

/* Gives the table with the streams of the child and the process. */
static istle_status child_table(istle_context *context, const char *program, int pipes[3][2],
                                pid_t pid, istle_value *result) {
    static const char *const keys[] = {"input", "output", "error", "process"};
    istle_value pairs[8];
    for (size_t i = 0; i < 4; i++) {
        if (istle_keyword(context, keys[i], &pairs[2 * i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    pairs[1] = pipe_stream(context, &input_type, pipes[0][1], program, "input");
    pairs[3] = pipe_stream(context, &output_type, pipes[1][0], program, "output");
    pairs[5] = pipe_stream(context, &error_type, pipes[2][0], program, "errors");
    struct process *process = istle_allocate(sizeof *process);
    *process = (struct process){.pid = pid};
    pairs[7] = istle_resource(context, &process_type, process);
    *result = istle_table(context, 4, pairs);
    return ISTLE_OK;
}

static istle_status start_process(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    if (count < 1 || count > 3) {
        return istle_fault(
            context,
            "system/start-process: expected a program and, optionally, arguments and options");
    }
    reap_left_behind();
    struct start start = {0};
    bool has_null = false;
    if (get_text(context, arguments[0], &start.program, &has_null) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    if (has_null) {
        status = error_with(context, "invalid-path", "a path cannot have a null byte", "path",
                            arguments[0], result);
    }
    if (status == ISTLE_OK && istle_type_of(*result) == ISTLE_NIL) {
        istle_value empty = istle_vector(context, 0, NULL);
        status = read_arguments(context, count >= 2 ? arguments[1] : empty, &start, result);
    }
    if (status == ISTLE_OK && istle_type_of(*result) == ISTLE_NIL && count == 3) {
        status = read_options(context, arguments[2], &start, result);
    }
    if (status != ISTLE_OK || istle_type_of(*result) != ISTLE_NIL) {
        free_start(&start);
        return status;
    }
    int pipes[3][2] = {{-1, -1}, {-1, -1}, {-1, -1}};
    int failure = 0;
    for (int i = 0; i < 3 && failure == 0; i++) {
        if (!create_pipe(pipes[i])) {
            failure = errno;
        }
    }
    pid_t pid;
    if (failure == 0) {
        failure = spawn(&start, pipes, &pid);
    }
    if (failure != 0) {
        close_pipes(pipes);
        free_start(&start);
        return start_error(context, arguments[0], failure, result);
    }
    /* The ends of the child are its own now, and those of the parent never block. */
    for (int i = 0; i < 3; i++) {
        int kept = i == 0 ? 1 : 0;
        close(pipes[i][1 - kept]);
        pipes[i][1 - kept] = -1;
        fcntl(pipes[i][kept], F_SETFL, fcntl(pipes[i][kept], F_GETFL) | O_NONBLOCK);
    }
    status = child_table(context, start.program, pipes, pid, result);
    free_start(&start);
    return status;
}

/* --- Waiting and stopping --- */

static istle_status get_process(istle_context *context, const char *function, size_t count,
                                size_t most, const istle_value *arguments,
                                struct process **process) {
    if (count < 1 || count > most ||
        istle_get_resource(context, arguments[0], &process_type, (void **)process) != ISTLE_OK) {
        char message[96];
        snprintf(message, sizeof message, "%s: expected a process", function);
        istle_fault(context, message);
        return ISTLE_FAULT; /* as istle_fault does, but visible to static analysis */
    }
    return ISTLE_OK;
}

/* Receives the process and how long to pause next, in milliseconds. */
static istle_status wait_again(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    struct process *process;
    int64_t delay;
    if (istle_get_resource(context, arguments[0], &process_type, (void **)&process) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &delay) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!check_ended(process)) {
        static const char message[] = "cannot wait for the process: it is not a child of this one";
        return istle_error(context, "wait-failed", message, NULL, result);
    }
    if (process->ended) {
        *result = istle_integer(context, process->status);
        return ISTLE_OK;
    }
    istle_wait wait = {.descriptor = -1, .timeout = delay};
    istle_value next[2] = {
        arguments[0], istle_integer(context, delay * 2 < LONGEST_WAIT ? delay * 2 : LONGEST_WAIT)};
    (void)count;
    return istle_pause(context, &wait, wait_again, 2, next);
}

static istle_status wait_process(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    struct process *process;
    if (get_process(context, "system/wait-process", count, 1, arguments, &process) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    reap_left_behind();
    istle_value start[2] = {arguments[0], istle_integer(context, FIRST_WAIT)};
    return wait_again(context, 2, start, result);
}

static istle_status stop_process(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    (void)result;
    struct process *process = NULL;
    if (get_process(context, "system/stop-process", count, 2, arguments, &process) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int signal_number = SIGTERM;
    if (count == 2) {
        const char *option;
        if (istle_get_keyword(context, arguments[1], &option) != ISTLE_OK ||
            strcmp(option, "force") != 0) {
            return istle_fault(context, "system/stop-process: expected the option :force");
        }
        signal_number = SIGKILL;
    }
    reap_left_behind();
    /* A child that ended but was not reaped keeps its number, so the signal reaches no other. */
    if (!process->ended && kill(process->pid, signal_number) != 0 && errno != ESRCH) {
        return istle_error(context, "stop-failed", strerror(errno), NULL, result);
    }
    return ISTLE_OK;
}

/* --- Environment --- */

static istle_status environment_variable(istle_context *context, size_t count,
                                         const istle_value *arguments, istle_value *result) {
    const char *name;
    size_t length;
    if (count != 1 || istle_get_string(context, arguments[0], &name, &length) != ISTLE_OK) {
        return istle_fault(context, "system/environment-variable: expected the name of a variable");
    }
    if (strlen(name) != length) {
        return error_with(context, "invalid-argument", "a variable cannot have a null byte",
                          "variable", arguments[0], result);
    }
    const char *value = getenv(name);
    if (value == NULL) {
        return ISTLE_OK;
    }
    if (istle_string(context, value, strlen(value), result) != ISTLE_OK) {
        *result = istle_nil(context);
        return error_with(context, "invalid-text", "the value of the variable is not valid UTF-8",
                          "variable", arguments[0], result);
    }
    return ISTLE_OK;
}

istle_init istle_system_init;

istle_status istle_system_init(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
        const char *documentation;
    } functions[] = {
        {"start-process", start_process,
         "`(system/start-process program arguments options)`: starts a program, and gives a table "
         "with "
         "its `:process` and the streams `:input`, `:output` and `:error`. The arguments and the "
         "options are optional."},
        {"wait-process", wait_process,
         "`(system/wait-process process)`: pauses until the process ends, and gives its exit "
         "status."},
        {"stop-process", stop_process,
         "`(system/stop-process process)`: asks the process to end, and gives `nil` without "
         "waiting. With "
         "`:force` after it, ends the process."},
        {"environment-variable", environment_variable,
         "`(system/environment-variable name)`: the value of a variable of the environment, or "
         "`nil` if "
         "it is not set."},
    };
    if (istle_plugin_declare(context, "system", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; i++) {
        if (istle_function_register(context, functions[i].name, functions[i].function) !=
                ISTLE_OK ||
            istle_documentation_set(context, functions[i].name, functions[i].documentation) !=
                ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}
