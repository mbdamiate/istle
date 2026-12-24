#define _GNU_SOURCE      /* glibc hides O_PATH */
#define _DARWIN_C_SOURCE /* and macOS hides O_CLOEXEC */

#include "deletion.h"

#include "istle.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * Each entry is reached by its name from the descriptor of its directory, never by a path, whose
 * directories another program could replace with symbolic links between two calls. Going back to
 * the directory above is through "..", so that a deep tree needs no descriptor for each level, and
 * only after checking that it is still the directory that the deletion came from.
 */

enum {
    BATCH = 256, /* how many names of a directory are read at once */
    TRIES = 16   /* for an entry that keeps changing between a file and a directory */
};

/* A directory on the way from the root of the tree to the current one. */
struct level {
    char *name; /* in the directory above */
    dev_t device;
    ino_t number;
    char **names; /* read and not deleted yet, from next on */
    size_t next;
    size_t count;
};

struct deletion {
    char *path;   /* without slashes at its end */
    char *name;   /* the last part of the path */
    int parent;   /* the directory that holds the tree, or -1 */
    DIR *current; /* the directory of the last level, or NULL */
    int inside;   /* its descriptor, which the stream above owns */
    bool changed; /* whether the current one had names since it was last read from its start */
    struct level *levels;
    size_t depth;
    size_t capacity;
    int failure;
    const char *reason;
    char *failed_path;
};

