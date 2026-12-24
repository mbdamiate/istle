#include "internal.h"

/*
 * Names that a library defines when code first uses one of them (ADR-062). Until then each one has
 * no value, but refers to the function of the library that gives all of them theirs.
 *
 * Programs cannot tell: every place that needs the value of a name gives it one first, and so does
 * everything that would change what the library finds when it runs.
 */

struct later {
    struct later *next; /* in the order in which libraries gave them */
    istle_init *define;
    struct library *library; /* the one that gave the names */
    bool running;
    size_t count;
    struct symbol *names[];
};

bool core_is_pending(const struct symbol *symbol) {
    return symbol->later != NULL && !symbol->later->running;
}

static void take_out(istle_context *context, struct later *later) {
    struct later **link = &context->later;
    while (*link != later) {
        link = &(*link)->next;
    }
    *link = later->next;
    for (size_t i = 0; i < later->count; i++) {
        if (later->names[i]->later == later) {
            later->names[i]->later = NULL;
        }
    }
    istle_free(later);
}

/* Takes away the values that some of the names already got, so that the next use starts again. */
static void undo(istle_context *context, const struct later *later) {
    for (size_t i = 0; i < later->count; i++) {
        core_undefine(context, later->names[i]);
    }
}

static istle_status check_defined(istle_context *context, const struct later *later) {
    for (size_t i = 0; i < later->count; i++) {
        if (!later->names[i]->defined) {
            return core_fault(context, "library %s did not define %s", later->library->name,
                              later->names[i]->name);
        }
    }
    return ISTLE_OK;
}

/*
 * Runs the function of the library as when the library was loaded, whatever is in progress now:
 * with no limit but that of memory, outside any check, and without the errors that fibers lost,
 * which belong to the program.
 */
static istle_status run(istle_context *context, struct later *later) {
    struct core_limits_state limits = core_limits_suspend(context);
    struct library *declared = context->declared;
    struct checker *checker = context->checker;
    struct node *lost_errors = context->lost_errors;
    size_t depth = context->depth;
    context->declared = later->library;
    context->checker = NULL;
    context->lost_errors = NULL;
    context->depth = 0;
    core_clear_fault(context);
    istle_scope scope = istle_scope_open(context);
    istle_status status = later->define(context);
    if (status != ISTLE_OK && context->fault == NULL) {
        core_fault(context, "library faulted without a message");
    }
    istle_scope_close(context, scope);
    core_release_object(context, context->lost_errors);
    context->declared = declared;
    context->checker = checker;
    context->lost_errors = lost_errors;
    context->depth = depth;
    core_limits_resume(context, &limits);
    return status == ISTLE_OK ? check_defined(context, later) : ISTLE_FAULT;
}

istle_status core_define_pending(istle_context *context, const struct symbol *symbol) {
    if (!core_is_pending(symbol)) {
        return ISTLE_OK;
    }
    struct later *later = symbol->later;
    later->running = true;
    istle_status status = run(context, later);
    later->running = false;
    if (status == ISTLE_OK) {
        take_out(context, later);
    } else {
        undo(context, later);
    }
    return status;
}

/* Gives their values to the pending names of the libraries with a greater number than this. */
static istle_status define_those_after(istle_context *context, uint16_t number) {
    const struct later *later = context->later;
    while (later != NULL) {
        if (later->running || later->library->number <= number) {
            later = later->next;
            continue;
        }
        if (core_define_pending(context, later->names[0]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        later = context->later; /* it may have needed others, which are gone too */
    }
    return ISTLE_OK;
}

istle_status core_define_all_pending(istle_context *context) {
    return define_those_after(context, 0);
}

istle_status core_prepare_definition(istle_context *context, const struct symbol *symbol) {
    if (context->later == NULL || !symbol->shared ||
        (symbol->later != NULL && symbol->later->running)) {
        return ISTLE_OK;
    }
    if (core_define_pending(context, symbol) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return define_those_after(context, symbol->library); /* no other could have seen the name */
}

void core_later_forget(istle_context *context, const struct library *library) {
    struct later *later = context->later;
    while (later != NULL) {
        struct later *next = later->next;
        if (library == NULL || later->library == library) {
            take_out(context, later);
        }
        later = next;
    }
}

bool core_has_later(const istle_context *context, const struct library *library) {
    const struct later *later = context->later;
    while (later != NULL && later->library != library) {
        later = later->next;
    }
    return later != NULL;
}

istle_status istle_names_define_later(istle_context *context, size_t count,
                                      const char *const *names, istle_init *define) {
    if (context->declared == NULL) {
        return core_fault(context, "cannot define names later before istle_library_declare");
    }
    if (count == 0) {
        return core_fault(context, "istle_names_define_later: expected at least one name");
    }
    bool defined = false;
    for (size_t i = 0; i < count; i++) {
        struct symbol *symbol = core_own_name(context, names[i]);
        if (symbol == NULL) {
            return core_fault(context, "cannot define a value with the name: %s", names[i]);
        }
        if (core_prepare_definition(context, symbol) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        defined = defined || symbol->defined;
    }
    struct later *later = istle_allocate(sizeof *later + count * sizeof later->names[0]);
    *later = (struct later){.define = define, .library = context->declared, .count = count};
    for (size_t i = 0; i < count; i++) {
        later->names[i] = core_own_name(context, names[i]);
        later->names[i]->later = later;
        core_share(context, later->names[i]);
    }
    struct later **link = &context->later;
    while (*link != NULL) {
        link = &(*link)->next;
    }
    *link = later;
    /* Code that was compiled before reads the value that a name has, so it cannot wait. */
    return defined ? core_define_pending(context, later->names[0]) : ISTLE_OK;
}
