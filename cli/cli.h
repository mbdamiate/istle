#ifndef CLI_H
#define CLI_H

#include "istle.h"

/* What the files of the istle executable share. */

enum { EXIT_USAGE = 2 };

/* Returns the whole file, or NULL with errno set. The caller frees it with free. */
char *cli_read_file(const char *path, size_t *length);

/*
 * Creates a context with the bundled plugins, then one more. If a plugin faults, *status says so
 * and the context holds the message. Returns NULL when the system gives no random bytes, after
 * saying so.
 */
istle_context *cli_create_context(istle_init *last_plugin, istle_status *status);

/* istle test: runs the tests of these files (ADR-042), and returns the exit status. */
int cli_run_tests(size_t count, char **paths);

#endif