static char *copy_text(const char *text, size_t length) {
    char *copy = istle_allocate(length + 1);
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

static size_t length_without_slashes(const char *path) {
    size_t length = strlen(path);
    while (length > 0 && path[length - 1] == '/') {
        length--;
    }
    return length;
}

/* Where the last part of a path of this length starts. */
static size_t last_part(const char *path, size_t length) {
    while (length > 0 && path[length - 1] != '/') {
        length--;
    }
    return length;
}

static bool is_dots(const char *name, size_t length) {
    return (length == 1 && name[0] == '.') || (length == 2 && name[0] == '.' && name[1] == '.');
}

bool deletion_allows(const char *path) {
    size_t length = length_without_slashes(path);
    size_t start = last_part(path, length);
    return length > 0 && !is_dots(path + start, length - start);
}

struct deletion *deletion_start(const char *path) {
    size_t length = length_without_slashes(path);
    size_t start = last_part(path, length);
    struct deletion *deletion = istle_allocate(sizeof *deletion);
    *deletion = (struct deletion){.path = copy_text(path, length),
                                  .name = copy_text(path + start, length - start),
                                  .parent = -1};
    return deletion;
}

/* The path of the current directory, followed by a name in it unless it is NULL. */
static char *path_inside(const struct deletion *deletion, const char *name) {
    size_t size = strlen(deletion->path) + 1;
    for (size_t i = 1; i < deletion->depth; i++) { /* the name of the first is in the path */
        size += strlen(deletion->levels[i].name) + 1;
    }
    bool has_name = name != NULL && deletion->depth > 0;
    size += has_name ? strlen(name) + 1 : 0;
    char *path = istle_allocate(size);
    size_t length = strlen(deletion->path);
    memcpy(path, deletion->path, length);
    for (size_t i = 1; i <= deletion->depth; i++) {
        const char *part = i < deletion->depth ? deletion->levels[i].name : name;
        if (i == deletion->depth && !has_name) {
            break;
        }
        path[length++] = '/';
        memcpy(path + length, part, strlen(part));
        length += strlen(part);
    }
    path[length] = '\0';
    return path;
}

/* Ends the deletion because of an entry of the current directory, or of itself if it is NULL. */
static bool fail(struct deletion *deletion, const char *name, int failure, const char *reason) {
    deletion->failure = failure;
    deletion->reason = reason;
    deletion->failed_path = path_inside(deletion, name);
    return false;
}

static bool fail_with(struct deletion *deletion, const char *name, int failure) {
    return fail(deletion, name, failure, strerror(failure));
}

/* Gives a descriptor to read a directory that is not behind a symbolic link, or -1. */
static int open_directory(int parent, const char *name) {
    int descriptor;
    do {
        descriptor = openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    } while (descriptor < 0 && errno == EINTR);
    return descriptor;
}

/* Starts to read a directory, whose descriptor it takes over. */
static bool set_current(struct deletion *deletion, int descriptor) {
    DIR *stream = fdopendir(descriptor);
    if (stream == NULL) {
        int failure = errno;
        close(descriptor);
        errno = failure;
        return false;
    }
    if (deletion->current != NULL) {
        closedir(deletion->current);
    }
    deletion->current = stream;
    deletion->inside = descriptor;
    deletion->changed = false;
    return true;
}

/* Goes into a directory of the current one, or into the root of the tree. */
static bool enter(struct deletion *deletion, const char *name, int descriptor) {
    struct stat status;
    if (fstat(descriptor, &status) != 0) {
        int failure = errno;
        close(descriptor);
        return fail_with(deletion, name, failure);
    }
    if (deletion->depth > 0 && status.st_dev != deletion->levels[0].device) {
        close(descriptor);
        return fail(deletion, name, EXDEV, "it is in another file system");
    }
    if (!set_current(deletion, descriptor)) {
        return fail_with(deletion, name, errno);
    }
    if (deletion->depth == deletion->capacity) {
        deletion->capacity = deletion->capacity == 0 ? 8 : 2 * deletion->capacity;
        deletion->levels =
            istle_reallocate(deletion->levels, deletion->capacity * sizeof *deletion->levels);
    }
    deletion->levels[deletion->depth++] = (struct level){
        .name = copy_text(name, strlen(name)), .device = status.st_dev, .number = status.st_ino};
    return true;
}

/* Whether opening an entry as a directory failed because it is something else. */
static bool is_no_directory(int failure) {
    /* A symbolic link gives one of the first two, and macOS gives the others for sockets. */
    return failure == ENOTDIR || failure == ELOOP || failure == EOPNOTSUPP || failure == ENXIO;
}

/* Deletes an entry of a directory, or goes into it when it is a directory. */
static bool delete_entry(struct deletion *deletion, int directory, const char *name) {
    bool forbidden = false;
    for (int i = 0; i < TRIES; i++) {
        /* Opening it as a directory tells what it is, and opens nothing else. */
        int descriptor = open_directory(directory, name);
        if (descriptor >= 0) {
            return enter(deletion, name, descriptor);
        }
        int failure = errno;
        if (deletion->depth == 0) {
            return fail_with(deletion, name, is_no_directory(failure) ? ENOTDIR : failure);
        }
        if (failure == ENOENT) {
            return true;
        }
        if (failure == EACCES && unlinkat(directory, name, AT_REMOVEDIR) == 0) {
            return true; /* it was empty, which needs no permission to read it */
        }
        if (!is_no_directory(failure)) {
            return fail_with(deletion, name, failure);
        }
        if (unlinkat(directory, name, 0) == 0 || errno == ENOENT) {
            return true;
        }
        /* The two that a directory gives, if one took the place of the entry. */
        if (errno != EISDIR && errno != EPERM) {
            return fail_with(deletion, name, errno);
        }
        forbidden = errno == EPERM;
    }
    return fail_with(deletion, name, forbidden ? EPERM : EBUSY);
}

/* Opens the directory that holds the tree, which can be behind symbolic links. */
static bool open_parent(struct deletion *deletion) {
#if defined(O_PATH)
    enum { SEARCH = O_PATH }; /* deleting needs no permission to read it */
#elif defined(O_SEARCH)
    enum { SEARCH = O_SEARCH };
#else
    enum { SEARCH = O_RDONLY };
#endif
    size_t start = last_part(deletion->path, strlen(deletion->path));
    char *parent = start == 0 ? copy_text(".", 1) : copy_text(deletion->path, start);
    do {
        deletion->parent = open(parent, SEARCH | O_DIRECTORY | O_CLOEXEC);
    } while (deletion->parent < 0 && errno == EINTR);
    int failure = errno;
    istle_free(parent);
    if (deletion->parent < 0) {
        /* A path through something that is not a directory leads to nothing. */
        return fail_with(deletion, NULL, failure == ENOTDIR ? ENOENT : failure);
    }
    return true;
}

/* Reads more names of the current directory. Gives false if it failed, with errno set. */
static bool read_names(struct deletion *deletion, struct level *level) {
    level->next = 0;
    level->count = 0;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(deletion->current);
        if (entry == NULL && errno != 0 && errno != ENOENT) { /* Linux says so of one deleted */
            return false;
        }
        if (entry == NULL) {
            if (level->count > 0 || !deletion->changed) {
                return true;
            }
            /* Deleting while reading can hide names, so only a pass without any is the last. */
            int again = open_directory(deletion->inside, ".");
            if (again < 0 && errno == ENOENT) {
                return true; /* another program deleted it */
            }
            if (again < 0 || !set_current(deletion, again)) {
                return false;
            }
            continue;
        }
        if (is_dots(entry->d_name, strlen(entry->d_name))) {
            continue;
        }
        if (level->names == NULL) {
            level->names = istle_allocate(BATCH * sizeof *level->names);
        }
        level->names[level->count++] = copy_text(entry->d_name, strlen(entry->d_name));
        deletion->changed = true;
        if (level->count == BATCH) {
            return true;
        }
    }
}

