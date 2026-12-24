#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and macOS hides O_CLOEXEC */

#include "deletion.h"
#include "istle.h"
#include "sync.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/*
 * The files library: files as streams and at any position, waiting until they reach the disk,
 * locking, deleting, renaming and describing them, directories and trees of them.
 *
 * Descriptors are opened as non-blocking, which matters for named pipes and devices. The operating
 * system ignores that for regular files, so a slow disk holds back the other fibers.
 */

/* The data of a stream. */
struct file {
    int descriptor; /* -1 once closed */
    char *path;     /* for the errors */
    int flags;      /* those of open */
    bool locked;

    /* Trips to the disk (ADR-037). Only a trip that starts after a write is sure to include it. */
    struct sync *trip;   /* the one in progress, or NULL */
    int64_t started;     /* how many trips did */
    int64_t reached;     /* the last one that succeeded, counted from 1 */
    int persist_failure; /* errno of the first one that failed, or 0 */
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
    case EEXIST:
        return "already-exists";
    case ENOTEMPTY:
        return "not-empty";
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

/* Takes note of how the trip in progress ended, if it did. */
static istle_status end_trip(istle_context *context, struct file *file) {
    if (file->trip == NULL || !sync_has_ended(file->trip)) {
        return ISTLE_OK;
    }
    if (sync_failure(file->trip) == 0) {
        file->reached = file->started;
    } else {
        file->persist_failure = sync_failure(file->trip);
    }
    istle_status status = istle_wake(context, sync_descriptor(file->trip));
    sync_release(file->trip);
    file->trip = NULL;
    return status;
}

/* A trip in progress holds a copy of the descriptor, which would keep the lock. */
static void unlock(struct file *file) {
    if (file->locked) {
        flock(file->descriptor, LOCK_UN);
        file->locked = false;
    }
}

static istle_status close_file(istle_context *context, void *data, istle_stream_answer *answer) {
    struct file *file = data;
    istle_status status = end_trip(context, file);
    if (file->trip != NULL) { /* whoever waits for it finds the file closed */
        status = istle_wake(context, sync_descriptor(file->trip));
        sync_release(file->trip);
        file->trip = NULL;
    }
    unlock(file);
    int outcome = close(file->descriptor);
    file->descriptor = -1; /* even after a failure, the descriptor is gone */
    if (outcome != 0 && errno != EINTR) {
        return answer_failure(context, file, errno, "close-failed", "close", answer);
    }
    return status;
}

static void release_file(void *data) {
    struct file *file = data;
    if (file->trip != NULL) {
        sync_release(file->trip);
    }
    if (file->descriptor >= 0) {
        unlock(file);
        close(file->descriptor);
    }
    istle_free(file->path);
    istle_free(file);
}

static const istle_stream_operations input_operations = {.read = read_file, .close = close_file};
static const istle_stream_operations output_operations = {.write = write_file, .close = close_file};
static const istle_stream_operations update_operations = {
    .read = read_file, .write = write_file, .close = close_file};

static const istle_resource_type input_type = {
    .name = "file", .release = release_file, .stream = &input_operations};
static const istle_resource_type output_type = {
    .name = "file", .release = release_file, .stream = &output_operations};
static const istle_resource_type update_type = {
    .name = "file", .release = release_file, .stream = &update_operations};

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
    if (strcmp(mode, "create") == 0) {
        return O_WRONLY | O_CREAT | O_EXCL;
    }
    if (strcmp(mode, "update") == 0) {
        return O_RDWR;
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
        return istle_fault(context, "files/open: expected a path and, optionally, a mode");
    }
    if (get_path(context, "files/open", arguments[0], &path) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (count == 2 && istle_get_keyword(context, arguments[1], &mode) != ISTLE_OK) {
        return fault_in(context, "files/open");
    }
    int flags = mode_flags(mode);
    if (flags < 0) {
        return istle_fault(
            context, "files/open: expected the mode :read, :write, :append, :create or :update");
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
    *file = (struct file){.descriptor = descriptor, .path = istle_allocate(size), .flags = flags};
    memcpy(file->path, path, size);
    const istle_resource_type *type = flags == O_RDONLY ? &input_type
                                      : flags == O_RDWR ? &update_type
                                                        : &output_type;
    *result = istle_resource(context, type, file);
    return ISTLE_OK;
}

/* --- Open files --- */

static istle_status fault_of(istle_context *context, const char *function, const char *problem) {
    char message[128];
    snprintf(message, sizeof message, "%s: %s", function, problem);
    return istle_fault(context, message);
}

/* Gets a file, which may be closed. */
static istle_status get_file(istle_context *context, const char *function, istle_value value,
                             struct file **file) {
    void *data = NULL;
    if (istle_get_resource(context, value, &update_type, &data) != ISTLE_OK &&
        istle_get_resource(context, value, &output_type, &data) != ISTLE_OK &&
        istle_get_resource(context, value, &input_type, &data) != ISTLE_OK) {
        fault_in(context, function);
        return ISTLE_FAULT;
    }
    *file = data;
    return ISTLE_OK;
}

/* What a function does with a file, which the mode has to allow. */
enum purpose { ANY_PURPOSE, TO_READ, TO_WRITE };

/* Gets a file that is open, and that can be read or written as the function needs. */
static istle_status get_open_file(istle_context *context, const char *function, istle_value value,
                                  enum purpose purpose, struct file **file) {
    if (get_file(context, function, value, file) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if ((*file)->descriptor < 0) {
        return fault_of(context, function, "the file is closed");
    }
    int access = (*file)->flags & O_ACCMODE;
    if (purpose == TO_READ && access == O_WRONLY) {
        return fault_of(context, function, "the file is not open for reading");
    }
    if (purpose == TO_WRITE && access == O_RDONLY) {
        return fault_of(context, function, "the file is not open for writing");
    }
    return ISTLE_OK;
}

/* Gets an integer from 0 on, such as a position. */
static istle_status get_natural(istle_context *context, const char *function, const char *name,
                                istle_value value, int64_t *result) {
    if (istle_get_integer(context, value, result) != ISTLE_OK) {
        return fault_in(context, function);
    }
    if (*result < 0) {
        char problem[64];
        snprintf(problem, sizeof problem, "the %s cannot be negative", name);
        return fault_of(context, function, problem);
    }
    return ISTLE_OK;
}

static istle_status read_at(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    enum { FIRST_CAPACITY = 1 << 16 }; /* the count can be far more than the file has */
    struct file *file = NULL;
    int64_t position = 0;
    int64_t wanted = 0;
    if (count != 3) {
        return istle_fault(context,
                           "files/read-at: expected a file, a position and a count of bytes");
    }
    if (get_open_file(context, "files/read-at", arguments[0], TO_READ, &file) != ISTLE_OK ||
        get_natural(context, "files/read-at", "position", arguments[1], &position) != ISTLE_OK ||
        get_natural(context, "files/read-at", "count", arguments[2], &wanted) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t capacity = wanted < FIRST_CAPACITY ? (size_t)wanted : FIRST_CAPACITY;
    char *bytes = istle_allocate(capacity + 1);
    size_t length = 0;
    int failure = 0;
    istle_status status = ISTLE_OK;
    while ((int64_t)length < wanted) {
        if (length == capacity) {
            capacity = wanted - (int64_t)length < (int64_t)length ? (size_t)wanted : 2 * length;
            status = istle_limit_spend(context, 0, capacity);
            if (status != ISTLE_OK) {
                break;
            }
            bytes = istle_reallocate(bytes, capacity);
        }
        ssize_t got = pread(file->descriptor, bytes + length, capacity - length,
                            (off_t)(position + (int64_t)length));
        if (got == 0) {
            break;
        }
        if (got > 0) {
            length += (size_t)got;
        } else if (errno != EINTR) {
            failure = errno;
            break;
        }
    }
    if (failure != 0) {
        status = file_error(context, "read-failed", "read", file->path, strerror(failure), result);
    } else if (status == ISTLE_OK && (length > 0 || wanted == 0)) {
        *result = istle_buffer(context, bytes, length);
    }
    istle_free(bytes);
    return status;
}

static istle_status write_at(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    enum { LARGEST_WRITE = 1 << 30 }; /* macOS refuses more than INT_MAX */
    struct file *file = NULL;
    int64_t position = 0;
    const char *bytes = NULL;
    size_t length = 0;
    if (count != 3) {
        return istle_fault(context, "files/write-at: expected a file, a position and a buffer");
    }
    if (get_open_file(context, "files/write-at", arguments[0], TO_WRITE, &file) != ISTLE_OK ||
        get_natural(context, "files/write-at", "position", arguments[1], &position) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_get_buffer(context, arguments[2], &bytes, &length) != ISTLE_OK) {
        return fault_in(context, "files/write-at");
    }
    if ((file->flags & O_APPEND) != 0) {
        return istle_fault(context,
                           "files/write-at: a file open with :append only grows at its end");
    }
    if ((int64_t)length > INT64_MAX - position) {
        return file_error(context, "write-failed", "write", file->path, strerror(EFBIG), result);
    }
    size_t written = 0;
    while (written < length) {
        size_t left = length - written;
        ssize_t put =
            pwrite(file->descriptor, bytes + written, left < LARGEST_WRITE ? left : LARGEST_WRITE,
                   (off_t)(position + (int64_t)written));
        if (put > 0) {
            written += (size_t)put;
        } else if (put == 0 || errno != EINTR) {
            return file_error(context, "write-failed", "write", file->path,
                              strerror(put == 0 ? EIO : errno), result);
        }
    }
    return ISTLE_OK;
}

static istle_status resize_file(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    struct file *file = NULL;
    int64_t size = 0;
    if (count != 2) {
        return istle_fault(context, "files/resize: expected a file and a size");
    }
    if (get_open_file(context, "files/resize", arguments[0], TO_WRITE, &file) != ISTLE_OK ||
        get_natural(context, "files/resize", "size", arguments[1], &size) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int outcome;
    do {
        outcome = ftruncate(file->descriptor, (off_t)size);
    } while (outcome != 0 && errno == EINTR);
    if (outcome != 0) {
        return file_error(context, "resize-failed", "resize", file->path, strerror(errno), result);
    }
    return ISTLE_OK;
}

static istle_status lock_file(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    struct file *file = NULL;
    if (count != 1) {
        return istle_fault(context, "files/lock: expected a file");
    }
    if (get_open_file(context, "files/lock", arguments[0], ANY_PURPOSE, &file) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int outcome;
    do {
        outcome = flock(file->descriptor, LOCK_EX | LOCK_NB);
    } while (outcome != 0 && errno == EINTR);
    if (outcome == 0) {
        file->locked = true;
        return ISTLE_OK;
    }
    if (errno == EWOULDBLOCK) {
        return file_error(context, "already-locked", "lock", file->path, "it is locked already",
                          result);
    }
    return file_error(context, "lock-failed", "lock", file->path, strerror(errno), result);
}

/* --- Reaching the disk --- */

static istle_status persist_error(istle_context *context, const char *path, int failure,
                                  istle_value *result) {
    return file_error(context, "persist-failed", "persist", path, strerror(failure), result);
}

/* Waits until a trip, the second argument by its number, succeeds or an earlier one fails. */
static istle_status await_trip(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    struct file *file = NULL;
    int64_t needed = 0;
    if (get_file(context, "files/persist", arguments[0], &file) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &needed) != ISTLE_OK ||
        end_trip(context, file) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (file->reached >= needed) {
        return ISTLE_OK;
    }
    if (file->persist_failure != 0) {
        return persist_error(context, file->path, file->persist_failure, result);
    }
    if (file->descriptor < 0) {
        return istle_fault(context, "files/persist: the file is closed");
    }
    if (file->trip == NULL) {
        int copy = fcntl(file->descriptor, F_DUPFD_CLOEXEC, 0); /* the file may close meanwhile */
        file->trip = copy < 0 ? NULL : sync_start(copy);
        if (file->trip == NULL) {
            return persist_error(context, file->path, errno, result);
        }
        file->started++;
    }
    istle_wait wait = {.descriptor = sync_descriptor(file->trip)};
    return istle_pause(context, &wait, await_trip, count, arguments);
}

static istle_status persist_file(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    struct file *file = NULL;
    if (count != 1) {
        return istle_fault(context, "files/persist: expected a file");
    }
    if (get_open_file(context, "files/persist", arguments[0], ANY_PURPOSE, &file) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    /* A trip that started already may have missed the latest writes. */
    const istle_value waiting[2] = {arguments[0], istle_integer(context, file->started + 1)};
    return await_trip(context, 2, waiting, result);
}

/* A trip for a directory, which a single fiber waits for. */
struct directory_trip {
    struct sync *sync;
    char *path;
};

static void release_directory_trip(void *data) {
    struct directory_trip *trip = data;
    sync_release(trip->sync);
    istle_free(trip->path);
    istle_free(trip);
}

static const istle_resource_type directory_trip_type = {.name = "directory-trip",
                                                        .release = release_directory_trip};

static istle_status await_directory(istle_context *context, size_t count,
                                    const istle_value *arguments, istle_value *result) {
    void *data = NULL;
    if (istle_get_resource(context, arguments[0], &directory_trip_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct directory_trip *trip = data;
    if (!sync_has_ended(trip->sync)) {
        istle_wait wait = {.descriptor = sync_descriptor(trip->sync)};
        return istle_pause(context, &wait, await_directory, count, arguments);
    }
    int failure = sync_failure(trip->sync);
    return failure == 0 ? ISTLE_OK : persist_error(context, trip->path, failure, result);
}

static istle_status delete_file(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    const char *path;
    if (count != 1) {
        return istle_fault(context, "files/delete: expected a path");
    }
    if (get_path(context, "files/delete", arguments[0], &path) != ISTLE_OK) {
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
        return istle_fault(context, "files/exists?: expected a path");
    }
    if (get_path(context, "files/exists?", arguments[0], &path) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct stat status;
    bool exists = path != NULL && stat(path, &status) == 0 && !S_ISDIR(status.st_mode);
    *result = istle_boolean(context, exists);
    return ISTLE_OK;
}

/* Gets the one path of a function. A path with a null byte is NULL, with its error as the result.
 */
static istle_status one_path(istle_context *context, const char *function, size_t count,
                             const istle_value *arguments, const char **path, istle_value *result) {
    if (count != 1) {
        char message[64];
        snprintf(message, sizeof message, "%s: expected a path", function);
        return istle_fault(context, message);
    }
    if (get_path(context, function, arguments[0], path) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return *path == NULL ? invalid_path(context, arguments[0], result) : ISTLE_OK;
}

/* Gives the error of a call to the system that failed with errno. */
static istle_status system_error(istle_context *context, const char *otherwise, const char *action,
                                 const char *path, istle_value *result) {
    int failure = errno;
    return file_error(context, error_kind(failure, otherwise), action, path, strerror(failure),
                      result);
}

static int compare_names(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static istle_status list_directory(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    const char *path = NULL;
    if (one_path(context, "files/list-directory", count, arguments, &path, result) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (path == NULL) {
        return ISTLE_OK; /* the result is the error */
    }
    DIR *directory = opendir(path);
    if (directory == NULL) {
        return system_error(context, "list-failed", "list", path, result);
    }
    size_t name_count = 0;
    size_t capacity = 16;
    char **names = istle_allocate(capacity * sizeof *names);
    struct dirent *entry;
    while ((errno = 0, entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (name_count == capacity) {
            capacity *= 2;
            names = istle_reallocate(names, capacity * sizeof *names);
        }
        size_t size = strlen(entry->d_name) + 1;
        names[name_count] = istle_allocate(size);
        memcpy(names[name_count++], entry->d_name, size);
    }
    istle_status status = ISTLE_OK;
    if (errno != 0) {
        status = system_error(context, "list-failed", "list", path, result);
    }
    closedir(directory);
    qsort(names, name_count, sizeof *names, compare_names);
    istle_value *values = istle_allocate((name_count + 1) * sizeof *values);
    bool valid = true;
    for (size_t i = 0; i < name_count && status == ISTLE_OK && valid; i++) {
        valid = istle_string(context, names[i], strlen(names[i]), &values[i]) == ISTLE_OK;
    }
    if (status == ISTLE_OK && valid) {
        *result = istle_vector(context, name_count, values);
    } else if (status == ISTLE_OK) {
        status =
            file_error(context, "invalid-text", "list", path, "a name is not valid UTF-8", result);
    }
    for (size_t i = 0; i < name_count; i++) {
        istle_free(names[i]);
    }
    istle_free(names);
    istle_free(values);
    return status;
}

static istle_status persist_directory(istle_context *context, size_t count,
                                      const istle_value *arguments, istle_value *result) {
    const char *path = NULL;
    if (one_path(context, "files/persist-directory", count, arguments, &path, result) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (path == NULL) {
        return ISTLE_OK; /* the result is the error */
    }
    int descriptor;
    do {
        descriptor = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    } while (descriptor < 0 && errno == EINTR);
    struct sync *sync = descriptor < 0 ? NULL : sync_start(descriptor);
    if (sync == NULL) {
        return system_error(context, "persist-failed", "persist", path, result);
    }
    struct directory_trip *trip = istle_allocate(sizeof *trip);
    size_t size = strlen(path) + 1;
    *trip = (struct directory_trip){.sync = sync, .path = istle_allocate(size)};
    memcpy(trip->path, path, size);
    istle_value handle = istle_resource(context, &directory_trip_type, trip);
    return await_directory(context, 1, &handle, result);
}

static istle_status create_directory(istle_context *context, size_t count,
                                     const istle_value *arguments, istle_value *result) {
    const char *path = NULL;
    if (one_path(context, "files/create-directory", count, arguments, &path, result) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (path == NULL) {
        return ISTLE_OK; /* the result is the error */
    }
    if (mkdir(path, 0777) != 0) {
        return system_error(context, "create-failed", "create", path, result);
    }
    return ISTLE_OK;
}

static istle_status delete_directory(istle_context *context, size_t count,
                                     const istle_value *arguments, istle_value *result) {
    const char *path = NULL;
    if (one_path(context, "files/delete-directory", count, arguments, &path, result) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (path == NULL) {
        return ISTLE_OK; /* the result is the error */
    }
    /* As rmdir does, which would be one more function for each start to look up. */
    if (unlinkat(AT_FDCWD, path, AT_REMOVEDIR) != 0) {
        if (errno == EEXIST) {
            errno = ENOTEMPTY; /* POSIX allows either */
        }
        return system_error(context, "delete-failed", "delete", path, result);
    }
    return ISTLE_OK;
}

/* --- Trees of directories --- */

/*
 * Creates a directory, unless there is one. Gives 0 or errno, which is ENOTDIR when something else
 * is in the way.
 */
static int ensure_directory(const char *path) {
    if (mkdir(path, 0777) == 0) {
        return 0;
    }
    int failure = errno; /* it can be another one than EEXIST for a directory that is there */
    struct stat status;
    if (stat(path, &status) == 0) {
        return S_ISDIR(status.st_mode) ? 0 : ENOTDIR;
    }
    /* A symbolic link that leads nowhere is in the way too. */
    return failure == EEXIST && lstat(path, &status) == 0 ? ENOTDIR : failure;
}

static istle_status tree_error(istle_context *context, int failure, const char *otherwise,
                               const char *action, const char *path, const char *reason,
                               istle_value *result) {
    const char *kind = failure == ENOTDIR ? "not-directory" : error_kind(failure, otherwise);
    return file_error(context, kind, action, path, reason, result);
}

static istle_status create_directories(istle_context *context, size_t count,
                                       const istle_value *arguments, istle_value *result) {
    const char *path = NULL;
    if (one_path(context, "files/create-directories", count, arguments, &path, result) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (path == NULL) {
        return ISTLE_OK; /* the result is the error */
    }
    size_t length = strlen(path);
    if (length == 0) {
        errno = ENOENT;
        return system_error(context, "create-failed", "create", path, result);
    }
    char *part = istle_allocate(length + 1);
    memcpy(part, path, length + 1);
    istle_status status = ISTLE_OK;
    int failure = 0;
    for (size_t i = 1; i <= length && status == ISTLE_OK && failure == 0; i++) {
        if ((path[i] == '/' || path[i] == '\0') && path[i - 1] != '/') {
            part[i] = '\0';
            status = istle_limit_spend(context, 1, 0);
            failure = status == ISTLE_OK ? ensure_directory(part) : 0;
            if (failure == 0) {
                part[i] = path[i];
            }
        }
    }
    if (failure != 0) {
        status = tree_error(context, failure, "create-failed", "create", part, strerror(failure),
                            result);
    }
    istle_free(part);
    return status;
}

static void release_deletion(void *data) { deletion_release(data); }

static const istle_resource_type deletion_type = {.name = "deletion", .release = release_deletion};

/*
 * The path of what could not be deleted, as a string, whose names are not always UTF-8. Then it is
 * that of the closest directory above whose path is. The tree has a path that is, as it came from a
 * string.
 */
static char *failed_path(istle_context *context, const struct deletion *deletion) {
    const char *failed = deletion_failed_path(deletion);
    size_t length = strlen(failed);
    istle_value text;
    while (length > 0 && istle_string(context, failed, length, &text) != ISTLE_OK) {
        do {
            length--;
        } while (length > 0 && failed[length] != '/');
    }
    char *path = istle_allocate(length + 1);
    memcpy(path, failed, length);
    path[length] = '\0';
    return path;
}

static int64_t milliseconds_now(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* Deletes for a few milliseconds, and then lets the other fibers run. */
static istle_status go_on_deleting(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    enum { TURN = 5 };
    void *data = NULL;
    if (istle_get_resource(context, arguments[0], &deletion_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct deletion *deletion = data;
    int64_t start = milliseconds_now();
    do {
        if (istle_limit_spend(context, 1, 0) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (!deletion_step(deletion)) {
            int failure = deletion_failure(deletion);
            if (failure == 0) {
                return ISTLE_OK;
            }
            char *path = failed_path(context, deletion);
            istle_status status = tree_error(context, failure, "delete-failed", "delete", path,
                                             deletion_reason(deletion), result);
            istle_free(path);
            return status;
        }
    } while (milliseconds_now() - start < TURN);
    istle_wait turn = {.descriptor = -1};
    return istle_pause(context, &turn, go_on_deleting, count, arguments);
}

static istle_status delete_tree(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    const char *path = NULL;
    if (one_path(context, "files/delete-tree", count, arguments, &path, result) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (path == NULL) {
        return ISTLE_OK; /* the result is the error */
    }
    if (!deletion_allows(path)) {
        return file_error(context, "invalid-path", "delete", path,
                          "the path of a tree cannot be empty or /, nor end in . or ..", result);
    }
    istle_value handle = istle_resource(context, &deletion_type, deletion_start(path));
    return go_on_deleting(context, 1, &handle, result);
}

static istle_status rename_file(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    const char *from;
    const char *to;
    if (count != 2) {
        return istle_fault(context, "files/rename: expected two paths");
    }
    if (get_path(context, "files/rename", arguments[0], &from) != ISTLE_OK ||
        get_path(context, "files/rename", arguments[1], &to) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (from == NULL || to == NULL) {
        return invalid_path(context, arguments[from == NULL ? 0 : 1], result);
    }
    if (rename(from, to) != 0) {
        return system_error(context, "rename-failed", "rename", from, result);
    }
    return ISTLE_OK;
}

/* In milliseconds since the start of 1970. */
static int64_t modified_time(const struct stat *status) {
#ifdef __APPLE__
    struct timespec time = status->st_mtimespec;
#else
    struct timespec time = status->st_mtim;
#endif
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

static istle_status file_details(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    const char *path = NULL;
    const char *option = NULL;
    if (count < 1 || count > 2) {
        return istle_fault(context, "files/details: expected a path and, optionally, :itself");
    }
    if (one_path(context, "files/details", 1, arguments, &path, result) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (count == 2 && istle_get_keyword(context, arguments[1], &option) != ISTLE_OK) {
        return fault_in(context, "files/details");
    }
    if (option != NULL && strcmp(option, "itself") != 0) {
        return istle_fault(context, "files/details: expected the option :itself");
    }
    if (path == NULL) {
        return ISTLE_OK; /* the result is the error */
    }
    struct stat status;
    if ((option == NULL ? stat(path, &status) : lstat(path, &status)) != 0) {
        return system_error(context, "details-failed", "describe", path, result);
    }
    const char *kind = S_ISREG(status.st_mode)   ? "file"
                       : S_ISDIR(status.st_mode) ? "directory"
                       : S_ISLNK(status.st_mode) ? "symbolic-link"
                                                 : "other";
    istle_value pairs[6];
    if (istle_keyword(context, "kind", &pairs[0]) != ISTLE_OK ||
        istle_keyword(context, kind, &pairs[1]) != ISTLE_OK ||
        istle_keyword(context, "size", &pairs[2]) != ISTLE_OK ||
        istle_keyword(context, "modified", &pairs[4]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pairs[3] = istle_integer(context, (int64_t)status.st_size);
    pairs[5] = istle_integer(context, modified_time(&status));
    *result = istle_table(context, 3, pairs);
    return ISTLE_OK;
}

istle_init istle_files_init;

istle_status istle_files_init(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
        const char *documentation;
    } functions[] = {
        {"open", open_file,
         "`(files/open path mode)`: opens a file as a stream. The mode is `:read`, the default, "
         "`:write`, `:append`, `:create` or `:update`."},
        {"delete", delete_file, "`(files/delete path)`: deletes a file, and gives `nil`."},
        {"exists?", file_exists, "`(files/exists? path)`: whether there is a file at the path."},
        {"list-directory", list_directory,
         "`(files/list-directory path)`: a vector with the names in a directory, sorted by their "
         "bytes."},
        {"create-directory", create_directory,
         "`(files/create-directory path)`: creates a directory, whose parent must exist, and gives "
         "`nil`."},
        {"delete-directory", delete_directory,
         "`(files/delete-directory path)`: deletes an empty directory, and gives `nil`."},
        {"create-directories", create_directories,
         "`(files/create-directories path)`: creates a directory and those above it that are "
         "missing, and gives `nil`, also when it is already there."},
        {"delete-tree", delete_tree,
         "`(files/delete-tree path)`: deletes a directory with everything inside, without "
         "following symbolic links, and gives `nil`."},
        {"rename", rename_file,
         "`(files/rename from to)`: gives a file or a directory another path, replacing a file "
         "that "
         "is there, and gives `nil`."},
        {"details", file_details,
         "`(files/details path)`: a table with the `:kind`, the `:size` in bytes and the time when "
         "a file was last `:modified`. With `:itself` after the path, a symbolic link is "
         "described, "
         "and not what it points to."},
        {"read-at", read_at,
         "`(files/read-at file position count)`: a buffer with up to as many bytes as the count, "
         "from a "
         "position on. Gives `nil` when there are none."},
        {"write-at", write_at,
         "`(files/write-at file position buffer)`: writes the whole buffer at a position, and "
         "gives "
         "`nil`."},
        {"resize", resize_file,
         "`(files/resize file size)`: cuts a file to a size in bytes, or fills it with zeros up to "
         "it, and gives `nil`."},
        {"lock", lock_file,
         "`(files/lock file)`: takes the lock of a file, which only one open file can have at a "
         "time, and gives `nil`."},
        {"persist", persist_file,
         "`(files/persist file)`: pauses until everything written to the file is on the disk, and "
         "gives `nil`."},
        {"persist-directory", persist_directory,
         "`(files/persist-directory path)`: pauses until the names in a directory are on the disk, "
         "and "
         "gives `nil`."},
    };
    if (istle_library_declare(context, "files", ISTLE_ABI_VERSION) != ISTLE_OK) {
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
