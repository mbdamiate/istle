#ifndef ISTLE_HTTP_MULTIPART_H
#define ISTLE_HTTP_MULTIPART_H

#include "istle.h"

/* The parts of a body of multipart/form-data, one after the other as they arrive (ADR-076). */

/*
 * (open-parts source boundary limit): the parts of a stream or of a buffer. The limit is the most
 * bytes of each one, or nil.
 */
istle_function http_open_parts;

/*
 * (next-part parts): skips what is left of the part before, and gives a vector with the bytes of
 * the headers of the next one and a stream with its body, or nil when there are no more. That
 * stream is to be closed before the next call. What is not valid gives an error.
 */
istle_function http_next_part;

/*
 * (parse-parameters text): what a header such as content-disposition says, as a vector of its first
 * word, in lower case, and a table of its parameters, whose names are in lower case. Gives nil when
 * it is malformed or a parameter repeats.
 */
istle_function http_parse_parameters;

/* (random-boundary): a boundary that nobody can guess, so that no part can have it on purpose. */
istle_function http_random_boundary;

#endif
