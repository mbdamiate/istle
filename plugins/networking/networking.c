#define _GNU_SOURCE      /* glibc hides EAI_NODATA, and parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and macOS hides SO_NOSIGPIPE */

#include "istle.h"
#include "lookup.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/*
 * The networking plugin: TCP connections as streams, and listeners that accept them (ADR-022).
 *
 * Writing to a connection that the other side closed must not end the process with SIGPIPE, even in
 * a program that embeds Istle and does not ignore it. macOS has an option of the socket for that,
 * and other systems a flag of each write.
 */

#ifdef SO_NOSIGPIPE
#define SEND_FLAGS 0
#else
#define SEND_FLAGS MSG_NOSIGNAL
#endif

/* One side of a connection, for the errors. */
struct endpoint {
    char *host;
    int port;
};

struct connection {
    int descriptor;         /* -1 once closed */
    struct endpoint peer;   /* as the program named it, for the errors */
    struct endpoint remote; /* the address of the other side, with the host as numbers */
    int64_t timeout;        /* the limit of each wait, in milliseconds, or 0 for none */
    int64_t read_deadline;  /* of the current wait, which fibers share, or 0 when there is none */
    int64_t write_deadline;
};

struct listener {
    int descriptor; /* -1 once closed */
    struct endpoint local;
    int64_t timeout; /* for the connections */
};

/* A connect or a listen in progress. Programs never see it. */
struct request {
    bool listening;
    struct endpoint target;
    int64_t timeout;
    int64_t deadline; /* as in a connection, but for everything together */
    struct lookup *lookup;
    struct addrinfo *addresses; /* all of them, which next goes through */
    const struct addrinfo *next;
    int descriptor; /* the socket of the current attempt, or -1 */
    int failure;    /* the most useful so far */
};

/* --- Errors --- */

