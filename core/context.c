#include "internal.h"

#ifdef CORE_ORACLE
#include <stdlib.h>
#endif

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* --- Symbols --- */

static void grow_buckets(istle_context *context) {
    size_t count = context->bucket_count == 0 ? 64 : context->bucket_count * 2;
    struct symbol **buckets = core_allocate(context, count * sizeof *buckets);
    for (size_t i = 0; i < count; i++) {
        buckets[i] = NULL;
    }
    for (size_t i = 0; i < context->bucket_count; i++) {
        struct symbol *symbol = context->buckets[i];
        while (symbol != NULL) {
            struct symbol *next = symbol->next;
            symbol->next = buckets[symbol->hash & (count - 1)];
            buckets[symbol->hash & (count - 1)] = symbol;
            symbol = next;
        }
    }
    core_free(context, context->buckets, context->bucket_count * sizeof *buckets);
    context->buckets = buckets;
    context->bucket_count = count;
}

struct symbol *core_intern(istle_context *context, const char *name, size_t length) {
    uint32_t hash = (uint32_t)core_hash_bytes(&context->seed, name, length);
    if (context->bucket_count > 0) {
        struct symbol *symbol = context->buckets[hash & (context->bucket_count - 1)];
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
    struct symbol **bucket = &context->buckets[hash & (context->bucket_count - 1)];
    struct symbol *symbol = core_allocate(context, sizeof *symbol + length + 1);
    *symbol = (struct symbol){.next = *bucket, .hash = hash, .length = length};
    memcpy(symbol->name, name, length);
    symbol->name[length] = '\0';
    *bucket = symbol;
    context->symbol_count++;
    return symbol;
}

/* The number makes it unique, and the reader accepts no name with a dot. */
struct symbol *core_unique_symbol(istle_context *context, const struct symbol *name) {
    char number[24];
    int digits = snprintf(number, sizeof number, ".%" PRIu64, ++context->unique_count);
    size_t length = strcspn(name->name, "."); /* leaves out the number of another unique symbol */
    char *unique = istle_allocate(length + (size_t)digits);
    memcpy(unique, name->name, length);
    memcpy(unique + length, number, (size_t)digits);
    struct symbol *symbol = core_intern(context, unique, length + (size_t)digits);
    istle_free(unique);
    return symbol;
}

void core_define(istle_context *context, struct symbol *symbol, struct value value) {
    struct value previous = symbol->defined ? symbol->global : core_nil();
    symbol->global = value;
    symbol->defined = true;
    symbol->macro = false;
    if (symbol->documentation != NULL) { /* it was about the previous value */
        core_document(context, symbol, core_nil());
    }
    core_release(context, previous);
}

void core_undefine(istle_context *context, struct symbol *symbol) {
    if (!symbol->defined) {
        return;
    }
    struct value value = symbol->global;
    symbol->global = core_nil();
    symbol->defined = false;
    symbol->macro = false;
    core_document(context, symbol, core_nil());
    core_release(context, value);
}

void core_share(const istle_context *context, struct symbol *symbol) {
    symbol->shared = true;
    symbol->library = context->declared == NULL ? 0 : context->declared->number;
    symbol->prefixed = context->declared != NULL && context->declared->prefixes;
}

void core_library_free(struct library *library) {
    if (library != NULL) {
        core_module_empty(&library->names);
        istle_free(library);
    }
}

void core_define_macro(istle_context *context, struct symbol *symbol, struct value function) {
    core_define(context, symbol, function);
    symbol->macro = true;
}

void core_define_native(istle_context *context, const char *name, istle_function *function) {
    struct symbol *symbol = core_intern(context, name, strlen(name));
    struct function *made = core_function_new(context, function, NULL, NULL, NULL);
    made->name = symbol;
    core_define(context, symbol, core_function(made));
    core_share(context, symbol);
}

void core_define_core(istle_context *context, const char *name, core_native *function) {
    struct symbol *symbol = core_intern(context, name, strlen(name));
    struct function *made = core_function_new(context, NULL, NULL, NULL, NULL);
    made->core = function;
    made->name = symbol;
    core_define(context, symbol, core_function(made));
    core_share(context, symbol);
}

/* --- Scopes --- */

static struct slot_chunk *new_chunk(istle_context *context, struct slot_chunk *previous) {
    struct slot_chunk *chunk = core_allocate(context, sizeof *chunk);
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
            chunk->next = new_chunk(context, chunk);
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
            core_release(context, chunk->slots[--chunk->used].value);
        }
        if (chunk->before <= scope || chunk->previous == NULL) {
            return;
        }
        context->slots = chunk->previous;
    }
}

