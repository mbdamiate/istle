#define _DEFAULT_SOURCE /* glibc hides getentropy from -std=c11 */

#include "connection.h"

#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

/*
 * How a websocket works (ADR-065). Everything about the conversation is in the struct below, never
 * in the fiber that sends or receives, so a fiber can be cancelled at any point and another one
 * goes on from there. Frames to send go whole into one buffer, which any fiber writes, so they
 * never mix.
 *
 * A conversation ends once: `ended` then says that no message goes in either direction, and the
 * outcome says why. The connection may stay open a little longer, to finish the closing handshake:
 * whoever uses the websocket meanwhile goes on with it, in finish.
 */

enum {
    INPUT_SIZE = 16384,   /* the most bytes read at once */
    KEPT_SIZE = 65536,    /* the largest buffer that stays for the next message */
    CONTROL_LIMIT = 125,  /* bytes in a control frame */
    REASON_LIMIT = 123,   /* of them, for the reason of closing */
    HEADER_LIMIT = 14,    /* bytes before the ones of a frame */
    CLOSING_TIME = 5000,  /* milliseconds that the other side has to answer a close frame */
    BLOCKED_TIME = 100,   /* milliseconds between attempts to write while a fiber reads */
    READS_IN_A_ROW = 64,  /* before the other fibers get a turn */
    BYTES_IN_A_STEP = 64, /* since going through bytes is fast */
    MESSAGE_SIZE = 300    /* of the texts of errors and faults */
};

enum opcode {
    OPCODE_CONTINUATION = 0,
    OPCODE_TEXT = 1,
    OPCODE_BINARY = 2,
    OPCODE_CLOSE = 8,
    OPCODE_PING = 9,
    OPCODE_PONG = 10
};

enum code {
    CODE_NORMAL = 1000,
    CODE_GOING_AWAY = 1001,
    CODE_PROTOCOL_ERROR = 1002,
    CODE_NONE = 1005, /* the close frame had no code; never sent */
    CODE_LOST = 1006, /* there was no close frame; never sent */
    CODE_INVALID_TEXT = 1007,
    CODE_TOO_LARGE = 1009
};

struct bytes {
    char *start;
    size_t length;
    size_t capacity;
};

struct websocket {
    istle_value connection; /* pinned */
    istle_value protocol;   /* pinned: a string or nil */
    int64_t limit;

    /* How the conversation ended. */
    istle_value failure; /* pinned: what receiving gives, or NULL for nil */
    size_t reason_length;
    int64_t deadline; /* of the closing handshake */

    /* Bytes that arrived and are not used yet, from input_start on. */
    struct bytes input;
    size_t input_start;

    /* The frame that is arriving. */
    size_t header_length; /* bytes of the header so far */
    uint64_t remaining;
    size_t mask_position;
    size_t control_length;

    struct bytes message; /* the one that is arriving */

    /* Whole frames on their way out, from output_start on. */
    struct bytes output;
    size_t output_start;
    uint64_t queued; /* bytes that ever went into the output, and out of it */
    uint64_t written;
    size_t pong_length;

    int code; /* what sending says about the end */
    /* What fibers last waited for, to wake them when the connection closes. */
    int reading;
    int writing;

    bool server;
    bool open; /* whether the connection is */
    bool ended;
    bool close_received;
    bool out_of_step;  /* where the next frame starts is not known anymore */
    bool in_payload;   /* of a frame */
    bool in_message;   /* some frame of a message arrived, and it goes on */
    bool text;         /* whether the message is */
    bool complete;     /* the message arrived whole */
    bool write_failed; /* the connection takes nothing more, though it may still give something */
    bool pong_waiting; /* of many pings that wait, only the last one needs an answer */
    bool pinged;       /* the last limit of time ended in a ping, and nothing arrived since */

    unsigned char header[HEADER_LIMIT];
    char control[CONTROL_LIMIT]; /* the bytes of a control frame */
    char pong[CONTROL_LIMIT];
    char reason[REASON_LIMIT + 1];
};

static void release_websocket(void *data) {
    struct websocket *websocket = data;
    istle_unpin(websocket->connection);
    istle_unpin(websocket->protocol);
    istle_unpin(websocket->failure);
    istle_free(websocket->input.start);
    istle_free(websocket->message.start);
    istle_free(websocket->output.start);
    istle_free(websocket);
}

/* --- Bytes and time --- */

