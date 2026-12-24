#define _GNU_SOURCE      /* glibc hides EAI_NODATA, and parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and macOS hides SO_NOSIGPIPE */

#include "datagrams.h"
#include "istle.h"
#include "lookup.h"
#include "paths.h"
#include "sockets.h"

#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/*
 * The networking library: connections as streams and listeners that accept them, over TCP (ADR-022)
 * and Unix sockets, and datagrams, whose functions are in datagrams.c (ADR-072).
 */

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
    struct path_file file; /* of a Unix socket */
    int64_t timeout;       /* for the connections */
};

/* What a function does with the addresses of a host. */
struct purpose {
    const char *function;
    const char *action;  /* for the errors, as is the next */
    const char *failure; /* the kind of those that have no other */
    int lowest_port;
    bool limited;    /* whether it takes a limit of time */
    bool connecting; /* whether begin leaves the socket still on its way */
    /* Gives a socket for the address, or -1 with errno set. NULL when the addresses are enough. */
    int (*begin)(const struct addrinfo *address);
    /* Creates what the program asked for, which takes over the descriptor and the host. */
    istle_value (*finish)(istle_context *context, int descriptor, struct endpoint target,
                          int64_t timeout);
};

/* One of those functions in progress. Programs never see it. */
struct request {
    const struct purpose *purpose;
    struct endpoint target;
    int64_t timeout;
    int64_t deadline; /* as in a connection, but for everything together */
    struct lookup *lookup;
    struct addrinfo *addresses; /* all of them, which next goes through */
    const struct addrinfo *next;
    int descriptor; /* the socket of the current attempt, or -1 */
    int failure;    /* the most useful so far */
};

/* --- Connections --- */

static istle_status answer_failure(istle_context *context, const struct connection *connection,
                                   int failure, const char *kind, const char *action,
                                   istle_stream_answer *answer) {
    answer->state = ISTLE_STREAM_ERROR;
    return networking_error(context, networking_error_kind(failure, kind), action,
                            &connection->peer, strerror(failure), &answer->error);
}

