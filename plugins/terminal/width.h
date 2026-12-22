#ifndef ISTLE_TERMINAL_WIDTH_H
#define ISTLE_TERMINAL_WIDTH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The columns that a character takes in a terminal: 0, 1 or 2. A control character takes none. */
size_t width_of(uint32_t character);

/* Whether a terminal would obey the character instead of showing it. */
bool is_control(uint32_t character);

/* The bytes of the character that starts with this one, in valid UTF-8. */
size_t character_size(char byte);

/* The character in these bytes, which are valid UTF-8. */
uint32_t character_at(const char *bytes, size_t size);

#endif