static void reserve(struct bytes *bytes, size_t more) {
    size_t needed = bytes->length + more;
    if (needed > bytes->capacity) {
        size_t doubled = bytes->capacity * 2;
        bytes->capacity = needed > doubled ? needed : doubled;
        bytes->start = istle_reallocate(bytes->start, bytes->capacity);
    }
}

static void add_bytes(struct bytes *bytes, const void *added, size_t length) {
    if (length > 0) {
        reserve(bytes, length);
        memcpy(bytes->start + bytes->length, added, length);
        bytes->length += length;
    }
}

/* Empties the bytes, and keeps their memory only if it is small. */
static void empty(struct bytes *bytes) {
    bytes->length = 0;
    if (bytes->capacity > KEPT_SIZE) {
        istle_free(bytes->start);
        *bytes = (struct bytes){0};
    }
}

/* In milliseconds. Never goes back. */
static int64_t read_clock(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

istle_status websockets_fill_random(istle_context *context, void *bytes, size_t length) {
    if (getentropy(bytes, length) != 0) {
        return istle_fault(context, "the operating system gave no random bytes");
    }
    return ISTLE_OK;
}

/* Changes the bytes by the mask of a frame, whose place for the first of them is the position. */
static void apply_mask(char *bytes, size_t length, const unsigned char mask[4], size_t position) {
    for (size_t i = 0; i < length; i++) {
        bytes[i] = (char)((unsigned char)bytes[i] ^ mask[(position + i) % 4]);
    }
}

/* --- Sending frames --- */

/* Puts a whole frame in the output. Only clients mask what they send. */
static istle_status queue_frame(istle_context *context, struct websocket *websocket,
                                enum opcode opcode, const char *payload, size_t length) {
    unsigned char header[HEADER_LIMIT];
    unsigned char mask_bit = websocket->server ? 0 : 0x80;
    size_t header_length = 2;
    header[0] = (unsigned char)(0x80 | opcode);
    if (length <= CONTROL_LIMIT) {
        header[1] = (unsigned char)(mask_bit | length);
    } else {
        size_t size = length <= UINT16_MAX ? 2 : 8;
        header[1] = (unsigned char)(mask_bit | (size == 2 ? 126 : 127));
        for (size_t i = 0; i < size; i++) {
            header[2 + i] = (unsigned char)((uint64_t)length >> (8 * (size - 1 - i)));
        }
        header_length += size;
    }
    unsigned char *mask = header + header_length;
    if (!websocket->server) {
        if (websockets_fill_random(context, mask, 4) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        header_length += 4;
    }
    struct bytes *output = &websocket->output;
    reserve(output, header_length + length);
    add_bytes(output, header, header_length);
    add_bytes(output, payload, length);
    if (!websocket->server) {
        apply_mask(output->start + output->length - length, length, mask, 0);
    }
    websocket->queued += header_length + length;
    return ISTLE_OK;
}

/* Queues the frame that closes the conversation, without a code when there was none. */
static istle_status queue_close(istle_context *context, struct websocket *websocket, int code,
                                const char *reason, size_t reason_length) {
    char payload[CONTROL_LIMIT];
    size_t length = 0;
    if (code != CODE_NONE) {
        payload[0] = (char)(code >> 8);
        payload[1] = (char)(code & 0xff);
        memcpy(payload + 2, reason, reason_length);
        length = 2 + reason_length;
    }
    return queue_frame(context, websocket, OPCODE_CLOSE, payload, length);
}

/*
 * Writes what waits to go out, as far as it can without waiting. The answer is ready once there is
 * nothing left, and not ready with what to wait for. After an error, nothing else is written.
 */
static istle_status flush(istle_context *context, struct websocket *websocket,
                          istle_stream_answer *answer) {
    struct bytes *output = &websocket->output;
    *answer = (istle_stream_answer){.state = ISTLE_STREAM_READY, .wait.descriptor = -1};
    for (;;) {
        if (websocket->write_failed) {
            return ISTLE_OK;
        }
        if (output->start == NULL || websocket->output_start == output->length) {
            websocket->output_start = 0;
            empty(output);
            if (!websocket->pong_waiting || websocket->ended) {
                return ISTLE_OK;
            }
            websocket->pong_waiting = false;
            if (queue_frame(context, websocket, OPCODE_PONG, websocket->pong,
                            websocket->pong_length) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            continue;
        }
        if (istle_stream_write(context, websocket->connection,
                               output->start + websocket->output_start,
                               output->length - websocket->output_start, answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer->state == ISTLE_STREAM_NOT_READY) {
            websocket->writing = answer->wait.descriptor;
            return ISTLE_OK;
        }
        if (answer->state == ISTLE_STREAM_ERROR) {
            websocket->write_failed = true;
            websocket->output_start = 0;
            empty(output);
            return ISTLE_OK;
        }
        websocket->output_start += answer->count;
        websocket->written += answer->count;
    }
}

/* --- The end of a conversation --- */

/* Notes how the conversation ended. The failure, or NULL, is what receiving gives from now on. */
static void end(struct websocket *websocket, istle_context *context, istle_value failure, int code,
                const char *reason, size_t reason_length) {
    websocket->ended = true;
    websocket->failure = failure == NULL ? NULL : istle_pin(context, failure);
    websocket->code = code;
    websocket->reason_length = reason_length;
    memcpy(websocket->reason, reason, reason_length);
    websocket->deadline = read_clock() + CLOSING_TIME;
    websocket->in_message = false;
    websocket->complete = false;
    websocket->message.length = 0;
    istle_free(websocket->message.start);
    websocket->message = (struct bytes){0};
}

/* The error that says with which code the conversation ended. */
static istle_status closed_error(istle_context *context, int code, const char *reason,
                                 size_t reason_length, istle_value *error) {
    char message[MESSAGE_SIZE];
    istle_value pairs[4];
    if (code == CODE_LOST) {
        snprintf(message, sizeof message, "the connection ended without closing the websocket");
    } else if (code == CODE_NONE) {
        snprintf(message, sizeof message, "the websocket was closed");
    } else {
        snprintf(message, sizeof message, "the websocket was closed with the code %d", code);
    }
    pairs[1] = istle_integer(context, code);
    if (istle_keyword(context, "code", &pairs[0]) != ISTLE_OK ||
        istle_keyword(context, "reason", &pairs[2]) != ISTLE_OK ||
        istle_string(context, reason, reason_length, &pairs[3]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_error(context, "websocket-closed", message, istle_table(context, 2, pairs), error);
}

/*
 * Ends the conversation because of what the other side sent, and tells it why. When that happens
 * again during the closing handshake, only the handshake ends.
 */
static istle_status refuse(istle_context *context, struct websocket *websocket, int code,
                           const char *kind, const char *problem) {
    istle_value failure;
    websocket->out_of_step = websocket->out_of_step || code == CODE_PROTOCOL_ERROR;
    if (websocket->ended) {
        return ISTLE_OK;
    }
    if (istle_error(context, kind, problem, NULL, &failure) != ISTLE_OK ||
        queue_close(context, websocket, code, "", 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    end(websocket, context, failure, code, "", 0);
    return ISTLE_OK;
}

static istle_status refuse_frame(istle_context *context, struct websocket *websocket,
                                 const char *problem) {
    return refuse(context, websocket, CODE_PROTOCOL_ERROR, "invalid-websocket", problem);
}

/* Closes the connection, and wakes the fibers that wait for it, which then find that it is over. */
static istle_status shut(istle_context *context, struct websocket *websocket) {
    istle_stream_answer ignored;
    if (!websocket->open) {
        return ISTLE_OK;
    }
    websocket->open = false;
    empty(&websocket->output);
    websocket->output_start = 0;
    websocket->input.length = 0;
    websocket->input_start = 0;
    if ((websocket->reading >= 0 && istle_wake(context, websocket->reading) != ISTLE_OK) ||
        (websocket->writing >= 0 && istle_wake(context, websocket->writing) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    return istle_stream_close(context, websocket->connection, &ignored);
}

static istle_status get_kind(istle_context *context, istle_value error, const char **kind) {
    istle_value data;
    istle_value key;
    istle_value value;
    if (istle_error_data(context, error, &data) != ISTLE_OK ||
        istle_keyword(context, "kind", &key) != ISTLE_OK ||
        istle_table_get(context, data, key, &value) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_get_keyword(context, value, kind);
}

/*
 * Ends the conversation because the connection failed, with its error, or NULL when it only ended.
 * One that the other side dropped says so with a code, as when it ends.
 */
static istle_status lose(istle_context *context, struct websocket *websocket, istle_value error) {
    const char *kind = "connection-closed";
    if (!websocket->ended) {
        if (error != NULL && get_kind(context, error, &kind) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (strcmp(kind, "connection-closed") == 0 &&
            closed_error(context, CODE_LOST, "", 0, &error) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        end(websocket, context, error, CODE_LOST, "", 0);
    }
    return shut(context, websocket);
}

/* --- Receiving frames --- */

/* Whether a close frame can have this code. */
static bool is_code(int code) {
    return (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1014) ||
           (code >= 3000 && code <= 4999);
}

/* A close frame arrived whole. It is answered with the same code, unless it is an answer itself. */
static istle_status take_close(istle_context *context, struct websocket *websocket) {
    const char *reason = websocket->control + 2;
    size_t length = websocket->control_length;
    size_t reason_length = length < 2 ? 0 : length - 2;
    int code = CODE_NONE;
    istle_value text;
    websocket->close_received = true;
    if (websocket->ended) {
        return ISTLE_OK;
    }
    if (length > 0) {
        code = length < 2 ? 0
                          : (unsigned char)websocket->control[0] << 8 |
                                (unsigned char)websocket->control[1];
        if (!is_code(code)) {
            return refuse_frame(context, websocket, "the code of a close frame is not valid");
        }
        if (istle_string(context, reason, reason_length, &text) != ISTLE_OK) {
            return refuse(context, websocket, CODE_INVALID_TEXT, "invalid-websocket",
                          "the reason of a close frame is not UTF-8");
        }
    }
    istle_value failure = NULL;
    if (code != CODE_NORMAL && code != CODE_GOING_AWAY && code != CODE_NONE &&
        closed_error(context, code, reason, reason_length, &failure) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (queue_close(context, websocket, code, "", 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    end(websocket, context, failure, code, reason, reason_length);
    return ISTLE_OK;
}

/* A frame arrived whole. */
static istle_status end_frame(istle_context *context, struct websocket *websocket) {
    enum opcode opcode = websocket->header[0] & 0x0f;
    websocket->header_length = 0;
    websocket->in_payload = false;
    if (opcode == OPCODE_CLOSE) {
        return take_close(context, websocket);
    }
    if (opcode == OPCODE_PING) {
        /* Answered in order, unless the other side sends pings and does not read the answers. */
        if (!websocket->ended && !websocket->pong_waiting &&
            websocket->output.length - websocket->output_start < KEPT_SIZE) {
            return queue_frame(context, websocket, OPCODE_PONG, websocket->control,
                               websocket->control_length);
        }
        websocket->pong_waiting = true;
        websocket->pong_length = websocket->control_length;
        memcpy(websocket->pong, websocket->control, websocket->control_length);
    } else if (opcode != OPCODE_PONG && !websocket->ended) {
        websocket->complete = (websocket->header[0] & 0x80) != 0;
        websocket->in_message = !websocket->complete;
    }
    return ISTLE_OK;
}

/* How many bytes the header has, as far as its first two say. */
static size_t header_size(const unsigned char *header, size_t length) {
    if (length < 2) {
        return 2;
    }
    size_t size = header[1] & 0x7f;
    return 2 + (size == 126 ? 2 : size == 127 ? 8 : 0) + ((header[1] & 0x80) != 0 ? 4 : 0);
}

/* The header of a frame arrived whole. */
static istle_status begin_frame(istle_context *context, struct websocket *websocket) {
    const unsigned char *header = websocket->header;
    enum opcode opcode = header[0] & 0x0f;
    bool final = (header[0] & 0x80) != 0;
    bool masked = (header[1] & 0x80) != 0;
    uint64_t length = header[1] & 0x7f;
    if (length > CONTROL_LIMIT) {
        size_t size = length == 126 ? 2 : 8;
        length = 0;
        for (size_t i = 0; i < size; i++) {
            length = length << 8 | header[2 + i];
        }
        if (length <= (size == 2 ? CONTROL_LIMIT : UINT16_MAX) || length > INT64_MAX) {
            return refuse_frame(context, websocket, "the length of a frame is not valid");
        }
    }
    if ((header[0] & 0x70) != 0) {
        return refuse_frame(context, websocket, "a frame uses an extension that nobody agreed on");
    }
    if (masked != websocket->server) {
        return refuse_frame(context, websocket,
                            masked ? "a frame of a server is masked"
                                   : "a frame of a client is not masked");
    }
    switch (opcode) {
    case OPCODE_CLOSE:
    case OPCODE_PING:
    case OPCODE_PONG:
        if (!final || length > CONTROL_LIMIT) {
            return refuse_frame(context, websocket, "a control frame is too long or in parts");
        }
        websocket->control_length = 0;
        break;
    case OPCODE_CONTINUATION:
        if (!websocket->in_message && !websocket->ended) {
            return refuse_frame(context, websocket, "a frame goes on with no message");
        }
        break;
    case OPCODE_TEXT:
    case OPCODE_BINARY:
        if (websocket->in_message) {
            return refuse_frame(context, websocket, "a message starts inside another");
        }
        websocket->text = opcode == OPCODE_TEXT;
        break;
    default:
        return refuse_frame(context, websocket, "a frame is of an unknown kind");
    }
    websocket->in_payload = true;
    websocket->remaining = length;
    websocket->mask_position = 0;
    if (opcode < OPCODE_CLOSE && !websocket->ended &&
        length > (uint64_t)websocket->limit - websocket->message.length) {
        return refuse(context, websocket, CODE_TOO_LARGE, "message-too-large",
                      "the message is larger than the limit");
    }
    return ISTLE_OK;
}

/* Bytes of the frame itself. Those of messages are dropped once the conversation ended. */
static void take_payload(struct websocket *websocket, const char *bytes, size_t length) {
    char *start;
    if ((websocket->header[0] & 0x0f) >= OPCODE_CLOSE) {
        start = websocket->control + websocket->control_length;
        memcpy(start, bytes, length);
        websocket->control_length += length;
    } else if (websocket->ended) {
        return;
    } else {
        add_bytes(&websocket->message, bytes, length);
        start = websocket->message.start + websocket->message.length - length;
    }
    if (websocket->server) {
        size_t size = header_size(websocket->header, 2);
        apply_mask(start, length, websocket->header + size - 4, websocket->mask_position);
        websocket->mask_position += length;
    }
}

/* Takes bytes until they run out, a message is complete or nothing else matters. */
static istle_status take(istle_context *context, struct websocket *websocket, const char *bytes,
                         size_t length, size_t *used) {
    *used = 0;
    while (!websocket->complete && !websocket->close_received && !websocket->out_of_step) {
        if (websocket->in_payload && websocket->remaining == 0) {
            if (end_frame(context, websocket) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
        } else if (*used == length) {
            break;
        } else if (websocket->in_payload) {
            size_t part = length - *used;
            if (part > websocket->remaining) {
                part = (size_t)websocket->remaining;
            }
            take_payload(websocket, bytes + *used, part);
            websocket->remaining -= part;
            *used += part;
        } else {
            websocket->header[websocket->header_length++] = (unsigned char)bytes[(*used)++];
            if (websocket->header_length ==
                    header_size(websocket->header, websocket->header_length) &&
                begin_frame(context, websocket) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
        }
    }
    return ISTLE_OK;
}

/*
 * Reads once, unless there are bytes left from before, and takes them. The answer is that of the
 * connection.
 */
static istle_status advance(istle_context *context, struct websocket *websocket,
                            istle_stream_answer *answer) {
    char bytes[INPUT_SIZE];
    size_t used;
    struct bytes *input = &websocket->input;
    *answer = (istle_stream_answer){.state = ISTLE_STREAM_READY, .wait.descriptor = -1};
    if (websocket->input_start < input->length) {
        if (take(context, websocket, input->start + websocket->input_start,
                 input->length - websocket->input_start, &used) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        websocket->input_start += used;
        return ISTLE_OK;
    }
    if (istle_stream_read(context, websocket->connection, bytes, sizeof bytes, answer) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (answer->state == ISTLE_STREAM_NOT_READY) {
        websocket->reading = answer->wait.descriptor;
    }
    if (answer->state != ISTLE_STREAM_READY) {
        return ISTLE_OK;
    }
    websocket->pinged = false;
    if (istle_limit_spend(context, answer->count / BYTES_IN_A_STEP + 1, answer->count) !=
            ISTLE_OK ||
        take(context, websocket, bytes, answer->count, &used) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_free(input->start);
    *input = (struct bytes){0};
    websocket->input_start = 0;
    add_bytes(input, bytes + used, answer->count - used);
    return ISTLE_OK;
}

/* --- The closing handshake --- */

/* Reads and drops what already arrived, or closing would take back what was just sent. */
static istle_status drain(istle_context *context, struct websocket *websocket) {
    char bytes[INPUT_SIZE];
    istle_stream_answer answer = {.state = ISTLE_STREAM_READY};
    for (int i = 0; i < READS_IN_A_ROW && answer.state == ISTLE_STREAM_READY; i++) {
        if (istle_stream_read(context, websocket->connection, bytes, sizeof bytes, &answer) !=
            ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/*
 * After the conversation ended: sends the close frame, waits for that of the other side, dropping
 * what comes before it, and closes the connection. Gives the wait in *wait while it has to wait,
 * and otherwise the connection is closed.
 */
static istle_status finish(istle_context *context, struct websocket *websocket, istle_wait *wait) {
    istle_stream_answer answer;
    for (int reads = 0; websocket->open; reads++) {
        int64_t left = websocket->deadline - read_clock();
        if (flush(context, websocket, &answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer.state == ISTLE_STREAM_READY) {
            if (websocket->out_of_step && drain(context, websocket) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            if (websocket->out_of_step || websocket->close_received) {
                return shut(context, websocket);
            }
            if (reads == READS_IN_A_ROW) {
                *wait = (istle_wait){.descriptor = -1}; /* only a turn for the others */
                return ISTLE_OK;
            }
            if (left > 0 && advance(context, websocket, &answer) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
        }
        if (left <= 0 || answer.state == ISTLE_STREAM_ERROR || answer.state == ISTLE_STREAM_END) {
            return shut(context, websocket);
        }
        if (answer.state == ISTLE_STREAM_NOT_READY) {
            *wait = answer.wait;
            wait->timeout = wait->timeout == 0 || wait->timeout > left ? left : wait->timeout;
            return ISTLE_OK;
        }
    }
    return ISTLE_OK;
}

/* --- Functions --- */

/* Closing it as any stream does not wait: the close frame goes only if it can right away. */
static istle_status close_now(istle_context *context, void *data, istle_stream_answer *answer) {
    struct websocket *websocket = data;
    istle_stream_answer ignored;
    (void)answer;
    if (!websocket->open) {
        return ISTLE_OK;
    }
    if (!websocket->ended) {
        if (queue_close(context, websocket, CODE_NORMAL, "", 0) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        end(websocket, context, NULL, CODE_NORMAL, "", 0);
    }
    if (flush(context, websocket, &ignored) != ISTLE_OK || drain(context, websocket) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return shut(context, websocket);
}

static const istle_stream_operations websocket_operations = {.close = close_now};
static const istle_resource_type websocket_type = {
    .name = "websocket", .release = release_websocket, .stream = &websocket_operations};

/* Adds the name of the function to the latest fault. */
static istle_status fault_in(istle_context *context, const char *function) {
    char message[MESSAGE_SIZE];
    snprintf(message, sizeof message, "%s: %s", function, istle_fault_message(context));
    return istle_fault(context, message);
}

/* Gives the websocket, or NULL after a fault. */
static struct websocket *get_websocket(istle_context *context, const char *function,
                                       istle_value value) {
    void *data;
    if (istle_get_resource(context, value, &websocket_type, &data) != ISTLE_OK) {
        fault_in(context, function);
        return NULL;
    }
    return data;
}

istle_status websockets_create(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    bool server;
    int64_t limit;
    if (count != 4) {
        return istle_fault(context, "create-websocket: expected 4 arguments");
    }
    if (istle_get_boolean(context, arguments[1], &server) != ISTLE_OK ||
        istle_get_integer(context, arguments[2], &limit) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct websocket *websocket = istle_allocate(sizeof *websocket);
    *websocket = (struct websocket){.connection = istle_pin(context, arguments[0]),
                                    .protocol = istle_pin(context, arguments[3]),
                                    .server = server,
                                    .open = true,
                                    .limit = limit,
                                    .reading = -1,
                                    .writing = -1};
    *result = istle_resource(context, &websocket_type, websocket);
    return ISTLE_OK;
}

istle_status websockets_protocol(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    if (count != 1) {
        return istle_fault(context, "websockets/protocol: expected a websocket");
    }
    struct websocket *websocket = get_websocket(context, "websockets/protocol", arguments[0]);
    if (websocket == NULL) {
        return ISTLE_FAULT;
    }
    *result = websocket->protocol;
    return ISTLE_OK;
}

/* What sending gives once the conversation ended: the same error as receiving, or one of its own.
 */
static istle_status refuse_message(istle_context *context, const struct websocket *websocket,
                                   istle_value *result) {
    if (websocket->failure != NULL) {
        *result = websocket->failure;
        return ISTLE_OK;
    }
    return closed_error(context, websocket->code, websocket->reason, websocket->reason_length,
                        result);
}

/*
 * What sending gives after the connection refused bytes. The other side may have closed the
 * websocket before it went away, which only receiving finds out, so only a limit of time ends the
 * conversation here.
 */
static istle_status fail_to_send(istle_context *context, struct websocket *websocket,
                                 const istle_stream_answer *answer, istle_value *result) {
    const char *kind = "connection-closed";
    if (answer->state == ISTLE_STREAM_ERROR) {
        if (get_kind(context, answer->error, &kind) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        *result = answer->error;
    }
    if (strcmp(kind, "connection-closed") == 0) {
        return closed_error(context, CODE_LOST, "", 0, result);
    }
    return strcmp(kind, "timed-out") == 0 ? lose(context, websocket, answer->error) : ISTLE_OK;
}

/* Waits until the bytes of a message left. Its arguments are the websocket and their end. */
static istle_status finish_sending(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    int64_t target;
    istle_stream_answer answer = {.state = ISTLE_STREAM_READY};
    struct websocket *websocket = get_websocket(context, "websockets/send-message", arguments[0]);
    if (websocket == NULL || istle_get_integer(context, arguments[1], &target) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (websocket->open && !websocket->write_failed && websocket->written < (uint64_t)target &&
        flush(context, websocket, &answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (websocket->written >= (uint64_t)target) {
        return ISTLE_OK;
    }
    if (!websocket->open) {
        return refuse_message(context, websocket, result);
    }
    if (websocket->write_failed) {
        return fail_to_send(context, websocket, &answer, result);
    }
    return istle_pause(context, &answer.wait, finish_sending, count, arguments);
}

/* Waits for the frames before it to leave, and queues the message. */
istle_status websockets_send(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    istle_stream_answer answer = {.state = ISTLE_STREAM_READY};
    const char *bytes;
    size_t length;
    if (count != 2) {
        return istle_fault(context, "websockets/send-message: expected a websocket and a message");
    }
    struct websocket *websocket = get_websocket(context, "websockets/send-message", arguments[0]);
    if (websocket == NULL) {
        return ISTLE_FAULT;
    }
    bool text = istle_type_of(arguments[1]) == ISTLE_STRING;
    if (!text && istle_type_of(arguments[1]) != ISTLE_BUFFER) {
        return istle_fault(context, "websockets/send-message: expected a string or a buffer");
    }
    if (websocket->ended) {
        return refuse_message(context, websocket, result);
    }
    if (flush(context, websocket, &answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (websocket->write_failed) {
        return fail_to_send(context, websocket, &answer, result);
    }
    if (answer.state == ISTLE_STREAM_NOT_READY) {
        return istle_pause(context, &answer.wait, websockets_send, count, arguments);
    }
    if ((text ? istle_get_string(context, arguments[1], &bytes, &length)
              : istle_get_buffer(context, arguments[1], &bytes, &length)) != ISTLE_OK ||
        istle_limit_spend(context, length / BYTES_IN_A_STEP + 1, length) != ISTLE_OK ||
        queue_frame(context, websocket, text ? OPCODE_TEXT : OPCODE_BINARY, bytes, length) !=
            ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const istle_value sending[] = {arguments[0],
                                   istle_integer(context, (int64_t)websocket->queued)};
    return finish_sending(context, 2, sending, result);
}

/* Gives the message that arrived, unless its text is not UTF-8, and gets ready for the next. */
static istle_status give_message(istle_context *context, struct websocket *websocket, bool *given,
                                 istle_value *result) {
    struct bytes *message = &websocket->message;
    const char *start = message->start == NULL ? "" : message->start;
    if (istle_limit_spend(context, message->length / BYTES_IN_A_STEP + 1, message->length) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!websocket->text) {
        *result = istle_buffer(context, start, message->length);
    } else if (istle_string(context, start, message->length, result) != ISTLE_OK) {
        return refuse(context, websocket, CODE_INVALID_TEXT, "invalid-websocket",
                      "a message of text is not UTF-8");
    }
    websocket->complete = false;
    empty(message);
    *given = true;
    return ISTLE_OK;
}

/*
 * The connection waited for as long as its limit. The first time, a ping asks whether the other
 * side is still there; if nothing arrived since then, it is not.
 */
static istle_status check_presence(istle_context *context, struct websocket *websocket,
                                   istle_value error) {
    const char *kind;
    if (get_kind(context, error, &kind) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (strcmp(kind, "timed-out") != 0 || websocket->pinged) {
        return lose(context, websocket, error);
    }
    websocket->pinged = true;
    return queue_frame(context, websocket, OPCODE_PING, "", 0);
}

istle_status websockets_receive(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    istle_stream_answer answer;
    if (count != 1) {
        return istle_fault(context, "websockets/receive-message: expected a websocket");
    }
    struct websocket *websocket =
        get_websocket(context, "websockets/receive-message", arguments[0]);
    if (websocket == NULL) {
        return ISTLE_FAULT;
    }
    for (int reads = 0; !websocket->ended; reads++) {
        bool given = false;
        if (websocket->complete) {
            if (give_message(context, websocket, &given, result) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            if (given) {
                return ISTLE_OK;
            }
            break;
        }
        if (reads == READS_IN_A_ROW) {
            const istle_wait turn = {.descriptor = -1};
            return istle_pause(context, &turn, websockets_receive, count, arguments);
        }
        /* What waits to leave goes on, but receiving does not wait for it. */
        if (flush(context, websocket, &answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer.state == ISTLE_STREAM_ERROR) {
            istle_value ignored;
            if (fail_to_send(context, websocket, &answer, &ignored) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            continue;
        }
        bool blocked = answer.state == ISTLE_STREAM_NOT_READY;
        if (advance(context, websocket, &answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer.state == ISTLE_STREAM_NOT_READY) {
            if (blocked && (answer.wait.timeout == 0 || answer.wait.timeout > BLOCKED_TIME)) {
                answer.wait.timeout = BLOCKED_TIME;
            }
            return istle_pause(context, &answer.wait, websockets_receive, count, arguments);
        }
        if ((answer.state == ISTLE_STREAM_END && lose(context, websocket, NULL) != ISTLE_OK) ||
            (answer.state == ISTLE_STREAM_ERROR &&
             check_presence(context, websocket, answer.error) != ISTLE_OK)) {
            return ISTLE_FAULT;
        }
    }
    istle_wait wait = {.descriptor = -1};
    if (finish(context, websocket, &wait) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (websocket->open) {
        return istle_pause(context, &wait, websockets_receive, count, arguments);
    }
    if (websocket->failure != NULL) {
        *result = websocket->failure;
    }
    return ISTLE_OK;
}

/* Goes on with the closing handshake of the only argument. */
static istle_status finish_closing(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    (void)result;
    istle_wait wait = {.descriptor = -1};
    struct websocket *websocket = get_websocket(context, "websockets/close", arguments[0]);
    if (websocket == NULL || finish(context, websocket, &wait) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return websocket->open ? istle_pause(context, &wait, finish_closing, count, arguments)
                           : ISTLE_OK;
}

istle_status websockets_close(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    int64_t code = CODE_NORMAL;
    const char *reason = "";
    size_t length = 0;
    if (count < 1 || count > 3) {
        return istle_fault(context,
                           "websockets/close: expected a websocket and, optionally, a code "
                           "and a reason");
    }
    struct websocket *websocket = get_websocket(context, "websockets/close", arguments[0]);
    if (websocket == NULL) {
        return ISTLE_FAULT;
    }
    if (count > 1 && (istle_type_of(arguments[1]) != ISTLE_INTEGER ||
                      istle_get_integer(context, arguments[1], &code) != ISTLE_OK || code < 0 ||
                      code > UINT16_MAX || !is_code((int)code))) {
        return istle_fault(context, "websockets/close: expected a code that can be sent, such as "
                                    "1000 or one from 3000 to 4999");
    }
    if (count > 2 && (istle_type_of(arguments[2]) != ISTLE_STRING ||
                      istle_get_string(context, arguments[2], &reason, &length) != ISTLE_OK ||
                      length > REASON_LIMIT)) {
        return istle_fault(context,
                           "websockets/close: expected a reason, a string of at most 123 bytes");
    }
    if (!websocket->ended) {
        if (queue_close(context, websocket, (int)code, reason, length) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        end(websocket, context, NULL, (int)code, reason, length);
    }
    return finish_closing(context, 1, arguments, result);
}