/* --- Pins --- */

static void link_pin(struct pin **list, struct pin *pin) {
    pin->next = *list;
    pin->link = list;
    if (pin->next != NULL) {
        pin->next->link = &pin->next;
    }
    *list = pin;
}

static void unlink_pin(struct pin *pin) {
    *pin->link = pin->next;
    if (pin->next != NULL) {
        pin->next->link = pin->link;
    }
}

istle_value istle_pin(istle_context *context, istle_value value) {
    struct pin *pin = core_allocate(context, sizeof *pin);
    pin->context = context;
    pin->slot.value = core_retain(value->value);
    link_pin(&context->pins, pin);
    return &pin->slot;
}

void istle_unpin(istle_value pinned) {
    if (pinned == NULL) {
        return;
    }
    struct pin *pin = (struct pin *)pinned; /* only handles are read-only */
    istle_context *context = pin->context;
    struct value value = pin->slot.value;
    unlink_pin(pin);
    core_free(context, pin, sizeof *pin);
    core_release(context, value); /* last, as it may release a resource that unpins others */
}

/*
 * Releases the values still pinned. The pins themselves move to another list, since a resource
 * released from here on may still unpin them.
 */
static void empty_pins(istle_context *context, struct pin **emptied) {
    while (context->pins != NULL) {
        struct pin *pin = context->pins;
        struct value value = pin->slot.value;
        pin->slot.value = core_nil();
        unlink_pin(pin);
        link_pin(emptied, pin);
        core_release(context, value);
    }
}

/* --- Faults --- */

static char *format_message(const char *format, va_list arguments) {
    va_list copy;
    va_copy(copy, arguments);
    int length = vsnprintf(NULL, 0, format, copy);
    /* NOLINTNEXTLINE(clang-analyzer-security.VAList): on arm64 it loses track of va_copy */
    va_end(copy);
    size_t size = length < 0 ? 1 : (size_t)length + 1;
    char *message = istle_allocate(size);
    message[0] = '\0';
    vsnprintf(message, size, format, arguments);
    return message;
}

/* The arguments may include the current message, so that one is freed last. */
static void set_fault(istle_context *context, const char *format, va_list arguments) {
    char *message = format_message(format, arguments);
    istle_free(context->fault);
    context->fault = message;
}

istle_status core_fault(istle_context *context, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    set_fault(context, format, arguments);
    va_end(arguments);
    context->fault_located = false;
    context->fault_at_caller = false;
    context->fault_escapes = false;
    context->fault_length = 0;
    context->reached = CORE_NO_LIMIT;
    return ISTLE_FAULT;
}

void core_clear_fault(istle_context *context) {
    istle_free(context->fault);
    context->fault = NULL;
    context->fault_escapes = false;
    context->fault_length = 0;
    context->reached = CORE_NO_LIMIT;
}

void core_extend_fault(istle_context *context, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    set_fault(context, format, arguments);
    va_end(arguments);
}

istle_status core_enter(istle_context *context, const char *activity) {
    if (context->depth == CORE_MAX_NESTING) {
        return core_fault(context, "%s is nested too deeply", activity);
    }
    context->depth++;
    return ISTLE_OK;
}

void core_locate_fault(istle_context *context, struct position position) {
    if (context->fault == NULL || context->fault_located || position.source == NULL) {
        return;
    }
    size_t length = strlen(context->fault);
    const char *macro = position.macro == NULL ? "" : position.macro->name;
    core_extend_fault(
        context, "%s:%lu:%lu: %s%.*s%s%s", position.source->name, (unsigned long)position.line,
        (unsigned long)position.column, position.macro == NULL ? "" : "in macro ",
        (int)strcspn(macro, "."), /* a unique name, as of a module, without its number */
        macro, position.macro == NULL ? "" : ": ", context->fault);
    if (context->fault_length > 0) {
        context->fault_length += strlen(context->fault) - length;
    }
    context->fault_located = true;
    context->fault_at_caller = false;
}

