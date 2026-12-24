#ifndef ISTLE_TERMINAL_KEYS_H
#define ISTLE_TERMINAL_KEYS_H

#include <stdbool.h>
#include <stddef.h>

/* A key as a terminal sends it. */
struct key {
    const char *name; /* such as "up", or NULL when it is a character */
    char text[5];     /* the character, in UTF-8 */
    bool control;
    bool alt;
    bool shift;
};

enum { LONGEST_KEY = 32 }; /* in bytes; a longer sequence is none that a key sends */

/*
 * Reads a key from the start of the bytes, which are at least one, and gives how many it took, or 0
 * if more of them could change what it is. When no more will come, final is true and it always
 * takes some. *known tells whether they were a key: others, such as a sequence that no key sends,
 * are to be skipped.
 */
size_t key_read(const char *bytes, size_t length, bool final, struct key *key, bool *known);

#endif
