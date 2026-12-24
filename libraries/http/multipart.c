#define _DEFAULT_SOURCE /* glibc hides getentropy from -std=c11 */

#include "multipart.h"

#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <unistd.h>

enum {
    WINDOW_SIZE = 65536,      /* the most bytes of a stream held at once */
    HEAD_LIMIT = 8192,        /* for the headers of a part */
    BOUNDARY_LIMIT = 70,      /* that RFC 2046 sets */
    EPILOGUE_LIMIT = 65536,   /* the most that is read, and dropped, after the last part */
    FILLS_EACH_TURN = 16,     /* how many windows are skipped before the other fibers run */
    BOUNDARY_RANDOM_SIZE = 16 /* in bytes */
};

/* --- Reading parts --- */

/* What comes next. */
enum place {
    PLACE_BODY,           /* the body of a part, or what comes before the first one */
    PLACE_DELIMITER_LINE, /* the rest of the line of a delimiter */
    PLACE_HEAD,           /* the headers of a part */
    PLACE_EPILOGUE,       /* what comes after the last part, which means nothing */
    PLACE_DONE,
    PLACE_FAILED
};

struct parts {
    istle_value source; /* pinned: a stream or a buffer */
    bool streaming;
    bool ended; /* the source has nothing more to give */
    enum place place;
    bool too_large;     /* once it failed: whether a part was too large, and not malformed */
    const char *reason; /* of the failure */
    bool at_start;      /* a delimiter here needs no line break before it */
    int64_t number;     /* of the current part, from 1, or 0 before the first */
    int64_t size;       /* bytes of the current part so far, or of the epilogue */
    int64_t limit;
    int fills; /* since the other fibers ran */
    /* Bytes that arrived and are not used yet, from start to end: of the window, or of the buffer.
     */
    const char *bytes;
    size_t start;
    size_t end;
    char *window; /* NULL for a buffer */
    size_t delimiter_length;
    char delimiter[4 + BOUNDARY_LIMIT]; /* a line break, two hyphens and the boundary */
};

/* The body of a part. */
struct part {
    istle_value parts; /* pinned */
    int64_t number;
};

static void fail(struct parts *parts, bool too_large, const char *reason) {
    parts->place = PLACE_FAILED;
    parts->too_large = too_large;
    parts->reason = reason;
}

static istle_status answer_failure(istle_context *context, const struct parts *parts,
                                   istle_stream_answer *answer) {
    char message[200];
    answer->state = ISTLE_STREAM_ERROR;
    answer->count = 0;
    snprintf(message, sizeof message, "the multipart body is not accepted: %s", parts->reason);
    return istle_error(context, parts->too_large ? "part-too-large" : "invalid-multipart", message,
                       NULL, &answer->error);
}

