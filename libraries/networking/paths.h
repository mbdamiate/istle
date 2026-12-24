#ifndef ISTLE_NETWORKING_PATHS_H
#define ISTLE_NETWORKING_PATHS_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

/*
 * Unix sockets of the stream kind, which have the path of a file in place of a host and a port
 * (ADR-072). The descriptors never block, and are as good as those of TCP from then on.
 */

/* Tells the file that a listener made from another one at the same path. */
struct path_file {
    dev_t device;
    ino_t number;
};

/* Why no socket can have this path, or NULL if one can. */
const char *path_problem(const char *path, size_t length);

/*
 * Makes the file, with these permissions from the first moment that anybody can connect, and
 * listens. Gives a descriptor, or -1 with errno set.
 */
int path_listen(const char *path, mode_t permissions, struct path_file *file);

/* Deletes the file that path_listen made, before its descriptor closes, if it is still there. */
void path_delete(const char *path, const struct path_file *file);

/*
 * Gives a descriptor that is connected, or -1 with errno set. EAGAIN means that the listener has no
 * room now, which nothing tells the end of.
 */
int path_connect(const char *path);

/* Prepares a connection that a listener of path_listen accepted. */
bool path_prepare_accepted(int descriptor);

/* The path of the other side, for the caller to free. It is empty when that one has none. */
char *path_of_other_side(int descriptor);

#endif
