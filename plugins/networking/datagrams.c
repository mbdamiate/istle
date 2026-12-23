#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and so does macOS */

#include "datagrams.h"

#include <errno.h>
#include <netinet/in.h>
#include <string.h>
#include <unistd.h>

enum {
    LARGEST_IPV4 = 65507, /* what a datagram holds, by the fields of its headers */
    LARGEST_IPV6 = 65527,
    RETRY_DELAY = 1 /* in milliseconds */
};

struct datagram_socket {
    int descriptor;           /* -1 once closed */
    struct endpoint endpoint; /* as the program named it, for the errors */
    int family;               /* of the addresses that the socket takes */
    int port;                 /* of this side */
    size_t largest;           /* what fits, when it is connected, or 0 when it is not */
};

/* --- Sockets --- */

static int open_socket(int family) {
    const int wanted = 65535;
    const int off = 0;
    int descriptor = socket(family, SOCK_DGRAM, 0);
    if (descriptor < 0) {
        return -1;
    }
    if (!networking_prepare(descriptor)) {
        return networking_give_up(descriptor);
    }
    /* macOS takes only 9216 bytes in a datagram unless there is room for more. */
    int room = 0;
    socklen_t size = sizeof room;
    if (getsockopt(descriptor, SOL_SOCKET, SO_SNDBUF, &room, &size) == 0 && room < wanted) {
        setsockopt(descriptor, SOL_SOCKET, SO_SNDBUF, &wanted, sizeof wanted);
    }
    if (family == AF_INET6) { /* "::" stands for IPv4 too, as for listeners */
        setsockopt(descriptor, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off);
    }
    return descriptor;
}

/* SO_REUSEADDR is left alone: with it, Linux lets two sockets take the same port. */
int datagram_open(const struct addrinfo *address) {
    int descriptor = open_socket(address->ai_family);
    if (descriptor >= 0 && bind(descriptor, address->ai_addr, address->ai_addrlen) != 0) {
        return networking_give_up(descriptor);
    }
    return descriptor;
}

int datagram_connect(const struct addrinfo *address) {
    int descriptor = open_socket(address->ai_family);
    if (descriptor >= 0 && connect(descriptor, address->ai_addr, address->ai_addrlen) != 0) {
        return networking_give_up(descriptor);
    }
    return descriptor;
}

/* Whether the address is one of IPv4 as a socket of IPv6 writes it. */
static bool is_mapped(const struct sockaddr_storage *address) {
    return address->ss_family == AF_INET6 &&
           IN6_IS_ADDR_V4MAPPED(&((const struct sockaddr_in6 *)address)->sin6_addr);
}

static size_t largest_for(const struct sockaddr_storage *address) {
    return address->ss_family == AF_INET || is_mapped(address) ? LARGEST_IPV4 : LARGEST_IPV6;
}

/* Turns an address of IPv4 into the form that a socket of IPv6 takes, and gives its size. */
static socklen_t map_address(struct sockaddr_storage *address) {
    const struct sockaddr_in plain = *(const struct sockaddr_in *)address;
    struct sockaddr_in6 mapped = {.sin6_family = AF_INET6, .sin6_port = plain.sin_port};
    mapped.sin6_addr.s6_addr[10] = 0xff;
    mapped.sin6_addr.s6_addr[11] = 0xff;
    memcpy(&mapped.sin6_addr.s6_addr[12], &plain.sin_addr, sizeof plain.sin_addr);
    memcpy(address, &mapped, sizeof mapped);
    return sizeof mapped;
}

/* The opposite, so that programs see the same address whatever the socket. */
static socklen_t unmap_address(struct sockaddr_storage *address) {
    const struct sockaddr_in6 mapped = *(const struct sockaddr_in6 *)address;
    struct sockaddr_in plain = {.sin_family = AF_INET, .sin_port = mapped.sin6_port};
    memcpy(&plain.sin_addr, &mapped.sin6_addr.s6_addr[12], sizeof plain.sin_addr);
    memcpy(address, &plain, sizeof plain);
    return sizeof plain;
}

/* --- The resource --- */

/* Whoever waits for a datagram tries again, and finds out that there will be none. */
static istle_status close_socket(istle_context *context, void *data, istle_stream_answer *answer) {
    struct datagram_socket *socket = data;
    istle_status status = istle_wake(context, socket->descriptor);
    int outcome = close(socket->descriptor);
    int failure = errno;
    socket->descriptor = -1;
    if (status == ISTLE_OK && outcome != 0 && failure != EINTR) {
        answer->state = ISTLE_STREAM_ERROR;
        return networking_error(context, "close-failed", "close the datagram socket of",
                                &socket->endpoint, strerror(failure), &answer->error);
    }
    return status;
}

