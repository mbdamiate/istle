#include "internal.h"

#include <stdlib.h>
#include <string.h>

/*
 * istle_lint (ADR-054): warnings about code that runs, but likely not as meant. It is the check of
 * ADR-047, whose problems it leaves out. While the compiler looks at the expanded forms, it says
 * here which names are read, whoever wrote the code that reads them, and which forms do nothing.
 * Only what the source writes gives warnings, never what a macro made.
 */

static const char UNUSED[] = "unused-"; /* starts a name that is not used on purpose */

static struct lint *lint_of(const istle_context *context) {
    return context->checker == NULL ? NULL : context->checker->lint;
}

/* Whether the source given writes what is at a place, which a macro did not make. */
static bool is_written(const struct lint *lint, struct position place) {
    return place.source != NULL && place.source == lint->source && place.macro == NULL;
}

/* Keeps the message that a fault just made as a warning at a place. */
static void warn(istle_context *context, struct position place) {
    core_locate_fault(context, place);
    core_keep_finding(context, ISTLE_WARNING, place);
}

/* --- What code reads --- */

static void add_read(struct lint *lint, const struct symbol *name) {
    if (name == lint->defining) {
        return; /* a function that only calls itself is never used */
    }
    lint->read =
        core_make_room(lint->read, lint->read_count, &lint->read_capacity, sizeof lint->read[0]);
    lint->read[lint->read_count++] = name;
}

void core_lint_read(istle_context *context, struct value name, size_t definition) {
    struct lint *lint = lint_of(context);
    if (lint == NULL || name.type != ISTLE_SYMBOL) {
        return;
    }
    if (definition != 0) {
        context->checker->names->definitions.items[definition - 1].used = true;
    } else if (name.depth == 0) {
        add_read(lint, name.as.symbol);
    }
}

/* The reader and macro expansion limit how deep forms nest, so this recursion is bounded. */
static void mention(struct lint *lint, struct value form) {
    if (form.type == ISTLE_SYMBOL && form.as.symbol->special == NOT_SPECIAL) {
        add_read(lint, form.as.symbol);
    } else if (form.type == ISTLE_LIST || form.type == ISTLE_VECTOR) {
        struct cursor cursor = core_cursor(form);
        struct value element;
        while (core_cursor_next(&cursor, &element)) {
            mention(lint, element);
        }
    }
}

void core_lint_mention(istle_context *context, struct value form) {
    struct lint *lint = lint_of(context);
    if (lint != NULL) {
        mention(lint, form);
    }
}

void core_lint_brought(istle_context *context, const struct symbol *name, struct position place) {
    struct lint *lint = lint_of(context);
    if (lint == NULL || !is_written(lint, place)) {
        return;
    }
    lint->brought = core_make_room(lint->brought, lint->brought_count, &lint->brought_capacity,
                                   sizeof lint->brought[0]);
    lint->brought[lint->brought_count++] = (struct brought_name){.name = name, .place = place};
}

void core_lint_defining(istle_context *context, const struct symbol *name) {
    struct lint *lint = lint_of(context);
    if (lint != NULL) {
        lint->defining = name;
    }
}

void core_lint_malformed(istle_context *context) {
    struct lint *lint = lint_of(context);
    if (lint != NULL) {
        lint->malformed = true;
    }
}

void core_lint_plain(istle_context *context, size_t definition) {
    if (lint_of(context) != NULL && definition != 0) {
        context->checker->names->definitions.items[definition - 1].plain = true;
    }
}

/* --- Forms --- */

void core_lint_condition(istle_context *context, const struct node *form) {
    const struct lint *lint = lint_of(context);
    const struct node *condition = form->rest;
    if (lint != NULL && is_written(lint, form->position) && condition != NULL &&
        core_is_fixed(condition->first)) {
        core_fault(context, "if: the condition is always the same");
        warn(context, condition->position.source == NULL ? form->position : condition->position);
    }
}

void core_lint_dropped(istle_context *context, const struct node *element) {
    const struct lint *lint = lint_of(context);
    struct value form = element->first;
    if (lint != NULL && is_written(lint, element->position) &&
        (core_is_fixed(form) ||
         (form.type == ISTLE_SYMBOL && form.as.symbol->special == NOT_SPECIAL))) {
        core_fault(context, "the value is never used");
        warn(context, element->position);
    }
}

void core_lint_try(istle_context *context, const struct node *form, struct position place) {
    const struct lint *lint = lint_of(context);
    if (lint != NULL && is_written(lint, form->position) && core_is_fixed(form->rest->first)) {
        core_fault(context, "try: the value is never an error");
        warn(context, place);
    }
}

void core_lint_table(istle_context *context, const struct node *call) {
    const struct lint *lint = lint_of(context);
    const struct symbol *name = call->first.as.symbol;
    if (lint == NULL || !is_written(lint, call->position) || !name->shared ||
        strcmp(name->name, "table") != 0 || name->global.type != ISTLE_FUNCTION ||
        name->global.as.function->core == NULL) {
        return;
    }
    struct table *keys = core_table_new(context);
    for (const struct node *key = call->rest; key != NULL && key->rest != NULL;
         key = key->rest->rest) {
        if (!core_is_fixed(key->first)) {
            continue;
        }
        if (core_table_get(context, keys, key->first) != NULL) {
            struct value text = core_to_text(context, key->first);
            core_fault(context, "table: repeated key: %s", text.as.string->bytes);
            core_release(context, text);
            warn(context, key->position.source == NULL ? call->position : key->position);
        }
        keys = core_table_put(context, keys, core_retain(key->first), core_nil());
    }
    core_release(context, core_table(keys));
}

