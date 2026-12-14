/*
 * Builds linenoise, kept unchanged in linenoise/, with the allocator of the core in place of the
 * one in the C library. The version is recorded in docs/tech-stack.md.
 */

#define _DEFAULT_SOURCE /* glibc hides the terminal functions from -std=c11 */

#include "istle.h"

/* Everything linenoise includes comes first, so that the macros below reach only its own code. */
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>

static char *duplicate(const char *text) {
    size_t size = strlen(text) + 1;
    return memcpy(istle_allocate(size), text, size);
}

#undef strdup /* a macro in some C libraries */
#define malloc istle_allocate
#define realloc istle_reallocate
#define free istle_free
#define strdup duplicate

#include "linenoise/linenoise.c"
