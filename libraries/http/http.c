#include "connections.h"
#include "istle.h"
#include "multipart.h"

#include <stdio.h>
#include <string.h>

/*
 * The http library: evaluates http.ist, whose bytes the Makefile puts in http_source.inc (ADR-028),
 * over the parts below in C (ADR-058): the stream of a body that arrives, since only C can make
 * streams, that of a connection that left HTTP (ADR-065), and percent-encoding, which goes byte by
 * byte. connections.c keeps the connections of a client, and multipart.c reads forms (ADR-076).
 *
 * The source gives a vector with the functions of the library, which only this file defines, so
 * that the functions they use stay out of the global names.
 */

enum {
    INPUT_SIZE = 4096,  /* the most bytes read at once around the chunks */
    LINE_LIMIT = 65536, /* for the line of a size, and for all the trailers */
    DIGIT_LIMIT = 15    /* of the size of a chunk, which so fits in 64 bits */
};

/* --- Bodies --- */

/* What comes next in the body. Those of chunks go on in the order of a chunked body. */
enum step {
    STEP_DATA,           /* the bytes of a body or of a chunk whose size is known */
    STEP_UNTIL_END,      /* the bytes of a body that goes on until the connection ends */
    STEP_SIZE,           /* the size of a chunk, with spaces around it */
    STEP_EXTENSION,      /* what follows the size, which is ignored */
    STEP_SIZE_END,       /* the line feed after the size */
    STEP_DATA_END,       /* the carriage return after the bytes of a chunk */
    STEP_DATA_LINE_FEED, /* the line feed after it */
    STEP_TRAILER_START,  /* a trailer, or the empty line that ends the body */
    STEP_TRAILER,        /* the rest of a trailer, which is ignored */
    STEP_TRAILER_END,    /* the line feed after a trailer */
    STEP_LAST,           /* the line feed of the empty line */
    STEP_DONE,           /* the whole body was read */
    STEP_FAILED          /* the body cannot be read any further */
};

enum failure { FAILURE_INVALID, FAILURE_TOO_LARGE, FAILURE_INCOMPLETE };

struct body {
    istle_value connection; /* pinned */
    bool owned;             /* whether closing the body closes the connection: that of a client */
    istle_value kept_in;    /* pinned: the connections that it goes back to, or NULL */
    istle_value key;        /* pinned: the key that it has there, or NULL */
    bool chunked;
    enum step step;
    enum failure failure; /* once the step is the one of a failure */
    const char *reason;   /* of the failure */
    int64_t remaining;    /* bytes left of the body or of the chunk */
    int64_t allowed;      /* bytes that the limit still lets through */
    size_t line_length;   /* bytes of the line or of the trailers so far */
    int digit_count;      /* of the size of the chunk */
    bool size_ended;      /* a space came after the digits */
    /* Bytes that arrived and are not used yet, from start to end. */
    char *received;
    size_t start;
    size_t end;
    size_t capacity;
};

static void fail(struct body *body, enum failure failure, const char *reason) {
    body->step = STEP_FAILED;
    body->failure = failure;
    body->reason = reason;
}

/* The error of a body that failed, the same each time it is read. */
static istle_status answer_failure(istle_context *context, const struct body *body,
                                   istle_stream_answer *answer) {
    char message[256];
    answer->state = ISTLE_STREAM_ERROR;
    answer->count = 0;
    if (body->failure == FAILURE_TOO_LARGE) {
        return istle_error(context, "body-too-large", body->reason, NULL, &answer->error);
    }
    snprintf(message, sizeof message, "the %s is not valid HTTP: %s",
             body->owned ? "response" : "request", body->reason);
    return istle_error(context, "invalid-http", message, NULL, &answer->error);
}

static void start_chunk(struct body *body) {
    body->step = STEP_SIZE;
    body->remaining = 0;
    body->line_length = 0;
    body->digit_count = 0;
    body->size_ended = false;
}

static int digit_value(char byte) {
    if (byte >= '0' && byte <= '9') {
        return byte - '0';
    }
    if (byte >= 'a' && byte <= 'f') {
        return byte - 'a' + 10;
    }
    return byte >= 'A' && byte <= 'F' ? byte - 'A' + 10 : -1;
}

