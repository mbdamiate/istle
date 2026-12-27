#include "internal.h"

/*
 * Samples of what a program does (ADR-086). The machine of machine_profiled.c asks at each step
 * whether to take one, and this file tells which calls are in progress. Whoever started the profile
 * has the clock and adds the samples up.
 */

enum {
    BYTES_BETWEEN_SAMPLES = 32 * 1024, /* on average */
    MOST_CALLS = 512                   /* in a sample */
};

/*
 * The count of bytes for the next sample of memory. The bytes in between vary, or else a loop that
 * always allocates the same would have all of its samples in the same function. They come from a
 * fixed sequence, that of xorshift, as nothing depends on guessing them.
 */
static uint64_t choose_next(const istle_context *context, struct profile *profile) {
    profile->random ^= profile->random << 13;
    profile->random ^= profile->random >> 7;
    profile->random ^= profile->random << 17;
    return context->allocated + 1 + profile->random % (2 * (uint64_t)BYTES_BETWEEN_SAMPLES);
}

void istle_profile_start(istle_context *context, istle_profile_sample *sample, void *data) {
    istle_profile_stop(context);
    struct profile *profile = istle_allocate(sizeof *profile);
    *profile = (struct profile){.random = UINT64_C(0x9E3779B97F4A7C15),
                                .bytes_at_start = context->allocated,
                                .bytes_before = context->allocated,
                                .sample = sample,
                                .data = data};
    atomic_init(&profile->asked, false);
    profile->next_bytes = choose_next(context, profile);
    profile->calls = istle_allocate(MOST_CALLS * sizeof profile->calls[0]);
    context->profile = profile;
}

void istle_profile_ask(istle_context *context) {
    atomic_store_explicit(&context->profile->asked, true, memory_order_relaxed);
}

uint64_t istle_profile_allocated(const istle_context *context) {
    return context->profile == NULL ? 0 : context->allocated - context->profile->bytes_at_start;
}

void istle_profile_stop(istle_context *context) {
    if (context->profile != NULL) {
        istle_free(context->profile->calls);
        istle_free(context->profile);
        context->profile = NULL;
    }
}

/* Tells an activation, whose code may have no places, as that of a library. */
static istle_profile_call describe(const struct activation *activation) {
    const struct function *function = activation->running;
    const struct position *position = &activation->code->positions[activation->place_in_code];
    istle_profile_call call = {0};
    if (function != NULL) {
        call.name = function->name == NULL ? "function" : function->name->name;
        if (function->body != NULL) {
            call.start = function->body->position.line;
            position = position->source == NULL ? &function->body->position : position;
        }
    }
    if (position->source != NULL) {
        call.source = position->source->name;
        call.line = position->line;
    }
    return call;
}

void core_take_sample(istle_context *context, const struct fiber *fiber, const char *name) {
    struct profile *profile = context->profile;
    size_t count = 0;
    if (name != NULL) {
        profile->calls[count++] = (istle_profile_call){.name = name};
    }
    for (size_t i = fiber == NULL ? 0 : fiber->activation_count; i > 0 && count < MOST_CALLS; i--) {
        if (fiber->activations[i - 1].code != NULL) { /* or else it only starts a call */
            profile->calls[count++] = describe(&fiber->activations[i - 1]);
        }
    }
    uint64_t bytes = 0;
    if (context->allocated >= profile->next_bytes) {
        bytes = context->allocated - profile->bytes_before;
        profile->bytes_before = context->allocated;
        profile->next_bytes = choose_next(context, profile);
    }
    bool is_time = atomic_exchange_explicit(&profile->asked, false, memory_order_relaxed);
    profile->sample(profile->data, profile->calls, count, is_time, bytes);
}
