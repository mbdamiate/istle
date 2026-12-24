#include "istle.h"

#include "codec.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

/*
 * The compression library: gzip and zstd, as streams over streams and for whole buffers (ADR-064).
 * Each operation of a stream goes through one piece of data at most, and the functions for buffers
 * let the other fibers run between pieces, so none holds them back for long.
 */

enum { PIECE_SIZE = 65536 };

#define USUAL_SIZE_LIMIT (INT64_C(64) << 20) /* of decompress, in bytes */

/* --- Arguments --- */

/* What the functions differ in. */
struct operation {
    const char *name;
    bool compressing;
    bool stream; /* takes a stream, and not a buffer */
};

struct options {
    enum format format;
    int level;
    int64_t size_limit; /* or -1 */
};

static istle_status fault(istle_context *context, const struct operation *operation,
                          const char *problem) {
    char message[300];
    snprintf(message, sizeof message, "%s: %s", operation->name, problem);
    return istle_fault(context, message);
}

/* Adds the name of the function to the latest fault, unless it is of a limit, which stays as it is
 * so that istle_limit_reached knows it. */
static istle_status fault_in(istle_context *context, const struct operation *operation) {
    char problem[200];
    istle_limit limit;
    if (istle_limit_reached(context, &limit)) {
        return ISTLE_FAULT;
    }
    snprintf(problem, sizeof problem, "%s", istle_fault_message(context));
    return fault(context, operation, problem);
}