/* --- Names --- */

static int compare_symbols(const void *a, const void *b) {
    uintptr_t first = (uintptr_t)*(const struct symbol *const *)a;
    uintptr_t second = (uintptr_t)*(const struct symbol *const *)b;
    return first < second ? -1 : first > second;
}

static bool has_symbol(const struct lint *lint, const struct symbol *name) {
    return lint->read_count > 0 && bsearch(&name, lint->read, lint->read_count,
                                           sizeof lint->read[0], compare_symbols) != NULL;
}

/* Quoted data keeps the names as written, even in a module, whose own names are private. */
static bool is_read(istle_context *context, const struct lint *lint, const struct symbol *name) {
    return has_symbol(lint, name) ||
           (name->module != NULL &&
            has_symbol(lint, core_intern(context, name->name, (size_t)core_shown_length(name))));
}

static void warn_unused(istle_context *context, const struct symbol *name, struct position place) {
    if (strncmp(name->name, UNUSED, sizeof UNUSED - 1) != 0) {
        core_fault(context, "unused name: %.*s", core_shown_length(name), name->name);
        warn(context, place);
    }
}

static int compare_records(const void *a, const void *b) {
    const struct name_record *first = *(const struct name_record *const *)a;
    const struct name_record *second = *(const struct name_record *const *)b;
    if (first->place.line != second->place.line) {
        return first->place.line < second->place.line ? -1 : 1;
    }
    return first->place.column < second->place.column   ? -1
           : first->place.column > second->place.column ? 1
                                                        : 0;
}

/* A macro can copy code, so a local name is used when any of the copies at its place is. */
static void check_locals(istle_context *context, const struct lint *lint) {
    const struct name_records *definitions = &context->checker->names->definitions;
    const struct name_record **locals = istle_allocate((definitions->count + 1) * sizeof *locals);
    size_t count = 0;
    for (size_t i = 0; i < definitions->count; i++) {
        const struct name_record *record = &definitions->items[i];
        if (record->kind == ISTLE_NAME_LOCAL && record->plain && is_written(lint, record->place)) {
            locals[count++] = record;
        }
    }
    qsort(locals, count, sizeof locals[0], compare_records);
    for (size_t i = 0; i < count;) {
        const struct name_record *record = locals[i];
        bool used = false;
        for (; i < count && compare_records(&record, &locals[i]) == 0; i++) {
            used = used || locals[i]->used;
        }
        if (!used) {
            warn_unused(context, record->symbol, record->place);
        }
    }
    istle_free(locals);
}

/* Names that a library or the core has too are left out, as modules may read them (ADR-027). */
static void check_globals(istle_context *context, const struct lint *lint) {
    const struct name_records *definitions = &context->checker->names->definitions;
    for (size_t i = 0; i < definitions->count; i++) {
        const struct name_record *record = &definitions->items[i];
        bool global = record->kind == ISTLE_NAME_FUNCTION || record->kind == ISTLE_NAME_MACRO ||
                      record->kind == ISTLE_NAME_VALUE;
        if (global && is_written(lint, record->place) && !record->symbol->shared &&
            !core_is_exported(record) && !is_read(context, lint, record->symbol)) {
            warn_unused(context, record->symbol, record->place);
        }
    }
}

void core_lint_unused_library(istle_context *context, const char *name, struct position place) {
    const struct lint *lint = lint_of(context);
    if (lint != NULL && is_written(lint, place)) {
        core_fault(context, "unused library: %s", name);
        warn(context, place);
    }
}

void core_lint_names(istle_context *context) {
    struct lint *lint = lint_of(context);
    if (lint == NULL || lint->malformed) {
        return;
    }
    if (lint->read_count > 1) {
        qsort(lint->read, lint->read_count, sizeof lint->read[0], compare_symbols);
    }
    check_locals(context, lint);
    check_globals(context, lint);
    core_lint_uses(context);
    for (size_t i = 0; i < lint->brought_count; i++) {
        if (!is_read(context, lint, lint->brought[i].name)) {
            warn_unused(context, lint->brought[i].name, lint->brought[i].place);
        }
    }
}

istle_status istle_lint(istle_context *context, const char *name, const char *source, size_t length,
                        istle_check_report *report, void *data) {
    core_clear_fault(context);
    if (name == NULL || report == NULL) {
        return core_fault(context, "istle_lint: expected a name and a function to report to");
    }
    struct names names = {0};
    struct lint lint = {0};
    struct checker checker = {.report = report, .names = &names, .lint = &lint, .data = data};
    core_check(context, &checker, name, source, length);
    core_free_names(&names);
    istle_free(lint.read);
    istle_free(lint.brought);
    return ISTLE_OK;
}