/* One byte of the line with the size of a chunk. */
static void take_size(struct body *body, char byte) {
    int digit = digit_value(byte);
    if (digit >= 0 && !body->size_ended && body->digit_count < DIGIT_LIMIT) {
        body->remaining = body->remaining * 16 + digit;
        body->digit_count++;
    } else if (byte == ' ' || byte == '\t') {
        body->size_ended = body->digit_count > 0;
    } else if (byte == ';' && body->digit_count > 0) {
        body->step = STEP_EXTENSION;
    } else if (byte == '\r' && body->digit_count > 0) {
        body->step = STEP_SIZE_END;
    } else {
        fail(body, FAILURE_INVALID, "the size of a chunk is not a number");
    }
}

/* The size is known: its bytes come next or, after a size of zero, the trailers. */
static void finish_size(struct body *body) {
    if (body->remaining == 0) {
        body->step = STEP_TRAILER_START;
        body->line_length = 0;
    } else if (body->remaining > body->allowed) {
        fail(body, FAILURE_TOO_LARGE, "the body is too large");
    } else {
        body->allowed -= body->remaining;
        body->step = STEP_DATA;
    }
}

/* Goes on after a byte that has to be the one expected. */
static void expect(struct body *body, char byte, char expected, enum step next,
                   const char *reason) {
    if (byte == expected) {
        body->step = next;
    } else {
        fail(body, FAILURE_INVALID, reason);
    }
}

/* One byte of what goes around the bytes of the chunks. */
static void take(struct body *body, char byte) {
    static const char line_reason[] = "a line of a chunked body does not end as it should";
    static const char data_reason[] = "a chunk does not end where its size says";
    if (++body->line_length > LINE_LIMIT) {
        fail(body, FAILURE_INVALID, "a line of a chunked body is too long");
        return;
    }
    switch (body->step) {
    case STEP_SIZE:
        take_size(body, byte);
        break;
    case STEP_EXTENSION:
    case STEP_TRAILER:
        if (byte == '\r') {
            body->step = body->step == STEP_TRAILER ? STEP_TRAILER_END : STEP_SIZE_END;
        } else if (byte == '\n') {
            fail(body, FAILURE_INVALID, line_reason);
        }
        break;
    case STEP_SIZE_END:
        expect(body, byte, '\n', STEP_SIZE_END, line_reason);
        if (body->step == STEP_SIZE_END) {
            finish_size(body);
        }
        break;
    case STEP_DATA_END:
        expect(body, byte, '\r', STEP_DATA_LINE_FEED, data_reason);
        break;
    case STEP_DATA_LINE_FEED:
        expect(body, byte, '\n', STEP_SIZE, data_reason);
        if (body->step == STEP_SIZE) {
            start_chunk(body);
        }
        break;
    case STEP_TRAILER_START:
        if (byte == '\n') {
            fail(body, FAILURE_INVALID, line_reason);
        } else {
            body->step = byte == '\r' ? STEP_LAST : STEP_TRAILER;
        }
        break;
    case STEP_TRAILER_END:
        expect(body, byte, '\n', STEP_TRAILER_START, line_reason);
        break;
    case STEP_LAST:
        expect(body, byte, '\n', STEP_DONE, line_reason);
        break;
    default:
        break;
    }
}

