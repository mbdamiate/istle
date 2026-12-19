#ifndef ISTLE_FILES_SYNC_H
#define ISTLE_FILES_SYNC_H

#include <stdbool.h>

/*
 * A trip to the disk: waits, in a thread of its own, until what was written to a descriptor is
 * there (ADR-037).
 */
struct sync;

/* Takes over the descriptor, even on failure, which gives NULL with errno set. */
struct sync *sync_start(int descriptor);

/* The descriptor that becomes ready to read once the trip ended. */
int sync_descriptor(const struct sync *sync);

bool sync_has_ended(const struct sync *sync);

/* Gives 0 or the reason why it failed, as errno. Only for a trip that ended. */
int sync_failure(const struct sync *sync);

/* The trip goes on if it has not ended, and nobody learns how it does. */
void sync_release(struct sync *sync);

#endif
