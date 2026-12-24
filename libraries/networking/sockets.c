#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and macOS hides SO_NOSIGPIPE */

#include "sockets.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

const char *networking_error_kind(int failure, const char *otherwise) {
    switch (failure) {
    case ECONNREFUSED:
        return "connection-refused";
    case EHOSTUNREACH:
    case ENETUNREACH:
    case EHOSTDOWN:
    case ENETDOWN:
        return "unreachable";
    case ETIMEDOUT:
        return "timed-out";
    case ECONNRESET:
    case ECONNABORTED:
    case ENOTCONN:
    case EPIPE:
    case EPROTOTYPE: /* macOS, when writing while the connection goes away */
        return "connection-closed";
    case EADDRINUSE:
        return "address-in-use";
    case EACCES:
    case EPERM:
        return "permission-denied";
    default:
        return otherwise;
    }
}

/* The context of an error: what names the endpoint. */
static istle_status create_details(istle_context *context, const struct endpoint *endpoint,
                                   istle_value *result) {
    istle_value pairs[4];
    bool has_port = endpoint->kind == ENDPOINT_PORT;
    const char *name = endpoint->kind == ENDPOINT_PATH ? "path" : "host";
    istle_status status = istle_keyword(context, name, &pairs[0]);
    if (status == ISTLE_OK) {
        status = istle_string(context, endpoint->host, strlen(endpoint->host), &pairs[1]);
    }
    if (status == ISTLE_OK && has_port) {
        pairs[3] = istle_integer(context, endpoint->port);
        status = istle_keyword(context, "port", &pairs[2]);
    }
    if (status == ISTLE_OK) {
        *result = istle_table(context, has_port ? 2 : 1, pairs);
    }
    return status;
}

istle_status networking_error(istle_context *context, const char *kind, const char *action,
                              const struct endpoint *endpoint, const char *reason,
                              istle_value *result) {
    char port[32] = "";
    if (endpoint->kind == ENDPOINT_PORT) {
        snprintf(port, sizeof port, " port %d", endpoint->port);
    }
    static const char format[] = "cannot %s %s%s: %s";
    size_t size =
        sizeof format + strlen(action) + strlen(endpoint->host) + strlen(port) + strlen(reason);
    char *message = istle_allocate(size);
    snprintf(message, size, format, action, endpoint->host, port, reason);
    istle_value details;
    istle_status status = create_details(context, endpoint, &details);
    if (status == ISTLE_OK) {
        status = istle_error(context, kind, message, details, result);
    }
    istle_free(message);
    return status;
}

istle_status networking_fault_in(istle_context *context, const char *function) {
    char message[256];
    snprintf(message, sizeof message, "%s: %s", function, istle_fault_message(context));
    return istle_fault(context, message);
}

/* In milliseconds. Never goes back. */
static int64_t read_clock(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

/* The clock leaves out the fraction of a millisecond, which one more makes up for. */
bool networking_limit_wait(int64_t timeout, int64_t *deadline, istle_wait *wait) {
    if (timeout == 0) {
        return true;
    }
    int64_t now = read_clock();
    if (*deadline == 0) {
        *deadline = now >= INT64_MAX - timeout ? INT64_MAX : now + timeout + 1;
    }
    if (now >= *deadline) {
        *deadline = 0;
        return false;
    }
    wait->timeout = *deadline - now;
    return true;
}

bool networking_should_wait(int failure) {
    return failure == EINTR || failure == EAGAIN || failure == EWOULDBLOCK;
}

bool networking_prepare(int descriptor) {
    const int on = 1;
    /*
     * Programs write whole buffers, so there is nothing to gain from waiting for more. Only TCP has
     * this, and the others refuse it.
     */
    setsockopt(descriptor, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
#ifdef SO_NOSIGPIPE
    if (setsockopt(descriptor, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on) != 0) {
        return false;
    }
#endif
    int flags = fcntl(descriptor, F_GETFL);
    return flags >= 0 && fcntl(descriptor, F_SETFL, flags | O_NONBLOCK) == 0 &&
           fcntl(descriptor, F_SETFD, FD_CLOEXEC) == 0;
}

int networking_give_up(int descriptor) {
    int failure = errno;
    close(descriptor);
    errno = failure;
    return -1;
}

bool networking_describe(const struct sockaddr_storage *address, socklen_t size,
                         struct endpoint *endpoint) {
    char host[NI_MAXHOST];
    char port[NI_MAXSERV];
    if (getnameinfo((const struct sockaddr *)address, size, host, sizeof host, port, sizeof port,
                    NI_NUMERICHOST | NI_NUMERICSERV) != 0) {
        return false;
    }
    size_t length = strlen(host) + 1;
    *endpoint =
        (struct endpoint){.host = istle_allocate(length), .port = (int)strtol(port, NULL, 10)};
    memcpy(endpoint->host, host, length);
    return true;
}

istle_status networking_address_table(istle_context *context, const struct endpoint *endpoint,
                                      size_t pair_count, const istle_value *pairs,
                                      istle_value *result) {
    istle_value all[8];
    size_t used = 2 * pair_count;
    for (size_t i = 0; i < used; i++) {
        all[i] = pairs[i];
    }
    istle_status status = istle_keyword(context, "address", &all[used]);
    if (status == ISTLE_OK) {
        status = istle_string(context, endpoint->host, strlen(endpoint->host), &all[used + 1]);
    }
    if (status == ISTLE_OK) {
        status = istle_keyword(context, "port", &all[used + 2]);
    }
    if (status == ISTLE_OK) {
        all[used + 3] = istle_integer(context, endpoint->port);
        *result = istle_table(context, pair_count + 2, all);
    }
    return status;
}
