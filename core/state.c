#include "internal.h"

#include <string.h>

/*
 * Cells and channels (ADR-025): values whose state changes. A fiber that waits for a channel is in
 * one of its queues, and keeps the channel alive through the call that it will make when it wakes.
 */

static struct value take_last_item(struct channel *channel);

/* --- Lifetime --- */

static void link_state(istle_context *context, struct state_link *entry, struct object *owner) {
    *entry = (struct state_link){.owner = owner, .next = context->states, .link = &context->states};
    if (context->states != NULL) {
        context->states->link = &entry->next;
    }
    context->states = entry;
}

static void unlink_state(struct state_link *entry) {
    *entry->link = entry->next;
    if (entry->next != NULL) {
        entry->next->link = entry->link;
    }
}

void core_cell_free(struct cell *cell, void (*drop)(void *object, void *data), void *data) {
    unlink_state(&cell->in_context);
    drop(core_counted_object(cell->value), data);
}

/* No fiber waits for the channel, since each one that does keeps it alive. */
void core_channel_free(struct channel *channel, void (*drop)(void *object, void *data),
                       void *data) {
    unlink_state(&channel->in_context);
    for (size_t i = 0; i < channel->count; i++) {
        drop(core_counted_object(channel->items[(channel->start + i) % channel->room]), data);
    }
    istle_free(channel->items);
}

/* Takes what a cell or a channel holds, without freeing it yet. */
static struct node *empty_state(struct object *owner) {
    struct node *taken = NULL;
    if (owner->kind == OBJECT_CELL) {
        struct cell *cell = (struct cell *)owner;
        taken = core_node_new(NULL, cell->value, NULL);
        cell->value = core_nil();
    } else {
        struct channel *channel = (struct channel *)owner;
        while (channel->count > 0) {
            taken = core_node_new(NULL, take_last_item(channel), taken);
        }
    }
    return taken;
}

/*
 * Releasing what one held can free others, which leave the list, but never this one, which is kept
 * until its next is known.
 */
void core_states_destroy(istle_context *context) {
    struct state_link *entry = context->states;
    while (entry != NULL) {
        struct object *owner = entry->owner;
        core_retain_object(owner);
        core_release_object(context, empty_state(owner));
        entry = entry->next;
        core_release_object(context, owner);
    }
}

/* --- Cells --- */

