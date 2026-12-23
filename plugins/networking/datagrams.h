#ifndef ISTLE_NETWORKING_DATAGRAMS_H
#define ISTLE_NETWORKING_DATAGRAMS_H

#include "istle.h"
#include "sockets.h"

/* Datagram sockets, over UDP (ADR-072). They are no streams, but close works on them. */

/* A socket that receives at an address of this machine, or -1 with errno set. */
int datagram_open(const struct addrinfo *address);

/* A socket that only talks to one address, or -1 with errno set. */
int datagram_connect(const struct addrinfo *address);

/* Takes over the descriptor and the host, which name the socket in errors. */
istle_value datagram_create(istle_context *context, int descriptor, struct endpoint endpoint,
                            int64_t timeout);

/* The port of this side, or -1 if the value is not a datagram socket. */
int datagram_port(istle_context *context, istle_value value);

/* networking/send-datagram and networking/receive-datagram */
istle_function datagram_send;
istle_function datagram_receive;

#endif
