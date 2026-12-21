#include "internal.h"

#include <stdlib.h>
#include <string.h>

/*
 * istle_check (ADR-047): reads, expands and compiles each top-level form without running it, and
 * reports what would fault if it ran. The compiler already turns a malformed form into an
 * instruction that faults, so the check reads the bytecode for those, and for the global names
 * that it reads and calls. Only the definitions of macros, functions and fixed values run, so that
 * macros can expand.
 */

/* A global name that code inside a function reads or calls, checked once the source ends. */
struct reference {
    struct value name;
    struct position place;      /* of the call, or of the name that is read */
    struct position name_place; /* of the name */
    uint32_t count;             /* of the arguments of a call */
    bool call;                  /* whether it is the function of a call */
};

struct references {
    struct reference *items;
    size_t count;
    size_t capacity;
};

/* --- Reporting --- */

/* Keeps the fault of the context, found at a place, which it then clears. */
static void keep_fault(istle_context *context, istle_finding kind, struct position position) {
    struct checker *checker = context->checker;
    checker->findings = core_make_room(checker->findings, checker->finding_count,
                                       &checker->finding_capacity, sizeof checker->findings[0]);
    const char *message = context->fault == NULL ? "" : context->fault;
    size_t length = strlen(message);
    char *copy = istle_allocate(length + 1);
    memcpy(copy, message, length + 1);
    checker->findings[checker->finding_count] = (struct finding){
        .message = copy,
        .kind = kind,
        .line = position.line,
        .column = position.column,
        .order = checker->finding_count,
    };
    checker->finding_count++;
    core_clear_fault(context);
}

static void report_at(istle_context *context, struct position position) {
    core_locate_fault(context, position);
    keep_fault(context, ISTLE_PROBLEM, position);
}

static int compare_findings(const void *a, const void *b) {
    const struct finding *first = a;
    const struct finding *second = b;
    if (first->line != second->line) {
        return first->line < second->line ? -1 : 1;
    }
    if (first->column != second->column) {
        return first->column < second->column ? -1 : 1;
    }
    return first->order < second->order ? -1 : first->order > second->order;
}

/* Reports, in the order of their places, what was found since the count was this one. */
static void report_findings(istle_context *context, size_t start) {
    struct checker *checker = context->checker;
    size_t count = checker->finding_count - start;
    if (count == 0) {
        return; /* findings may still be NULL */
    }
    struct finding *findings = checker->findings + start;
    if (count > 1) {
        qsort(findings, count, sizeof findings[0], compare_findings);
    }
    for (size_t i = 0; i < count; i++) {
        checker->report(context, findings[i].kind, findings[i].message, checker->data);
        istle_free(findings[i].message);
    }
    checker->finding_count = start;
}

istle_status core_fault_unknown_value(istle_context *context, const struct symbol *symbol) {
    context->checker->needed = symbol;
    return core_fault(context, "needs the value of %.*s, which only running gives",
                      core_shown_length(symbol), symbol->name);
}

/* --- Names --- */

/* Whether a function in Istle, whose count of arguments the core knows. */
static bool is_written_in_istle(struct value value) {
    return value.type == ISTLE_FUNCTION && value.as.function->native == NULL &&
           value.as.function->core == NULL;
}

/*
 * Checks a global name as the machine does when it reads it or calls it, with the same messages
 * and places. The arguments of a call are checked only when it is given a count. Gives whether it
 * found a problem.
 */
static bool check_name(istle_context *context, const struct reference *reference,
                       bool count_arguments) {
    const struct symbol *symbol = reference->name.as.symbol;
    if (!symbol->defined && symbol->known && symbol->special == NOT_SPECIAL) {
        return false; /* its value comes only when the program runs */
    }
    if (reference->call && symbol->macro) {
        core_fault(context, "%s is a macro, and was not defined before the whole expression",
                   symbol->name);
        report_at(context, reference->place);
        return true;
    }
    if (!symbol->defined || symbol->macro || symbol->special != NOT_SPECIAL) {
        struct value value;
        core_look_up(context, reference->name, NULL, &value); /* faults, with the message */
        report_at(context, reference->name_place);
        return true;
    }
    if (count_arguments && reference->call && is_written_in_istle(symbol->global) &&
        core_check_call(context, symbol->global, symbol, reference->count) != ISTLE_OK) {
        report_at(context, reference->place);
        return true;
    }
    return false;
}

/*
 * Whether a call inside a function can be checked against the value that the name has once the
 * source ends: only when a single definition gives it, so that no other can hold when it runs.
 */
static bool defined_once(const struct symbol *symbol) {
    return symbol->definitions == 0 || (symbol->definitions == 1 && !symbol->shared);
}

static void check_references(istle_context *context, const struct references *references) {
    for (size_t i = 0; i < references->count; i++) {
        const struct reference *reference = &references->items[i];
        check_name(context, reference, defined_once(reference->name.as.symbol));
    }
}

/* --- Reading the bytecode --- */