static istle_status make_cell(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    if (core_check_count(context, "cell", count, 1) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct cell *cell = istle_allocate(sizeof *cell);
    *cell = (struct cell){.object = core_object(OBJECT_CELL),
                          .value = core_retain(arguments[0]->value)};
    link_state(context, &cell->in_context, &cell->object);
    *result = core_handle(context, core_cell(cell));
    return ISTLE_OK;
}

static istle_status cell_value(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    if (core_check_count(context, "cell-value", count, 1) != ISTLE_OK ||
        core_check_type(context, "cell-value", arguments[0], ISTLE_CELL) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_handle(context, core_retain(arguments[0]->value.as.cell->value));
    return ISTLE_OK;
}

static istle_status set_cell(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    if (core_check_count(context, "set-cell", count, 2) != ISTLE_OK ||
        core_check_type(context, "set-cell", arguments[0], ISTLE_CELL) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct cell *cell = arguments[0]->value.as.cell;
    struct value old = cell->value;
    cell->value = core_retain(arguments[1]->value);
    core_release(context, old);
    *result = core_handle(context, core_retain(cell->value));
    return ISTLE_OK;
}

/* --- Channels --- */

static void add_item(struct channel *channel, struct value item) {
    if (channel->count == channel->room) {
        size_t room = channel->room == 0 ? 4 : channel->room * 2;
        struct value *items = istle_allocate(room * sizeof *items);
        for (size_t i = 0; i < channel->count; i++) {
            items[i] = channel->items[(channel->start + i) % channel->room];
        }
        istle_free(channel->items);
        channel->items = items;
        channel->room = room;
        channel->start = 0;
    }
    channel->items[(channel->start + channel->count) % channel->room] = item;
    channel->count++;
}

static struct value take_first_item(struct channel *channel) {
    struct value item = channel->items[channel->start];
    channel->start = (channel->start + 1) % channel->room;
    channel->count--;
    return item;
}

static struct value take_last_item(struct channel *channel) {
    channel->count--;
    return channel->items[(channel->start + channel->count) % channel->room];
}

/* Pauses the current fiber in a queue until it is woken, and then calls the function. */
static istle_status wait_in(istle_context *context, struct fiber_queue *queue, core_native *next,
                            struct value channel) {
    struct fiber *current = context->current;
    if (current == NULL || current->state != FIBER_RUNNING) {
        return core_fault(context, "there is no running fiber to pause");
    }
    struct function *function = core_function_new(context, NULL, NULL, NULL, NULL);
    function->core = next;
    core_prepare_call(current, core_function(function));
    core_prepare_argument(current, core_retain(channel));
    current->state = FIBER_WAITING;
    core_fiber_enqueue(queue, current);
    return ISTLE_OK;
}

static istle_status make_channel(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    if (count > 1) {
        return core_fault(context, "channel: expected 0 or 1 arguments, got %zu", count);
    }
    int64_t capacity = 0;
    if (count == 1) {
        if (core_check_type(context, "channel", arguments[0], ISTLE_INTEGER) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        capacity = arguments[0]->value.as.integer;
        if (capacity < 0) {
            return core_fault(context, "channel: the capacity cannot be negative, got %lld",
                              (long long)capacity);
        }
    }
    struct channel *channel = istle_allocate(sizeof *channel);
    *channel =
        (struct channel){.object = core_object(OBJECT_CHANNEL),
                         .capacity = (uint64_t)capacity > SIZE_MAX ? SIZE_MAX : (size_t)capacity};
    link_state(context, &channel->in_context, &channel->object);
    *result = core_handle(context, core_channel(channel));
    return ISTLE_OK;
}

/* Called when a sender wakes: its value was accepted, unless the channel closed first. */
static istle_status finish_send(istle_context *context, size_t count, struct value *arguments,
                                struct value *result) {
    (void)count;
    (void)arguments;
    (void)result;
    struct fiber *current = context->current;
    if (current->sending_to != NULL) {
        current->sending_to = NULL;
        return core_fault(context, "send: the channel closed before anyone received the value");
    }
    return ISTLE_OK;
}

static istle_status send(istle_context *context, size_t count, struct value *arguments,
                         struct value *result) {
    (void)result;
    if (core_check_count(context, "send", count, 2) != ISTLE_OK ||
        core_check_value_type(context, "send", arguments[0], ISTLE_CHANNEL) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct channel *channel = arguments[0].as.channel;
    if (channel->closed) {
        return core_fault(context, "send: the channel is closed");
    }
    add_item(channel, core_retain(arguments[1]));
    if (channel->receivers.first != NULL) {
        core_fiber_wake(channel->receivers.first);
    }
    if (channel->count <= channel->capacity) {
        return ISTLE_OK;
    }
    if (wait_in(context, &channel->senders, finish_send, arguments[0]) != ISTLE_OK) {
        core_release(context, take_last_item(channel));
        return ISTLE_FAULT;
    }
    context->current->sending_to = channel;
    return ISTLE_OK;
}

static istle_status receive(istle_context *context, size_t count, struct value *arguments,
                            struct value *result) {
    if (core_check_count(context, "receive", count, 1) != ISTLE_OK ||
        core_check_value_type(context, "receive", arguments[0], ISTLE_CHANNEL) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct channel *channel = arguments[0].as.channel;
    if (channel->count > 0) {
        bool had_waiting_sender = channel->count > channel->capacity;
        *result = take_first_item(channel);
        /* The first sender that waits now has its value taken, or within the capacity. */
        struct fiber *sender = channel->senders.first;
        if (had_waiting_sender && sender != NULL) {
            sender->sending_to = NULL;
            core_fiber_wake(sender);
        }
        return ISTLE_OK;
    }
    if (channel->closed) {
        static const char message[] = "the channel is closed";
        struct string *text = core_string_new(context, sizeof message - 1);
        memcpy(text->bytes, message, sizeof message - 1);
        struct value kind = core_keyword(core_intern(context, "closed", 6));
        *result = core_error(kind, core_string(text), NULL);
        core_release_object(context, text);
        return ISTLE_OK;
    }
    return wait_in(context, &channel->receivers, receive, arguments[0]);
}

void core_channel_withdraw(struct fiber *fiber) {
    struct channel *channel = fiber->sending_to;
    if (channel == NULL) {
        return;
    }
    fiber->sending_to = NULL;
    size_t index = channel->capacity;
    for (const struct fiber *sender = channel->senders.first; sender != fiber;
         sender = sender->next) {
        index++;
    }
    struct value item = channel->items[(channel->start + index) % channel->room];
    for (size_t i = index; i + 1 < channel->count; i++) {
        channel->items[(channel->start + i) % channel->room] =
            channel->items[(channel->start + i + 1) % channel->room];
    }
    channel->count--;
    core_release(fiber->context, item);
}

istle_status core_channel_close(istle_context *context, struct channel *channel) {
    (void)context;
    if (channel->closed) {
        return ISTLE_OK;
    }
    channel->closed = true;
    /* The values of the senders that wait are never received; each sender faults. */
    while (channel->count > channel->capacity) {
        core_release(context, take_last_item(channel));
    }
    while (channel->senders.first != NULL) {
        core_fiber_wake(channel->senders.first);
    }
    while (channel->receivers.first != NULL) {
        core_fiber_wake(channel->receivers.first);
    }
    return ISTLE_OK;
}

void core_register_state(istle_context *context) {
    core_define_native(context, "cell", make_cell);
    core_define_native(context, "cell-value", cell_value);
    core_define_native(context, "set-cell", set_cell);
    core_define_native(context, "channel", make_channel);
    core_define_core(context, "send", send);
    core_define_core(context, "receive", receive);
}
