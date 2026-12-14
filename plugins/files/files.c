#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and macOS hides O_CLOEXEC */

#include "istle.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The files plugin: files as streams, deleting them and asking whether they exist.
 *
 * Descriptors are opened as non-blocking, which matters for named pipes and devices. The operating
 * system ignores that for regular files, so a slow disk holds back the other fibers.
 */

/* The data of a stream. */
struct file {
    int descriptor; /* -1 once closed */
    char *path;     /* for the errors */
};

/* --- Errors --- */

/* The kinds that a program usually handles are the same whatever it was doing. */
static const char *error_kind(int failure, const char *otherwise) {
    switch (failure) {
    case ENOENT:
    case ENOTDIR:
        return "not-found";
    case EACCES:
    case EPERM:
        return "permission-denied";
    case EISDIR:
        return "is-directory";
    default:
        return otherwise;
    }
}

/* Creates an error such as "cannot open data.txt: No such file or directory". */
static istle_status file_error(istle_context *context, const char *kind, const char *action,
                               const char *path, const char *reason, istle_value *result) {
    static const char format[] = "cannot %s %s: %s";
    size_t size = sizeof format + strlen(action) + strlen(path) + strlen(reason);
    char *message = istle_allocate(size);
    snprintf(message, size, format, action, path, reason);
    istle_value pair[2];
    istle_status status = istle_keyword(context, "path", &pair[0]);
    if (status == ISTLE_OK) {
        status = istle_string(context, path, strlen(path), &pair[1]);
    }
    if (status == ISTLE_OK) {
        status = istle_error(context, kind, message, istle_table(context, 1, pair), result);
    }
    istle_free(message);
    return status;
}

/* --- Streams --- */

static istle_status answer_failure(istle_context *context, const struct file *file, int failure,
                                   const char *kind, const char *action,
                                   istle_stream_answer *answer) {
    answer->state = ISTLE_STREAM_ERROR;
    return file_error(context, kind, action, file->path, strerror(failure), &answer->error);
}

static bool should_wait(int failure) {
    return failure == EINTR || failure == EAGAIN || failure == EWOULDBLOCK;
}

static istle_status read_file(istle_context *context, void *data, char *bytes, size_t capacity,
                              istle_stream_answer *answer) {
    const struct file *file = data;
    ssize_t count = read(file->descriptor, bytes, capacity);
    if (count > 0) {
        answer->count = (size_t)count;
    } else if (count == 0) {
        answer->state = ISTLE_STREAM_END;
    } else if (should_wait(errno)) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait.descriptor = file->descriptor;
    } else {
        return answer_failure(context, file, errno, "read-failed", "read", answer);
    }
    return ISTLE_OK;
}

static istle_status write_file(istle_context *context, void *data, const char *bytes, size_t length,
                               istle_stream_answer *answer) {
    enum { LARGEST_WRITE = 1 << 30 }; /* macOS refuses more than INT_MAX */
    const struct file *file = data;
    ssize_t count = write(file->descriptor, bytes, length < LARGEST_WRITE ? length : LARGEST_WRITE);
    if (count > 0) {
        answer->count = (size_t)count;
    } else if (count < 0 && should_wait(errno)) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait = (istle_wait){.descriptor = file->descriptor, .writing = true};
    } else {
        return answer_failure(context, file, count < 0 ? errno : EIO, "write-failed", "write",
                              answer);
    }
    return ISTLE_OK;
}

static istle_status close_file(istle_context *context, void *data, istle_stream_answer *answer) {
    struct file *file = data;
    int outcome = close(file->descriptor);
    file->descriptor = -1; /* even after a failure, the descriptor is gone */
    if (outcome != 0 && errno != EINTR) {
        return answer_failure(context, file, errno, "close-failed", "close", answer);
    }
    return ISTLE_OK;
}

static void release_file(void *data) {
    struct file *file = data;
    if (file->descriptor >= 0) {
        close(file->descriptor);
    }
    istle_free(file->path);
    istle_free(file);
}

static const istle_stream_operations input_operations = {.read = read_file, .close = close_file};
static const istle_stream_operations output_operations = {.write = write_file, .close = close_file};

static const istle_resource_type input_type = {
    .name = "file", .release = release_file, .stream = &input_operations};
static const istle_resource_type output_type = {
    .name = "file", .release = release_file, .stream = &output_operations};

/* --- Functions --- */

/* Adds the name of the function to the latest fault. */
static istle_status fault_in(istle_context *context, const char *function) {
    char message[128];
    snprintf(message, sizeof message, "%s: %s", function, istle_fault_message(context));
    return istle_fault(context, message);
}