static void add_reference(struct references *references, struct reference reference) {
    if (references->count == references->capacity) {
        references->items = core_make_room(references->items, references->count,
                                           &references->capacity, sizeof references->items[0]);
    }
    references->items[references->count++] = reference;
}

/* Marks a name that the code defines. */
static void define_name(struct symbol *symbol, struct references *defined) {
    symbol->known = true;
    if (symbol->definitions < 2) { /* more tell nothing more */
        symbol->definitions++;
    }
    add_reference(defined, (struct reference){.name = core_symbol_value(symbol)});
}

/*
 * Reads a code, which runs at the top level unless it is that of a function, and those of the
 * functions inside it. The names that it defines are added. Gives whether the code at the top level
 * would fault, as making the functions inside it never does.
 */
static bool read_code(istle_context *context, const struct code *code, bool top,
                      struct references *later, struct references *defined) {
    bool found = false;
    for (uint32_t i = 0; i < code->count; i++) {
        const struct instruction *instruction = &code->instructions[i];
        struct reference reference = {.place = code->positions[i]};
        switch ((enum instruction_operation)instruction->operation) {
        case OPERATION_FAULT:
            core_fault(context, "%s", code->constants[instruction->a].as.string->bytes);
            context->fault_located = instruction->b != 0;
            report_at(context, reference.place);
            found = found || top;
            break;
        case OPERATION_GLOBAL:
            reference.name = code->constants[instruction->a];
            reference.name_place = reference.place;
            break;
        case OPERATION_CALLEE:
        case OPERATION_CORE_CALLEE:
            reference.name = code->constants[instruction->a];
            reference.name_place = code->positions[i + 1]; /* that of the instruction after */
            reference.count = instruction->c;
            reference.call = true;
            break;
        case OPERATION_DEFINE:
        case OPERATION_MACRO:
            define_name(code->constants[instruction->a].as.symbol, defined);
            break;
        default:
            break;
        }
        if (reference.name.type != ISTLE_SYMBOL) {
            continue;
        }
        if (top) {
            found = check_name(context, &reference, true) || found;
        } else {
            add_reference(later, reference);
        }
    }
    for (uint32_t i = 0; i < code->function_count; i++) {
        read_code(context, code->functions[i], false, later, defined);
    }
    return found;
}

/* --- What runs --- */

/* A number, a string, a keyword, a boolean, nil, a quoted form or a vector of those. */
static bool is_fixed(struct value form) {
    switch (form.type) {
    case ISTLE_NIL:
    case ISTLE_BOOLEAN:
    case ISTLE_INTEGER:
    case ISTLE_FLOAT:
    case ISTLE_STRING:
    case ISTLE_BUFFER:
    case ISTLE_KEYWORD:
        return true;
    case ISTLE_LIST:
        return core_special(form) == SPECIAL_QUOTE;
    case ISTLE_VECTOR: {
        struct cursor cursor = core_cursor(form);
        struct value element;
        while (core_cursor_next(&cursor, &element)) {
            if (!is_fixed(element)) {
                return false;
            }
        }
        return true;
    }
    default:
        return false;
    }
}

/* A define whose value is a function, a macro or a fixed value, which runs nothing. */
static bool defines_safely(struct value form) {
    if (core_special(form) != SPECIAL_DEFINE || core_list_length(form.as.list) != 3) {
        return false;
    }
    struct value value = form.as.list->rest->rest->first;
    enum special_form special = core_special(value);
    return special == SPECIAL_FUNCTION || special == SPECIAL_MACRO || is_fixed(value);
}

/*
 * Evaluates the definitions that run nothing, alone or inside a do at the top level, in order.
 * Gives false if one faulted, which it reported.
 */
static bool evaluate_definitions(istle_context *context, const struct node *at) {
    struct value form = at->first;
    if (core_special(form) == SPECIAL_DO) {
        for (const struct node *node = form.as.list->rest; node != NULL; node = node->rest) {
            if (!evaluate_definitions(context, node)) {
                return false;
            }
        }
        return true;
    }
    if (!defines_safely(form)) {
        return true;
    }
    struct value value;
    if (core_evaluate(context, at, &value) != ISTLE_OK) {
        report_at(context, at->position);
        return false;
    }
    core_release(context, value);
    return true;
}

/* A name that a define gave and that has no value now, as running would give it one. */
static void forget(istle_context *context, struct symbol *symbol) {
    if (symbol->defined) {
        struct value value = symbol->global;
        symbol->global = core_nil();
        symbol->defined = false;
        symbol->macro = false;
        core_release(context, value);
    }
    symbol->known = true;
}

/* The names that a form defines, as written: of a define, or of those in a do. */
static void forget_written(istle_context *context, const struct node *at) {
    struct value form = at->first;
    enum special_form special = core_special(form);
    if (special == SPECIAL_DEFINE && form.as.list->rest != NULL &&
        form.as.list->rest->first.type == ISTLE_SYMBOL &&
        form.as.list->rest->first.as.symbol->special == NOT_SPECIAL) {
        forget(context, form.as.list->rest->first.as.symbol);
    } else if (special == SPECIAL_DO) {
        for (const struct node *node = form.as.list->rest; node != NULL; node = node->rest) {
            forget_written(context, node);
        }
    }
}

