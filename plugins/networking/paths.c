#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and macOS hides SO_NOSIGPIPE */

#include "paths.h"

#include "istle.h"
#include "sockets.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

const char *path_problem(const char *path, size_t length) {
    if (length == 0) { /* Linux would make up a name without a file */
        return "the path is empty";
    }
    if (strlen(path) != length) {
        return "a path cannot have a null byte";
    }
    if (length >= sizeof((struct sockaddr_un *)0)->sun_path) {
        return "the path is too long for a socket";
    }
    return NULL;
}

static struct sockaddr_un to_address(const char *path) {
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    memcpy(address.sun_path, path, strlen(path) + 1); /* path_problem checked that it fits */
    return address;
}

static int open_socket(void) {
    int descriptor = socket(AF_UNIX, SOCK_STREAM, 0);
    if (descriptor >= 0 && !networking_prepare(descriptor)) {
        return networking_give_up(descriptor);
    }
    return descriptor;
}

/*
 * Nobody can connect between bind and listen, so the permissions that bind gave the file, from the
 * process, never let anybody in.
 */
int path_listen(const char *path, mode_t permissions, struct path_file *file) {
    int descriptor = open_socket();
    if (descriptor < 0) {
        return -1;
    }
    struct sockaddr_un address = to_address(path);
    if (bind(descriptor, (const struct sockaddr *)&address, sizeof address) != 0) {
        return networking_give_up(descriptor);
    }
    struct stat status;
    if (lstat(path, &status) != 0) {
        return networking_give_up(descriptor);
    }
    *file = (struct path_file){.device = status.st_dev, .number = status.st_ino};
    if (chmod(path, permissions) != 0 || listen(descriptor, SOMAXCONN) != 0) {
        int failure = errno;
        path_delete(path, file);
        errno = failure;
        return networking_give_up(descriptor);
    }
    return descriptor;
}

/* While the socket is open, the system gives the number of its file to no other. */
void path_delete(const char *path, const struct path_file *file) {
    struct stat status;
    if (lstat(path, &status) == 0 && status.st_dev == file->device &&
        status.st_ino == file->number) {
        unlink(path);
    }
}

int path_connect(const char *path) {
    int descriptor = open_socket();
    if (descriptor < 0) {
        return -1;
    }
    struct sockaddr_un address = to_address(path);
    if (connect(descriptor, (const struct sockaddr *)&address, sizeof address) != 0) {
        return networking_give_up(descriptor);
    }
    return descriptor;
}

/*
 * macOS refuses to set an option of a socket whose other side has already closed, but what that one
 * wrote can still be read, and the option comes from the listener anyway.
 */
bool path_prepare_accepted(int descriptor) {
#ifdef SO_NOSIGPIPE
    int on = 0;
    socklen_t size = sizeof on;
    if (getsockopt(descriptor, SOL_SOCKET, SO_NOSIGPIPE, &on, &size) != 0 || on == 0) {
        return false;
    }
#endif
    int flags = fcntl(descriptor, F_GETFL);
    return flags >= 0 && fcntl(descriptor, F_SETFL, flags | O_NONBLOCK) == 0 &&
           fcntl(descriptor, F_SETFD, FD_CLOEXEC) == 0;
}

char *path_of_other_side(int descriptor) {
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    socklen_t size = sizeof address;
    size_t length = 0;
    /* A name without a file, of Linux, starts with a null byte, and counts as none. */
    if (getpeername(descriptor, (struct sockaddr *)&address, &size) == 0 &&
        size > offsetof(struct sockaddr_un, sun_path)) {
        size_t room = size - offsetof(struct sockaddr_un, sun_path);
        length = strnlen(address.sun_path,
                         room < sizeof address.sun_path ? room : sizeof address.sun_path);
    }
    char *path = istle_allocate(length + 1);
    memcpy(path, address.sun_path, length);
    path[length] = '\0';
    return path;
}