/* Gets the path, or NULL if a null byte would cut it short. */
static istle_status get_path(istle_context *context, const char *function, istle_value value,
                             const char **path) {
    size_t length;
    if (istle_get_string(context, value, path, &length) != ISTLE_OK) {
        return fault_in(context, function);
    }
    if (strlen(*path) != length) {
        *path = NULL;
    }
    return ISTLE_OK;
}

static istle_status invalid_path(istle_context *context, istle_value path, istle_value *result) {
    istle_value pair[2] = {NULL, path};
    if (istle_keyword(context, "path", &pair[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_error(context, "invalid-path", "a path cannot have a null byte",
                       istle_table(context, 1, pair), result);
}

/* Gives the flags for open, or -1 if there is no such mode. */
static int mode_flags(const char *mode) {
    if (strcmp(mode, "read") == 0) {
        return O_RDONLY;
    }
    if (strcmp(mode, "write") == 0) {
        return O_WRONLY | O_CREAT | O_TRUNC;
    }
    if (strcmp(mode, "append") == 0) {
        return O_WRONLY | O_CREAT | O_APPEND;
    }
    return -1;
}

/* Gives a descriptor, or -1 with errno set. */
static int open_descriptor(const char *path, int flags) {
    int descriptor;
    do {
        descriptor = open(path, flags | O_CLOEXEC | O_NONBLOCK | O_NOCTTY, 0666);
    } while (descriptor < 0 && errno == EINTR);
    struct stat status;
    if (descriptor >= 0 && fstat(descriptor, &status) == 0 && S_ISDIR(status.st_mode)) {
        close(descriptor); /* a directory opens for reading, but cannot be read */
        errno = EISDIR;
        return -1;
    }
    return descriptor;
}

static istle_status open_file(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    const char *path;
    const char *mode = "read";
    if (count < 1 || count > 2) {
        return istle_fault(context, "open-file: expected a path and, optionally, a mode");
    }
    if (get_path(context, "open-file", arguments[0], &path) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (count == 2 && istle_get_keyword(context, arguments[1], &mode) != ISTLE_OK) {
        return fault_in(context, "open-file");
    }
    int flags = mode_flags(mode);
    if (flags < 0) {
        return istle_fault(context, "open-file: expected the mode :read, :write or :append");
    }
    if (path == NULL) {
        return invalid_path(context, arguments[0], result);
    }
    int descriptor = open_descriptor(path, flags);
    if (descriptor < 0) {
        int failure = errno;
        return file_error(context, error_kind(failure, "open-failed"), "open", path,
                          strerror(failure), result);
    }
    struct file *file = istle_allocate(sizeof *file);
    size_t size = strlen(path) + 1;
    *file = (struct file){.descriptor = descriptor, .path = istle_allocate(size)};
    memcpy(file->path, path, size);
    *result = istle_resource(context, flags == O_RDONLY ? &input_type : &output_type, file);
    return ISTLE_OK;
}

static istle_status delete_file(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    const char *path;
    if (count != 1) {
        return istle_fault(context, "delete-file: expected a path");
    }
    if (get_path(context, "delete-file", arguments[0], &path) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (path == NULL) {
        return invalid_path(context, arguments[0], result);
    }
    if (unlink(path) == 0) {
        return ISTLE_OK;
    }
    int failure = errno;
    struct stat status;
    if (failure == EPERM && lstat(path, &status) == 0 && S_ISDIR(status.st_mode)) {
        failure = EISDIR; /* what Linux says, unlike macOS */
    }
    return file_error(context, error_kind(failure, "delete-failed"), "delete", path,
                      strerror(failure), result);
}

static istle_status file_exists(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    const char *path;
    if (count != 1) {
        return istle_fault(context, "file-exists?: expected a path");
    }
    if (get_path(context, "file-exists?", arguments[0], &path) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct stat status;
    bool exists = path != NULL && stat(path, &status) == 0 && !S_ISDIR(status.st_mode);
    *result = istle_boolean(context, exists);
    return ISTLE_OK;
}

istle_init istle_files_init;

istle_status istle_files_init(istle_context *context) {
    if (istle_plugin_declare(context, "files", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "open-file", open_file) != ISTLE_OK ||
        istle_function_register(context, "delete-file", delete_file) != ISTLE_OK ||
        istle_function_register(context, "file-exists?", file_exists) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return ISTLE_OK;
}
