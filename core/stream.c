#include "internal.h"

/*
 * Streams (ADR-007): checks around the operations that libraries implement. A library can rely on
 * what istle.h says about when they are called, and callers on the answers making sense.
 */

/* Finds the stream in the value and prepares the answer. Faults, giving NULL, if there is none. */
static struct resource *begin(istle_context *context, istle_value value,
                              istle_stream_answer *answer) {
    if (!core_is_stream(value->value)) {
        core_fault(context, "expected a stream, got %s", core_type_name(value->value.type));
        return NULL;
    }
    core_clear_fault(context);
    *answer = (istle_stream_answer){.state = ISTLE_STREAM_READY, .wait.descriptor = -1};
    return value->value.as.resource;
}

static bool is_valid(const istle_stream_answer *answer, size_t requested, bool can_end) {
    switch (answer->state) {
    case ISTLE_STREAM_READY:
        return answer->count <= requested && (answer->count > 0 || requested == 0);
    case ISTLE_STREAM_END:
        return can_end;
    case ISTLE_STREAM_NOT_READY:
        return true;
    case ISTLE_STREAM_ERROR:
        return answer->error != NULL && answer->error->value.type == ISTLE_ERROR;
    }
    return false;
}

/* Checks how an operation ended. */
static istle_status finish(istle_context *context, const struct resource *stream,
                           istle_status status, const istle_stream_answer *answer, size_t requested,
                           bool can_end) {
    if (status != ISTLE_OK) {
        if (context->fault == NULL) {
            core_fault(context, "the stream %s faulted without a message", stream->type->name);
        }
        return ISTLE_FAULT;
    }
    if (!is_valid(answer, requested, can_end)) {
        return core_fault(context, "the stream %s gave an invalid answer", stream->type->name);
    }
    return ISTLE_OK;
}

istle_status istle_stream_read(istle_context *context, istle_value value, char *bytes,
                               size_t capacity, istle_stream_answer *answer) {
    struct resource *stream = begin(context, value, answer);
    if (stream == NULL) {
        return ISTLE_FAULT;
    }
    if (stream->type->stream->read == NULL) {
        return core_fault(context, "cannot read from the stream %s", stream->type->name);
    }
    if (stream->closed) {
        return core_fault(context, "cannot read from a closed stream");
    }
    if (capacity == 0) {
        return ISTLE_OK;
    }
    istle_status status =
        stream->type->stream->read(context, stream->data, bytes, capacity, answer);
    return finish(context, stream, status, answer, capacity, true);
}

istle_status istle_stream_write(istle_context *context, istle_value value, const char *bytes,
                                size_t length, istle_stream_answer *answer) {
    struct resource *stream = begin(context, value, answer);
    if (stream == NULL) {
        return ISTLE_FAULT;
    }
    if (stream->type->stream->write == NULL) {
        return core_fault(context, "cannot write to the stream %s", stream->type->name);
    }
    if (stream->closed) {
        return core_fault(context, "cannot write to a closed stream");
    }
    if (length == 0) {
        return ISTLE_OK;
    }
    istle_status status = stream->type->stream->write(context, stream->data, bytes, length, answer);
    return finish(context, stream, status, answer, length, false);
}

istle_status istle_stream_close(istle_context *context, istle_value value,
                                istle_stream_answer *answer) {
    struct resource *stream = begin(context, value, answer);
    if (stream == NULL) {
        return ISTLE_FAULT;
    }
    if (stream->closed) {
        return ISTLE_OK;
    }
    /* Whoever waits for the stream tries again, before its descriptor can be gone. */
    istle_status status = core_wake_waiters(context, stream);
    if (status != ISTLE_OK) {
        return status;
    }
    if (stream->type->stream->close != NULL) {
        status = stream->type->stream->close(context, stream->data, answer);
        status = finish(context, stream, status, answer, 0, false);
    }
    stream->closed = status != ISTLE_OK || answer->state != ISTLE_STREAM_NOT_READY;
    return status;
}