static istle_status read_connection(istle_context *context, void *data, char *bytes,
                                    size_t capacity, istle_stream_answer *answer) {
    struct connection *connection = data;
    ssize_t count = recv(connection->descriptor, bytes, capacity, 0);
    int failure = errno;
    if (count < 0 && networking_should_wait(failure)) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait.descriptor = connection->descriptor;
        if (networking_limit_wait(connection->timeout, &connection->read_deadline, &answer->wait)) {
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
    if (count < 0 && networking_should_wait(failure)) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait = (istle_wait){.descriptor = connection->descriptor, .writing = true};
        if (networking_limit_wait(connection->timeout, &connection->write_deadline,
                                  &answer->wait)) {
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
    struct endpoint copy = *endpoint;
    copy.host = istle_allocate(length);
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
    if (peer.kind == ENDPOINT_PATH) {
        remote = (struct endpoint){.kind = ENDPOINT_PATH, .host = path_of_other_side(descriptor)};
    } else if (getpeername(descriptor, (struct sockaddr *)&address, &size) != 0 ||
               !networking_describe(&address, size, &remote)) {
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
        return istle_fault(context, "networking/remote-address: expected a connection");
    }
    if (istle_get_resource(context, arguments[0], &connection_type, &data) != ISTLE_OK) {
        return networking_fault_in(context, "networking/remote-address");
    }
    const struct endpoint *remote = &((const struct connection *)data)->remote;
    if (remote->kind != ENDPOINT_PATH) {
        return networking_address_table(context, remote, 0, NULL, result);
    }
    /* Most clients of a Unix socket have no path, and one that is not text counts as none. */
    istle_value pair[2];
    bool named = remote->host[0] != '\0' &&
                 istle_string(context, remote->host, strlen(remote->host), &pair[1]) == ISTLE_OK;
    if (named && istle_keyword(context, "path", &pair[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = istle_table(context, named ? 1 : 0, pair);
    return ISTLE_OK;
}

/*
 * Ends the writing side, so that the other side reads the end while it can still answer. Whoever
 * waits to write tries again, and finds out that it cannot.
 */
static istle_status close_writing(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    void *data;
    if (count != 1) {
        return istle_fault(context, "networking/close-writing: expected a connection");
    }
    if (istle_get_resource(context, arguments[0], &connection_type, &data) != ISTLE_OK) {
        return networking_fault_in(context, "networking/close-writing");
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
        return networking_error(context, networking_error_kind(errno, "close-failed"),
                                "close the writing side of the connection to", &connection->peer,
                                strerror(errno), result);
    }
    return ISTLE_OK;
}

/* --- Listeners --- */

static void delete_file(const struct listener *listener) {
    if (listener->local.kind == ENDPOINT_PATH) {
        path_delete(listener->local.host, &listener->file);
    }
}

/* Whoever waits for a connection tries again, and finds out that there will be none. */
static istle_status close_listener(istle_context *context, void *data,
                                   istle_stream_answer *answer) {
    struct listener *listener = data;
    istle_status status = istle_wake(context, listener->descriptor);
    delete_file(listener);
    int outcome = close(listener->descriptor);
    int failure = errno;
    listener->descriptor = -1;
    if (status == ISTLE_OK && outcome != 0 && failure != EINTR) {
        answer->state = ISTLE_STREAM_ERROR;
        return networking_error(context, "close-failed", "close the listener on", &listener->local,
                                strerror(failure), &answer->error);
    }
    return status;
}

static void release_listener(void *data) {
    struct listener *listener = data;
    if (listener->descriptor >= 0) {
        delete_file(listener);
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
        networking_describe(&address, size, &actual)) {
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
        return istle_fault(context, "networking/accept: expected a listener");
    }
    if (istle_get_resource(context, arguments[0], &listener_type, &data) != ISTLE_OK) {
        return networking_fault_in(context, "networking/accept");
    }
    const struct listener *listener = data;
    while (listener->descriptor >= 0) {
        struct sockaddr_storage address;
        socklen_t size = sizeof address;
        struct endpoint peer;
        int descriptor = accept(listener->descriptor, (struct sockaddr *)&address, &size);
        if (descriptor >= 0 && listener->local.kind == ENDPOINT_PATH) {
            if (path_prepare_accepted(descriptor)) {
                peer = copy_endpoint(&listener->local);
                *result = create_connection(context, descriptor, peer, listener->timeout);
                return ISTLE_OK;
            }
            close(descriptor);
        } else if (descriptor >= 0) {
            if (networking_prepare(descriptor) && networking_describe(&address, size, &peer)) {
                *result = create_connection(context, descriptor, peer, listener->timeout);
                return ISTLE_OK;
            }
            close(descriptor); /* macOS refuses to prepare one that is already gone */
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            const istle_wait wait = {.descriptor = listener->descriptor};
            return istle_pause(context, &wait, accept_connection, count, arguments);
        } else if (!lost_connection(errno)) {
            return networking_error(context, "accept-failed", "accept a connection on",
                                    &listener->local, strerror(errno), result);
        }
    }
    return ISTLE_OK; /* the listener is closed */
}

static istle_status listening_port(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    void *data;
    if (count != 1) {
        return istle_fault(context, "networking/listening-port: expected a listener");
    }
    int port = datagram_port(context, arguments[0]);
    if (port < 0) {
        if (istle_get_resource(context, arguments[0], &listener_type, &data) != ISTLE_OK) {
            return networking_fault_in(context, "networking/listening-port");
        }
        const struct listener *listener = data;
        if (listener->local.kind == ENDPOINT_PATH) {
            return istle_fault(context,
                               "networking/listening-port: a listener at a path has no port");
        }
        port = listener->local.port;
    }
    *result = istle_integer(context, port);
    return ISTLE_OK;
}

/* --- Connecting and listening --- */

/* Gives a descriptor, or -1 with errno set. */
static int open_socket(const struct addrinfo *address) {
    int descriptor = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    if (descriptor >= 0 && !networking_prepare(descriptor)) {
        return networking_give_up(descriptor);
    }
    return descriptor;
}

/* Gives a socket that is connected or on its way there, or -1 with errno set. */
static int begin_connecting(const struct addrinfo *address) {
    int descriptor = open_socket(address);
    if (descriptor >= 0 && connect(descriptor, address->ai_addr, address->ai_addrlen) != 0 &&
        errno != EINPROGRESS && errno != EINTR) {
        return networking_give_up(descriptor);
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
        return networking_give_up(descriptor);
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
    const struct purpose *purpose = request->purpose;
    return networking_error(context, kind == NULL ? purpose->failure : kind, purpose->action,
                            &request->target, reason, result);
}

static istle_status fail(istle_context *context, const struct request *request, int failure,
                         istle_value *result) {
    return fail_with(context, request, networking_error_kind(failure, NULL), strerror(failure),
                     result);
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
    *result = request->purpose->finish(context, descriptor, target, request->timeout);
    return ISTLE_OK;
}

/* A vector of the addresses as numbers, each once. Systems may give one several times. */
static istle_status list_addresses(istle_context *context, const struct addrinfo *addresses,
                                   istle_value *result) {
    size_t capacity = 0;
    size_t count = 0;
    istle_status status = ISTLE_OK;
    for (const struct addrinfo *next = addresses; next != NULL; next = next->ai_next) {
        capacity++;
    }
    struct endpoint *found = istle_allocate(capacity * sizeof *found + 1);
    istle_value *elements = istle_allocate(capacity * sizeof(istle_value) + 1);
    for (const struct addrinfo *next = addresses; next != NULL && status == ISTLE_OK;
         next = next->ai_next) {
        struct sockaddr_storage address = {0};
        memcpy(&address, next->ai_addr, next->ai_addrlen);
        if (!networking_describe(&address, next->ai_addrlen, &found[count])) {
            continue;
        }
        size_t same = 0;
        while (strcmp(found[same].host, found[count].host) != 0) {
            same++;
        }
        const char *host = found[count].host;
        if (same < count) {
            istle_free(found[count].host);
        } else {
            status = istle_string(context, host, strlen(host), &elements[count]);
            count++;
        }
    }
    if (status == ISTLE_OK) {
        *result = istle_vector(context, count, elements);
    }
    for (size_t i = 0; i < count; i++) {
        istle_free(found[i].host);
    }
    istle_free(found);
    istle_free(elements);
    return status;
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
    const struct purpose *purpose = request->purpose;
    if (wait.descriptor < 0 && purpose->begin == NULL) {
        return list_addresses(context, request->addresses, result);
    }
    while (wait.descriptor < 0) {
        int failure = 0;
        if (request->descriptor < 0) {
            const struct addrinfo *address = request->next;
            if (address == NULL) {
                return fail(context, request, request->failure, result);
            }
            request->next = address->ai_next;
            request->descriptor = purpose->begin(address);
            if (request->descriptor < 0) {
                record_failure(request, errno);
            }
        } else if (!purpose->connecting || is_connected(request->descriptor, &failure)) {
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
    if (purpose->connecting &&
        !networking_limit_wait(request->timeout, &request->deadline, &wait)) {
        return fail(context, request, ETIMEDOUT, result);
    }
    return istle_pause(context, &wait, advance, count, arguments);
}

/* Starts with a host, whose length is given because it may have null bytes. */
static istle_status start_request(istle_context *context, const struct purpose *purpose,
                                  enum endpoint_kind kind, const char *host, size_t length,
                                  int port, int64_t timeout, istle_value *result) {
    struct request *request = istle_allocate(sizeof *request);
    *request =
        (struct request){.purpose = purpose,
                         .target = {.kind = kind, .host = istle_allocate(length + 1), .port = port},
                         .timeout = timeout,
                         .descriptor = -1};
    memcpy(request->target.host, host, length + 1);
    istle_value handle = istle_resource(context, &request_type, request);
    if (length == 0 || strlen(host) != length) { /* systems disagree about an empty name */
        return fail_with(context, request, "not-found", "no host can have this name", result);
    }
    request->lookup = lookup_start(host, port);
    if (request->lookup == NULL) {
        return fail(context, request, errno, result);
    }
    return advance(context, 1, &handle, result);
}

static istle_status fault_with(istle_context *context, const char *function, const char *problem) {
    char message[128];
    snprintf(message, sizeof message, "%s: %s", function, problem);
    return istle_fault(context, message);
}

/* Checks the arguments of a function that takes a host and a port, and starts. */
static istle_status begin(istle_context *context, const struct purpose *purpose, size_t count,
                          const istle_value *arguments, istle_value *result) {
    const char *function = purpose->function;
    const char *host;
    size_t length;
    int64_t port;
    int64_t timeout = 0;
    if (count < 2 || count > (purpose->limited ? 3 : 2)) {
        return fault_with(context, function,
                          purpose->limited
                              ? "expected a host, a port and, optionally, a limit of time"
                              : "expected a host and a port");
    }
    if (istle_get_string(context, arguments[0], &host, &length) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &port) != ISTLE_OK ||
        (count == 3 && istle_get_integer(context, arguments[2], &timeout) != ISTLE_OK)) {
        return networking_fault_in(context, function);
    }
    if (port < purpose->lowest_port || port > 65535) {
        return fault_with(context, function,
                          purpose->lowest_port == 0 ? "expected a port from 0 to 65535"
                                                    : "expected a port from 1 to 65535");
    }
    if (count == 3 && timeout <= 0) {
        return fault_with(context, function, "expected a limit of at least 1 millisecond");
    }
    return start_request(context, purpose, ENDPOINT_PORT, host, length, (int)port, timeout, result);
}

static istle_status connect_to(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    static const struct purpose purpose = {.function = "networking/connect",
                                           .action = "connect to",
                                           .failure = "connect-failed",
                                           .lowest_port = 1,
                                           .limited = true,
                                           .connecting = true,
                                           .begin = begin_connecting,
                                           .finish = create_connection};
    return begin(context, &purpose, count, arguments, result);
}

static istle_status listen_on(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    static const struct purpose purpose = {.function = "networking/listen",
                                           .action = "listen on",
                                           .failure = "listen-failed",
                                           .limited = true,
                                           .begin = begin_listening,
                                           .finish = create_listener};
    return begin(context, &purpose, count, arguments, result);
}

static istle_status open_datagram_socket(istle_context *context, size_t count,
                                         const istle_value *arguments, istle_value *result) {
    static const struct purpose purpose = {.function = "networking/open-datagram-socket",
                                           .action = "open a datagram socket on",
                                           .failure = "open-failed",
                                           .begin = datagram_open,
                                           .finish = datagram_create};
    return begin(context, &purpose, count, arguments, result);
}

static istle_status connect_datagram_socket(istle_context *context, size_t count,
                                            const istle_value *arguments, istle_value *result) {
    static const struct purpose purpose = {.function = "networking/connect-datagram-socket",
                                           .action = "connect a datagram socket to",
                                           .failure = "connect-failed",
                                           .lowest_port = 1,
                                           .begin = datagram_connect,
                                           .finish = datagram_create};
    return begin(context, &purpose, count, arguments, result);
}

static istle_status host_addresses(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    static const struct purpose purpose = {.function = "networking/host-addresses",
                                           .action = "find the addresses of",
                                           .failure = "lookup-failed"};
    const char *host;
    size_t length;
    if (count != 1) {
        return istle_fault(context, "networking/host-addresses: expected a host");
    }
    if (istle_get_string(context, arguments[0], &host, &length) != ISTLE_OK) {
        return networking_fault_in(context, purpose.function);
    }
    return start_request(context, &purpose, ENDPOINT_HOST, host, length, 0, 0, result);
}

/* --- Unix sockets --- */

static istle_status fail_path(istle_context *context, const char *action, const char *otherwise,
                              char *path, int failure, istle_value *result) {
    const struct endpoint endpoint = {.kind = ENDPOINT_PATH, .host = path};
    const char *kind = failure == ENOENT ? "not-found" : networking_error_kind(failure, otherwise);
    return networking_error(context, kind, action, &endpoint, strerror(failure), result);
}

/* Gives a copy of the path, or NULL with an error in the result, or a fault, in the status. */
static char *take_path(istle_context *context, const char *action, const char *path, size_t length,
                       istle_status *status, istle_value *result) {
    char *copy = istle_allocate(length + 1);
    memcpy(copy, path, length + 1);
    const char *problem = path_problem(path, length);
    if (problem == NULL) {
        return copy;
    }
    const struct endpoint endpoint = {.kind = ENDPOINT_PATH, .host = copy};
    *status = networking_error(context, "invalid-path", action, &endpoint, problem, result);
    istle_free(copy);
    return NULL;
}

/* The arguments are the path, the limit, or 0 for none, and the deadline of the wait. */
static istle_status try_path(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    enum { RETRY_DELAY = 10 }; /* in milliseconds */
    static const char action[] = "connect to";
    const char *bytes;
    size_t length;
    int64_t timeout;
    int64_t deadline;
    istle_status status = ISTLE_OK;
    if (istle_get_string(context, arguments[0], &bytes, &length) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &timeout) != ISTLE_OK ||
        istle_get_integer(context, arguments[2], &deadline) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    char *path = take_path(context, action, bytes, length, &status, result);
    if (path == NULL) {
        return status;
    }
    int descriptor = path_connect(path);
    int failure = errno;
    if (descriptor >= 0) {
        const struct endpoint peer = {.kind = ENDPOINT_PATH, .host = path};
        *result = create_connection(context, descriptor, peer, timeout);
        return ISTLE_OK;
    }
    if (networking_should_wait(failure)) {
        /* On Linux, the listener has no room, and the system does not say when that ends. */
        istle_wait wait = {.descriptor = -1};
        if (networking_limit_wait(timeout, &deadline, &wait)) {
            if (wait.timeout == 0 || wait.timeout > RETRY_DELAY) {
                wait.timeout = RETRY_DELAY;
            }
            const istle_value next[] = {arguments[0], arguments[1],
                                        istle_integer(context, deadline)};
            istle_free(path);
            return istle_pause(context, &wait, try_path, count, next);
        }
        failure = ETIMEDOUT;
    }
    status = fail_path(context, action, "connect-failed", path, failure, result);
    istle_free(path);
    return status;
}

static istle_status connect_unix(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    static const char function[] = "networking/connect-unix";
    const char *path;
    size_t length;
    int64_t timeout = 0;
    if (count < 1 || count > 2) {
        return fault_with(context, function, "expected a path and, optionally, a limit of time");
    }
    if (istle_get_string(context, arguments[0], &path, &length) != ISTLE_OK ||
        (count == 2 && istle_get_integer(context, arguments[1], &timeout) != ISTLE_OK)) {
        return networking_fault_in(context, function);
    }
    if (count == 2 && timeout <= 0) {
        return fault_with(context, function, "expected a limit of at least 1 millisecond");
    }
    const istle_value next[] = {arguments[0], istle_integer(context, timeout),
                                istle_integer(context, 0)};
    return try_path(context, 3, next, result);
}

/* Reads one option of networking/listen-unix. */
static istle_status read_option(istle_context *context, istle_value key, istle_value value,
                                int64_t *timeout, mode_t *permissions) {
    static const char function[] = "networking/listen-unix";
    const char *name = "";
    const char *access = "";
    if (istle_type_of(key) == ISTLE_KEYWORD && istle_get_keyword(context, key, &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (strcmp(name, "limit") == 0) {
        if (istle_get_integer(context, value, timeout) != ISTLE_OK) {
            return networking_fault_in(context, function);
        }
        return *timeout > 0
                   ? ISTLE_OK
                   : fault_with(context, function, "expected a limit of at least 1 millisecond");
    }
    if (strcmp(name, "access") != 0) {
        return fault_with(context, function, "expected only the options :limit and :access");
    }
    if (istle_type_of(value) == ISTLE_KEYWORD &&
        istle_get_keyword(context, value, &access) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (strcmp(access, "owner") == 0) {
        *permissions = 0600;
    } else if (strcmp(access, "group") == 0) {
        *permissions = 0660;
    } else if (strcmp(access, "everyone") == 0) {
        *permissions = 0666;
    } else {
        return fault_with(context, function,
                          "expected the option :access to be :owner, :group or :everyone");
    }
    return ISTLE_OK;
}

static istle_status listen_unix(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    static const char function[] = "networking/listen-unix";
    static const char action[] = "listen on";
    const char *bytes;
    size_t length;
    int64_t timeout = 0;
    mode_t permissions = 0600;
    istle_status status = ISTLE_OK;
    if (count < 1 || count > 2) {
        return fault_with(context, function, "expected a path and, optionally, options");
    }
    if (istle_get_string(context, arguments[0], &bytes, &length) != ISTLE_OK) {
        return networking_fault_in(context, function);
    }
    if (count == 2) {
        size_t pair_count;
        istle_value *pairs;
        if (istle_get_pairs(context, arguments[1], &pair_count, &pairs) != ISTLE_OK) {
            return networking_fault_in(context, function);
        }
        for (size_t i = 0; i < pair_count && status == ISTLE_OK; i++) {
            status = read_option(context, pairs[2 * i], pairs[2 * i + 1], &timeout, &permissions);
        }
        istle_free(pairs);
        if (status != ISTLE_OK) {
            return status;
        }
    }
    char *path = take_path(context, action, bytes, length, &status, result);
    if (path == NULL) {
        return status;
    }
    struct path_file file;
    int descriptor = path_listen(path, permissions, &file);
    if (descriptor < 0) {
        status = fail_path(context, action, "listen-failed", path, errno, result);
        istle_free(path);
        return status;
    }
    struct listener *listener = istle_allocate(sizeof *listener);
    *listener = (struct listener){.descriptor = descriptor,
                                  .local = {.kind = ENDPOINT_PATH, .host = path},
                                  .file = file,
                                  .timeout = timeout};
    *result = istle_resource(context, &listener_type, listener);
    return ISTLE_OK;
}

istle_init istle_networking_init;

istle_status istle_networking_init(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
        const char *documentation;
    } functions[] = {
        {"connect", connect_to,
         "`(networking/connect host port limit)`: connects to a server, and gives the connection, "
         "a stream. "
         "The limit, in milliseconds, is optional."},
        {"listen", listen_on,
         "`(networking/listen host port limit)`: starts to receive connections at an address of "
         "this machine, "
         "and gives a listener. The limit is optional."},
        {"accept", accept_connection,
         "`(networking/accept listener)`: pauses until the next connection, and gives it, or `nil` "
         "once the "
         "listener is closed."},
        {"listening-port", listening_port,
         "`(networking/listening-port listener)`: the port where a listener receives connections, "
         "or a "
         "datagram socket its datagrams."},
        {"remote-address", remote_address,
         "`(networking/remote-address connection)`: a table with the `:address` and the `:port` of "
         "the other "
         "side, or with its `:path`, if it has one, over a Unix socket."},
        {"close-writing", close_writing,
         "`(networking/close-writing connection)`: ends the writing side of a connection, and "
         "gives `nil`. "
         "Reading goes on."},
        {"connect-unix", connect_unix,
         "`(networking/connect-unix path limit)`: connects to a server of this machine over a Unix "
         "socket, "
         "and gives the connection, a stream. The limit, in milliseconds, is optional."},
        {"listen-unix", listen_unix,
         "`(networking/listen-unix path options)`: starts to receive connections at a path, and "
         "gives a "
         "listener, which deletes the file when it closes. The options are optional: `:limit`, and "
         "`:access`, which is `:owner`, `:group` or `:everyone`."},
        {"open-datagram-socket", open_datagram_socket,
         "`(networking/open-datagram-socket host port)`: a socket that receives datagrams at an "
         "address of "
         "this machine, over UDP, and sends them to any other. The port 0 takes one that is free."},
        {"connect-datagram-socket", connect_datagram_socket,
         "`(networking/connect-datagram-socket host port)`: a socket that sends datagrams to one "
         "address, "
         "over UDP, and receives only those that come from it."},
        {"send-datagram", datagram_send,
         "`(networking/send-datagram socket bytes host port)`: sends a buffer as one datagram, and "
         "gives "
         "`nil`. The host is an address as numbers. A connected socket takes no host and no "
         "port."},
        {"receive-datagram", datagram_receive,
         "`(networking/receive-datagram socket limit)`: pauses until the next datagram, and gives "
         "a table "
         "with its `:bytes` and the `:address` and `:port` of the sender, or `nil` once the socket "
         "is closed. The limit, in milliseconds, is optional."},
        {"host-addresses", host_addresses,
         "`(networking/host-addresses host)`: a vector with the addresses of a host, as numbers."},
    };
    if (istle_library_declare(context, "networking", ISTLE_ABI_VERSION) != ISTLE_OK) {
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
