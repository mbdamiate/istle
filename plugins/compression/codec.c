#define ZLIB_CONST
#define ZSTD_STATIC_LINKING_ONLY /* the functions that take an allocator (ADR-064) */

#include "codec.h"

#include <limits.h>
#include <stdio.h>
#include <zlib.h>
#include <zstd.h>
#include <zstd_errors.h>

#if ZLIB_VERNUM < 0x12b0
#error "the compression plugin needs zlib 1.2.11 or later"
#endif
#if ZSTD_VERSION_NUMBER < 10400
#error "the compression plugin needs zstd 1.4.0 or later"
#endif

enum {
    GZIP_WINDOW = 15 + 16, /* the largest window, and the gzip format instead of that of zlib */
    GZIP_MEMORY = 8,       /* the usual one of zlib */
    GZIP_UNIX = 3          /* the system in the header, the same on all of them */
};

struct codec {
    enum format format;
    bool compressing;
    bool inside;  /* a member has started and not ended */
    bool ended;   /* at least one member has ended */
    bool full;    /* the last call filled its output, so there may be more */
    bool refused; /* an allocation went beyond the limit of memory, with a fault in the context */
    istle_context *context; /* of the call in progress, for the allocator */
    z_stream gzip;
    gz_header header;
    ZSTD_CCtx *compressor;
    ZSTD_DCtx *decompressor;
};

const char *codec_format_name(enum format format) {
    return format == FORMAT_GZIP ? "gzip" : "zstd";
}

int codec_usual_level(enum format format) { return format == FORMAT_GZIP ? 6 : 3; }

int codec_highest_level(enum format format) { return format == FORMAT_GZIP ? 9 : 19; }

/* --- Memory --- */

/* The libraries take NULL well, and give an error that ends as the fault already in the context. */
static void *allocate(void *data, size_t size) {
    struct codec *codec = data;
    if (codec->refused || istle_limit_spend(codec->context, 0, size) != ISTLE_OK) {
        codec->refused = true;
        return NULL;
    }
    return istle_allocate(size);
}

static void release(void *data, void *memory) {
    (void)data;
    istle_free(memory);
}

static voidpf allocate_items(voidpf data, uInt count, uInt size) {
    return allocate(data, (size_t)count * size);
}

/* --- Starting and ending --- */

/* A failure that is not of the data. The limit of memory has its own message. */
static istle_status library_fault(istle_context *context, const struct codec *codec,
                                  const char *reason) {
    if (codec->refused) {
        return ISTLE_FAULT;
    }
    char message[200];
    snprintf(message, sizeof message, "%s failed: %s", codec_format_name(codec->format),
             reason == NULL ? "unknown reason" : reason);
    return istle_fault(context, message);
}

static struct codec *create(istle_context *context, enum format format, bool compressing) {
    struct codec *codec = istle_allocate(sizeof *codec);
    *codec = (struct codec){.format = format, .compressing = compressing, .context = context};
    codec->gzip.zalloc = allocate_items;
    codec->gzip.zfree = release;
    codec->gzip.opaque = codec;
    codec->header.os = GZIP_UNIX;
    return codec;
}

/* Gives the codec if it started, and otherwise frees it. */
static struct codec *started(istle_context *context, struct codec *codec, bool success) {
    if (success) {
        return codec;
    }
    library_fault(context, codec, "it cannot start");
    codec_free(codec);
    return NULL;
}

static bool set_zstd(ZSTD_CCtx *compressor, ZSTD_cParameter parameter, int value) {
    return !ZSTD_isError(ZSTD_CCtx_setParameter(compressor, parameter, value));
}

struct codec *codec_compressor(istle_context *context, enum format format, int level,
                               int64_t size) {
    struct codec *codec = create(context, format, true);
    if (format == FORMAT_GZIP) {
        return started(context, codec,
                       deflateInit2(&codec->gzip, level, Z_DEFLATED, GZIP_WINDOW, GZIP_MEMORY,
                                    Z_DEFAULT_STRATEGY) == Z_OK &&
                           deflateSetHeader(&codec->gzip, &codec->header) == Z_OK);
    }
    codec->compressor = ZSTD_createCCtx_advanced((ZSTD_customMem){allocate, release, codec});
    return started(context, codec,
                   codec->compressor != NULL &&
                       set_zstd(codec->compressor, ZSTD_c_compressionLevel, level) &&
                       set_zstd(codec->compressor, ZSTD_c_checksumFlag, 1) &&
                       (size < 0 || !ZSTD_isError(ZSTD_CCtx_setPledgedSrcSize(
                                        codec->compressor, (unsigned long long)size))));
}

struct codec *codec_decompressor(istle_context *context, enum format format) {
    struct codec *codec = create(context, format, false);
    if (format == FORMAT_GZIP) {
        return started(context, codec, inflateInit2(&codec->gzip, GZIP_WINDOW) == Z_OK);
    }
    /* It refuses by itself data that needs more than 128 MiB, as the command does. */
    codec->decompressor = ZSTD_createDCtx_advanced((ZSTD_customMem){allocate, release, codec});
    return started(context, codec, codec->decompressor != NULL);
}

void codec_free(struct codec *codec) {
    if (codec == NULL) {
        return;
    }
    if (codec->format == FORMAT_ZSTD) {
        ZSTD_freeCCtx(codec->compressor);
        ZSTD_freeDCtx(codec->decompressor);
    } else if (codec->compressing) {
        deflateEnd(&codec->gzip);
    } else {
        inflateEnd(&codec->gzip);
    }
    istle_free(codec);
}