static void release_socket(void *data) {
    struct datagram_socket *socket = data;
    if (socket->descriptor >= 0) {
        close(socket->descriptor);
    }
    istle_free(socket->endpoint.host);
    istle_free(socket);
}

/* A stream that can only be closed, as a listener is. */
static const istle_stream_operations socket_operations = {.close = close_socket};
static const istle_resource_type socket_type = {
    .name = "datagram-socket", .release = release_socket, .stream = &socket_operations};

istle_value datagram_create(istle_context *context, int descriptor, struct endpoint endpoint,
                            int64_t timeout) {
    (void)timeout;
    struct datagram_socket *socket = istle_allocate(sizeof *socket);
    *socket =
        (struct datagram_socket){.descriptor = descriptor, .endpoint = endpoint, .family = AF_INET};
    struct sockaddr_storage address;
    socklen_t size = sizeof address;
    struct endpoint local;
    if (getsockname(descriptor, (struct sockaddr *)&address, &size) == 0 &&
        networking_describe(&address, size, &local)) {
        socket->family = address.ss_family;
        socket->port = local.port;
        istle_free(local.host);
    }
    size = sizeof address;
    if (getpeername(descriptor, (struct sockaddr *)&address, &size) == 0) {
        socket->largest = largest_for(&address);
    } else {
        socket->endpoint.port = socket->port; /* which the system may have chosen */
    }
    return istle_resource(context, &socket_type, socket);
}

int datagram_port(istle_context *context, istle_value value) {
    void *data;
    if (istle_get_resource(context, value, &socket_type, &data) != ISTLE_OK) {
        return -1;
    }
    return ((const struct datagram_socket *)data)->port;
}

/* --- Sending --- */

/*
 * Reads an address written as numbers, in the form that the socket takes. Names are left to
 * networking/host-addresses, because looking one up for each datagram would take a thread every
 * time. Gives why it cannot be used, or NULL.
 */
static const char *read_address(const struct datagram_socket *socket, const char *host,
                                size_t length, int port, struct sockaddr_storage *address,
                                socklen_t *size) {
    static const char not_numbers[] = "expected an address as numbers";
    const struct addrinfo hints = {
        .ai_family = AF_UNSPEC, .ai_socktype = SOCK_DGRAM, .ai_flags = AI_NUMERICHOST};
    struct addrinfo *found = NULL;
    if (length == 0 || strlen(host) != length || getaddrinfo(host, NULL, &hints, &found) != 0) {
        return not_numbers;
    }
    memcpy(address, found->ai_addr, found->ai_addrlen);
    *size = found->ai_addrlen;
    freeaddrinfo(found);
    if (address->ss_family == AF_INET) {
        ((struct sockaddr_in *)address)->sin_port = htons((uint16_t)port);
        if (socket->family == AF_INET6) {
            *size = map_address(address);
        }
        return NULL;
    }
    ((struct sockaddr_in6 *)address)->sin6_port = htons((uint16_t)port);
    return socket->family == AF_INET6 ? NULL : "the socket only takes addresses of IPv4";
}

static istle_status answer_send(istle_context *context, ssize_t sent, int failure,
                                const struct endpoint *target, istle_value *result) {
    static const char action[] = "send a datagram to";
    if (sent >= 0) {
        return ISTLE_OK;
    }
    if (failure == EMSGSIZE) {
        return networking_error(context, "too-large", action, target, strerror(failure), result);
    }
    return networking_error(context, networking_error_kind(failure, "send-failed"), action, target,
                            strerror(failure), result);
}

