#ifndef COMPRESSION_CODEC_H
#define COMPRESSION_CODEC_H

#include "istle.h"

/*
 * Compressing or decompressing in pieces, with zlib for gzip and with zstd. The other file of the
 * library only knows this interface.
 */

enum format { FORMAT_GZIP, FORMAT_ZSTD };

struct codec;

/* What a call reads and writes, whose start moves on as it does. */
struct piece {
    const char *input;
    size_t input_length;
    char *output;
    size_t output_capacity;
};

/* The name of the format, as in the keywords of programs. */
const char *codec_format_name(enum format format);

int codec_usual_level(enum format format);
int codec_highest_level(enum format format);

/*
 * Each gives a new codec, or NULL with a fault in the context. The size is that of the whole input,
 * when it is known, or -1. The memory of zlib or zstd is asked of the limit of the context.
 */
struct codec *codec_compressor(istle_context *context, enum format format, int level, int64_t size);
struct codec *codec_decompressor(istle_context *context, enum format format);

/* Uses no context, so that the release function of a resource can call it. Ignores NULL. */
void codec_free(struct codec *codec);

/*
 * Compresses until the input is over or the output is full. When finishing, *done says whether the
 * end of the data was written too, after which the codec is over.
 */
istle_status codec_compress(istle_context *context, struct codec *codec, struct piece *piece,
                            bool finishing, bool *done);

/*
 * Decompresses until the input is over or the output is full, through as many members as there are.
 * *problem is set to what is wrong with the data, valid until the next call, or stays NULL.
 */
istle_status codec_decompress(istle_context *context, struct codec *codec, struct piece *piece,
                              const char **problem);

/* Whether decompressing can give more without more input. */
bool codec_has_more(const struct codec *codec);

/* Whether the input can end here: after a whole member, and not before the first. */
bool codec_can_end(const struct codec *codec);

#endif