/* The kinds that a program usually handles are the same whatever it was doing. */
static const char *error_kind(int failure, const char *otherwise) {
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

/* Creates an error such as "cannot connect to localhost port 80: Connection refused". */
static istle_status create_error(istle_context *context, const char *kind, const char *action,
                                 const struct endpoint *endpoint, const char *reason,
                                 istle_value *result) {
    static const char format[] = "cannot %s %s port %d: %s";
    size_t size =
        sizeof format + strlen(action) + strlen(endpoint->host) + strlen(reason) + 3 * sizeof(int);
    char *message = istle_allocate(size);
    snprintf(message, size, format, action, endpoint->host, endpoint->port, reason);
    istle_value pairs[4];
    istle_status status = istle_keyword(context, "host", &pairs[0]);
    if (status == ISTLE_OK) {
        status = istle_string(context, endpoint->host, strlen(endpoint->host), &pairs[1]);
    }
    if (status == ISTLE_OK) {
        status = istle_keyword(context, "port", &pairs[2]);
    }
    if (status == ISTLE_OK) {
        pairs[3] = istle_integer(context, endpoint->port);
        status = istle_error(context, kind, message, istle_table(context, 2, pairs), result);
    }
    istle_free(message);
    return status;
}

/* Adds the name of the function to the latest fault. */
static istle_status fault_in(istle_context *context, const char *function) {
    char message[128];
    snprintf(message, sizeof message, "%s: %s", function, istle_fault_message(context));
    return istle_fault(context, message);
}

/* --- Limits of time --- */

/* In milliseconds. Never goes back. */
static int64_t read_clock(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

/*
 * Limits a wait that may take several attempts, since each of them can find that it has to go on.
 *
 * Puts what is left of the timeout in the wait. The first time, the deadline is 0 and is set.
 * Returns false, with the deadline at 0 again, if it has passed. The clock leaves out the fraction
 * of a millisecond, which one more makes up for.
 */
static bool limit_wait(int64_t timeout, int64_t *deadline, istle_wait *wait) {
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

/* --- Sockets --- */

static bool should_wait(int failure) {
    return failure == EINTR || failure == EAGAIN || failure == EWOULDBLOCK;
}

/* Fails, with errno set, if the socket cannot be used safely. */
static bool prepare_socket(int descriptor) {
    const int on = 1;
    /* Programs write whole buffers, so there is nothing to gain from waiting for more. */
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

/* Closes the descriptor, keeping errno, and gives -1. */
static int give_up(int descriptor) {
    int failure = errno;
    close(descriptor);
    errno = failure;
    return -1;
}

/* Gives a descriptor, or -1 with errno set. */
static int open_socket(const struct addrinfo *address) {
    int descriptor = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    if (descriptor >= 0 && !prepare_socket(descriptor)) {
        return give_up(descriptor);
    }
    return descriptor;
}

/* Gives a socket that is connected or on its way there, or -1 with errno set. */
static int begin_connecting(const struct addrinfo *address) {
    int descriptor = open_socket(address);
    if (descriptor >= 0 && connect(descriptor, address->ai_addr, address->ai_addrlen) != 0 &&
        errno != EINPROGRESS && errno != EINTR) {
        return give_up(descriptor);
    }
    return descriptor;
}

/* Gives a socket that accepts connections, or -1 with errno set. */
static int begin_listening(const struct addrinfo *address) {
    const int on = 1;
    const int off = 0;
    int descriptor = open_socket(address);
    if (descriptor < 0) {
        return -1;
    }
    /* A server can start again right after it ended. */
    setsockopt(descriptor, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    if (address->ai_family == AF_INET6) { /* "::" stands for IPv4 too, on every system */
        setsockopt(descriptor, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off);
    }
    if (bind(descriptor, address->ai_addr, address->ai_addrlen) != 0 ||
        listen(descriptor, SOMAXCONN) != 0) {
        return give_up(descriptor);
    }
    return descriptor;
}

/* Whether the connection is made, or EINPROGRESS or why it failed in *failure. */
static bool is_connected(int descriptor, int *failure) {
    struct pollfd request = {.fd = descriptor, .events = POLLOUT};
    if (poll(&request, 1, 0) <= 0) {
        *failure = EINPROGRESS;
        return false;
    }
    socklen_t size = sizeof *failure;
    if (getsockopt(descriptor, SOL_SOCKET, SO_ERROR, failure, &size) != 0) {
        *failure = errno;
    }
    return *failure == 0;
}

/* Fills in an endpoint from an address, with the host as numbers. */
static bool describe_address(const struct sockaddr_storage *address, socklen_t size,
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

/* --- Connections --- */

static istle_status answer_failure(istle_context *context, const struct connection *connection,
                                   int failure, const char *kind, const char *action,
                                   istle_stream_answer *answer) {
    answer->state = ISTLE_STREAM_ERROR;
    return create_error(context, error_kind(failure, kind), action, &connection->peer,
                        strerror(failure), &answer->error);
}

static istle_status read_connection(istle_context *context, void *data, char *bytes,
                                    size_t capacity, istle_stream_answer *answer) {
    struct connection *connection = data;
    ssize_t count = recv(connection->descriptor, bytes, capacity, 0);
    int failure = errno;
    if (count < 0 && should_wait(failure)) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait.descriptor = connection->descriptor;
        if (limit_wait(connection->timeout, &connection->read_deadline, &answer->wait)) {
            return ISTLE_OK;
        }
        failure = ETIMEDOUT;
    }
    connection->read_deadline = 0;
    if (count < 0) {
        return answer_failure(context, connection, failure, "read-failed", "read from", answer);
    }
    answer->count = (size_t)count;
    answer->state = count == 0 ? ISTLE_STREAM_END : ISTLE_STREAM_READY;
    return ISTLE_OK;
}

static istle_status write_connection(istle_context *context, void *data, const char *bytes,
                                     size_t length, istle_stream_answer *answer) {
    enum { LARGEST_WRITE = 1 << 30 }; /* macOS refuses more than INT_MAX */
    struct connection *connection = data;
    ssize_t count = send(connection->descriptor, bytes,
                         length < LARGEST_WRITE ? length : LARGEST_WRITE, SEND_FLAGS);
    int failure = count == 0 ? EIO : errno;
    if (count < 0 && should_wait(failure)) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait = (istle_wait){.descriptor = connection->descriptor, .writing = true};
        if (limit_wait(connection->timeout, &connection->write_deadline, &answer->wait)) {
            return ISTLE_OK;
        }
        failure = ETIMEDOUT;
    }
    connection->write_deadline = 0;
    if (count <= 0) {
        return answer_failure(context, connection, failure, "write-failed", "write to", answer);
    }
    answer->count = (size_t)count;
    return ISTLE_OK;
}

static istle_status close_connection(istle_context *context, void *data,
                                     istle_stream_answer *answer) {
    struct connection *connection = data;
    int outcome = close(connection->descriptor);
    connection->descriptor = -1; /* even after a failure, the descriptor is gone */
    if (outcome != 0 && errno != EINTR) {
        return answer_failure(context, connection, errno, "close-failed", "close the connection to",
                              answer);
    }
    return ISTLE_OK;
}

static void release_connection(void *data) {
    struct connection *connection = data;
    if (connection->descriptor >= 0) {
        close(connection->descriptor);
    }
    istle_free(connection->peer.host);
    istle_free(connection->remote.host);
    istle_free(connection);
}

static const istle_stream_operations connection_operations = {
    .read = read_connection, .write = write_connection, .close = close_connection};
static const istle_resource_type connection_type = {
    .name = "connection", .release = release_connection, .stream = &connection_operations};

/* Copies an endpoint, with a host of its own. */
static struct endpoint copy_endpoint(const struct endpoint *endpoint) {
    size_t length = strlen(endpoint->host) + 1;
    struct endpoint copy = {.host = istle_allocate(length), .port = endpoint->port};
    memcpy(copy.host, endpoint->host, length);
    return copy;
}

/*
 * Takes over the descriptor and the host of the peer. The remote address is kept from the start, so
 * that it can be read after the other side went away, or after closing.
 */
static istle_value create_connection(istle_context *context, int descriptor, struct endpoint peer,
                                     int64_t timeout) {
    struct sockaddr_storage address;
    socklen_t size = sizeof address;
    struct endpoint remote;
    if (getpeername(descriptor, (struct sockaddr *)&address, &size) != 0 ||
        !describe_address(&address, size, &remote)) {
        remote = copy_endpoint(&peer);
    }
    struct connection *connection = istle_allocate(sizeof *connection);
    *connection = (struct connection){
        .descriptor = descriptor, .peer = peer, .remote = remote, .timeout = timeout};
    return istle_resource(context, &connection_type, connection);
}

static istle_status remote_address(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    void *data;
    if (count != 1) {
        return istle_fault(context, "remote-address: expected a connection");
    }
    if (istle_get_resource(context, arguments[0], &connection_type, &data) != ISTLE_OK) {
        return fault_in(context, "remote-address");
    }
    const struct endpoint *remote = &((const struct connection *)data)->remote;
    istle_value pairs[4];
    istle_status status = istle_keyword(context, "address", &pairs[0]);
    if (status == ISTLE_OK) {
        status = istle_string(context, remote->host, strlen(remote->host), &pairs[1]);
    }
    if (status == ISTLE_OK) {
        status = istle_keyword(context, "port", &pairs[2]);
    }
    if (status == ISTLE_OK) {
        pairs[3] = istle_integer(context, remote->port);
        *result = istle_table(context, 2, pairs);
    }
    return status;
}

/*
 * Ends the writing side, so that the other side reads the end while it can still answer. Whoever
 * waits to write tries again, and finds out that it cannot.
 */
static istle_status close_writing(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    void *data;
    if (count != 1) {
        return istle_fault(context, "close-writing: expected a connection");
    }
    if (istle_get_resource(context, arguments[0], &connection_type, &data) != ISTLE_OK) {
        return fault_in(context, "close-writing");
    }
    struct connection *connection = data;
    if (connection->descriptor < 0) {
        return ISTLE_OK;
    }
    if (istle_wake(context, connection->descriptor) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    /* The other side may be gone already, which leaves nothing to end. */
    if (shutdown(connection->descriptor, SHUT_WR) != 0 && errno != ENOTCONN) {
        return create_error(context, error_kind(errno, "close-failed"),
                            "close the writing side of the connection to", &connection->peer,
                            strerror(errno), result);
    }
    return ISTLE_OK;
}

/* --- Listeners --- */

/* Whoever waits for a connection tries again, and finds out that there will be none. */
static istle_status close_listener(istle_context *context, void *data,
                                   istle_stream_answer *answer) {
    struct listener *listener = data;
    istle_status status = istle_wake(context, listener->descriptor);
    int outcome = close(listener->descriptor);
    int failure = errno;
    listener->descriptor = -1;
    if (status == ISTLE_OK && outcome != 0 && failure != EINTR) {
        answer->state = ISTLE_STREAM_ERROR;
        return create_error(context, "close-failed", "close the listener on", &listener->local,
                            strerror(failure), &answer->error);
    }
    return status;
}

static void release_listener(void *data) {
    struct listener *listener = data;
    if (listener->descriptor >= 0) {
        close(listener->descriptor);
    }
    istle_free(listener->local.host);
    istle_free(listener);
}

/* A stream that can only be closed. */
static const istle_stream_operations listener_operations = {.close = close_listener};
static const istle_resource_type listener_type = {
    .name = "listener", .release = release_listener, .stream = &listener_operations};

/* Takes over the descriptor and the host. The system may have chosen the port. */
static istle_value create_listener(istle_context *context, int descriptor, struct endpoint local,
                                   int64_t timeout) {
    struct sockaddr_storage address;
    socklen_t size = sizeof address;
    struct endpoint actual;
    if (getsockname(descriptor, (struct sockaddr *)&address, &size) == 0 &&
        describe_address(&address, size, &actual)) {
        local.port = actual.port;
        istle_free(actual.host);
    }
    struct listener *listener = istle_allocate(sizeof *listener);
    *listener = (struct listener){.descriptor = descriptor, .local = local, .timeout = timeout};
    return istle_resource(context, &listener_type, listener);
}

/* Whether only the connection that was about to be accepted failed, and not the listener. */
static bool lost_connection(int failure) {
    switch (failure) {
    case EINTR:
    case ECONNABORTED:
    case EPROTO:
    case ENETDOWN: /* Linux gives the failures that the new connection already has */
    case ENETUNREACH:
    case EHOSTDOWN:
    case EHOSTUNREACH:
        return true;
    default:
        return false;
    }
}

static istle_status accept_connection(istle_context *context, size_t count,
                                      const istle_value *arguments, istle_value *result) {
    void *data;
    if (count != 1) {
        return istle_fault(context, "accept: expected a listener");
    }
    if (istle_get_resource(context, arguments[0], &listener_type, &data) != ISTLE_OK) {
        return fault_in(context, "accept");
    }
    const struct listener *listener = data;
    while (listener->descriptor >= 0) {
        struct sockaddr_storage address;
        socklen_t size = sizeof address;
        struct endpoint peer;
        int descriptor = accept(listener->descriptor, (struct sockaddr *)&address, &size);
        if (descriptor >= 0) {
            if (prepare_socket(descriptor) && describe_address(&address, size, &peer)) {
                *result = create_connection(context, descriptor, peer, listener->timeout);
                return ISTLE_OK;
            }
            close(descriptor); /* macOS refuses to prepare one that is already gone */
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            const istle_wait wait = {.descriptor = listener->descriptor};
            return istle_pause(context, &wait, accept_connection, count, arguments);
        } else if (!lost_connection(errno)) {
            return create_error(context, "accept-failed", "accept a connection on",
                                &listener->local, strerror(errno), result);
        }
    }
    return ISTLE_OK; /* the listener is closed */
}

static istle_status listening_port(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    void *data;
    if (count != 1) {
        return istle_fault(context, "listening-port: expected a listener");
    }
    if (istle_get_resource(context, arguments[0], &listener_type, &data) != ISTLE_OK) {
        return fault_in(context, "listening-port");
    }
    *result = istle_integer(context, ((const struct listener *)data)->local.port);
    return ISTLE_OK;
}

/* --- Connecting and listening --- */

static void release_request(void *data) {
    struct request *request = data;
    if (request->lookup != NULL) {
        lookup_release(request->lookup);
    }
    if (request->addresses != NULL) {
        freeaddrinfo(request->addresses);
    }
    if (request->descriptor >= 0) {
        close(request->descriptor);
    }
    istle_free(request->target.host);
    istle_free(request);
}

static const istle_resource_type request_type = {.name = "request", .release = release_request};

static istle_status fail_with(istle_context *context, const struct request *request,
                              const char *kind, const char *reason, istle_value *result) {
    const char *otherwise = request->listening ? "listen-failed" : "connect-failed";
    const char *action = request->listening ? "listen on" : "connect to";
    return create_error(context, kind == NULL ? otherwise : kind, action, &request->target, reason,
                        result);
}

static istle_status fail(istle_context *context, const struct request *request, int failure,
                         istle_value *result) {
    return fail_with(context, request, error_kind(failure, NULL), strerror(failure), result);
}

static istle_status fail_lookup(istle_context *context, const struct request *request, int failure,
                                istle_value *result) {
    if (failure == EAI_SYSTEM) {
        return fail(context, request, errno, result);
    }
    bool missing = failure == EAI_NONAME;
#ifdef EAI_NODATA
    missing = missing || failure == EAI_NODATA;
#endif
    return fail_with(context, request, missing ? "not-found" : NULL, gai_strerror(failure), result);
}

/*
 * Remembers why an address failed. An address that this machine cannot even try, such as one of
 * IPv6 without IPv6, says less than the others.
 */
static void record_failure(struct request *request, int failure) {
    switch (request->failure) {
    case 0:
    case EADDRNOTAVAIL:
    case EAFNOSUPPORT:
    case EHOSTUNREACH:
    case ENETUNREACH:
        request->failure = failure;
        break;
    default:
        break;
    }
}

/* Takes the socket out of the request and creates what the program asked for. */
static istle_status complete(istle_context *context, struct request *request, istle_value *result) {
    int descriptor = request->descriptor;
    struct endpoint target = request->target;
    request->descriptor = -1;
    request->target.host = NULL;
    *result = request->listening ? create_listener(context, descriptor, target, request->timeout)
                                 : create_connection(context, descriptor, target, request->timeout);
    return ISTLE_OK;
}

/* Goes on with a request, the only argument, as far as it can without waiting. */
static istle_status advance(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    void *data;
    if (istle_get_resource(context, arguments[0], &request_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct request *request = data;
    istle_wait wait = {.descriptor = -1};
    if (request->lookup != NULL && !lookup_has_ended(request->lookup)) {
        wait.descriptor = lookup_descriptor(request->lookup);
    } else if (request->lookup != NULL) {
        int failure;
        request->addresses = lookup_take(request->lookup, &failure);
        request->next = request->addresses;
        if (failure != 0) {
            return fail_lookup(context, request, failure, result);
        }
        lookup_release(request->lookup);
        request->lookup = NULL;
    }
    while (wait.descriptor < 0) {
        int failure = 0;
        if (request->descriptor < 0) {
            const struct addrinfo *address = request->next;
            if (address == NULL) {
                return fail(context, request, request->failure, result);
            }
            request->next = address->ai_next;
            request->descriptor =
                request->listening ? begin_listening(address) : begin_connecting(address);
            if (request->descriptor < 0) {
                record_failure(request, errno);
            }
        } else if (request->listening || is_connected(request->descriptor, &failure)) {
            return complete(context, request, result);
        } else if (failure == EINPROGRESS) {
            wait = (istle_wait){.descriptor = request->descriptor, .writing = true};
        } else {
            close(request->descriptor);
            request->descriptor = -1;
            record_failure(request, failure);
        }
    }
    /* For listen, the limit is only about its connections. */
    if (!request->listening && !limit_wait(request->timeout, &request->deadline, &wait)) {
        return fail(context, request, ETIMEDOUT, result);
    }
    return istle_pause(context, &wait, advance, count, arguments);
}

/* Checks the arguments of connect and listen, and starts. */
static istle_status begin(istle_context *context, const char *function, bool listening,
                          size_t count, const istle_value *arguments, istle_value *result) {
    char message[128];
    const char *host;
    size_t length;
    int64_t port;
    int64_t timeout = 0;
    if (count < 2 || count > 3) {
        snprintf(message, sizeof message,
                 "%s: expected a host, a port and, optionally, a limit of time", function);
        return istle_fault(context, message);
    }
    if (istle_get_string(context, arguments[0], &host, &length) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &port) != ISTLE_OK ||
        (count == 3 && istle_get_integer(context, arguments[2], &timeout) != ISTLE_OK)) {
        return fault_in(context, function);
    }
    int lowest = listening ? 0 : 1;
    if (port < lowest || port > 65535) {
        snprintf(message, sizeof message, "%s: expected a port from %d to 65535", function, lowest);
        return istle_fault(context, message);
    }
    if (count == 3 && timeout <= 0) {
        snprintf(message, sizeof message, "%s: expected a limit of at least 1 millisecond",
                 function);
        return istle_fault(context, message);
    }
    struct request *request = istle_allocate(sizeof *request);
    *request = (struct request){.listening = listening,
                                .target = {.host = istle_allocate(length + 1), .port = (int)port},
                                .timeout = timeout,
                                .descriptor = -1};
    memcpy(request->target.host, host, length + 1);
    istle_value handle = istle_resource(context, &request_type, request);
    if (length == 0 || strlen(host) != length) { /* systems disagree about an empty name */
        return fail_with(context, request, "not-found", "no host can have this name", result);
    }
    request->lookup = lookup_start(host, (int)port);
    if (request->lookup == NULL) {
        return fail(context, request, errno, result);
    }
    return advance(context, 1, &handle, result);
}

static istle_status connect_to(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    return begin(context, "connect", false, count, arguments, result);
}

static istle_status listen_on(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    return begin(context, "listen", true, count, arguments, result);
}

istle_init istle_networking_init;

istle_status istle_networking_init(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
        const char *documentation;
    } functions[] = {
        {"connect", connect_to,
         "`(connect host port limit)`: connects to a server, and gives the connection, a stream. "
         "The limit, in milliseconds, is optional."},
        {"listen", listen_on,
         "`(listen host port limit)`: starts to receive connections at an address of this machine, "
         "and gives a listener. The limit is optional."},
        {"accept", accept_connection,
         "`(accept listener)`: pauses until the next connection, and gives it, or `nil` once the "
         "listener is closed."},
        {"listening-port", listening_port,
         "`(listening-port listener)`: the port where a listener receives connections."},
        {"remote-address", remote_address,
         "`(remote-address connection)`: a table with the `:address` and the `:port` of the other "
         "side."},
        {"close-writing", close_writing,
         "`(close-writing connection)`: ends the writing side of a connection, and gives `nil`. "
         "Reading goes on."},
    };
    if (istle_plugin_declare(context, "networking", ISTLE_ABI_VERSION) != ISTLE_OK) {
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