istle_status datagram_send(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    static const char function[] = "networking/send-datagram";
    void *data;
    const char *bytes;
    const char *host;
    size_t length;
    size_t host_length;
    int64_t port;
    if (count != 2 && count != 4) {
        return istle_fault(context,
                           "networking/send-datagram: expected a datagram socket, a buffer and, "
                           "unless it is connected, a host and a port");
    }
    if (istle_get_resource(context, arguments[0], &socket_type, &data) != ISTLE_OK ||
        istle_get_buffer(context, arguments[1], &bytes, &length) != ISTLE_OK ||
        (count == 4 && (istle_get_string(context, arguments[2], &host, &host_length) != ISTLE_OK ||
                        istle_get_integer(context, arguments[3], &port) != ISTLE_OK))) {
        return networking_fault_in(context, function);
    }
    const struct datagram_socket *socket = data;
    bool connected = socket->largest > 0;
    if (connected && count == 4) {
        return istle_fault(
            context, "networking/send-datagram: a connected socket takes no host and no port");
    }
    if (!connected && count == 2) {
        return istle_fault(
            context,
            "networking/send-datagram: a socket that is not connected needs a host and a port");
    }
    if (count == 4 && (port < 1 || port > 65535)) {
        return istle_fault(context, "networking/send-datagram: expected a port from 1 to 65535");
    }
    if (socket->descriptor < 0) {
        return istle_fault(context, "networking/send-datagram: the socket is closed");
    }
    struct endpoint target = socket->endpoint;
    struct sockaddr_storage address;
    socklen_t size = 0;
    size_t largest = socket->largest;
    if (!connected) {
        const char *problem = read_address(socket, host, host_length, (int)port, &address, &size);
        target = (struct endpoint){.host = istle_allocate(host_length + 1), .port = (int)port};
        memcpy(target.host, host, host_length + 1);
        if (problem != NULL) {
            istle_status status = networking_error(context, "invalid-address", "send a datagram to",
                                                   &target, problem, result);
            istle_free(target.host);
            return status;
        }
        largest = largest_for(&address);
    }
    ssize_t sent = -1;
    int failure = EMSGSIZE; /* macOS accepts some that are too large, and loses them */
    if (length <= largest) {
        sent = sendto(socket->descriptor, bytes, length, SEND_FLAGS,
                      connected ? NULL : (const struct sockaddr *)&address, size);
        failure = errno;
    }
    istle_status status;
    if (sent < 0 && networking_should_wait(failure)) {
        const istle_wait wait = {.descriptor = socket->descriptor, .writing = true};
        status = istle_pause(context, &wait, datagram_send, count, arguments);
    } else if (sent < 0 && failure == ENOBUFS) {
        /* The queue of the network is full, and the system does not say when that ends. */
        const istle_wait wait = {.descriptor = -1, .timeout = RETRY_DELAY};
        status = istle_pause(context, &wait, datagram_send, count, arguments);
    } else {
        status = answer_send(context, sent, failure, &target, result);
    }
    if (!connected) {
        istle_free(target.host);
    }
    return status;
}

/* --- Receiving --- */

static istle_status create_datagram(istle_context *context, const char *bytes, size_t length,
                                    struct sockaddr_storage *address, socklen_t size,
                                    istle_value *result) {
    struct endpoint sender;
    istle_value pair[2];
    if (is_mapped(address)) {
        size = unmap_address(address);
    }
    if (!networking_describe(address, size, &sender)) {
        return istle_fault(context, "networking/receive-datagram: the system gave no address");
    }
    istle_status status = istle_keyword(context, "bytes", &pair[0]);
    if (status == ISTLE_OK) {
        pair[1] = istle_buffer(context, bytes, length);
        status = networking_address_table(context, &sender, 1, pair, result);
    }
    istle_free(sender.host);
    return status;
}

/* The arguments are the socket, the limit, or 0 for none, and the deadline of the wait. */
static istle_status receive(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    void *data;
    int64_t limit;
    int64_t deadline;
    if (istle_get_resource(context, arguments[0], &socket_type, &data) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &limit) != ISTLE_OK ||
        istle_get_integer(context, arguments[2], &deadline) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct datagram_socket *socket = data;
    if (socket->descriptor < 0) {
        return ISTLE_OK;
    }
    char bytes[65536]; /* more than any datagram, so none is ever cut */
    struct sockaddr_storage address;
    socklen_t size = sizeof address;
    ssize_t length =
        recvfrom(socket->descriptor, bytes, sizeof bytes, 0, (struct sockaddr *)&address, &size);
    int failure = errno;
    if (length >= 0) {
        return create_datagram(context, bytes, (size_t)length, &address, size, result);
    }
    if (networking_should_wait(failure)) {
        istle_wait wait = {.descriptor = socket->descriptor};
        if (limit >= 0 && networking_limit_wait(limit, &deadline, &wait)) {
            const istle_value next[] = {arguments[0], arguments[1],
                                        istle_integer(context, deadline)};
            return istle_pause(context, &wait, receive, count, next);
        }
        failure = ETIMEDOUT;
    }
    return networking_error(context, networking_error_kind(failure, "receive-failed"),
                            "receive a datagram on", &socket->endpoint, strerror(failure), result);
}

istle_status datagram_receive(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    static const char function[] = "networking/receive-datagram";
    void *data;
    int64_t limit = 0;
    if (count < 1 || count > 2) {
        return istle_fault(
            context, "networking/receive-datagram: expected a datagram socket and, optionally, "
                     "a limit of time");
    }
    if (istle_get_resource(context, arguments[0], &socket_type, &data) != ISTLE_OK ||
        (count == 2 && istle_get_integer(context, arguments[1], &limit) != ISTLE_OK)) {
        return networking_fault_in(context, function);
    }
    if (limit < 0) {
        return istle_fault(context,
                           "networking/receive-datagram: expected a limit that is not negative");
    }
    /* A limit of 0 only tries, without pausing, which is -1 from here on. */
    const istle_value next[] = {arguments[0],
                                istle_integer(context, count == 2 && limit == 0 ? -1 : limit),
                                istle_integer(context, 0)};
    return receive(context, 3, next, result);
}
