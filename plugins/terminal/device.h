#ifndef ISTLE_TERMINAL_DEVICE_H
#define ISTLE_TERMINAL_DEVICE_H

#include <stdbool.h>
#include <stddef.h>

/*
 * The terminal of the process, its standard input and output, taken and given back. Only one can
 * have it at a time, whatever the context, and it is given back when the process ends too, unless
 * nothing can run then.
 */

struct device {
    int queue;   /* can be read when there is a key, a new size or the terminal was given back */
    int wake[2]; /* a pipe that signals write to */
};

enum take_outcome { DEVICE_TAKEN, DEVICE_IN_USE, DEVICE_NO_TERMINAL, DEVICE_FAILED };

/* Whether standard output is a terminal that understands sequences. */
bool device_shows_styles(void);

/* The size of the terminal of standard output, or false if there is none or it does not say. */
bool device_size(size_t *columns, size_t *rows);

/*
 * Takes the terminal, all of its screen or only its keys. With interrupt, Ctrl-C and Ctrl-Z do what
 * they always do, and otherwise they are keys. errno says why it failed.
 */
enum take_outcome device_take(struct device *device, bool screen, bool interrupt);

/* Leaves the terminal as it was before. Whoever waits for the queue wakes up. */
void device_give_back(struct device *device);

/* Closes what is left, once the terminal was given back and nobody waits. */
void device_close(struct device *device);

/* Whether the size may have changed since the last call. Also empties the pipe. */
bool device_was_resized(struct device *device);

/* Whether what the screen shows is not known anymore, since the last call. */
bool device_was_lost(void);

#endif