static void free_level(struct level *level) {
    for (size_t i = level->next; i < level->count; i++) {
        istle_free(level->names[i]);
    }
    istle_free(level->names);
    istle_free(level->name);
}

/* Goes from the current directory, which is empty, to the one above it, and deletes it there. */
static bool leave(struct deletion *deletion) {
    int above = deletion->parent;
    if (deletion->depth > 1) {
        const struct level *expected = &deletion->levels[deletion->depth - 2];
        int descriptor = open_directory(deletion->inside, "..");
        if (descriptor < 0 && errno != ENOENT) {
            return fail_with(deletion, NULL, errno);
        }
        struct stat status;
        if (descriptor < 0) {
            return fail(deletion, NULL, EBUSY, "it was deleted while its tree was being deleted");
        }
        if (fstat(descriptor, &status) != 0 || status.st_dev != expected->device ||
            status.st_ino != expected->number) {
            close(descriptor);
            return fail(deletion, NULL, EBUSY, "it was moved while its tree was being deleted");
        }
        if (!set_current(deletion, descriptor)) {
            return fail_with(deletion, NULL, errno);
        }
        above = deletion->inside;
    }
    struct level *level = &deletion->levels[deletion->depth - 1];
    if (unlinkat(above, level->name, AT_REMOVEDIR) != 0 && errno != ENOENT) {
        /* ENOTDIR is for a tree that is none, and here something took the place of one. */
        return fail_with(deletion, NULL, errno == ENOTDIR ? EBUSY : errno);
    }
    deletion->changed = true;
    deletion->depth--;
    free_level(level);
    return deletion->depth > 0;
}

bool deletion_step(struct deletion *deletion) {
    if (deletion->failure != 0) {
        return false;
    }
    if (deletion->depth == 0) {
        if (deletion->parent >= 0) {
            return false; /* it ended */
        }
        return open_parent(deletion) && delete_entry(deletion, deletion->parent, deletion->name) &&
               deletion->depth > 0;
    }
    struct level *level = &deletion->levels[deletion->depth - 1];
    if (level->next == level->count && !read_names(deletion, level)) {
        return fail_with(deletion, NULL, errno);
    }
    if (level->count == 0) {
        return leave(deletion);
    }
    char *name = level->names[level->next++]; /* enter may move the levels */
    bool goes_on = delete_entry(deletion, deletion->inside, name);
    istle_free(name);
    return goes_on;
}

int deletion_failure(const struct deletion *deletion) { return deletion->failure; }

const char *deletion_reason(const struct deletion *deletion) { return deletion->reason; }

const char *deletion_failed_path(const struct deletion *deletion) { return deletion->failed_path; }

void deletion_release(struct deletion *deletion) {
    for (size_t i = 0; i < deletion->depth; i++) {
        free_level(&deletion->levels[i]);
    }
    istle_free(deletion->levels);
    if (deletion->current != NULL) {
        closedir(deletion->current);
    }
    if (deletion->parent >= 0) {
        close(deletion->parent);
    }
    istle_free(deletion->path);
    istle_free(deletion->name);
    istle_free(deletion->failed_path);
    istle_free(deletion);
}
