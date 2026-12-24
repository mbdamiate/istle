#ifndef WEBSOCKETS_CONNECTION_H
#define WEBSOCKETS_CONNECTION_H

#include "istle.h"

/*
 * A conversation of WebSocket (RFC 6455) over a stream, after the handshake: its frames, its
 * messages and its end (ADR-065). Not part of the public API.
 */

/*
 * (create-websocket stream server limit protocol): a websocket that takes over the stream. The
 * limit is the most bytes of a message, and the protocol a string or nil.
 */
istle_function websockets_create;

/* The functions of the library with these names, as Istle Reference describes them. */
istle_function websockets_send;
istle_function websockets_receive;
istle_function websockets_close;
istle_function websockets_protocol;

/* Fills in bytes that nobody can predict, or faults. */
istle_status websockets_fill_random(istle_context *context, void *bytes, size_t length);

#endif
