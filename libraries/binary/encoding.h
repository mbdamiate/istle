#ifndef ISTLE_BINARY_ENCODING_H
#define ISTLE_BINARY_ENCODING_H

#include <stddef.h>

/* Bytes written as text, in hexadecimal and in the two alphabets of base64 of RFC 4648 (ADR-057).
 */

typedef enum { ENCODING_HEXADECIMAL, ENCODING_BASE64, ENCODING_BASE64_URL } encoding;

/* How many characters stand for as many bytes, which are at most a third of SIZE_MAX. */
size_t encoding_text_length(encoding encoding, size_t length);

/* Writes the text, whose length encoding_text_length gives. */
void encoding_write(encoding encoding, const unsigned char *bytes, size_t length, char *text);

/*
 * Reads a text into bytes, which have room for as many as its characters. Gives NULL and the count
 * of bytes, or else what is wrong with the text and where.
 */
const char *encoding_read(encoding encoding, const char *text, size_t length, unsigned char *bytes,
                          size_t *count, size_t *position);

#endif
