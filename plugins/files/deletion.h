#ifndef ISTLE_FILES_DELETION_H
#define ISTLE_FILES_DELETION_H

#include <stdbool.h>

/*
 * The deletion of a directory with everything inside, one entry at a time (ADR-080). It never
 * follows a symbolic link, also when other programs change the tree meanwhile, and keeps at most
 * three descriptors open, whatever the depth.
 */
struct deletion;

/* Whether the path can be that of a tree: it is not empty or /, nor ends in . or .. */
bool deletion_allows(const char *path);

/* Starts at a path that is allowed, and deletes nothing yet. */
struct deletion *deletion_start(const char *path);

/* Deletes an entry, or goes into or out of a directory. Gives false once it ended or failed. */
bool deletion_step(struct deletion *deletion);

/* Gives 0 or errno. ENOTDIR is only about the path that the deletion started at. */
int deletion_failure(const struct deletion *deletion);

/* After a failure, in words. */
const char *deletion_reason(const struct deletion *deletion);

/* After a failure, the path of the entry that could not be deleted. It may not be UTF-8. */
const char *deletion_failed_path(const struct deletion *deletion);

void deletion_release(struct deletion *deletion);

#endif
