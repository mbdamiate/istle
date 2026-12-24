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
    bool documentation;         /* whether only its documentation is read */
};

struct references {
    struct reference *items;
    size_t count;
    size_t capacity;
};

/* --- Reporting --- */

void core_keep_finding(istle_context *context, istle_finding kind, struct position position) {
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
    core_keep_finding(context, ISTLE_PROBLEM, position);
}

static int compare_places(const struct finding *first, const struct finding *second) {
    if (first->line != second->line) {
        return first->line < second->line ? -1 : 1;
    }
    return first->column < second->column ? -1 : first->column > second->column;
}

static int compare_findings(const void *a, const void *b) {
    const struct finding *first = a;
    const struct finding *second = b;
    int places = compare_places(first, second);
    if (places != 0) {
        return places;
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
        bool wanted = checker->lint == NULL || findings[i].kind == ISTLE_WARNING;
        bool repeated = i > 0 && findings[i].kind == ISTLE_WARNING && /* a macro copied the code */
                        compare_places(&findings[i - 1], &findings[i]) == 0 &&
                        strcmp(findings[i - 1].message, findings[i].message) == 0;
        if (checker->report != NULL && wanted && !repeated) {
            checker->report(context, findings[i].kind, findings[i].message, checker->data);
        }
    }
    for (size_t i = 0; i < count; i++) {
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

static bool is_written_in_istle(struct value value) {
    return value.type == ISTLE_FUNCTION && value.as.function->native == NULL &&
           value.as.function->core == NULL;
}

/*
 * Checks how many arguments a call gives to a function, if the core knows how many it takes, which
 * it does not of its own functions in C.
 */
static istle_status check_count(istle_context *context, const struct reference *reference) {
    const struct symbol *symbol = reference->name.as.symbol;
    if (symbol->global.type != ISTLE_FUNCTION) {
        return ISTLE_OK;
    }
    if (is_written_in_istle(symbol->global)) {
        return core_check_call(context, symbol->global, symbol, reference->count);
    }
    const struct function *function = symbol->global.as.function;
    return core_accepts(function, reference->count) ? ISTLE_OK
                                                    : core_fault_count(context, function);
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
    if (reference->documentation && (symbol->defined || symbol->special != NOT_SPECIAL)) {
        return false;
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
    if (count_arguments && reference->call && check_count(context, reference) != ISTLE_OK) {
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
        case OPERATION_DOCUMENTATION:
            reference.name = code->constants[instruction->a];
            reference.name_place = reference.place;
            reference.documentation = true;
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

bool core_is_fixed(struct value form) {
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
            if (!core_is_fixed(element)) {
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
    const struct node *given =
        core_special(form) == SPECIAL_DEFINE ? core_defined_value(form.as.list->rest) : NULL;
    if (given == NULL) {
        return false;
    }
    struct value value = given->first;
    enum special_form special = core_special(value);
    return special == SPECIAL_FUNCTION || special == SPECIAL_MACRO || core_is_fixed(value);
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
    core_undefine(context, symbol);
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

/* --- Names (ADR-049) --- */

struct names *core_recorded_names(const istle_context *context) {
    const struct checker *checker = context->checker;
    return checker != NULL && checker->names != NULL && checker->names->compiling ? checker->names
                                                                                  : NULL;
}

/* Whether a template or a pattern made the name unique, which the source does not write. */
static bool is_hidden(const struct symbol *symbol) {
    return symbol->module == NULL && strchr(symbol->name, '.') != NULL;
}

static size_t shown_length(const struct symbol *symbol) {
    return symbol->module != NULL ? (size_t)core_shown_length(symbol) : symbol->length;
}

static struct names *names_of(const istle_context *context) {
    return context->checker == NULL ? NULL : context->checker->names;
}

static size_t add_record(struct name_records *records, struct name_record record) {
    if (records->count == records->capacity) {
        records->items = core_make_room(records->items, records->count, &records->capacity,
                                        sizeof records->items[0]);
    }
    records->items[records->count++] = record;
    return records->count;
}

/*
 * The text of a list of parameters, as code writes it, or NULL when a pattern took the place of
 * one with a name that the source does not write.
 */
static char *parameters_text(istle_context *context, struct value parameters) {
    for (const struct node *node = parameters.as.list; node != NULL; node = node->rest) {
        struct value parameter = node->first;
        if (core_is_rest_parameter(context, parameter)) {
            parameter = parameter.as.list->rest->first;
        }
        if (parameter.type == ISTLE_SYMBOL && is_hidden(parameter.as.symbol)) {
            return NULL;
        }
    }
    struct value text = core_to_text(context, parameters);
    const struct string *string = text.as.string;
    char *copy = istle_allocate(string->length + 1);
    memcpy(copy, string->bytes, string->length);
    copy[string->length] = '\0';
    core_release(context, text);
    return copy;
}

static char *copy_text(const char *text) {
    size_t size = strlen(text) + 1;
    char *copy = istle_allocate(size);
    memcpy(copy, text, size);
    return copy;
}

static char *documentation_text(struct value documentation) {
    return documentation.type == ISTLE_STRING ? copy_text(documentation.as.string->bytes) : NULL;
}

size_t core_record_definition(istle_context *context, istle_name_kind kind, struct value name,
                              struct position place, struct value parameters,
                              struct value documentation) {
    struct names *names = names_of(context);
    if (names == NULL || name.type != ISTLE_SYMBOL || is_hidden(name.as.symbol)) {
        return 0;
    }
    char *text = NULL;
    for (size_t i = 0; i < names->written_count && parameters.type == ISTLE_LIST; i++) {
        if (names->written[i].name == name.as.symbol) {
            text = copy_text(names->written[i].text);
            break;
        }
    }
    if (text == NULL && parameters.type == ISTLE_LIST) {
        text = parameters_text(context, parameters);
    }
    return add_record(&names->definitions,
                      (struct name_record){.kind = kind,
                                           .symbol = name.as.symbol,
                                           .place = place,
                                           .parameters = text,
                                           .documentation = documentation_text(documentation)});
}

void core_record_end(istle_context *context, size_t definition, struct position end) {
    struct names *names = names_of(context);
    if (names != NULL && definition != 0) {
        struct name_record *record = &names->definitions.items[definition - 1];
        bool before = end.line < record->place.line ||
                      (end.line == record->place.line && end.column < record->place.column);
        record->end = before ? record->place : end; /* a form without a body ends at the name */
    }
}

void core_record_use(istle_context *context, struct value name, struct position place,
                     size_t definition) {
    struct names *names = names_of(context);
    if (names == NULL || name.type != ISTLE_SYMBOL || is_hidden(name.as.symbol) ||
        place.source == NULL || place.macro != NULL) {
        return;
    }
    add_record(&names->uses, (struct name_record){.kind = ISTLE_NAME_USE,
                                                  .symbol = name.as.symbol,
                                                  .place = place,
                                                  .definition = definition,
                                                  .global = name.depth == 0});
}

void core_record_alias(istle_context *context, const struct symbol *name,
                       const struct symbol *target) {
    struct names *names = names_of(context);
    if (names == NULL) {
        return;
    }
    names->aliases = core_make_room(names->aliases, names->alias_count, &names->alias_capacity,
                                    sizeof names->aliases[0]);
    names->aliases[names->alias_count++] = (struct alias){.name = name, .target = target};
}

static void forget_written_parameters(struct names *names) {
    for (size_t i = 0; i < names->written_count; i++) {
        istle_free(names->written[i].text);
    }
    names->written_count = 0;
}

/* Keeps the parameters of each define of a function or a macro that a form writes, alone or in a
 * do. */
static void keep_written_parameters(istle_context *context, struct names *names,
                                    struct value form) {
    enum special_form special = core_special(form);
    if (special == SPECIAL_DO) {
        for (const struct node *node = form.as.list->rest; node != NULL; node = node->rest) {
            keep_written_parameters(context, names, node->first);
        }
        return;
    }
    const struct node *given =
        special == SPECIAL_DEFINE ? core_defined_value(form.as.list->rest) : NULL;
    if (given == NULL || form.as.list->rest->first.type != ISTLE_SYMBOL) {
        return;
    }
    struct value value = given->first;
    enum special_form kind = core_special(value);
    if ((kind != SPECIAL_FUNCTION && kind != SPECIAL_MACRO) || value.as.list->rest == NULL ||
        value.as.list->rest->first.type != ISTLE_LIST) {
        return;
    }
    names->written = core_make_room(names->written, names->written_count, &names->written_capacity,
                                    sizeof names->written[0]);
    names->written[names->written_count++] = (struct written_parameters){
        .name = form.as.list->rest->first.as.symbol,
        .text = parameters_text(context, value.as.list->rest->first),
    };
}

/* Records each name that the form of export or use writes, as a use. */
static void record_operands(istle_context *context, const struct node *at, bool skip_path) {
    if (names_of(context) == NULL) {
        return;
    }
    struct node *renamed;
    core_rename(context, at, &renamed); /* never faults in a check */
    const struct node *operands = renamed->first.as.list->rest;
    if (skip_path && operands != NULL) {
        operands = operands->rest;
    }
    for (; operands != NULL; operands = operands->rest) {
        if (operands->first.type == ISTLE_SYMBOL &&
            operands->first.as.symbol->special == NOT_SPECIAL) {
            core_record_use(context, operands->first, operands->position, 0);
        }
    }
    core_release_object(context, renamed);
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
        core_keep_finding(context, ISTLE_NOT_CHECKED, at->position);
    } else {
        core_keep_finding(context, ISTLE_PROBLEM, at->position);
    }
    core_lint_mention(context, at->first);
    forget_written(context, at);
    return NULL;
}

static void check_form(istle_context *context, const struct node *at, struct references *later) {
    struct node *renamed;
    core_rename(context, at, &renamed); /* never faults in a check */
    struct names *names = context->checker->names;
    if (names != NULL) {
        keep_written_parameters(context, names, renamed->first);
    }
    struct node *expanded = expand(context, renamed);
    core_release_object(context, renamed);
    if (expanded == NULL) {
        if (names != NULL) {
            forget_written_parameters(names);
        }
        return;
    }
    if (names != NULL) {
        names->compiling = true;
    }
    struct code *code = core_compile(context, expanded, false);
    if (names != NULL) {
        names->compiling = false;
        forget_written_parameters(names);
    }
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
            core_keep_finding(context, ISTLE_PROBLEM, at->position);
        }
    }
    checker->reported = false;
}

istle_status core_check_source(istle_context *context, const struct symbol *name,
                               const char *source, size_t length) {
    struct node *program;
    struct checker *checker = context->checker;
    bool first = checker->sources++ == 0;
    istle_status status = core_read(context, name, source, length, &program);
    if (status != ISTLE_OK) {
        checker->unreadable = first;
        if (checker->report != NULL && (checker->lint == NULL || first)) {
            checker->report(context, ISTLE_PROBLEM, context->fault, checker->data);
        }
        checker->reported = true;
        return ISTLE_FAULT;
    }
    if (first && checker->lint != NULL) {
        checker->lint->source = name;
    }
    struct references later = {0};
    size_t start = context->checker->finding_count;
    for (const struct node *node = program; node != NULL; node = node->rest) {
        enum special_form special = core_special(node->first);
        if (special == SPECIAL_USE) {
            check_use(context, name, node);
        } else if (special == SPECIAL_EXPORT) {
            if (core_export(context, node) != ISTLE_OK) {
                core_keep_finding(context, ISTLE_PROBLEM, node->position);
            } else {
                record_operands(context, node, false);
            }
        } else {
            check_form(context, node, &later);
        }
    }
    check_references(context, &later);
    istle_free(later.items);
    if (first) {
        core_lint_names(context);
    }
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

/* The source is a module when it exports names. */
void core_check(istle_context *context, struct checker *checker, const char *name,
                const char *source, size_t length) {
    struct checker *outer_checker = context->checker;
    struct module *outer_module = context->module;
    struct module program = context->program; /* its uses are not those of the source */
    context->checker = checker;
    context->module = NULL;
    context->program = (struct module){0};
    const struct symbol *source_name =
        name == NULL ? NULL : core_intern(context, name, strlen(name));
    if (source_name != NULL && exports(context, source_name, source, length)) {
        if (core_check_module(context, source_name, source, length) != ISTLE_OK) {
            core_keep_finding(context, ISTLE_PROBLEM, (struct position){0});
            report_findings(context, 0);
        }
    } else {
        core_check_source(context, source_name, source, length);
    }
    istle_free(checker->findings);
    core_module_empty(&context->program);
    context->program = program;
    context->checker = outer_checker;
    context->module = outer_module;
    core_clear_fault(context);
}

istle_status istle_check(istle_context *context, const char *name, const char *source,
                         size_t length, istle_check_report *report, void *data) {
    core_clear_fault(context);
    if (report == NULL) {
        return core_fault(context, "istle_check: expected a function to report to");
    }
    struct checker checker = {.report = report, .data = data};
    core_check(context, &checker, name, source, length);
    return ISTLE_OK;
}

/* --- Reporting names --- */

static int compare_by_name(const void *a, const void *b) {
    const struct name_record *first = a;
    const struct name_record *second = b;
    return strcmp(first->symbol->name, second->symbol->name);
}

static istle_name_kind kind_of(const struct symbol *symbol) {
    if (symbol->special != NOT_SPECIAL || symbol->shared) {
        return ISTLE_NAME_BUILT_IN;
    }
    return symbol->macro                           ? ISTLE_NAME_MACRO
           : symbol->global.type == ISTLE_FUNCTION ? ISTLE_NAME_FUNCTION
                                                   : ISTLE_NAME_VALUE;
}

/*
 * Each special form and each global that has a value, in the order of names: only the built-in
 * ones, or also those that programs defined.
 */
static void record_globals(istle_context *context, struct name_records *records,
                           bool only_built_ins) {
    for (size_t i = 0; i < context->bucket_count; i++) {
        for (const struct symbol *symbol = context->buckets[i]; symbol != NULL;
             symbol = symbol->next) {
            if (is_hidden(symbol) || symbol->module != NULL ||
                (symbol->special == NOT_SPECIAL && !symbol->defined) ||
                (only_built_ins && kind_of(symbol) != ISTLE_NAME_BUILT_IN)) {
                continue;
            }
            char *parameters = NULL;
            if (symbol->special == NOT_SPECIAL && is_written_in_istle(symbol->global)) {
                parameters =
                    parameters_text(context, core_list(symbol->global.as.function->parameters));
            }
            char *documentation =
                symbol->documentation == NULL ? NULL : copy_text(symbol->documentation->bytes);
            add_record(records, (struct name_record){.kind = kind_of(symbol),
                                                     .symbol = symbol,
                                                     .parameters = parameters,
                                                     .documentation = documentation});
        }
    }
    if (records->count > 1) {
        qsort(records->items, records->count, sizeof records->items[0], compare_by_name);
    }
}

/* A definition by its name, or by its place. */
struct found {
    const void *key;
    uint32_t line;
    uint32_t column;
    size_t number; /* of the definition, from 1 */
};

static int compare_found(const void *a, const void *b) {
    const struct found *first = a;
    const struct found *second = b;
    if (first->key != second->key) {
        return (uintptr_t)first->key < (uintptr_t)second->key ? -1 : 1;
    }
    if (first->line != second->line) {
        return first->line < second->line ? -1 : 1;
    }
    if (first->column != second->column) {
        return first->column < second->column ? -1 : 1;
    }
    return first->number < second->number ? -1 : first->number > second->number;
}

static const struct found *find(const struct found *found, size_t count, struct found key,
                                bool by_place) {
    size_t low = 0;
    size_t high = count;
    while (low < high) { /* the first that is not before the key */
        size_t middle = low + (high - low) / 2;
        const struct found *at = &found[middle];
        bool before = (uintptr_t)at->key != (uintptr_t)key.key
                          ? (uintptr_t)at->key < (uintptr_t)key.key
                      : !by_place            ? false
                      : at->line != key.line ? at->line < key.line
                                             : at->column < key.column;
        if (before) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    if (low == count || found[low].key != key.key ||
        (by_place && (found[low].line != key.line || found[low].column != key.column))) {
        return NULL;
    }
    return &found[low];
}

/* The private name of a module that a name stands for, through each use that brought it in. */
static const struct symbol *follow_aliases(const struct names *names, const struct symbol *name) {
    for (size_t hops = 0; hops <= names->alias_count; hops++) {
        const struct symbol *target = NULL;
        for (size_t i = 0; i < names->alias_count && target == NULL; i++) {
            if (names->aliases[i].name == name) {
                target = names->aliases[i].target;
            }
        }
        if (target == NULL) {
            break;
        }
        name = target;
    }
    return name;
}

/*
 * Finds the definitions of the uses of global names, and leaves out the uses at the place of a
 * definition, which a pattern writes as it takes a value apart.
 */
static void link_uses(struct names *names) {
    size_t count = names->definitions.count;
    struct found *by_name = istle_allocate((count + 1) * sizeof *by_name);
    struct found *by_place = istle_allocate((count + 1) * sizeof *by_place);
    size_t named = 0;
    size_t placed = 0;
    for (size_t i = 0; i < count; i++) {
        const struct name_record *definition = &names->definitions.items[i];
        if (definition->kind == ISTLE_NAME_BUILT_IN) {
            by_name[named++] = (struct found){.key = definition->symbol, .number = i + 1};
            continue;
        }
        if (definition->kind == ISTLE_NAME_FUNCTION || definition->kind == ISTLE_NAME_MACRO ||
            definition->kind == ISTLE_NAME_VALUE) {
            by_name[named++] = (struct found){.key = definition->symbol, .number = i + 1};
        }
        by_place[placed++] = (struct found){.key = definition->place.source,
                                            .line = definition->place.line,
                                            .column = definition->place.column,
                                            .number = i + 1};
    }
    qsort(by_name, named, sizeof by_name[0], compare_found);
    qsort(by_place, placed, sizeof by_place[0], compare_found);
    size_t kept = 0;
    for (size_t i = 0; i < names->uses.count; i++) {
        struct name_record use = names->uses.items[i];
        struct found place = {
            .key = use.place.source, .line = use.place.line, .column = use.place.column};
        if (find(by_place, placed, place, true) != NULL) {
            continue;
        }
        if (use.global) {
            struct found name = {.key = follow_aliases(names, use.symbol)};
            const struct found *found = find(by_name, named, name, false);
            /* A built-in is told by its name, unless use gave it another. */
            bool named_so = found != NULL && name.key == use.symbol &&
                            names->definitions.items[found->number - 1].kind == ISTLE_NAME_BUILT_IN;
            use.definition = found == NULL || named_so ? 0 : found->number;
        }
        names->uses.items[kept++] = use;
    }
    names->uses.count = kept;
    istle_free(by_name);
    istle_free(by_place);
}

bool core_is_exported(const struct name_record *record) {
    const struct module *module = record->symbol->module;
    if (module == NULL || record->kind == ISTLE_NAME_PARAMETER ||
        record->kind == ISTLE_NAME_LOCAL || record->kind == ISTLE_NAME_USE) {
        return false;
    }
    for (size_t i = 0; i < module->name_count; i++) {
        if (module->names[i].private_name == record->symbol) {
            return module->names[i].exported;
        }
    }
    return false;
}

static void report_records(istle_context *context, const struct name_records *records,
                           istle_names_report *report, void *data) {
    for (size_t i = 0; i < records->count; i++) {
        const struct name_record *record = &records->items[i];
        size_t length = shown_length(record->symbol);
        char *text = istle_allocate(length + 1);
        memcpy(text, record->symbol->name, length);
        text[length] = '\0';
        istle_name name = {
            .kind = record->kind,
            .name = text,
            .source = record->place.source == NULL ? NULL : record->place.source->name,
            .line = record->place.line,
            .column = record->place.column,
            .end_line = record->kind == ISTLE_NAME_PARAMETER || record->kind == ISTLE_NAME_LOCAL
                            ? record->end.line
                            : 0,
            .end_column = record->kind == ISTLE_NAME_PARAMETER || record->kind == ISTLE_NAME_LOCAL
                              ? record->end.column
                              : 0,
            .parameters = record->parameters,
            .definition = record->definition,
            .exported = core_is_exported(record),
            .documentation = record->documentation,
        };
        report(context, &name, data);
        istle_free(text);
    }
}

static void free_records(struct name_records *records) {
    for (size_t i = 0; i < records->count; i++) {
        istle_free(records->items[i].parameters);
        istle_free(records->items[i].documentation);
    }
    istle_free(records->items);
}

void core_free_names(struct names *names) {
    free_records(&names->definitions);
    free_records(&names->uses);
    forget_written_parameters(names);
    istle_free(names->written);
    istle_free(names->aliases);
}

istle_status istle_check_names(istle_context *context, const char *name, const char *source,
                               size_t length, istle_check_report *report,
                               istle_names_report *names_report, void *data) {
    core_clear_fault(context);
    if (names_report == NULL) {
        return core_fault(context, "istle_check_names: expected a function to report names to");
    }
    if (core_define_all_pending(context) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct names names = {0};
    record_globals(context, &names.definitions, true);
    struct checker checker = {.report = report, .names = &names, .data = data};
    core_check(context, &checker, name, source, length);
    if (!checker.unreadable) {
        link_uses(&names);
        report_records(context, &names.definitions, names_report, data);
        report_records(context, &names.uses, names_report, data);
    }
    core_free_names(&names);
    return ISTLE_OK;
}

istle_status istle_global_names(istle_context *context, istle_names_report *report, void *data) {
    if (report == NULL) {
        return core_fault(context, "istle_global_names: expected a function to report names to");
    }
    if (core_define_all_pending(context) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct name_records records = {0};
    record_globals(context, &records, false);
    report_records(context, &records, report, data);
    free_records(&records);
    return ISTLE_OK;
}
