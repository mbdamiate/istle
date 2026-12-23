#ifndef ISTLE_HTTP_CONNECTIONS_H
#define ISTLE_HTTP_CONNECTIONS_H

#include "istle.h"

/* Connections of a client that wait to be used again, which a program holds as a value (ADR-076).
 */

/*
 * (create-connections idle-limit count-limit): keeps at most this many connections, each for at
 * most this many milliseconds. It is a stream that can only be closed.
 */
istle_function http_create_connections;

/*
 * (take-connection connections key): one kept under the key, a string, that is still open, or nil.
 * Closes those that have waited for too long, and those whose server closed them.
 */
istle_function http_take_connection;

/*
 * (read-first connection limit): the first bytes of the answer over a connection that was taken, or
 * nil when it ended without any. The limit is that of the connection, in milliseconds, or nil.
 */
istle_function http_read_first;

/*
 * Keeps the connection under the key, a string, unless the program closed the connections. *kept
 * tells which.
 */
istle_status http_keep_connection(istle_context *context, istle_value connections, istle_value key,
                                  istle_value connection, bool *kept);

#endif
