#ifndef ISTLE_BINARY_CHECKSUM_H
#define ISTLE_BINARY_CHECKSUM_H

#include <stddef.h>
#include <stdint.h>

/* The CRC-32C of the bytes, going on from the one of the bytes before them, or from 0. */
uint32_t binary_checksum(const char *bytes, size_t length, uint32_t previous);

#endif