static istle_status read_format(istle_context *context, const struct operation *operation,
                                istle_value value, enum format *format) {
    const char *name;
    if (istle_type_of(value) == ISTLE_KEYWORD) {
        if (istle_get_keyword(context, value, &name) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        for (enum format each = FORMAT_GZIP; each <= FORMAT_ZSTD; each++) {
            if (strcmp(name, codec_format_name(each)) == 0) {
                *format = each;
                return ISTLE_OK;
            }
        }
    }
    return fault(context, operation, "the format is :gzip or :zstd");
}

static istle_status read_option(istle_context *context, const struct operation *operation,
                                const istle_value *pair, struct options *options) {
    const char *name = "";
    int64_t number = -1;
    if (istle_type_of(pair[0]) == ISTLE_KEYWORD &&
        istle_get_keyword(context, pair[0], &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (strcmp(name, operation->compressing ? "level" : "size-limit") != 0) {
        return fault(context, operation,
                     operation->compressing ? "the only option is :level"
                                            : "the only option is :size-limit");
    }
    if (istle_type_of(pair[1]) == ISTLE_INTEGER &&
        istle_get_integer(context, pair[1], &number) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!operation->compressing) {
        options->size_limit = number;
        return number >= 0 ? ISTLE_OK
                           : fault(context, operation,
                                   "the :size-limit is an integer of bytes, from zero on");
    }
    int highest = codec_highest_level(options->format);
    if (number < 1 || number > highest) {
        char problem[80];
        snprintf(problem, sizeof problem, "the :level of :%s is an integer from 1 to %d",
                 codec_format_name(options->format), highest);
        return fault(context, operation, problem);
    }
    options->level = (int)number;
    return ISTLE_OK;
}

/* Checks the arguments but for the type of the first one. */
static istle_status read_arguments(istle_context *context, const struct operation *operation,
                                   size_t count, const istle_value *arguments,
                                   struct options *options) {
    *options = (struct options){.format = FORMAT_GZIP};
    if (count < 2 || count > 3) {
        return fault(context, operation,
                     operation->stream ? "expected a stream, a format and maybe options"
                                       : "expected a buffer, a format and maybe options");
    }
    if (read_format(context, operation, arguments[1], &options->format) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    options->level = codec_usual_level(options->format);
    options->size_limit = operation->stream ? -1 : USUAL_SIZE_LIMIT;
    if (count == 2) {
        return ISTLE_OK;
    }
    size_t pair_count;
    istle_value *pairs;
    if (istle_type_of(arguments[2]) != ISTLE_TABLE) {
        return fault(context, operation, "the options are a table");
    }
    if (istle_get_pairs(context, arguments[2], &pair_count, &pairs) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < pair_count && status == ISTLE_OK; i++) {
        status = read_option(context, operation, &pairs[2 * i], options);
    }
    istle_free(pairs);
    return status;
}

/* --- Limits and errors --- */

/* Compressing is slower than going through bytes, which takes one step for each 64 of them. */
static istle_status spend_compressing(istle_context *context, size_t length) {
    return istle_limit_spend(context, length / 8 + 1, 0);
}

static istle_status spend_decompressing(istle_context *context, size_t read, size_t written) {
    return istle_limit_spend(context, (read + written) / 64 + 1, 0);
}

static istle_status invalid_data(istle_context *context, enum format format, const char *problem,
                                 istle_value *error) {
    char message[200];
    istle_value pair[2];
    snprintf(message, sizeof message, "cannot decompress %s: %s", codec_format_name(format),
             problem);
    if (istle_keyword(context, "format", &pair[0]) != ISTLE_OK ||
        istle_keyword(context, codec_format_name(format), &pair[1]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_error(context, "invalid-compressed-data", message, istle_table(context, 1, pair),
                       error);
}

static istle_status too_large(istle_context *context, int64_t limit, istle_value *error) {
    char message[100];
    istle_value pair[2];
    snprintf(message, sizeof message, "the decompressed data has more than %" PRId64 " bytes",
             limit);
    if (istle_keyword(context, "size-limit", &pair[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pair[1] = istle_integer(context, limit);
    return istle_error(context, "decompressed-too-large", message, istle_table(context, 1, pair),
                       error);
}

/* --- Decompressing, for streams and buffers --- */

struct decompression {
    struct codec *codec;
    enum format format;
    int64_t size_limit; /* or -1 */
    uint64_t size;      /* of what was decompressed so far */
};

/* Goes through one piece. *error is set when the data is damaged or too large, or stays NULL. */
static istle_status decompress_piece(istle_context *context, struct decompression *decompression,
                                     struct piece *piece, istle_value *error) {
    const char *problem;
    size_t length = piece->input_length;
    size_t capacity = piece->output_capacity;
    *error = NULL;
    if (codec_decompress(context, decompression->codec, piece, &problem) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t written = capacity - piece->output_capacity;
    decompression->size += written;
    if (spend_decompressing(context, length - piece->input_length, written) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (problem != NULL) {
        return invalid_data(context, decompression->format, problem, error);
    }
    if (decompression->size_limit >= 0 &&
        decompression->size > (uint64_t)decompression->size_limit) {
        return too_large(context, decompression->size_limit, error);
    }
    return ISTLE_OK;
}

/* Whether the input can end where it did; otherwise *error says that it is cut short. */
static istle_status check_end(istle_context *context, const struct decompression *decompression,
                              istle_value *error) {
    *error = NULL;
    return codec_can_end(decompression->codec)
               ? ISTLE_OK
               : invalid_data(context, decompression->format, "it ends too early", error);
}

/* --- Streams --- */

struct writer {
    istle_value below; /* pinned: the stream that this one owns */
    struct codec *codec;
    bool finished;       /* the end of the data is in the outgoing bytes */
    istle_value failure; /* pinned: of the stream below while closing, or NULL */
    /* What the codec produced and the stream below has not taken yet, from start to end. */
    size_t start;
    size_t end;
    char outgoing[PIECE_SIZE];
};

struct reader {
    istle_value below; /* pinned: the stream that this one owns */
    struct decompression decompression;
    bool ended;          /* the stream below has nothing more to read */
    istle_value failure; /* pinned: what is wrong with the data, which every read gives, or NULL */
    /* What the stream below gave and the codec has not taken yet, from start to end. */
    size_t start;
    size_t end;
    char incoming[PIECE_SIZE];
};

/* Writes the outgoing bytes below. The answer is ready once all of them went. */
static istle_status flush(istle_context *context, struct writer *writer,
                          istle_stream_answer *answer) {
    while (writer->start < writer->end) {
        if (istle_stream_write(context, writer->below, writer->outgoing + writer->start,
                               writer->end - writer->start, answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer->state != ISTLE_STREAM_READY) {
            return ISTLE_OK;
        }
        writer->start += answer->count;
    }
    writer->start = 0;
    writer->end = 0;
    answer->count = 0;
    return ISTLE_OK;
}

/* Compresses into the outgoing bytes, which are empty. */
static istle_status fill(istle_context *context, struct writer *writer, const char *bytes,
                         size_t length, size_t *taken) {
    struct piece piece = {bytes, length, writer->outgoing, sizeof writer->outgoing};
    bool finishing = length == 0;
    if (codec_compress(context, writer->codec, &piece, finishing, &writer->finished) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    writer->end = sizeof writer->outgoing - piece.output_capacity;
    *taken = length - piece.input_length;
    return ISTLE_OK;
}

static istle_status write_compressed(istle_context *context, void *data, const char *bytes,
                                     size_t length, istle_stream_answer *answer) {
    struct writer *writer = data;
    size_t taken = 0;
    length = length < PIECE_SIZE ? length : PIECE_SIZE;
    while (taken == 0) { /* the codec may first give what it still had */
        if (flush(context, writer, answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer->state != ISTLE_STREAM_READY) {
            return ISTLE_OK;
        }
        if (fill(context, writer, bytes, length, &taken) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    answer->count = taken;
    return spend_compressing(context, taken);
}

/* Writes the end of the data and closes the stream below, even if that end cannot be written. */
static istle_status close_writer(istle_context *context, void *data, istle_stream_answer *answer) {
    struct writer *writer = data;
    while (writer->failure == NULL && (!writer->finished || writer->start < writer->end)) {
        size_t taken;
        if (flush(context, writer, answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer->state == ISTLE_STREAM_NOT_READY) {
            return ISTLE_OK;
        }
        if (answer->state == ISTLE_STREAM_ERROR) {
            writer->failure = istle_pin(context, answer->error);
        } else if (!writer->finished && fill(context, writer, "", 0, &taken) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    if (istle_stream_close(context, writer->below, answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (writer->failure != NULL && answer->state != ISTLE_STREAM_NOT_READY) {
        answer->state = ISTLE_STREAM_ERROR;
        answer->error = writer->failure;
    }
    return ISTLE_OK;
}

static void release_writer(void *data) {
    struct writer *writer = data;
    codec_free(writer->codec);
    istle_unpin(writer->below);
    istle_unpin(writer->failure);
    istle_free(writer);
}

/* Reads from below when there is nothing left to decompress. */
static istle_status feed(istle_context *context, struct reader *reader,
                         istle_stream_answer *answer) {
    if (istle_stream_read(context, reader->below, reader->incoming, sizeof reader->incoming,
                          answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (answer->state == ISTLE_STREAM_READY) {
        reader->start = 0;
        reader->end = answer->count;
    } else if (answer->state == ISTLE_STREAM_END) {
        reader->ended = true;
        answer->state = ISTLE_STREAM_READY;
    }
    answer->count = 0;
    return ISTLE_OK;
}

static istle_status fail(istle_context *context, struct reader *reader, istle_value error,
                         istle_stream_answer *answer) {
    reader->failure = istle_pin(context, error);
    answer->state = ISTLE_STREAM_ERROR;
    answer->error = error;
    return ISTLE_OK;
}

static istle_status read_decompressed(istle_context *context, void *data, char *bytes,
                                      size_t capacity, istle_stream_answer *answer) {
    struct reader *reader = data;
    istle_value error;
    if (reader->failure != NULL) {
        answer->state = ISTLE_STREAM_ERROR;
        answer->error = reader->failure;
        return ISTLE_OK;
    }
    if (reader->start == reader->end && !codec_has_more(reader->decompression.codec)) {
        if (!reader->ended && feed(context, reader, answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer->state != ISTLE_STREAM_READY) {
            return ISTLE_OK;
        }
        if (reader->ended) {
            if (check_end(context, &reader->decompression, &error) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            if (error != NULL) {
                return fail(context, reader, error, answer);
            }
            answer->state = ISTLE_STREAM_END;
            return ISTLE_OK;
        }
    }
    capacity = capacity < PIECE_SIZE ? capacity : PIECE_SIZE;
    struct piece piece = {reader->incoming + reader->start, reader->end - reader->start, bytes,
                          capacity};
    if (decompress_piece(context, &reader->decompression, &piece, &error) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    reader->start = reader->end - piece.input_length;
    if (error != NULL) {
        return fail(context, reader, error, answer);
    }
    answer->count = capacity - piece.output_capacity;
    if (answer->count == 0) {
        /* The input gave nothing yet. The other fibers run before it is tried again, since an
         * input that never gives anything would otherwise hold them back. */
        answer->state = ISTLE_STREAM_NOT_READY;
    }
    return ISTLE_OK;
}

static istle_status close_reader(istle_context *context, void *data, istle_stream_answer *answer) {
    struct reader *reader = data;
    return istle_stream_close(context, reader->below, answer);
}

static void release_reader(void *data) {
    struct reader *reader = data;
    codec_free(reader->decompression.codec);
    istle_unpin(reader->below);
    istle_unpin(reader->failure);
    istle_free(reader);
}

static const istle_stream_operations writer_operations = {.write = write_compressed,
                                                          .close = close_writer};
static const istle_resource_type writer_type = {
    .name = "compressed-writer", .release = release_writer, .stream = &writer_operations};

static const istle_stream_operations reader_operations = {.read = read_decompressed,
                                                          .close = close_reader};
static const istle_resource_type reader_type = {
    .name = "compressed-reader", .release = release_reader, .stream = &reader_operations};

static istle_status compressed_writer(istle_context *context, size_t count,
                                      const istle_value *arguments, istle_value *result) {
    static const struct operation operation = {"compression/writer", true, true};
    struct options options;
    istle_stream_answer answer;
    if (read_arguments(context, &operation, count, arguments, &options) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    /* Writing nothing only checks that the stream is one, is open and can be written. */
    if (istle_stream_write(context, arguments[0], "", 0, &answer) != ISTLE_OK) {
        return fault_in(context, &operation);
    }
    struct codec *codec = codec_compressor(context, options.format, options.level, -1);
    if (codec == NULL) {
        return fault_in(context, &operation);
    }
    struct writer *writer = istle_allocate(sizeof *writer);
    writer->below = istle_pin(context, arguments[0]);
    writer->codec = codec;
    writer->finished = false;
    writer->failure = NULL;
    writer->start = 0;
    writer->end = 0;
    *result = istle_resource(context, &writer_type, writer);
    return ISTLE_OK;
}

static istle_status compressed_reader(istle_context *context, size_t count,
                                      const istle_value *arguments, istle_value *result) {
    static const struct operation operation = {"compression/reader", false, true};
    struct options options;
    istle_stream_answer answer;
    char nothing;
    if (read_arguments(context, &operation, count, arguments, &options) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_stream_read(context, arguments[0], &nothing, 0, &answer) != ISTLE_OK) {
        return fault_in(context, &operation);
    }
    struct codec *codec = codec_decompressor(context, options.format);
    if (codec == NULL) {
        return fault_in(context, &operation);
    }
    struct reader *reader = istle_allocate(sizeof *reader);
    reader->below = istle_pin(context, arguments[0]);
    reader->decompression = (struct decompression){
        .codec = codec, .format = options.format, .size_limit = options.size_limit};
    reader->ended = false;
    reader->failure = NULL;
    reader->start = 0;
    reader->end = 0;
    *result = istle_resource(context, &reader_type, reader);
    return ISTLE_OK;
}

/* --- Whole buffers --- */

/* A buffer on its way, which the next turn of its fiber finds as the first argument. */
struct work {
    const struct operation *operation;
    struct decompression decompression; /* or only its codec, when compressing */
    size_t position;                    /* in the input */
    char *output;
    size_t length;
    size_t capacity;
};

static void release_work(void *data) {
    struct work *work = data;
    codec_free(work->decompression.codec);
    istle_free(work->output);
    istle_free(work);
}

static const istle_resource_type work_type = {.name = "compression", .release = release_work};

/* Makes room for a piece of output. */
static istle_status make_room(istle_context *context, struct work *work) {
    if (work->capacity - work->length >= PIECE_SIZE) {
        return ISTLE_OK;
    }
    size_t capacity = work->capacity == 0 ? PIECE_SIZE : 2 * work->capacity;
    if (istle_limit_spend(context, 0, capacity) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    work->output = istle_reallocate(work->output, capacity);
    work->capacity = capacity;
    return ISTLE_OK;
}

/* Goes through one piece. *done says whether the work ended, with *error if it failed. */
static istle_status work_piece(istle_context *context, struct work *work, const char *bytes,
                               size_t length, bool *done, istle_value *error) {
    size_t left = length - work->position;
    size_t taken = left < PIECE_SIZE ? left : PIECE_SIZE;
    struct piece piece = {bytes + work->position, taken, work->output + work->length, PIECE_SIZE};
    *error = NULL;
    if (work->operation->compressing) {
        if (codec_compress(context, work->decompression.codec, &piece, taken == left, done) !=
                ISTLE_OK ||
            spend_compressing(context, taken - piece.input_length) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    } else if (decompress_piece(context, &work->decompression, &piece, error) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    work->position += taken - piece.input_length;
    work->length += PIECE_SIZE - piece.output_capacity;
    if (!work->operation->compressing) {
        *done = *error != NULL ||
                (work->position == length && !codec_has_more(work->decompression.codec));
        if (*done && *error == NULL) {
            return check_end(context, &work->decompression, error);
        }
    }
    return ISTLE_OK;
}

/* Goes on with a work, the first argument, on a buffer, the second one. */
static istle_status continue_work(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    void *data;
    const char *bytes;
    size_t length;
    bool done = false;
    istle_value error;
    if (istle_get_resource(context, arguments[0], &work_type, &data) != ISTLE_OK ||
        istle_get_buffer(context, arguments[1], &bytes, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct work *work = data;
    if (make_room(context, work) != ISTLE_OK ||
        work_piece(context, work, bytes, length, &done, &error) != ISTLE_OK) {
        return fault_in(context, work->operation);
    }
    if (!done) {
        const istle_wait turn = {.descriptor = -1};
        return istle_pause(context, &turn, continue_work, count, arguments);
    }
    if (error != NULL) {
        *result = error;
        return ISTLE_OK;
    }
    if (istle_limit_spend(context, 0, work->length) != ISTLE_OK) {
        return fault_in(context, work->operation);
    }
    *result = istle_buffer(context, work->output, work->length);
    return ISTLE_OK;
}

static istle_status start_work(istle_context *context, const struct operation *operation,
                               size_t count, const istle_value *arguments, istle_value *result) {
    struct options options;
    const char *bytes;
    size_t length;
    if (read_arguments(context, operation, count, arguments, &options) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_get_buffer(context, arguments[0], &bytes, &length) != ISTLE_OK) {
        return fault_in(context, operation);
    }
    struct codec *codec = operation->compressing ? codec_compressor(context, options.format,
                                                                    options.level, (int64_t)length)
                                                 : codec_decompressor(context, options.format);
    if (codec == NULL) {
        return fault_in(context, operation);
    }
    struct work *work = istle_allocate(sizeof *work);
    *work = (struct work){.operation = operation,
                          .decompression = {.codec = codec,
                                            .format = options.format,
                                            .size_limit = options.size_limit}};
    const istle_value next[] = {istle_resource(context, &work_type, work), arguments[0]};
    return continue_work(context, 2, next, result);
}

static istle_status compress_buffer(istle_context *context, size_t count,
                                    const istle_value *arguments, istle_value *result) {
    static const struct operation operation = {"compression/compress", true, false};
    return start_work(context, &operation, count, arguments, result);
}

static istle_status decompress_buffer(istle_context *context, size_t count,
                                      const istle_value *arguments, istle_value *result) {
    static const struct operation operation = {"compression/decompress", false, false};
    return start_work(context, &operation, count, arguments, result);
}

istle_init istle_compression_init;

istle_status istle_compression_init(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
        const char *documentation;
    } functions[] = {
        {"writer", compressed_writer,
         "`(compression/writer stream format options)`: a new stream that compresses what is "
         "written "
         "to it into the one below. The format is `:gzip` or `:zstd`. `close` writes the end of "
         "the data and closes both. The options, a table, are optional: `:level`."},
        {"reader", compressed_reader,
         "`(compression/reader stream format options)`: a new stream that gives what it reads from "
         "the one below, decompressed. The format is `:gzip` or `:zstd`, and `close` closes both. "
         "The options, a table, are optional: `:size-limit`."},
        {"compress", compress_buffer,
         "`(compression/compress buffer format options)`: a buffer with the bytes compressed as "
         "`:gzip` or "
         "`:zstd`. The options, a table, are optional: `:level`."},
        {"decompress", decompress_buffer,
         "`(compression/decompress buffer format options)`: a buffer with the bytes that "
         "`compression/compress` received, "
         "or an error. The format is `:gzip` or `:zstd`. The options, a table, are optional: "
         "`:size-limit`, 64 MiB unless given."},
    };
    if (istle_library_declare(context, "compression", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; i++) {
        if (istle_function_register(context, functions[i].name, functions[i].function) !=
                ISTLE_OK ||
            istle_documentation_set(context, functions[i].name, functions[i].documentation) !=
                ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}