/* --- Pieces --- */

static uInt part_of(size_t length) { return length < UINT_MAX ? (uInt)length : UINT_MAX; }

static void give_to_zlib(z_stream *stream, const struct piece *piece) {
    stream->next_in = (const Bytef *)piece->input;
    stream->avail_in = part_of(piece->input_length);
    stream->next_out = (Bytef *)piece->output;
    stream->avail_out = part_of(piece->output_capacity);
}

static void advance(struct piece *piece, size_t read, size_t written) {
    piece->input += read;
    piece->input_length -= read;
    piece->output += written;
    piece->output_capacity -= written;
}

static void take_from_zlib(const z_stream *stream, struct piece *piece) {
    advance(piece, (size_t)((const char *)stream->next_in - piece->input),
            (size_t)((char *)stream->next_out - piece->output));
}

istle_status codec_compress(istle_context *context, struct codec *codec, struct piece *piece,
                            bool finishing, bool *done) {
    codec->context = context;
    *done = false;
    while (piece->output_capacity > 0 && !*done && (finishing || piece->input_length > 0)) {
        if (codec->format == FORMAT_GZIP) {
            give_to_zlib(&codec->gzip, piece);
            int status = deflate(&codec->gzip, finishing ? Z_FINISH : Z_NO_FLUSH);
            take_from_zlib(&codec->gzip, piece);
            if (status != Z_OK && status != Z_STREAM_END && status != Z_BUF_ERROR) {
                return library_fault(context, codec, codec->gzip.msg);
            }
            *done = status == Z_STREAM_END;
        } else {
            ZSTD_inBuffer input = {piece->input, piece->input_length, 0};
            ZSTD_outBuffer output = {piece->output, piece->output_capacity, 0};
            size_t left = ZSTD_compressStream2(codec->compressor, &output, &input,
                                               finishing ? ZSTD_e_end : ZSTD_e_continue);
            if (ZSTD_isError(left)) {
                return library_fault(context, codec, ZSTD_getErrorName(left));
            }
            advance(piece, input.pos, output.pos);
            *done = finishing && left == 0;
        }
    }
    return ISTLE_OK;
}

static istle_status decompress_gzip(istle_context *context, struct codec *codec,
                                    struct piece *piece, const char **problem) {
    give_to_zlib(&codec->gzip, piece);
    int status = inflate(&codec->gzip, Z_NO_FLUSH);
    take_from_zlib(&codec->gzip, piece);
    switch (status) {
    case Z_OK:
    case Z_BUF_ERROR: /* it needs more input, or more room */
        return ISTLE_OK;
    case Z_STREAM_END:
        codec->inside = false;
        codec->ended = true;
        return inflateReset(&codec->gzip) == Z_OK ? ISTLE_OK
                                                  : library_fault(context, codec, codec->gzip.msg);
    case Z_DATA_ERROR:
        *problem = codec->gzip.msg == NULL ? "invalid data" : codec->gzip.msg;
        return ISTLE_OK;
    default:
        return library_fault(context, codec, codec->gzip.msg);
    }
}

/* Whether a frame of zstd can start so. The library may also read formats older than the first
 * stable one, which start otherwise, without the allocator. */
static bool starts_frame(char byte) {
    unsigned char first = (unsigned char)byte;
    return first == 0x28 || (first & 0xF0) == 0x50; /* data, or a frame to skip */
}

static istle_status decompress_zstd(istle_context *context, struct codec *codec, bool starting,
                                    struct piece *piece, const char **problem) {
    if (starting && !starts_frame(piece->input[0])) {
        *problem = "Unknown frame descriptor"; /* in the words of zstd */
        return ISTLE_OK;
    }
    ZSTD_inBuffer input = {piece->input, piece->input_length, 0};
    ZSTD_outBuffer output = {piece->output, piece->output_capacity, 0};
    size_t left = ZSTD_decompressStream(codec->decompressor, &output, &input);
    if (ZSTD_isError(left)) {
        if (ZSTD_getErrorCode(left) == ZSTD_error_memory_allocation) {
            return library_fault(context, codec, ZSTD_getErrorName(left));
        }
        *problem = ZSTD_getErrorName(left);
        return ISTLE_OK;
    }
    advance(piece, input.pos, output.pos);
    if (left == 0) {
        codec->inside = false;
        codec->ended = true;
    }
    return ISTLE_OK;
}

istle_status codec_decompress(istle_context *context, struct codec *codec, struct piece *piece,
                              const char **problem) {
    codec->context = context;
    *problem = NULL;
    while (piece->output_capacity > 0 && (piece->input_length > 0 || codec_has_more(codec))) {
        bool starting = !codec->inside;
        codec->inside = true;
        codec->full = false;
        istle_status status = codec->format == FORMAT_GZIP
                                  ? decompress_gzip(context, codec, piece, problem)
                                  : decompress_zstd(context, codec, starting, piece, problem);
        if (status != ISTLE_OK || *problem != NULL) {
            return status;
        }
        codec->full = piece->output_capacity == 0;
    }
    return ISTLE_OK;
}

bool codec_has_more(const struct codec *codec) { return codec->inside && codec->full; }

bool codec_can_end(const struct codec *codec) { return codec->ended && !codec->inside; }
