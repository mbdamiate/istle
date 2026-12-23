#ifndef ISTLE_NETWORKING_SOCKETS_H
#define ISTLE_NETWORKING_SOCKETS_H

#include "istle.h"

#include <netdb.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/socket.h>

/* What every kind of socket of the plugin shares: errors, limits of time and preparing one. */

/*
 * Writing to a connection that the other side closed must not end the process with SIGPIPE, even in
 * a program that embeds Istle and does not ignore it. macOS has an option of the socket for that,
 * and other systems a flag of each write.
 */
#ifdef SO_NOSIGPIPE
#define SEND_FLAGS 0
#else
#define SEND_FLAGS MSG_NOSIGNAL
#endif

enum endpoint_kind {
    ENDPOINT_PORT, /* a host and a port */
    ENDPOINT_HOST, /* a host alone */
    ENDPOINT_PATH  /* the path of a Unix socket, in place of the host */
};

/* One side of a conversation, for the errors. */
struct endpoint {
    enum endpoint_kind kind;
    char *host;
    int port;
};

/* The kind of an error, which is the same whatever a program was doing, or else the given one. */
const char *networking_error_kind(int failure, const char *otherwise);

/*
 * Creates an error such as "cannot connect to localhost port 80: Connection refused", with the
 * endpoint in its context.
 */
istle_status networking_error(istle_context *context, const char *kind, const char *action,
                              const struct endpoint *endpoint, const char *reason,
                              istle_value *result);

/* Adds the name of the function to the latest fault. */
istle_status networking_fault_in(istle_context *context, const char *function);

/*
 * Limits a wait that may take several attempts, since each of them can find that it has to go on.
 *
 * Puts what is left of the timeout, in milliseconds or 0 for none, in the wait. The first time, the
 * deadline is 0 and is set. Returns false, with the deadline at 0 again, if it has passed.
 */
bool networking_limit_wait(int64_t timeout, int64_t *deadline, istle_wait *wait);

/* Whether the operation can be tried again once the socket is ready. */
bool networking_should_wait(int failure);

/* Makes a socket that never blocks. Fails, with errno set, if it cannot be used safely. */
bool networking_prepare(int descriptor);

/* Closes the descriptor, keeping errno, and gives -1. */
int networking_give_up(int descriptor);

/* Fills in an endpoint from an address of the internet, with the host as numbers. */
bool networking_describe(const struct sockaddr_storage *address, socklen_t size,
                         struct endpoint *endpoint);

/* A table with the :address and the :port of the endpoint, after these other pairs, up to 2. */
istle_status networking_address_table(istle_context *context, const struct endpoint *endpoint,
                                      size_t pair_count, const istle_value *pairs,
                                      istle_value *result);

#endif