/* --- Forms --- */

/* Checks a form, renamed for its module, and gives its expanded copy, or NULL. */
static struct node *expand(istle_context *context, const struct node *at) {
    struct checker *checker = context->checker;
    checker->needed = NULL;
    struct node *expanded;
    if (core_expand(context, at, true, &expanded) == ISTLE_OK) {
        return expanded;
    }
    if (checker->needed != NULL) {
        const struct symbol *needed = checker->needed;
        core_fault(context,
                   "not checked: a macro needs the value of %.*s, which only running gives",
                   core_shown_length(needed), needed->name);
        core_locate_fault(context, at->position);
        keep_fault(context, ISTLE_NOT_CHECKED, at->position);
    } else {
        keep_fault(context, ISTLE_PROBLEM, at->position);
    }
    forget_written(context, at);
    return NULL;
}

static void check_form(istle_context *context, const struct node *at, struct references *later) {
    struct node *renamed = context->module == NULL ? NULL : core_rename(context, at);
    struct node *expanded = expand(context, renamed == NULL ? at : renamed);
    core_release_object(context, renamed);
    if (expanded == NULL) {
        return;
    }
    struct code *code = core_compile(context, expanded);
    struct references defined = {0};
    bool found = read_code(context, code, true, later, &defined);
    core_release_object(context, code);
    /* What a define gives has no value until it runs, unless it runs nothing. */
    for (size_t i = 0; i < defined.count; i++) {
        forget(context, defined.items[i].name.as.symbol);
    }
    istle_free(defined.items);
    if (!found) {
        evaluate_definitions(context, expanded);
    }
    core_release_object(context, expanded);
}

static void check_use(istle_context *context, const struct symbol *name, const struct node *at) {
    struct checker *checker = context->checker;
    checker->reported = false;
    if (core_use(context, name, at) != ISTLE_OK) {
        if (checker->reported) {
            core_clear_fault(context);
        } else {
            keep_fault(context, ISTLE_PROBLEM, at->position);
        }
    }
    checker->reported = false;
}

istle_status core_check_source(istle_context *context, const struct symbol *name,
                               const char *source, size_t length) {
    struct node *program;
    istle_status status = core_read(context, name, source, length, &program);
    if (status != ISTLE_OK) {
        struct checker *checker = context->checker;
        checker->report(context, ISTLE_PROBLEM, context->fault, checker->data);
        checker->reported = true;
        return ISTLE_FAULT;
    }
    struct references later = {0};
    size_t start = context->checker->finding_count;
    for (const struct node *node = program; node != NULL; node = node->rest) {
        enum special_form special = core_special(node->first);
        if (special == SPECIAL_USE) {
            check_use(context, name, node);
        } else if (special == SPECIAL_EXPORT) {
            if (core_export(context, node) != ISTLE_OK) {
                keep_fault(context, ISTLE_PROBLEM, node->position);
            }
        } else {
            check_form(context, node, &later);
        }
    }
    check_references(context, &later);
    istle_free(later.items);
    report_findings(context, start);
    core_release_object(context, program);
    return ISTLE_OK;
}

/* Whether the source has an export at its top level, which makes it a module. */
static bool exports(istle_context *context, const struct symbol *name, const char *source,
                    size_t length) {
    struct node *program;
    if (core_read(context, name, source, length, &program) != ISTLE_OK) {
        core_clear_fault(context);
        return false;
    }
    bool found = false;
    for (const struct node *node = program; node != NULL && !found; node = node->rest) {
        found = core_special(node->first) == SPECIAL_EXPORT;
    }
    core_release_object(context, program);
    return found;
}

istle_status istle_check(istle_context *context, const char *name, const char *source,
                         size_t length, istle_check_report *report, void *data) {
    core_clear_fault(context);
    if (report == NULL) {
        return core_fault(context, "istle_check: expected a function to report to");
    }
    struct checker checker = {.report = report, .data = data};
    struct checker *outer_checker = context->checker;
    struct module *outer_module = context->module;
    context->checker = &checker;
    context->module = NULL;
    const struct symbol *source_name =
        name == NULL ? NULL : core_intern(context, name, strlen(name));
    if (source_name != NULL && exports(context, source_name, source, length)) {
        if (core_check_module(context, source_name, source, length) != ISTLE_OK) {
            keep_fault(context, ISTLE_PROBLEM, (struct position){0});
            report_findings(context, 0);
        }
    } else {
        core_check_source(context, source_name, source, length);
    }
    istle_free(checker.findings);
    context->checker = outer_checker;
    context->module = outer_module;
    core_clear_fault(context);
    return ISTLE_OK;
}
