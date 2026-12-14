#ifndef ISTLE_NETWORKING_LOOKUP_H
#define ISTLE_NETWORKING_LOOKUP_H

#include <netdb.h>
#include <stdbool.h>

/*
 * Finds the addresses of a host without holding back the caller. The operating system only offers
 * a function that blocks, so each name is looked up in a thread of its own.
 */

struct lookup;

/*
 * Starts looking a host up. The addresses have the port, which is a number, and are for TCP. Gives
 * NULL with errno set if it cannot start.
 */
struct lookup *lookup_start(const char *host, int port);

/* Whether it has ended. An address given as numbers does at once. */
bool lookup_has_ended(const struct lookup *lookup);

/* A descriptor that is ready for reading once the lookup has ended. */
int lookup_descriptor(const struct lookup *lookup);

/*
 * Gives the addresses, which the caller frees with freeaddrinfo. Only for a lookup that has ended,
 * and once. If it failed, gives NULL and says why, as getaddrinfo does, with errno set if that is
 * EAI_SYSTEM.
 */
struct addrinfo *lookup_take(struct lookup *lookup, int *failure);

/* Frees a lookup, ended or not. A thread that has not ended goes on until the system gives up. */
void lookup_release(struct lookup *lookup);

#endif