/* Reads bytes of the body itself: those that arrived already, or else from the connection. */
static istle_status read_data(istle_context *context, struct body *body, char *bytes,
                              size_t capacity, istle_stream_answer *answer) {
    bool until_end = body->step == STEP_UNTIL_END;
    size_t available = body->end - body->start;
    if (!until_end && (uint64_t)body->remaining < capacity) {
        capacity = (size_t)body->remaining;
    }
    if (available > 0) {
        answer->count = available < capacity ? available : capacity;
        memcpy(bytes, body->received + body->start, answer->count);
        body->start += answer->count;
    } else if (istle_stream_read(context, body->connection, bytes, capacity, answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (answer->state == ISTLE_STREAM_END) {
        if (until_end) {
            body->step = STEP_DONE;
            return ISTLE_OK;
        }
        fail(body, FAILURE_INCOMPLETE, "the connection ended in the middle of a message");
        return answer_failure(context, body, answer);
    }
    if (answer->state != ISTLE_STREAM_READY) {
        return ISTLE_OK;
    }
    if (until_end) {
        if ((uint64_t)body->allowed < answer->count) {
            fail(body, FAILURE_TOO_LARGE, "the body is too large");
            return answer_failure(context, body, answer);
        }
        body->allowed -= (int64_t)answer->count;
        return ISTLE_OK;
    }
    body->remaining -= (int64_t)answer->count;
    if (body->remaining == 0) {
        body->step = body->chunked ? STEP_DATA_END : STEP_DONE;
        body->line_length = 0;
    }
    return ISTLE_OK;
}

/* Reads more of what goes around the chunks. It may bring bytes of the body and of what follows. */
static istle_status fill(istle_context *context, struct body *body, istle_stream_answer *answer) {
    if (body->capacity < INPUT_SIZE) {
        body->received = istle_reallocate(body->received, INPUT_SIZE);
        body->capacity = INPUT_SIZE;
    }
    body->start = 0;
    body->end = 0;
    if (istle_stream_read(context, body->connection, body->received, INPUT_SIZE, answer) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (answer->state == ISTLE_STREAM_READY) {
        body->end = answer->count;
        answer->count = 0;
    } else if (answer->state == ISTLE_STREAM_END) {
        answer->state = ISTLE_STREAM_READY;
        fail(body, FAILURE_INCOMPLETE, "the connection ended in the middle of a message");
    }
    return ISTLE_OK;
}

static istle_status read_body(istle_context *context, void *data, char *bytes, size_t capacity,
                              istle_stream_answer *answer) {
    struct body *body = data;
    for (;;) {
        switch (body->step) {
        case STEP_DONE:
            answer->state = ISTLE_STREAM_END;
            return ISTLE_OK;
        case STEP_FAILED:
            return answer_failure(context, body, answer);
        case STEP_DATA:
        case STEP_UNTIL_END:
            return read_data(context, body, bytes, capacity, answer);
        default:
            if (body->start == body->end) {
                if (fill(context, body, answer) != ISTLE_OK) {
                    return ISTLE_FAULT;
                }
                if (answer->state != ISTLE_STREAM_READY) {
                    return ISTLE_OK;
                }
            }
            while (body->start < body->end && body->step != STEP_DATA && body->step != STEP_DONE &&
                   body->step != STEP_FAILED) {
                take(body, body->received[body->start++]);
            }
        }
    }
}

static istle_status write_upgraded(istle_context *context, void *data, const char *bytes,
                                   size_t length, istle_stream_answer *answer) {
    const struct body *body = data;
    return istle_stream_write(context, body->connection, bytes, length, answer);
}

/*
 * A connection whose response was read to its end, with nothing after it, can serve another
 * request. Any other one closes with its body.
 */
static istle_status close_body(istle_context *context, void *data, istle_stream_answer *answer) {
    const struct body *body = data;
    bool kept = false;
    if (body->kept_in != NULL && body->step == STEP_DONE && body->start == body->end &&
        http_keep_connection(context, body->kept_in, body->key, body->connection, &kept) !=
            ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return body->owned && !kept ? istle_stream_close(context, body->connection, answer) : ISTLE_OK;
}

static void release_body(void *data) {
    struct body *body = data;
    istle_unpin(body->connection);
    istle_unpin(body->kept_in);
    istle_unpin(body->key);
    istle_free(body->received);
    istle_free(body);
}

static const istle_stream_operations body_operations = {.read = read_body, .close = close_body};
static const istle_resource_type body_type = {
    .name = "http-body", .release = release_body, .stream = &body_operations};

/*
 * A connection that goes on with another protocol (ADR-065): a body that lasts until its end, from
 * the bytes that already arrived on, and that can be written to as well.
 */
static const istle_stream_operations upgraded_operations = {
    .read = read_body, .write = write_upgraded, .close = close_body};
static const istle_resource_type upgraded_type = {
    .name = "upgraded-connection", .release = release_body, .stream = &upgraded_operations};

/*
 * (open-body connection received framing limit owned kept-in key): a stream with the body that
 * comes next in the connection, after the bytes received. The framing is its size, :chunked, :end
 * when it goes on until the connection ends, or :upgraded for the connection itself, as another
 * protocol uses it. The limit is nil when there is none. Closing an owned body that was read to its
 * end keeps the connection in kept-in, under the key, unless they are nil.
 */
static istle_status open_body(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    (void)count;
    const char *received;
    const char *framing = "size";
    size_t length;
    int64_t size = 0;
    int64_t limit = INT64_MAX;
    bool owned;
    if (istle_get_buffer(context, arguments[1], &received, &length) != ISTLE_OK ||
        (istle_type_of(arguments[2]) == ISTLE_KEYWORD
             ? istle_get_keyword(context, arguments[2], &framing)
             : istle_get_integer(context, arguments[2], &size)) != ISTLE_OK ||
        (istle_type_of(arguments[3]) != ISTLE_NIL &&
         istle_get_integer(context, arguments[3], &limit) != ISTLE_OK) ||
        istle_get_boolean(context, arguments[4], &owned) != ISTLE_OK ||
        istle_limit_spend(context, 0, length + sizeof(struct body)) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct body *body = istle_allocate(sizeof *body);
    *body = (struct body){.connection = istle_pin(context, arguments[0]),
                          .owned = owned,
                          .allowed = limit < 0 ? 0 : limit,
                          .end = length,
                          .capacity = length};
    if (istle_type_of(arguments[5]) != ISTLE_NIL) {
        body->kept_in = istle_pin(context, arguments[5]);
        body->key = istle_pin(context, arguments[6]);
    }
    if (length > 0) {
        body->received = istle_allocate(length);
        memcpy(body->received, received, length);
    }
    bool upgraded = strcmp(framing, "upgraded") == 0;
    if (strcmp(framing, "chunked") == 0) {
        body->chunked = true;
        start_chunk(body);
    } else if (upgraded || strcmp(framing, "end") == 0) {
        body->step = STEP_UNTIL_END;
    } else if (size == 0) {
        body->step = STEP_DONE;
    } else if (size > body->allowed) {
        fail(body, FAILURE_TOO_LARGE, "the body is too large");
    } else {
        body->step = STEP_DATA;
        body->remaining = size;
    }
    *result = istle_resource(context, upgraded ? &upgraded_type : &body_type, body);
    return ISTLE_OK;
}

/*
 * (body-outcome body): how far a body was read, even once it is closed. Gives a buffer with the
 * bytes that arrived after it when it was read to its end, :unread before that, and :invalid,
 * :too-large or :incomplete when it failed.
 */
static istle_status body_outcome(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    (void)count;
    static const char *const failures[] = {[FAILURE_INVALID] = "invalid",
                                           [FAILURE_TOO_LARGE] = "too-large",
                                           [FAILURE_INCOMPLETE] = "incomplete"};
    void *data;
    if (istle_get_resource(context, arguments[0], &body_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct body *body = data;
    if (body->step == STEP_DONE) {
        *result = istle_buffer(context, body->received == NULL ? "" : body->received + body->start,
                               body->end - body->start);
        return ISTLE_OK;
    }
    return istle_keyword(context, body->step == STEP_FAILED ? failures[body->failure] : "unread",
                         result);
}

/* --- Percent-encoding --- */

/* The bytes of a string or a buffer. */
static istle_status get_bytes(istle_context *context, istle_value value, const char **bytes,
                              size_t *length) {
    return istle_type_of(value) == ISTLE_BUFFER ? istle_get_buffer(context, value, bytes, length)
                                                : istle_get_string(context, value, bytes, length);
}

/*
 * (percent-decode text plus-is-space): a string with each % and its two digits as the byte they
 * stand for, or an error when they are malformed or the bytes are not UTF-8.
 */
static istle_status percent_decode(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    (void)count;
    const char *bytes;
    size_t length;
    bool plus_is_space;
    if (get_bytes(context, arguments[0], &bytes, &length) != ISTLE_OK ||
        istle_get_boolean(context, arguments[1], &plus_is_space) != ISTLE_OK ||
        istle_limit_spend(context, 0, length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    char *decoded = istle_allocate(length + 1);
    size_t decoded_length = 0;
    const char *reason = NULL;
    for (size_t i = 0; i < length && reason == NULL; i++) {
        char byte = bytes[i];
        if (byte == '%') {
            int high = length - i > 2 ? digit_value(bytes[i + 1]) : -1;
            int low = length - i > 2 ? digit_value(bytes[i + 2]) : -1;
            if (high < 0 || low < 0) {
                reason = "expected two hexadecimal digits after %";
                break;
            }
            byte = (char)(high * 16 + low);
            i += 2;
        } else if (byte == '+' && plus_is_space) {
            byte = ' ';
        }
        decoded[decoded_length++] = byte;
    }
    if (reason == NULL && istle_string(context, decoded, decoded_length, result) != ISTLE_OK) {
        reason = "the decoded bytes are not UTF-8";
    }
    istle_free(decoded);
    return reason == NULL ? ISTLE_OK
                          : istle_error(context, "invalid-url-encoding", reason, NULL, result);
}

static bool is_unreserved(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
           (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' || byte == '_' || byte == '~';
}

/* (percent-encode text): a string with every byte that could mean something in a URL encoded. */
static istle_status percent_encode(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    (void)count;
    static const char digits[] = "0123456789ABCDEF";
    const char *bytes;
    size_t length;
    if (get_bytes(context, arguments[0], &bytes, &length) != ISTLE_OK ||
        istle_limit_spend(context, 0, 3 * length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    char *encoded = istle_allocate(3 * length + 1);
    size_t encoded_length = 0;
    for (size_t i = 0; i < length; i++) {
        unsigned char byte = (unsigned char)bytes[i];
        if (is_unreserved(bytes[i])) {
            encoded[encoded_length++] = bytes[i];
        } else {
            encoded[encoded_length++] = '%';
            encoded[encoded_length++] = digits[byte >> 4];
            encoded[encoded_length++] = digits[byte & 15];
        }
    }
    istle_status status = istle_string(context, encoded, encoded_length, result);
    istle_free(encoded);
    return status;
}

/* --- The library --- */

static const unsigned char source[] = {
#include "http_source.inc"
};

istle_init istle_http_init;

/*
 * The names of the library, a function in C that the source finds under each of them, and what they
 * are for once the source gave them their own values.
 */
static const istle_definition functions[] = {
    {"serve",
     open_body,
     {7, 7, "open-body: expected 7 arguments"},
     "Answers the requests of each connection that the listener accepts, with the table that the "
     "handler gives for each one, until the listener is closed."},
    {"request",
     body_outcome,
     {1, 1, "body-outcome: expected 1 argument"},
     "Sends a request, described by a table with its `:url`, and gives the response as a table."},
    {"connections",
     http_create_connections,
     {2, 2, "create-connections: expected 2 arguments"},
     "Connections that requests with them as `:connections` leave open for the next ones, until "
     "`close`."},
    {"parse-multipart",
     http_open_parts,
     {3, 3, "open-parts: expected 3 arguments"},
     "A vector with the parts of a request that is a form with files, each one a table with its "
     "`:name` and its `:body`."},
    {"receive-parts",
     http_next_part,
     {1, 1, "next-part: expected 1 argument"},
     "Calls the action with each part of a request that is a form with files, whose `:body` is a "
     "stream, and gives a vector with the results."},
    {"multipart-of",
     http_random_boundary,
     {0, 0, "random-boundary: expected no arguments"},
     "The `:headers` and the `:body` of a request that sends these parts as a form with files."},
    {"parse-url-path",
     percent_decode,
     {2, 2, "percent-decode: expected 2 arguments"},
     "A vector with the parts of the path of a URL, decoded: `[\"a b\" \"c\"]` for "
     "`\"/a%20b/c\"`."},
    {"url-path-of",
     percent_encode,
     {1, 1, "percent-encode: expected 1 argument"},
     "The path of a URL with these parts, encoded: `\"/a%20b/c\"` for `[\"a b\" \"c\"]`."},
    {"parse-query",
     http_take_connection,
     {2, 2, "take-connection: expected 2 arguments"},
     "A table with the names and the values of a query or a form, decoded. When a name repeats, "
     "the last value stays."},
    {"query-pairs",
     http_read_first,
     {2, 2, "read-first: expected 2 arguments"},
     "A vector with each name and value of a query or a form, decoded, in order."},
    {"query-of",
     http_parse_parameters,
     {1, 1, "parse-parameters: expected 1 argument"},
     "The text of a query, encoded, from a table or from pairs of names and values."},
};

enum { NAME_COUNT = sizeof functions / sizeof functions[0] };

/*
 * The source receives the functions above under names of the library, which its own functions then
 * take. It has no name, so that faults point to the program that uses the library.
 */
static istle_status define_names(istle_context *context) {
    istle_value result;
    size_t count;
    istle_value *values = NULL;
    if (istle_functions_register(context, NAME_COUNT, functions) != ISTLE_OK ||
        istle_evaluate(context, NULL, (const char *)source, sizeof source, &result) != ISTLE_OK ||
        istle_get_elements(context, result, &count, &values) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && i < NAME_COUNT && status == ISTLE_OK; i++) {
        status = istle_global_define(context, functions[i].name, values[i]);
        if (status == ISTLE_OK) {
            status =
                istle_documentation_set(context, functions[i].name, functions[i].documentation);
        }
    }
    istle_free(values);
    return status;
}

istle_status istle_http_init(istle_context *context) {
    if (istle_library_declare(context, "http") != ISTLE_OK ||
        istle_library_require(context, "prelude") != ISTLE_OK ||
        istle_library_require(context, "networking") != ISTLE_OK ||
        istle_library_require(context, "text") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    /* Defined when one of them is first used (ADR-062). */
    const char *names[NAME_COUNT];
    for (size_t i = 0; i < NAME_COUNT; i++) {
        names[i] = functions[i].name;
    }
    return istle_names_define_later(context, NAME_COUNT, names, define_names);
}
