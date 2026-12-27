#include "internal.h"

/*
 * Cells and channels (ADR-025): values whose state changes. A fiber that waits for a channel is in
 * one of its queues, and keeps the channel alive through the call that it will make when it wakes.
 * The first receiver in line is given each value as it is sent, so no other fiber can take it
 * (ADR-039).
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
void core_channel_free(istle_context *context, struct channel *channel,
                       void (*drop)(void *object, void *data), void *data) {
    unlink_state(&channel->in_context);
    for (size_t i = 0; i < channel->count; i++) {
        drop(core_counted_object(channel->items[(channel->start + i) % channel->room]), data);
    }
    core_free(context, channel->items, channel->room * sizeof channel->items[0]);
}

/* Takes what a cell or a channel holds, without freeing it yet. */
static struct node *empty_state(istle_context *context, struct object *owner) {
    struct node *taken = NULL;
    if (owner->kind == OBJECT_CELL) {
        struct cell *cell = (struct cell *)owner;
        taken = core_node_new(context, cell->value, NULL);
        cell->value = core_nil();
    } else {
        struct channel *channel = (struct channel *)owner;
        while (channel->count > 0) {
            taken = core_node_new(context, take_last_item(channel), taken);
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
        core_release_object(context, empty_state(context, owner));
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
    struct cell *cell = core_allocate(context, sizeof *cell);
    *cell = (struct cell){.object = core_object(context, OBJECT_CELL),
                          .value = core_retain(arguments[0]->value)};
    if (context->current != NULL) {
        cell->made = core_fiber_position(context->current);
    }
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

static void add_item(istle_context *context, struct channel *channel, struct value item) {
    if (channel->count == channel->room) {
        size_t room = channel->room == 0 ? 4 : channel->room * 2;
        struct value *items = core_allocate(context, room * sizeof *items);
        for (size_t i = 0; i < channel->count; i++) {
            items[i] = channel->items[(channel->start + i) % channel->room];
        }
        core_free(context, channel->items, channel->room * sizeof *items);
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

/* Reads the limit of a wait, in milliseconds, or -1 when there is no such argument. */
static istle_status read_limit(istle_context *context, const char *name, size_t count,
                               const struct value *arguments, size_t index, int64_t *limit) {
    if (count != index && count != index + 1) {
        return core_fault(context, "%s: expected %zu or %zu arguments, got %zu", name, index,
                          index + 1, count);
    }
    *limit = -1;
    if (count == index) {
        return ISTLE_OK;
    }
    if (arguments[index].type != ISTLE_INTEGER || arguments[index].as.integer < 0) {
        return core_fault(context, "%s: expected a limit of milliseconds, 0 or more", name);
    }
    *limit = arguments[index].as.integer;
    return ISTLE_OK;
}

/*
 * Pauses the current fiber until it is woken, or until a limit above 0 runs out, and then calls the
 * function. The caller puts it in the queue of a channel, which the argument keeps alive.
 */
static istle_status pause_fiber(istle_context *context, const char *name, int64_t limit,
                                core_native *next, struct value argument) {
    struct fiber *current = context->current;
    if (current == NULL || current->state != FIBER_RUNNING) {
        return core_fault(context, "there is no running fiber to pause");
    }
    if (limit > 0 && context->event_loop == NULL) {
        return core_fault(context, "%s: a limit of time needs an event loop", name);
    }
    struct function *function = core_function_new(context, NULL, NULL, NULL, NULL);
    function->core = next;
    core_prepare_call(current, core_function(function));
    core_prepare_argument(current, core_retain(argument));
    current->state = FIBER_WAITING;
    if (limit > 0) {
        core_fiber_limit(context, current, limit);
    }
    return ISTLE_OK;
}

/* Puts the fiber at the end of the line of a channel. */
static void join_line(struct fiber *fiber, struct receiver *receiver, struct channel *channel) {
    *receiver =
        (struct receiver){.fiber = fiber, .channel = channel, .previous = channel->last_receiver};
    *(channel->last_receiver == NULL ? &channel->first_receiver : &channel->last_receiver->next) =
        receiver;
    channel->last_receiver = receiver;
}

void core_channel_leave_lines(struct fiber *fiber) {
    for (size_t i = 0; i < fiber->receiver_count; i++) {
        struct receiver *receiver = &fiber->receivers[i];
        struct channel *channel = receiver->channel;
        *(receiver->previous == NULL ? &channel->first_receiver : &receiver->previous->next) =
            receiver->next;
        *(receiver->next == NULL ? &channel->last_receiver : &receiver->next->previous) =
            receiver->previous;
    }
    if (fiber->receivers != &fiber->one_receiver) {
        istle_free(fiber->receivers);
    }
    fiber->receivers = NULL;
    fiber->receiver_count = 0;
}

/* Gives a value, which it takes over, to the first fiber in the line of the channel. */
static void hand_over(struct channel *channel, struct value item) {
    struct fiber *fiber = channel->first_receiver->fiber;
    fiber->received = item;
    fiber->received_from = channel;
    core_fiber_wake(fiber);
}

/* Lets a sender that waits go on. */
static void release_sender(struct fiber *sender, enum send_outcome outcome) {
    sender->sending_to = NULL;
    sender->send_outcome = outcome;
    core_fiber_wake(sender);
}

/* Takes the first value of a channel that has any, and accepts those of senders that now fit. */
static struct value take_value(struct channel *channel) {
    struct value item = take_first_item(channel);
    if (channel->accepted > 0) {
        channel->accepted--;
    } else {
        release_sender(channel->senders.first, SEND_ACCEPTED);
    }
    while (channel->accepted < channel->capacity && channel->senders.first != NULL) {
        channel->accepted++;
        release_sender(channel->senders.first, SEND_ACCEPTED);
    }
    return item;
}

static struct value make_closed_error(istle_context *context) {
    return core_make_error(context, "closed", "the channel is closed");
}

static struct value make_late_error(istle_context *context) {
    return core_make_error(context, "timed-out", "no value arrived in time");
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
    struct channel *channel = core_allocate(context, sizeof *channel);
    *channel =
        (struct channel){.object = core_object(context, OBJECT_CHANNEL),
                         .capacity = (uint64_t)capacity > SIZE_MAX ? SIZE_MAX : (size_t)capacity};
    link_state(context, &channel->in_context, &channel->object);
    *result = core_handle(context, core_channel(channel));
    return ISTLE_OK;
}

/* Called when a sender wakes. */
static istle_status finish_send(istle_context *context, size_t count, struct value *arguments,
                                struct value *result) {
    (void)count;
    (void)arguments;
    switch (context->current->send_outcome) {
    case SEND_ACCEPTED:
        break;
    case SEND_CLOSED:
        return core_fault(context, "send: the channel closed before anyone received the value");
    case SEND_TIMED_OUT:
        *result = core_make_error(context, "timed-out", "nobody received the value in time");
        break;
    }
    return ISTLE_OK;
}

static istle_status send(istle_context *context, size_t count, struct value *arguments,
                         struct value *result) {
    int64_t limit = -1;
    if (read_limit(context, "send", count, arguments, 2, &limit) != ISTLE_OK ||
        core_check_value_type(context, "send", arguments[0], ISTLE_CHANNEL) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct channel *channel = arguments[0].as.channel;
    if (channel->closed) {
        return core_fault(context, "send: the channel is closed");
    }
    if (channel->first_receiver != NULL) {
        hand_over(channel, core_retain(arguments[1]));
        return ISTLE_OK;
    }
    if (channel->accepted < channel->capacity) {
        add_item(context, channel, core_retain(arguments[1]));
        channel->accepted++;
        return ISTLE_OK;
    }
    if (limit == 0) {
        *result = core_make_error(context, "timed-out", "nobody received the value in time");
        return ISTLE_OK;
    }
    if (pause_fiber(context, "send", limit, finish_send, arguments[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    add_item(context, channel, core_retain(arguments[1]));
    context->current->sending_to = channel;
    core_fiber_enqueue(&channel->senders, context->current);
    return ISTLE_OK;
}

/* Gives a value or the error of a closed channel. Returns whether there was any of them. */
static bool receive_now(istle_context *context, struct channel *channel, struct value *result) {
    if (channel->count > 0) {
        *result = take_value(channel);
        return true;
    }
    if (channel->closed) {
        *result = make_closed_error(context);
        return true;
    }
    return false;
}

/* Gives the value that a channel handed to the current fiber, and which channel, if any did. */
static struct channel *take_received(istle_context *context, struct value *result) {
    struct fiber *current = context->current;
    struct channel *channel = current->received_from;
    if (channel != NULL) {
        *result = current->received;
        current->received = core_nil();
        current->received_from = NULL;
    }
    return channel;
}

/* Called when a receiver wakes: with a value, or because the channel closed or the time is over. */
static istle_status finish_receive(istle_context *context, size_t count, struct value *arguments,
                                   struct value *result) {
    (void)count;
    if (take_received(context, result) == NULL &&
        !receive_now(context, arguments[0].as.channel, result)) {
        *result = make_late_error(context);
    }
    return ISTLE_OK;
}

static istle_status receive(istle_context *context, size_t count, struct value *arguments,
                            struct value *result) {
    int64_t limit = -1;
    if (read_limit(context, "receive", count, arguments, 1, &limit) != ISTLE_OK ||
        core_check_value_type(context, "receive", arguments[0], ISTLE_CHANNEL) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct channel *channel = arguments[0].as.channel;
    if (receive_now(context, channel, result)) {
        return ISTLE_OK;
    }
    if (limit == 0) {
        *result = make_late_error(context);
        return ISTLE_OK;
    }
    if (pause_fiber(context, "receive", limit, finish_receive, arguments[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct fiber *current = context->current;
    current->receivers = &current->one_receiver;
    current->receiver_count = 1;
    join_line(current, current->receivers, channel);
    return ISTLE_OK;
}

/* A vector with the channel and what it gave, which it takes over. */
static struct value make_pair(istle_context *context, struct channel *channel, struct value item) {
    struct vector *pair =
        core_vector_append(context, core_vector_new(context), core_retain(core_channel(channel)));
    return core_vector(core_vector_append(context, pair, item));
}

/* Receives from the first channel of a sequence that has anything to give, if one does. */
static bool receive_first(istle_context *context, struct value channels, struct value *result) {
    struct cursor cursor = core_cursor(channels);
    struct value element;
    while (core_cursor_next(&cursor, &element)) {
        struct value item;
        if (receive_now(context, element.as.channel, &item)) {
            *result = make_pair(context, element.as.channel, item);
            return true;
        }
    }
    return false;
}

static istle_status finish_receive_any(istle_context *context, size_t count,
                                       struct value *arguments, struct value *result) {
    (void)count;
    struct value item;
    struct channel *channel = take_received(context, &item);
    if (channel != NULL) {
        *result = make_pair(context, channel, item);
    } else if (!receive_first(context, arguments[0], result)) {
        *result = make_late_error(context);
    }
    return ISTLE_OK;
}

/* Counts the channels of a sequence. Faults if it has none, or anything else. */
static istle_status count_channels(istle_context *context, struct value channels, size_t *count) {
    if (!core_is_sequence(channels)) {
        return core_fault(context, "receive-any: expected a list or a vector, got %s",
                          core_type_name(channels.type));
    }
    struct cursor cursor = core_cursor(channels);
    struct value element;
    *count = 0;
    while (core_cursor_next(&cursor, &element)) {
        if (core_check_value_type(context, "receive-any", element, ISTLE_CHANNEL) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        ++*count;
    }
    return *count > 0 ? ISTLE_OK
                      : core_fault(context, "receive-any: expected at least one channel");
}

static istle_status receive_any(istle_context *context, size_t count, struct value *arguments,
                                struct value *result) {
    int64_t limit = -1;
    size_t channel_count = 0;
    if (read_limit(context, "receive-any", count, arguments, 1, &limit) != ISTLE_OK ||
        count_channels(context, arguments[0], &channel_count) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (receive_first(context, arguments[0], result)) {
        return ISTLE_OK;
    }
    if (limit == 0) {
        *result = make_late_error(context);
        return ISTLE_OK;
    }
    if (pause_fiber(context, "receive-any", limit, finish_receive_any, arguments[0]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct fiber *current = context->current;
    current->receivers = istle_allocate(channel_count * sizeof *current->receivers);
    struct cursor cursor = core_cursor(arguments[0]);
    struct value element;
    while (core_cursor_next(&cursor, &element)) {
        join_line(current, &current->receivers[current->receiver_count++], element.as.channel);
    }
    return ISTLE_OK;
}

/* Removes the value that a fiber waits to send. */
static void take_back(struct fiber *fiber) {
    struct channel *channel = fiber->sending_to;
    size_t index = channel->accepted;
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
    fiber->sending_to = NULL;
    core_release(fiber->context, item);
}

/* Gives the value that a fiber never saw to the next one in line, or puts it first again. */
static void give_back(struct fiber *fiber) {
    struct channel *channel = fiber->received_from;
    struct value item = fiber->received;
    fiber->received = core_nil();
    fiber->received_from = NULL;
    if (channel->first_receiver != NULL) {
        hand_over(channel, item);
        return;
    }
    add_item(fiber->context, channel, item); /* makes room for one more */
    channel->start = (channel->start + channel->room - 1) % channel->room;
    channel->items[channel->start] = item;
    channel->accepted++;
}

void core_channel_withdraw(struct fiber *fiber) {
    if (fiber->sending_to != NULL) {
        take_back(fiber);
    }
    if (fiber->received_from != NULL) {
        give_back(fiber);
    }
}

void core_channel_time_out(struct fiber *fiber) {
    if (fiber->sending_to != NULL) {
        take_back(fiber);
        fiber->send_outcome = SEND_TIMED_OUT;
    }
}

istle_status core_channel_close(istle_context *context, struct channel *channel) {
    if (channel->closed) {
        return ISTLE_OK;
    }
    channel->closed = true;
    /* The values of the senders that wait are never received; each sender faults. */
    while (channel->count > channel->accepted) {
        core_release(context, take_last_item(channel));
    }
    while (channel->senders.first != NULL) {
        release_sender(channel->senders.first, SEND_CLOSED);
    }
    while (channel->first_receiver != NULL) {
        core_fiber_wake(channel->first_receiver->fiber);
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
    core_define_core(context, "receive-any", receive_any);
}
