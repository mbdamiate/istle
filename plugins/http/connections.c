#define _DEFAULT_SOURCE /* glibc hides clock_gettime from -std=c11 */

#include "connections.h"

#include <string.h>
#include <time.h>

/* A connection that nobody uses now. */
struct idle {
    istle_value connection; /* pinned */
    istle_value key;        /* pinned: a string */
    int64_t since;          /* when it was kept */
};

struct connections {
    bool closed;
    int64_t idle_limit; /* in milliseconds */
    size_t count_limit;
    size_t count;
    struct idle *idle; /* the oldest first */
};

static int64_t read_clock(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

/* --- Kept connections --- */

/* Takes one out of those that are kept. Its values stay pinned. */
static struct idle remove_idle(struct connections *connections, size_t position) {
    struct idle idle = connections->idle[position];
    connections->count--;
    memmove(connections->idle + position, connections->idle + position + 1,
            (connections->count - position) * sizeof idle);
    return idle;
}

static void forget(struct idle idle) {
    istle_unpin(idle.connection);
    istle_unpin(idle.key);
}

/* Closes a connection that nobody will use. What goes wrong then matters to no request. */
static istle_status discard(istle_context *context, struct connections *connections,
                            size_t position) {
    istle_stream_answer answer;
    struct idle idle = remove_idle(connections, position);
    istle_status status = istle_stream_close(context, idle.connection, &answer);
    forget(idle);
    return status;
}

static istle_status close_connections(istle_context *context, void *data,
                                      istle_stream_answer *answer) {
    struct connections *connections = data;
    (void)answer;
    connections->closed = true;
    while (connections->count > 0) {
        if (discard(context, connections, connections->count - 1) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* Letting go of the connections closes them, as nothing else refers to them. */
static void release_connections(void *data) {
    struct connections *connections = data;
    for (size_t i = 0; i < connections->count; i++) {
        forget(connections->idle[i]);
    }
    istle_free(connections->idle);
    istle_free(connections);
}

static const istle_stream_operations connections_operations = {.close = close_connections};
static const istle_resource_type connections_type = {
    .name = "http-connections", .release = release_connections, .stream = &connections_operations};

istle_status http_create_connections(istle_context *context, size_t count,
                                     const istle_value *arguments, istle_value *result) {
    int64_t idle_limit;
    int64_t count_limit;
    if (count != 2) {
        return istle_fault(context, "create-connections: expected 2 arguments");
    }
    if (istle_get_integer(context, arguments[0], &idle_limit) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &count_limit) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct connections *connections = istle_allocate(sizeof *connections);
    *connections =
        (struct connections){.idle_limit = idle_limit, .count_limit = (size_t)count_limit};
    *result = istle_resource(context, &connections_type, connections);
    return ISTLE_OK;
}

istle_status http_keep_connection(istle_context *context, istle_value value, istle_value key,
                                  istle_value connection, bool *kept) {
    void *data;
    *kept = false;
    if (istle_get_resource(context, value, &connections_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct connections *connections = data;
    if (connections->closed || connections->count_limit == 0) {
        return ISTLE_OK;
    }
    if (connections->count == connections->count_limit &&
        discard(context, connections, 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    connections->idle =
        istle_reallocate(connections->idle, (connections->count + 1) * sizeof *connections->idle);
    connections->idle[connections->count++] =
        (struct idle){.connection = istle_pin(context, connection),
                      .key = istle_pin(context, key),
                      .since = read_clock()};
    *kept = true;
    return ISTLE_OK;
}

static bool same_text(istle_context *context, istle_value a, istle_value b) {
    const char *a_bytes;
    const char *b_bytes;
    size_t a_length;
    size_t b_length;
    return istle_get_string(context, a, &a_bytes, &a_length) == ISTLE_OK &&
           istle_get_string(context, b, &b_bytes, &b_length) == ISTLE_OK && a_length == b_length &&
           memcmp(a_bytes, b_bytes, a_length) == 0;
}

/*
 * Whether a connection still waits for a request. A server has nothing to say before one, so
 * whatever can be read means that the connection is over: its end, an error, or an answer to
 * nobody.
 */
static istle_status is_open(istle_context *context, istle_value connection, bool *open) {
    char byte;
    istle_stream_answer answer;
    istle_status status = istle_stream_read(context, connection, &byte, 1, &answer);
    *open = status == ISTLE_OK && answer.state == ISTLE_STREAM_NOT_READY;
    return status;
}

/* A handle to a pinned value that lasts as long as those of the call. */
static istle_status unpinned(istle_context *context, istle_value pinned, istle_value *result) {
    size_t count;
    istle_value *elements;
    if (istle_get_elements(context, istle_vector(context, 1, &pinned), &count, &elements) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = elements[0];
    istle_free(elements);
    return ISTLE_OK;
}

istle_status http_take_connection(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    void *data;
    if (count != 2) {
        return istle_fault(context, "take-connection: expected 2 arguments");
    }
    if (istle_get_resource(context, arguments[0], &connections_type, &data) != ISTLE_OK) {
        return istle_fault(context, "http/request: the :connections must be a value that "
                                    "http/connections gave");
    }
    struct connections *connections = data;
    if (connections->closed) {
        return istle_fault(context, "http/request: the :connections are closed");
    }
    int64_t now = read_clock();
    while (connections->count > 0 && now - connections->idle[0].since >= connections->idle_limit) {
        if (discard(context, connections, 0) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    /* The latest one first, which is the least likely to have been closed. */
    for (size_t i = connections->count; i-- > 0;) {
        bool open;
        if (!same_text(context, connections->idle[i].key, arguments[1])) {
            continue;
        }
        if (is_open(context, connections->idle[i].connection, &open) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (open) {
            struct idle idle = remove_idle(connections, i);
            istle_status status = unpinned(context, idle.connection, result);
            forget(idle);
            return status;
        }
        if (discard(context, connections, i) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* --- The first bytes of an answer --- */

static istle_status is_timed_out(istle_context *context, istle_value error, bool *timed_out) {
    istle_value key;
    istle_value kind;
    istle_value details;
    const char *name;
    if (istle_error_data(context, error, &details) != ISTLE_OK ||
        istle_keyword(context, "kind", &key) != ISTLE_OK ||
        istle_table_get(context, details, key, &kind) != ISTLE_OK ||
        istle_get_keyword(context, kind, &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *timed_out = strcmp(name, "timed-out") == 0;
    return ISTLE_OK;
}

/*
 * The arguments are the connection, the time when the wait ends, or 0 for no limit, and the error
 * of a wait that ended before that, or nil.
 *
 * Looking whether the connection was open started the limit of the connection for its next read, so
 * that limit can run out while the request is still being sent. That error only starts it again.
 */
static istle_status wait_first(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    char bytes[4096];
    int64_t deadline;
    istle_value late = arguments[2];
    (void)count;
    if (istle_get_integer(context, arguments[1], &deadline) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (;;) {
        istle_stream_answer answer;
        bool timed_out;
        if (istle_stream_read(context, arguments[0], bytes, sizeof bytes, &answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        int64_t left = deadline - read_clock();
        switch (answer.state) {
        case ISTLE_STREAM_READY:
            *result = istle_buffer(context, bytes, answer.count);
            return ISTLE_OK;
        case ISTLE_STREAM_END:
            return ISTLE_OK;
        case ISTLE_STREAM_ERROR:
            *result = answer.error;
            if (is_timed_out(context, answer.error, &timed_out) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            if (!timed_out || deadline == 0 || left <= 0) {
                return ISTLE_OK;
            }
            late = answer.error;
            break;
        default:
            if (deadline != 0 && left <= 0 && istle_type_of(late) == ISTLE_ERROR) {
                *result = late;
                return ISTLE_OK;
            }
            if (deadline != 0 && left > 0 &&
                (answer.wait.timeout == 0 || answer.wait.timeout > left)) {
                answer.wait.timeout = left;
            }
            const istle_value next[] = {arguments[0], arguments[1], late};
            return istle_pause(context, &answer.wait, wait_first, 3, next);
        }
    }
}

istle_status http_read_first(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    int64_t limit = 0;
    if (count != 2) {
        return istle_fault(context, "read-first: expected 2 arguments");
    }
    if (istle_type_of(arguments[1]) != ISTLE_NIL &&
        istle_get_integer(context, arguments[1], &limit) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int64_t now = read_clock();
    int64_t deadline = limit == 0 ? 0 : limit > INT64_MAX - now ? INT64_MAX : now + limit;
    const istle_value next[] = {arguments[0], istle_integer(context, deadline), istle_nil(context)};
    return wait_first(context, 3, next, result);
}