/* Reads more of a source that has not ended. It is ready even if that only found the end. */
static istle_status fill(istle_context *context, struct parts *parts, istle_stream_answer *answer) {
    size_t left = parts->end - parts->start;
    if (!parts->streaming) {
        parts->ended = true;
        return ISTLE_OK;
    }
    if (parts->start > 0) {
        memmove(parts->window, parts->window + parts->start, left);
        parts->start = 0;
        parts->end = left;
    }
    if (istle_stream_read(context, parts->source, parts->window + left, WINDOW_SIZE - left,
                          answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (answer->state == ISTLE_STREAM_READY) {
        parts->end += answer->count;
        answer->count = 0;
        parts->fills++;
    } else if (answer->state == ISTLE_STREAM_END) {
        parts->ended = true;
        answer->state = ISTLE_STREAM_READY;
    }
    return istle_limit_spend(context, (parts->end - left) / 64 + 1, 0);
}

/*
 * How many of the bytes that arrived come before the next delimiter, or before what may turn out to
 * be one once more bytes arrive. *found is the length of a delimiter that is all there, or 0.
 */
static size_t count_before_delimiter(const struct parts *parts, size_t *found) {
    const char *bytes = parts->bytes + parts->start;
    size_t left = parts->end - parts->start;
    size_t position = 0;
    *found = 0;
    if (parts->at_start) {
        size_t length = parts->delimiter_length - 2;
        size_t compared = left < length ? left : length;
        if (memcmp(bytes, parts->delimiter + 2, compared) == 0) {
            *found = compared == length ? length : 0;
            return 0;
        }
    }
    while (position < left) {
        const char *next = memchr(bytes + position, '\r', left - position);
        if (next == NULL) {
            return left;
        }
        position = (size_t)(next - bytes);
        size_t compared =
            left - position < parts->delimiter_length ? left - position : parts->delimiter_length;
        if (memcmp(next, parts->delimiter, compared) == 0) {
            *found = compared == parts->delimiter_length ? compared : 0;
            return position;
        }
        position++;
    }
    return left;
}

/*
 * Goes over bytes of the body of a part, up to the capacity, and to where the delimiter starts,
 * which ends the body. *count says how many, which are the ones before the new start. When there
 * are none and the body goes on, more have to arrive.
 */
static void take_body(struct parts *parts, size_t capacity, size_t *count) {
    size_t found;
    size_t before = count_before_delimiter(parts, &found);
    *count = before < capacity ? before : capacity;
    if (parts->number > 0 && (uint64_t)(parts->limit - parts->size) < *count) {
        *count = 0;
        fail(parts, true, "a part is larger than the limit");
        return;
    }
    parts->start += *count;
    parts->size += (int64_t)*count;
    if (*count > 0) {
        parts->at_start = false;
    } else if (found > 0) {
        parts->start += found;
        parts->at_start = false;
        parts->place = PLACE_DELIMITER_LINE;
    } else if (parts->ended) {
        fail(parts, false, "it ends before its last delimiter");
    }
}

static void release_parts(void *data) {
    struct parts *parts = data;
    istle_unpin(parts->source);
    istle_free(parts->window);
    istle_free(parts);
}

static const istle_resource_type parts_type = {.name = "http-parts", .release = release_parts};

static istle_status read_part(istle_context *context, void *data, char *bytes, size_t capacity,
                              istle_stream_answer *answer) {
    const struct part *part = data;
    void *parts_data;
    if (istle_get_resource(context, part->parts, &parts_type, &parts_data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct parts *parts = parts_data;
    for (;;) {
        if (parts->place == PLACE_FAILED) {
            return answer_failure(context, parts, answer);
        }
        if (parts->place != PLACE_BODY || parts->number != part->number) {
            answer->state = ISTLE_STREAM_END;
            return ISTLE_OK;
        }
        const char *from = parts->bytes + parts->start;
        size_t count;
        take_body(parts, capacity, &count);
        if (count > 0) {
            memcpy(bytes, from, count);
            answer->count = count;
            return ISTLE_OK;
        }
        if (parts->place == PLACE_BODY) {
            if (fill(context, parts, answer) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            if (answer->state != ISTLE_STREAM_READY) {
                return ISTLE_OK;
            }
        }
    }
}

static void release_part(void *data) {
    struct part *part = data;
    istle_unpin(part->parts);
    istle_free(part);
}

static const istle_stream_operations part_operations = {.read = read_part};
static const istle_resource_type part_type = {
    .name = "http-part", .release = release_part, .stream = &part_operations};

istle_status http_open_parts(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    const char *boundary;
    size_t boundary_length;
    const char *bytes = NULL;
    size_t length = 0;
    int64_t limit = INT64_MAX;
    if (count != 3) {
        return istle_fault(context, "open-parts: expected 3 arguments");
    }
    bool streaming = istle_type_of(arguments[0]) == ISTLE_RESOURCE;
    if ((!streaming && istle_get_buffer(context, arguments[0], &bytes, &length) != ISTLE_OK) ||
        istle_get_string(context, arguments[1], &boundary, &boundary_length) != ISTLE_OK ||
        (istle_type_of(arguments[2]) != ISTLE_NIL &&
         istle_get_integer(context, arguments[2], &limit) != ISTLE_OK) ||
        istle_limit_spend(context, length / 64 + 1, streaming ? WINDOW_SIZE : 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (boundary_length == 0 || boundary_length > BOUNDARY_LIMIT) {
        return istle_error(
            context, "invalid-multipart",
            "the multipart body is not accepted: its boundary must have from 1 to 70 "
            "bytes",
            NULL, result);
    }
    struct parts *parts = istle_allocate(sizeof *parts);
    *parts = (struct parts){.source = istle_pin(context, arguments[0]),
                            .streaming = streaming,
                            .at_start = true,
                            .limit = limit,
                            .bytes = bytes,
                            .end = length,
                            .delimiter = "\r\n--",
                            .delimiter_length = 4 + boundary_length};
    memcpy(parts->delimiter + 4, boundary, boundary_length);
    if (streaming) {
        parts->window = istle_allocate(WINDOW_SIZE);
        parts->bytes = parts->window;
    }
    *result = istle_resource(context, &parts_type, parts);
    return ISTLE_OK;
}

/* Goes over the rest of the line of a delimiter. Gives false when more bytes have to arrive. */
static bool take_delimiter_line(struct parts *parts) {
    const char *bytes = parts->bytes + parts->start;
    size_t left = parts->end - parts->start;
    size_t spaces = 0;
    if (left >= 2 && bytes[0] == '-' && bytes[1] == '-') {
        parts->start += 2;
        parts->size = 0;
        parts->place = PLACE_EPILOGUE;
        return true;
    }
    while (spaces < left && (bytes[spaces] == ' ' || bytes[spaces] == '\t')) {
        spaces++;
    }
    if (left - spaces >= 2 && bytes[spaces] == '\r' && bytes[spaces + 1] == '\n') {
        parts->start += spaces + 2;
        parts->place = PLACE_HEAD;
        return true;
    }
    bool possible = spaces == left || (left - spaces == 1 && bytes[spaces] == '\r') ||
                    (left == 1 && bytes[0] == '-');
    if (!possible || spaces > HEAD_LIMIT) {
        fail(parts, false, "a delimiter does not end its line");
        return true;
    }
    return false;
}

/*
 * Finds the headers of a part, whose length it gives without the empty line after them. Gives false
 * when more bytes have to arrive.
 */
static bool take_head(struct parts *parts, size_t *length) {
    const char *bytes = parts->bytes + parts->start;
    size_t left = parts->end - parts->start;
    size_t searched = left < HEAD_LIMIT + 4 ? left : HEAD_LIMIT + 4;
    if (left >= 2 && bytes[0] == '\r' && bytes[1] == '\n') {
        *length = 0;
        parts->start += 2;
    } else {
        size_t i = 0;
        while (i + 4 <= searched && memcmp(bytes + i, "\r\n\r\n", 4) != 0) {
            i++;
        }
        if (i + 4 > searched) {
            if (searched < HEAD_LIMIT + 4) {
                return false;
            }
            fail(parts, false, "the headers of a part are larger than 8 KiB");
            return true;
        }
        *length = i;
        parts->start += i + 4;
    }
    parts->place = PLACE_BODY;
    parts->number++;
    parts->size = 0;
    return true;
}

/* A vector with the headers of the part that starts here and a stream with its body. */
static istle_status give_part(istle_context *context, istle_value handle, const char *head,
                              size_t length, int64_t number, istle_value *result) {
    struct part *part = istle_allocate(sizeof *part);
    *part = (struct part){.parts = istle_pin(context, handle), .number = number};
    const istle_value pair[] = {istle_buffer(context, head, length),
                                istle_resource(context, &part_type, part)};
    *result = istle_vector(context, 2, pair);
    return ISTLE_OK;
}

/* Goes over what can be used of the bytes that arrived. Gives false when more have to arrive. */
static bool skip(struct parts *parts) {
    size_t count = parts->end - parts->start;
    switch (parts->place) {
    case PLACE_BODY:
        take_body(parts, WINDOW_SIZE, &count);
        return count > 0 || parts->place != PLACE_BODY;
    case PLACE_DELIMITER_LINE:
        return take_delimiter_line(parts);
    case PLACE_EPILOGUE:
        parts->start = parts->end;
        parts->size += (int64_t)count;
        if (parts->ended || !parts->streaming || parts->size > EPILOGUE_LIMIT) {
            parts->place = PLACE_DONE;
            return true;
        }
        return false;
    default:
        return false;
    }
}

istle_status http_next_part(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    void *data;
    if (count != 1) {
        return istle_fault(context, "next-part: expected 1 argument");
    }
    if (istle_get_resource(context, arguments[0], &parts_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct parts *parts = data;
    for (;;) {
        istle_stream_answer answer = {.state = ISTLE_STREAM_READY, .wait.descriptor = -1};
        if (parts->place == PLACE_DONE) {
            return ISTLE_OK;
        }
        if (parts->place == PLACE_FAILED) {
            istle_status status = answer_failure(context, parts, &answer);
            *result = answer.error;
            return status;
        }
        if (parts->place == PLACE_HEAD) {
            const char *head = parts->bytes + parts->start;
            size_t length;
            if (take_head(parts, &length)) {
                if (parts->place == PLACE_FAILED) {
                    continue;
                }
                return give_part(context, arguments[0], head, length, parts->number, result);
            }
        } else if (skip(parts)) {
            continue;
        }
        if (parts->ended) {
            fail(parts, false,
                 parts->place == PLACE_HEAD ? "it ends in the middle of the headers of a part"
                                            : "it ends before its last delimiter");
            continue;
        }
        if (parts->fills >= FILLS_EACH_TURN) { /* a large part may be skipped whole */
            parts->fills = 0;
            return istle_pause(context, &answer.wait, http_next_part, count, arguments);
        }
        if (fill(context, parts, &answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer.state == ISTLE_STREAM_NOT_READY) {
            return istle_pause(context, &answer.wait, http_next_part, count, arguments);
        }
        if (answer.state == ISTLE_STREAM_ERROR) {
            *result = answer.error;
            return ISTLE_OK;
        }
    }
}

/* --- Headers --- */

static bool is_blank(char byte) { return byte == ' ' || byte == '\t'; }

/* Leaves out the blanks at both ends. */
static void trim(const char **bytes, size_t *length) {
    while (*length > 0 && is_blank(**bytes)) {
        (*bytes)++;
        (*length)--;
    }
    while (*length > 0 && is_blank((*bytes)[*length - 1])) {
        (*length)--;
    }
}

static istle_status lower_string(istle_context *context, const char *bytes, size_t length,
                                 istle_value *result) {
    char *lower = istle_allocate(length + 1);
    for (size_t i = 0; i < length; i++) {
        lower[i] = (char)(bytes[i] >= 'A' && bytes[i] <= 'Z' ? bytes[i] + ('a' - 'A') : bytes[i]);
    }
    istle_status status = istle_string(context, lower, length, result);
    istle_free(lower);
    return status;
}

/* A position in the text of a header, from start to end. */
struct text {
    const char *start;
    const char *end;
};

/* Takes the bytes up to one of these, or up to the end, without the blanks around them. */
static void take_until(struct text *text, const char *stops, const char **bytes, size_t *length) {
    *bytes = text->start;
    while (text->start < text->end && strchr(stops, *text->start) == NULL) {
        text->start++;
    }
    *length = (size_t)(text->start - *bytes);
    trim(bytes, length);
}

/*
 * Takes the value of a parameter. Between quotes, it goes up to the next quote: browsers write one
 * inside a name as %22, and a backslash as it is, so a backslash means nothing here.
 */
static bool take_value(struct text *text, const char **bytes, size_t *length) {
    while (text->start < text->end && is_blank(*text->start)) {
        text->start++;
    }
    if (text->start == text->end || *text->start != '"') {
        take_until(text, ";,\"", bytes, length);
        return *length > 0 && (text->start == text->end || *text->start == ';');
    }
    *bytes = ++text->start;
    const char *quote = memchr(text->start, '"', (size_t)(text->end - text->start));
    if (quote == NULL) {
        return false;
    }
    const char *after;
    size_t after_length;
    *length = (size_t)(quote - *bytes);
    text->start = quote + 1;
    take_until(text, ";", &after, &after_length);
    return after_length == 0;
}

istle_status http_parse_parameters(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    enum { PARAMETER_LIMIT = 16 };
    istle_value pairs[2 * PARAMETER_LIMIT];
    size_t pair_count = 0;
    const char *bytes;
    size_t length;
    istle_value first;
    if (count != 1) {
        return istle_fault(context, "parse-parameters: expected 1 argument");
    }
    if (istle_get_string(context, arguments[0], &bytes, &length) != ISTLE_OK ||
        istle_limit_spend(context, length / 64 + 1, 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct text text = {bytes, bytes + length};
    take_until(&text, ";", &bytes, &length);
    if (lower_string(context, bytes, length, &first) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    while (text.start < text.end) {
        text.start++; /* the semicolon */
        take_until(&text, "=;\"", &bytes, &length);
        if (length == 0 && (text.start == text.end || *text.start == ';')) {
            continue;
        }
        if (length == 0 || text.start == text.end || *text.start != '=' ||
            pair_count == PARAMETER_LIMIT) {
            return ISTLE_OK;
        }
        text.start++;
        if (lower_string(context, bytes, length, &pairs[2 * pair_count]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (!take_value(&text, &bytes, &length)) {
            return ISTLE_OK;
        }
        if (istle_string(context, bytes, length, &pairs[2 * pair_count + 1]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        pair_count++;
    }
    const istle_value table = istle_table(context, pair_count, pairs);
    size_t different;
    istle_value *kept;
    if (istle_get_pairs(context, table, &different, &kept) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_free(kept);
    if (different == pair_count) { /* or readers could disagree about which one counts */
        const istle_value both[] = {first, table};
        *result = istle_vector(context, 2, both);
    }
    return ISTLE_OK;
}

istle_status http_random_boundary(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    static const char digits[] = "0123456789abcdef";
    unsigned char bytes[BOUNDARY_RANDOM_SIZE];
    char text[2 * BOUNDARY_RANDOM_SIZE];
    (void)arguments;
    if (count != 0) {
        return istle_fault(context, "random-boundary: expected no arguments");
    }
    if (getentropy(bytes, sizeof bytes) != 0) {
        return istle_fault(context, "the operating system gave no random bytes");
    }
    for (size_t i = 0; i < sizeof bytes; i++) {
        text[2 * i] = digits[bytes[i] >> 4];
        text[2 * i + 1] = digits[bytes[i] & 15];
    }
    return istle_string(context, text, sizeof text, result);
}