/* --- Lifetime --- */

istle_context *istle_context_create(const unsigned char seed[ISTLE_SEED_SIZE]) {
    static const unsigned char fixed_seed[ISTLE_SEED_SIZE] = {0};
    static const struct {
        const char *name;
        enum special_form form;
    } specials[] = {
        {"define", SPECIAL_DEFINE},
        {"function", SPECIAL_FUNCTION},
        {"let", SPECIAL_LET},
        {"loop", SPECIAL_LOOP},
        {"match", SPECIAL_MATCH},
        {"again", SPECIAL_AGAIN},
        {"if", SPECIAL_IF},
        {"do", SPECIAL_DO},
        {"quote", SPECIAL_QUOTE},
        {"try", SPECIAL_TRY},
        {"macro", SPECIAL_MACRO},
        {"template", SPECIAL_TEMPLATE},
        {"unquote", SPECIAL_UNQUOTE},
        {"unquote-splicing", SPECIAL_UNQUOTE_SPLICING},
        {"use", SPECIAL_USE},
        {"export", SPECIAL_EXPORT},
        {"documentation", SPECIAL_DOCUMENTATION},
        {"source-path", SPECIAL_SOURCE_PATH},
    };
    istle_context *context = istle_allocate(sizeof *context);
    *context = (istle_context){.seed = core_hash_seed(seed == NULL ? fixed_seed : seed)};
    core_limits_start(context);
    context->slots = new_chunk(context, NULL);
#ifdef CORE_ORACLE
    /* Only the builds of the tests read the environment, to choose the oracle (ADR-033). */
    const char *evaluator = getenv("ISTLE_EVALUATOR");
    context->tree_walker = evaluator != NULL && strcmp(evaluator, "tree") == 0;
#endif
    for (size_t i = 0; i < sizeof specials / sizeof specials[0]; i++) {
        core_intern(context, specials[i].name, strlen(specials[i].name))->special =
            specials[i].form;
    }
    context->rest = core_intern(context, "rest", strlen("rest"));
    core_register_builtins(context);
    core_document_built_ins(context);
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
    struct pin *emptied = NULL;
    istle_scope_close(context, 0);
    empty_pins(context, &emptied);
    core_fibers_destroy(context);
    core_states_destroy(context);
    while (chunk != NULL) {
        struct slot_chunk *next = chunk->next;
        core_free(context, chunk, sizeof *chunk);
        chunk = next;
    }
    core_later_forget(context, NULL); /* before the names themselves */
    for (size_t i = 0; i < context->bucket_count; i++) {
        struct symbol *symbol = context->buckets[i];
        while (symbol != NULL) {
            struct symbol *next = symbol->next;
            if (symbol->defined) {
                core_release(context, symbol->global);
            }
            core_release_object(context, symbol->documentation);
            core_free(context, symbol, sizeof *symbol + symbol->length + 1);
            symbol = next;
        }
    }
    while (emptied != NULL) {
        istle_unpin(&emptied->slot);
    }
    core_release_object(context, context->lost_errors); /* after everything that may end a fiber */
    core_modules_destroy(context);
    while (context->libraries != NULL) {
        struct library *next = context->libraries->next;
        core_library_free(context->libraries);
        context->libraries = next;
    }
    core_free(context, context->buckets, context->bucket_count * sizeof(struct symbol *));
    istle_free(context->fault);
    istle_profile_stop(context);
    istle_debug_stop(context);
    core_pools_destroy(context); /* last, as everything before may give objects back */
#ifdef CORE_ORACLE
    if (core_memory_in_use(context) != 0) {
        abort(); /* every byte that was counted has been given back (ADR-055) */
    }
    for (size_t i = 0; i < OBJECT_KIND_COUNT; i++) {
        if (context->living[i] != 0) {
            abort(); /* and every object that was made has been freed (ADR-088) */
        }
    }
#endif
    istle_free(context);
}
