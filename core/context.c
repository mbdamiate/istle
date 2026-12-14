#include "internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* --- Symbols --- */

static uint32_t hash_name(const char *name, size_t length) { /* FNV-1a */
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; i++) {
        hash = (hash ^ (unsigned char)name[i]) * 16777619u;
    }
    return hash;
}

static void grow_buckets(istle_context *context) {
    size_t count = context->bucket_count == 0 ? 64 : context->bucket_count * 2;
    struct symbol **buckets = istle_allocate(count * sizeof *buckets);
    for (size_t i = 0; i < count; i++) {
        buckets[i] = NULL;
    }
    for (size_t i = 0; i < context->bucket_count; i++) {
        struct symbol *symbol = context->buckets[i];
        while (symbol != NULL) {
            struct symbol *next = symbol->next;
            symbol->next = buckets[symbol->hash % count];
            buckets[symbol->hash % count] = symbol;
            symbol = next;
        }
    }
    istle_free(context->buckets);
    context->buckets = buckets;
    context->bucket_count = count;
}

struct symbol *core_intern(istle_context *context, const char *name, size_t length) {
    uint32_t hash = hash_name(name, length);
    if (context->bucket_count > 0) {
        struct symbol *symbol = context->buckets[hash % context->bucket_count];
        for (; symbol != NULL; symbol = symbol->next) {
            if (symbol->hash == hash && symbol->length == length &&
                memcmp(symbol->name, name, length) == 0) {
                return symbol;
            }
        }
    }
    if (context->symbol_count == context->bucket_count) {
        grow_buckets(context);
    }
    struct symbol **bucket = &context->buckets[hash % context->bucket_count];
    struct symbol *symbol = istle_allocate(sizeof *symbol + length + 1);
    *symbol = (struct symbol){.next = *bucket, .hash = hash, .length = length};
    memcpy(symbol->name, name, length);
    symbol->name[length] = '\0';
    *bucket = symbol;
    context->symbol_count++;
    return symbol;
}

void core_define(struct symbol *symbol, struct value value) {
    struct value previous = symbol->defined ? symbol->global : core_nil();
    symbol->global = value;
    symbol->defined = true;
    core_release(previous);
}

void core_define_native(istle_context *context, const char *name, istle_function *function) {
    struct value value = {.type = ISTLE_FUNCTION,
                          .as.function = core_function_new(function, NULL, NULL, NULL)};
    core_define(core_intern(context, name, strlen(name)), value);
}

/* --- Scopes --- */

static struct slot_chunk *new_chunk(struct slot_chunk *previous) {
    struct slot_chunk *chunk = istle_allocate(sizeof *chunk);
    chunk->before = previous == NULL ? 0 : previous->before + previous->used;
    chunk->previous = previous;
    chunk->next = NULL;
    chunk->used = 0;
    return chunk;
}

istle_value core_handle(istle_context *context, struct value value) {
    struct slot_chunk *chunk = context->slots;
    if (chunk->used == CORE_SLOTS_PER_CHUNK) {
        if (chunk->next == NULL) {
            chunk->next = new_chunk(chunk);
        }
        chunk = chunk->next;
        context->slots = chunk;
    }
    struct istle_slot *slot = &chunk->slots[chunk->used++];
    slot->value = value;
    return slot;
}

istle_scope istle_scope_open(const istle_context *context) {
    return context->slots->before + context->slots->used;
}

/* Emptied chunks stay allocated for the next scopes. */
void istle_scope_close(istle_context *context, istle_scope scope) {
    for (;;) {
        struct slot_chunk *chunk = context->slots;
        while (chunk->used > 0 && chunk->before + chunk->used > scope) {
            core_release(chunk->slots[--chunk->used].value);
        }
        if (chunk->before <= scope) {
            return;
        }
        context->slots = chunk->previous;
    }
}

/* --- Errors --- */

static char *format_message(const char *format, va_list arguments) {
    va_list copy;
    va_copy(copy, arguments);
    int length = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    size_t size = length < 0 ? 1 : (size_t)length + 1;
    char *message = istle_allocate(size);
    message[0] = '\0';
    vsnprintf(message, size, format, arguments);
    return message;
}

/* The arguments may include the current message, so that one is freed last. */
static void set_error(istle_context *context, const char *format, va_list arguments) {
    char *message = format_message(format, arguments);
    istle_free(context->error);
    context->error = message;
}

istle_status core_fail(istle_context *context, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    set_error(context, format, arguments);
    va_end(arguments);
    context->error_located = false;
    return ISTLE_ERROR;
}

void core_clear_error(istle_context *context) {
    istle_free(context->error);
    context->error = NULL;
}

void core_locate_error(istle_context *context, struct position position) {
    if (context->error_located || position.source == NULL) {
        return;
    }
    core_fail(context, "%s:%lu:%lu: %s", position.source->name, (unsigned long)position.line,
              (unsigned long)position.column, context->error);
    context->error_located = true;
}

/* --- Lifetime --- */

istle_context *istle_context_create(void) {
    static const struct {
        const char *name;
        enum special_form form;
    } specials[] = {
        {"define", SPECIAL_DEFINE}, {"fn", SPECIAL_FN}, {"let", SPECIAL_LET},
        {"if", SPECIAL_IF},         {"do", SPECIAL_DO}, {"quote", SPECIAL_QUOTE},
    };
    istle_context *context = istle_allocate(sizeof *context);
    *context = (istle_context){.slots = new_chunk(NULL)};
    for (size_t i = 0; i < sizeof specials / sizeof specials[0]; i++) {
        core_intern(context, specials[i].name, strlen(specials[i].name))->special =
            specials[i].form;
    }
    context->quote = core_intern(context, "quote", strlen("quote"));
    core_register_builtins(context);
    return context;
}

void istle_context_destroy(istle_context *context) {
    if (context == NULL) {
        return;
    }
    struct slot_chunk *chunk = context->slots;
    while (chunk->previous != NULL) {
        chunk = chunk->previous;
    }
    istle_scope_close(context, 0);
    while (chunk != NULL) {
        struct slot_chunk *next = chunk->next;
        istle_free(chunk);
        chunk = next;
    }
    for (size_t i = 0; i < context->bucket_count; i++) {
        struct symbol *symbol = context->buckets[i];
        while (symbol != NULL) {
            struct symbol *next = symbol->next;
            if (symbol->defined) {
                core_release(symbol->global);
            }
            istle_free(symbol);
            symbol = next;
        }
    }
    istle_free(context->buckets);
    istle_free(context->error);
    istle_free(context);
}
