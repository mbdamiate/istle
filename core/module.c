#include "internal.h"

#include <string.h>

/*
 * Modules (ADR-027). Before the code of a module is expanded, each name it writes becomes a unique
 * symbol of that module, except the globals that the core, libraries and the owner share, unless
 * the module defines them. use loads a module once, and copies the values of the names it exports
 * into the names of whoever uses it.
 *
 * The names of a library start with the name of the library, and only a file that uses the library
 * can write them (ADR-073). What a program defines under a name that is shared becomes private too,
 * so that the code of libraries keeps the value they gave it.
 */

/* --- Names of a module --- */

/* The place of a name in the index, which has room for it: either empty or that of the name. */
static size_t *index_slot(const struct module *module, const struct symbol *name) {
    size_t mask = module->index_capacity - 1;
    for (size_t i = name->hash & mask;; i = (i + 1) & mask) {
        size_t *slot = &module->index[i];
        if (*slot == 0 || module->names[*slot - 1].name == name) {
            return slot;
        }
    }
}

static struct module_name *find_name(const struct module *module, const struct symbol *name) {
    if (module->index_capacity == 0) {
        return NULL;
    }
    size_t slot = *index_slot(module, name);
    return slot == 0 ? NULL : &module->names[slot - 1];
}

/* Keeps the index at most half full. */
static void grow_index(struct module *module) {
    istle_free(module->index);
    module->index_capacity = module->index_capacity == 0 ? 16 : module->index_capacity * 2;
    module->index = istle_allocate(module->index_capacity * sizeof module->index[0]);
    memset(module->index, 0, module->index_capacity * sizeof module->index[0]);
    for (size_t i = 0; i < module->name_count; i++) {
        *index_slot(module, module->names[i].name) = i + 1;
    }
}

/* What a module has for a name, made the first time with a symbol, or a unique one if NULL. */
static struct module_name *name_entry(istle_context *context, struct module *module,
                                      const struct symbol *name, struct symbol *private_name) {
    if (2 * (module->name_count + 1) > module->index_capacity) {
        grow_index(module);
    }
    size_t *slot = index_slot(module, name);
    if (*slot == 0) {
        module->names = core_make_room(module->names, module->name_count, &module->name_capacity,
                                       sizeof module->names[0]);
        if (private_name == NULL) {
            private_name = core_unique_symbol(context, name);
            private_name->module = module;
        }
        module->names[module->name_count++] =
            (struct module_name){.name = name, .private_name = private_name};
        *slot = module->name_count;
    }
    return &module->names[*slot - 1];
}

/* The private name of a module for a name, made the first time. */
static struct module_name *add_name(istle_context *context, struct module *module,
                                    const struct symbol *name) {
    return name_entry(context, module, name, NULL);
}

/* --- Libraries --- */

/* The names of the file whose code is being evaluated. */
static struct module *current_names(istle_context *context) {
    return context->module != NULL     ? context->module
           : context->declared != NULL ? &context->declared->names
                                       : &context->program;
}

static bool is_program(const istle_context *context) {
    return context->module == NULL && context->declared == NULL;
}

static void add_use(istle_context *context, uint16_t library, struct position place) {
    struct module *names = current_names(context);
    for (size_t i = 0; i < names->use_count; i++) {
        if (names->uses[i].library == library) {
            return;
        }
    }
    names->uses =
        core_make_room(names->uses, names->use_count, &names->use_capacity, sizeof names->uses[0]);
    names->uses[names->use_count++] = (struct library_use){.library = library, .place = place};
}

/* Whether the current file can write a name that starts with the name of its library. */
static bool can_write(istle_context *context, const struct symbol *name) {
    if (context->module == NULL && context->declared != NULL &&
        context->declared->number == name->library) {
        return true;
    }
    struct module *names = current_names(context);
    for (size_t i = 0; i < names->use_count; i++) {
        if (names->uses[i].library == name->library) {
            names->uses[i].read = true;
            return true;
        }
    }
    return false;
}

/*
 * Faults if an element is a name of a library that the file does not use. A check reports the first
 * one of each library and goes on.
 */
static istle_status check_library(istle_context *context, const struct node *element) {
    if (element->first.type != ISTLE_SYMBOL || !element->first.as.symbol->prefixed ||
        can_write(context, element->first.as.symbol)) {
        return ISTLE_OK;
    }
    const struct symbol *name = element->first.as.symbol;
    core_fault(context, "%s needs (use %.*s) before it", name->name, (int)strcspn(name->name, "/"),
               name->name);
    core_locate_fault(context, element->position);
    if (context->checker == NULL) {
        return ISTLE_FAULT;
    }
    core_keep_finding(context, ISTLE_PROBLEM, element->position);
    add_use(context, name->library, (struct position){0});
    return ISTLE_OK;
}

/* Whether the name of a library, and a slash, start another. */
static bool has_prefix(const struct library *library, const struct symbol *name) {
    size_t length = strlen(library->name);
    return strncmp(name->name, library->name, length) == 0 && name->name[length] == '/';
}

/*
 * Whether a name starts with that of a library that has a prefix, though the library may lack it.
 */
static bool of_a_library(const istle_context *context, const struct symbol *name) {
    for (const struct library *library = context->libraries; library != NULL;
         library = library->next) {
        if (library->prefixes && has_prefix(library, name)) {
            return true;
        }
    }
    return false;
}

istle_status core_check_definition(istle_context *context, const struct symbol *name) {
    bool own = context->module != NULL
                   ? name->module == context->module && !of_a_library(context, name)
               : context->declared != NULL
                   ? !context->declared->prefixes || has_prefix(context->declared, name)
                   : !name->shared && !of_a_library(context, name);
    if (own) {
        return ISTLE_OK;
    }
    return core_fault(context, "define: a %s can only define its own names, not %.*s",
                      context->module != NULL     ? "module"
                      : context->declared != NULL ? "library"
                                                  : "program",
                      core_shown_length(name), name->name);
}

void core_lint_uses(istle_context *context) {
    const struct module *names = current_names(context);
    for (size_t i = 0; i < names->use_count; i++) {
        const struct library *library = context->libraries;
        while (library != NULL && library->number != names->uses[i].library) {
            library = library->next;
        }
        if (!names->uses[i].read && library != NULL) {
            core_lint_unused_library(context, library->name, names->uses[i].place);
        }
    }
}

/* --- Paths --- */

void istle_path_normalize(char *path) {
    size_t length = strlen(path);
    char *result = istle_allocate(length + 1);
    size_t *starts = istle_allocate((length + 1) * sizeof *starts); /* of the segments kept */
    size_t count = 0;
    size_t used = 0;
    bool absolute = path[0] == '/';
    if (absolute) {
        result[used++] = '/';
    }
    size_t base = used;
    for (const char *segment = path;; segment++) {
        size_t size = strcspn(segment, "/");
        bool here = size == 1 && segment[0] == '.';
        bool up = size == 2 && segment[0] == '.' && segment[1] == '.';
        bool last_up = count > 0 && used - starts[count - 1] == 2 &&
                       memcmp(result + starts[count - 1], "..", 2) == 0;
        if (up && count > 0 && !last_up) {
            count--;
            used = count == 0 ? base : starts[count] - 1;
        } else if (!(size == 0 || here || (up && absolute && count == 0))) {
            if (count > 0) {
                result[used++] = '/';
            }
            starts[count++] = used;
            memcpy(result + used, segment, size);
            used += size;
        }
        segment += size;
        if (*segment == '\0') {
            break;
        }
    }
    result[used] = '\0';
    memcpy(path, result, used + 1);
    istle_free(starts);
    istle_free(result);
}

/* A path with an ending, from the directory of the source that has it, if it has one. */
static char *path_from(const struct symbol *source, const struct string *path, const char *ending) {
    const char *slash = source == NULL ? NULL : strrchr(source->name, '/');
    size_t directory =
        path->bytes[0] == '/' || slash == NULL ? 0 : (size_t)(slash - source->name) + 1;
    size_t ending_size = strlen(ending) + 1;
    char *text = istle_allocate(directory + path->length + ending_size);
    memcpy(text, source == NULL ? "" : source->name, directory);
    memcpy(text + directory, path->bytes, path->length);
    memcpy(text + directory + path->length, ending, ending_size);
    istle_path_normalize(text);
    return text;
}

static const struct symbol *resolve(istle_context *context, const struct symbol *source,
                                    const struct string *path) {
    char *text = path_from(source, path, ".ist");
    const struct symbol *symbol = core_intern(context, text, strlen(text));
    istle_free(text);
    return symbol;
}

/* Asks the owner whether a source can name a path (ADR-092). */
static istle_status check_path(istle_context *context, const struct symbol *source,
                               const char *path) {
    return context->path_checker == NULL
               ? ISTLE_OK
               : context->path_checker(context, source == NULL ? "" : source->name, path,
                                       context->path_checker_data);
}

/* Whether a path can be one of a file. */
static bool is_path(const struct string *path) {
    return path->length > 0 && memchr(path->bytes, '\0', path->length) == NULL;
}

/* Whether these are the operands of a source-path: a string alone. */
static bool is_source_path(const struct node *operands) {
    return operands != NULL && operands->rest == NULL && operands->first.type == ISTLE_STRING &&
           is_path(operands->first.as.string);
}

/*
 * The string that a source-path stands for (ADR-090). It takes the place of the form before
 * anything else sees it, so in a template it is from the source that has the template. A path that
 * the source cannot name leaves a fault in the context, which core_rename finds.
 */
static struct value source_path(istle_context *context, const struct node *form) {
    char *path = path_from(form->position.source, form->rest->first.as.string, "");
    const char *text = path[0] == '\0' ? "." : path;
    size_t length = strlen(text);
    struct string *result = core_string_new(context, length);
    memcpy(result->bytes, text, length);
    if (context->fault == NULL && check_path(context, form->position.source, path) != ISTLE_OK) {
        core_locate_fault(context, form->position);
    }
    istle_free(path);
    return core_string(result);
}

istle_status core_fault_source_path(istle_context *context, const struct node *operands) {
    return core_fault(context, is_source_path(operands)
                                   ? "source-path: only a source can write it, not code that a "
                                     "macro puts together"
                                   : "source-path: expected a path as a string");
}

/* --- Renaming --- */

/*
 * The symbol that stands for a name in the current file. In a module, definitions always make it
 * private. In a program, only those of a name that is shared do. Names of libraries stay as they
 * are: defining one is a fault.
 */
static struct value rename_symbol(istle_context *context, struct symbol *name, bool defining) {
    struct module *names = current_names(context);
    if (name->special != NOT_SPECIAL || name->prefixed) {
        return core_symbol_value(name);
    }
    struct module_name *entry = find_name(names, name);
    if (entry == NULL && ((context->module != NULL && (defining || !name->shared)) ||
                          (is_program(context) && defining && name->shared))) {
        entry = add_name(context, names, name);
    }
    if (defining && entry != NULL && entry->private_name == name) { /* from core_forget_names */
        entry->private_name = core_unique_symbol(context, name);
    }
    return core_symbol_value(entry == NULL ? name : entry->private_name);
}

void core_forget_names(istle_context *context) {
    if (!is_program(context)) {
        return;
    }
    for (size_t i = 0; i < context->program.name_count; i++) {
        struct module_name *entry = &context->program.names[i];
        if (entry->name->shared && !entry->private_name->defined) {
            entry->private_name = (struct symbol *)entry->name;
        }
    }
}

void core_own_definitions(istle_context *context, const struct node *program) {
    if (context->module != NULL || context->declared == NULL || !context->declared->prefixes) {
        return;
    }
    for (const struct node *node = program; node != NULL; node = node->rest) {
        const struct node *name =
            core_special(node->first) == SPECIAL_DEFINE ? node->first.as.list->rest : NULL;
        if (name == NULL || name->first.type != ISTLE_SYMBOL || name->first.as.symbol->prefixed) {
            continue;
        }
        struct symbol *own = core_own_name(context, name->first.as.symbol->name);
        if (own != NULL) {
            name_entry(context, &context->declared->names, name->first.as.symbol, own);
        }
    }
}

/* A new node with the position of another. Takes over the references. */
static struct node *copy_node(istle_context *context, const struct node *element,
                              struct value first, struct node *rest) {
    struct node *copy = core_node_new(context, first, rest);
    copy->position = element->position;
    return copy;
}

static struct value rename_form(istle_context *context, struct value form);

/* Leaves the first fault, of a name of a library that the file does not use, in the context. */
static struct node *rename_elements(istle_context *context, const struct node *elements) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (; elements != NULL; elements = elements->rest) {
        if (context->fault == NULL) {
            check_library(context, elements);
        }
        *tail = copy_node(context, elements, rename_form(context, elements->first), NULL);
        tail = &(*tail)->rest;
    }
    return first;
}

/* The word rest in (rest name) stays as it is, even in a module that defines it. */
static struct node *rename_parameters(istle_context *context, const struct node *parameters) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (; parameters != NULL; parameters = parameters->rest) {
        struct value parameter = parameters->first;
        struct value renamed;
        if (core_is_rest_parameter(context, parameter)) {
            const struct node *word = parameter.as.list;
            renamed = core_list(copy_node(context, word, core_retain(word->first),
                                          rename_elements(context, word->rest)));
        } else {
            renamed = rename_form(context, parameter);
        }
        *tail = copy_node(context, parameters, renamed, NULL);
        tail = &(*tail)->rest;
    }
    return first;
}

static struct node *rename_list(istle_context *context, const struct node *list) {
    const struct node *second = list->rest;
    switch (core_special(core_list((struct node *)list))) {
    case SPECIAL_QUOTE: /* data */
        core_retain_object((struct node *)list);
        return (struct node *)list;
    case SPECIAL_DEFINE:
        if (second != NULL && second->first.type == ISTLE_SYMBOL) {
            struct value name = rename_symbol(context, second->first.as.symbol, true);
            return copy_node(
                context, list, core_retain(list->first),
                copy_node(context, second, name, rename_elements(context, second->rest)));
        }
        break;
    case SPECIAL_FUNCTION:
    case SPECIAL_MACRO:
        if (second != NULL && second->first.type == ISTLE_LIST) {
            struct value parameters = core_list(rename_parameters(context, second->first.as.list));
            return copy_node(
                context, list, core_retain(list->first),
                copy_node(context, second, parameters, rename_elements(context, second->rest)));
        }
        break;
    default:
        break;
    }
    return rename_elements(context, list);
}

/* The reader limits how deep forms nest, so this recursion is bounded. */
static struct value rename_form(istle_context *context, struct value form) {
    switch (form.type) {
    case ISTLE_SYMBOL:
        return rename_symbol(context, form.as.symbol, false);
    case ISTLE_LIST:
        if (core_special(form) == SPECIAL_SOURCE_PATH && is_source_path(form.as.list->rest)) {
            return source_path(context, form.as.list);
        }
        return form.as.list == NULL ? form : core_list(rename_list(context, form.as.list));
    case ISTLE_VECTOR: {
        struct node *items = core_vector_to_list(context, form.as.vector);
        struct node *renamed = rename_elements(context, items);
        core_release_object(context, items);
        struct value result = core_vector(core_vector_from_list(context, renamed));
        core_release_object(context, renamed);
        return result;
    }
    default:
        return core_retain(form);
    }
}

istle_status core_rename(istle_context *context, const struct node *at, struct node **renamed) {
    core_clear_fault(context);
    check_library(context, at);
    *renamed = copy_node(context, at, rename_form(context, at->first), NULL);
    return context->fault == NULL ? ISTLE_OK : ISTLE_FAULT;
}

/* --- use --- */

static struct module *find_module(const istle_context *context, const struct symbol *path) {
    for (struct module *module = context->modules; module != NULL; module = module->next) {
        if (module->path == path) {
            return module;
        }
    }
    return NULL;
}

/*
 * Faults with the cycle that a module still loading is in: from it, through each module that the
 * one before uses, to the current one and back to it.
 */
static istle_status fault_cycle(istle_context *context, const struct module *module) {
    static const char arrow[] = " -> ";
    size_t arrow_size = sizeof arrow - 1;
    size_t size = strlen(module->path->name);
    size_t length = 2 * size + arrow_size + 1;
    const struct module *link = context->module;
    for (; link != NULL && link != module; link = link->user) {
        length += strlen(link->path->name) + arrow_size;
    }
    if (link == NULL) { /* used again by code that a library evaluates */
        return core_fault(context, "use: %s is still loading", module->path->name);
    }
    char *cycle = istle_allocate(length);
    char *start = cycle + length - 1; /* written from the end */
    *start = '\0';
    start -= size;
    memcpy(start, module->path->name, size);
    for (link = context->module; link != module; link = link->user) {
        size_t name_size = strlen(link->path->name);
        start -= arrow_size + name_size;
        memcpy(start, link->path->name, name_size);
        memcpy(start + name_size, arrow, arrow_size);
    }
    start -= arrow_size + size;
    memcpy(start, module->path->name, size);
    memcpy(start + size, arrow, arrow_size);
    istle_status status = core_fault(context, "use: modules use each other in a cycle: %s", start);
    istle_free(cycle);
    return status;
}

static istle_status read_and_evaluate(istle_context *context, struct module *module) {
    istle_scope scope = istle_scope_open(context);
    istle_value source;
    istle_status status =
        context->module_reader(context, module->path->name, context->module_reader_data, &source);
    if (status != ISTLE_OK) {
        if (context->fault == NULL) {
            core_fault(context, "the module reader faulted without a message");
        }
        status = ISTLE_FAULT;
    } else if (source->value.type != ISTLE_STRING && source->value.type != ISTLE_BUFFER) {
        status = core_fault(context, "the module reader gave %s for %s, not a string or a buffer",
                            core_type_name(source->value.type), module->path->name);
    } else {
        struct module *outer = context->module;
        context->module = module;
        const struct string *text = source->value.as.string;
        status = context->checker != NULL
                     ? core_check_source(context, module->path, text->bytes, text->length)
                     : core_evaluate_source(context, module->path, text->bytes, text->length, NULL);
        context->module = outer;
    }
    istle_scope_close(context, scope);
    return status == ISTLE_OK ? ISTLE_OK : ISTLE_FAULT;
}

static istle_status check_exports(istle_context *context, const struct module *module) {
    for (size_t i = 0; i < module->name_count; i++) {
        const struct module_name *entry = &module->names[i];
        if (entry->exported && entry->brought_in) {
            return core_fault(context, "module %s exports %s, which it brought in with use",
                              module->path->name, entry->name->name);
        }
        if (entry->exported && !entry->private_name->defined && !entry->private_name->known) {
            return core_fault(context, "module %s exports %s, which it does not define",
                              module->path->name, entry->name->name);
        }
    }
    return ISTLE_OK;
}

/* Gives the module of a file, which it loads unless it already has. */
static istle_status load(istle_context *context, const struct symbol *resolved,
                         struct module **result) {
    struct module *module = find_module(context, resolved);
    if (module != NULL && module->state == MODULE_LOADED) {
        *result = module;
        return ISTLE_OK;
    }
    if (module != NULL && module->state == MODULE_LOADING) {
        return fault_cycle(context, module);
    }
    if (module != NULL && module->state == MODULE_FAILED && context->checker != NULL) {
        context->checker->reported = true; /* ADR-047 */
        return core_fault(context, "use: %s cannot be read", resolved->name);
    }
    if (context->module_reader == NULL) {
        return core_fault(context, "use: no module reader to read %s", resolved->name);
    }
    if (core_enter(context, "use") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (module == NULL) {
        module = istle_allocate(sizeof *module);
        *module = (struct module){.next = context->modules, .path = resolved};
        context->modules = module;
    }
    /* One that failed before starts again, with new private names. */
    module->state = MODULE_LOADING;
    module->user = context->module;
    module->name_count = 0;
    module->use_count = 0;
    if (module->index != NULL) {
        memset(module->index, 0, module->index_capacity * sizeof module->index[0]);
    }
    istle_status status = read_and_evaluate(context, module);
    context->depth--;
    if (status == ISTLE_OK) {
        status = check_exports(context, module);
    }
    module->user = NULL;
    module->state = status == ISTLE_OK ? MODULE_LOADED : MODULE_FAILED;
    *result = module;
    return status;
}

static istle_status check_name_operand(istle_context *context, const char *form,
                                       struct value name) {
    if (name.type != ISTLE_SYMBOL) {
        return core_fault(context, "%s: expected names, got %s", form, core_type_name(name.type));
    }
    if (name.as.symbol->special != NOT_SPECIAL) {
        return core_fault(context, "%s: %s is a special form", form, name.as.symbol->name);
    }
    return ISTLE_OK;
}

/* Checks what comes after the word package, with the name and perhaps a path (ADR-090). */
static istle_status check_package(istle_context *context, const struct node *package) {
    const struct node *name = package->rest;
    const struct node *path = name == NULL ? NULL : name->rest;
    if (package->first.type != ISTLE_SYMBOL ||
        strcmp(package->first.as.symbol->name, "package") != 0 || name == NULL ||
        name->first.type != ISTLE_SYMBOL ||
        (path != NULL && (path->first.type != ISTLE_STRING || path->rest != NULL))) {
        return core_fault(context, "use: expected (package name) or (package name \"path\")");
    }
    if (path != NULL && !is_path(path->first.as.string)) {
        return core_fault(context, "use: the path of a module cannot be empty or have a null byte");
    }
    return ISTLE_OK;
}

static istle_status check_use(istle_context *context, const struct node *operands) {
    bool is_package =
        operands != NULL && operands->first.type == ISTLE_LIST && operands->first.as.list != NULL;
    if (operands == NULL || (operands->first.type != ISTLE_STRING &&
                             operands->first.type != ISTLE_SYMBOL && !is_package)) {
        return core_fault(context,
                          "use: expected the name of a library, the path of a module as a string, "
                          "or a package");
    }
    if (is_package && check_package(context, operands->first.as.list) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (operands->first.type == ISTLE_STRING && !is_path(operands->first.as.string)) {
        return core_fault(context, "use: the path of a module cannot be empty or have a null byte");
    }
    for (const struct node *node = operands->rest; node != NULL; node = node->rest) {
        if (check_name_operand(context, "use", node->first) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/*
 * Copies the value of a name, which a module exports or a library has, into a name of the current
 * code. Bringing in again what the name already has from a library does nothing.
 */
static istle_status bring_in(istle_context *context, const struct node *at,
                             const struct symbol *source) {
    struct symbol *name = at->first.as.symbol;
    struct module *names = current_names(context);
    bool program = is_program(context);
    const struct module_name *own = find_name(names, name);
    struct symbol *target = own != NULL ? own->private_name : program ? name : NULL;
    if (source->prefixed && target != NULL && target->defined &&
        core_equal(context, target->global, source->global)) {
        return ISTLE_OK;
    }
    /* NOLINTNEXTLINE(clang-analyzer-core.NullDereference): check_use took only symbols */
    if (name->shared || (target != NULL && (target->defined || target->known))) {
        return core_fault(context, "use: %s is already defined", name->name);
    }
    if (target == NULL || !program || context->checker != NULL) { /* a check leaves no name */
        struct module_name *entry = add_name(context, names, name);
        entry->brought_in = true;
        target = entry->private_name;
    }
    if (context->checker != NULL && context->checker->names != NULL) { /* ADR-049 */
        core_record_alias(context, target, source);
        core_record_use(context, core_symbol_value(target), at->position, 0);
        core_lint_brought(context, target, at->position);
    }
    if (!source->defined) { /* known only, under istle_check */
        target->known = true;
        return ISTLE_OK;
    }
    struct value value = core_retain(source->global);
    if (source->macro) {
        core_define_macro(context, target, value);
    } else {
        core_define(context, target, value);
    }
    if (source->documentation != NULL) {
        core_retain_object(source->documentation);
        core_document(context, target, core_string(source->documentation));
    }
    return ISTLE_OK;
}

/* The path of the module that a right use asks for, or NULL after a fault. */
static const struct symbol *find_path(istle_context *context, const struct symbol *source,
                                      struct value module) {
    if (module.type == ISTLE_STRING) {
        const struct symbol *path = resolve(context, source, module.as.string);
        return check_path(context, source, path->name) == ISTLE_OK ? path : NULL;
    }
    if (context->package_finder == NULL) {
        core_fault(context, "use: there are no packages here");
        return NULL;
    }
    const struct node *name = module.as.list->rest;
    const char *path = name->rest == NULL ? NULL : name->rest->first.as.string->bytes;
    const struct symbol *found = NULL;
    istle_scope scope = istle_scope_open(context);
    istle_value result;
    istle_status status = context->package_finder(context, source == NULL ? "" : source->name,
                                                  name->first.as.symbol->name, path,
                                                  context->package_finder_data, &result);
    if (status == ISTLE_OK) {
        found =
            core_intern(context, result->value.as.string->bytes, result->value.as.string->length);
    }
    istle_scope_close(context, scope);
    return found;
}

static istle_status use_module(istle_context *context, const struct symbol *source,
                               const struct node *operands) {
    const struct symbol *path = find_path(context, source, operands->first);
    if (path == NULL) {
        return ISTLE_FAULT;
    }
    struct module *module = NULL;
    istle_status status = load(context, path, &module);
    if (status != ISTLE_OK || module == NULL) { /* load gives one unless it faults */
        return status;
    }
    for (const struct node *node = operands->rest; node != NULL; node = node->rest) {
        const struct symbol *name = node->first.as.symbol;
        const struct module_name *exported = find_name(module, name);
        if (exported == NULL || !exported->exported) {
            return core_fault(context, "use: module %s does not export %s", module->path->name,
                              name->name);
        }
        if (bring_in(context, node, exported->private_name) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

static istle_status use_library(istle_context *context, const struct node *operands) {
    const char *name = operands->first.as.symbol->name;
    const struct library *library = context->libraries;
    while (library != NULL && strcmp(library->name, name) != 0) {
        library = library->next;
    }
    if (library == NULL && !is_program(context) && context->module == NULL &&
        operands->rest == NULL) {
        return ISTLE_OK; /* a library can do without another: using a name of it is what faults */
    }
    if (library == NULL) {
        return core_fault(context, "use: there is no library %s", name);
    }
    if (!library->prefixes) {
        return core_fault(context, "use: the names of %s are always there", name);
    }
    add_use(context, library->number, operands->position);
    size_t prefix = strlen(name);
    for (const struct node *node = operands->rest; node != NULL; node = node->rest) {
        const struct symbol *short_name = node->first.as.symbol;
        char *whole = istle_allocate(prefix + 1 + short_name->length + 1);
        memcpy(whole, name, prefix + 1);
        whole[prefix] = '/';
        memcpy(whole + prefix + 1, short_name->name, short_name->length + 1);
        const struct symbol *symbol = core_intern(context, whole, prefix + 1 + short_name->length);
        istle_free(whole);
        if (!symbol->prefixed) {
            return core_fault(context, "use: library %s does not have %s", name, short_name->name);
        }
        if (core_define_pending(context, symbol) != ISTLE_OK ||
            bring_in(context, node, symbol) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        can_write(context, symbol); /* the use is not idle */
    }
    return ISTLE_OK;
}

/*
 * Under istle_check, makes known the names that a use that failed would bring in, so that they do
 * not show again as undefined (ADR-047).
 */
static void know_names(istle_context *context, const struct node *operands) {
    for (const struct node *node = operands == NULL ? NULL : operands->rest; node != NULL;
         node = node->rest) {
        if (node->first.type == ISTLE_SYMBOL && node->first.as.symbol->special == NOT_SPECIAL) {
            struct symbol *name = node->first.as.symbol;
            if (context->module != NULL) {
                struct module_name *entry = add_name(context, context->module, name);
                entry->brought_in = true;
                name = entry->private_name;
            }
            name->known = true;
        }
    }
}

istle_status core_use(istle_context *context, const struct symbol *source, const struct node *at) {
    const struct node *operands = at->first.as.list->rest;
    istle_status status = check_use(context, operands);
    if (status == ISTLE_OK) {
        status = operands->first.type == ISTLE_SYMBOL ? use_library(context, operands)
                                                      : use_module(context, source, operands);
    }
    if (status != ISTLE_OK) {
        core_locate_fault(context, at->position);
        if (context->checker != NULL) {
            know_names(context, operands);
        }
    }
    return status;
}

istle_status core_export(istle_context *context, const struct node *at) {
    istle_status status = ISTLE_OK;
    if (context->module == NULL) {
        status = core_fault(context, "export: only allowed in a module");
    }
    for (const struct node *node = at->first.as.list->rest; node != NULL && status == ISTLE_OK;
         node = node->rest) {
        status = check_name_operand(context, "export", node->first);
        if (status == ISTLE_OK) {
            add_name(context, context->module, node->first.as.symbol)->exported = true;
        }
    }
    if (status != ISTLE_OK) {
        core_locate_fault(context, at->position);
    }
    return status;
}

istle_status core_check_module(istle_context *context, const struct symbol *path,
                               const char *source, size_t length) {
    struct module *module = istle_allocate(sizeof *module);
    *module = (struct module){.next = context->modules, .path = path, .state = MODULE_LOADING};
    context->modules = module;
    struct module *outer = context->module;
    context->module = module;
    istle_status status = core_check_source(context, path, source, length);
    context->module = outer;
    if (status == ISTLE_OK) {
        status = check_exports(context, module);
    } else {
        core_clear_fault(context); /* reported already */
        status = ISTLE_OK;
    }
    module->state = status == ISTLE_OK ? MODULE_LOADED : MODULE_FAILED;
    return status;
}

bool core_is_module(const istle_context *context, const struct symbol *source) {
    const struct module *module = context->modules;
    while (module != NULL && module->path != source) {
        module = module->next;
    }
    return module != NULL;
}

size_t core_modules_loading(const istle_context *context) {
    size_t count = 0;
    for (const struct module *module = context->module; module != NULL; module = module->user) {
        count++;
    }
    return count;
}

const struct symbol *core_name_in_file(istle_context *context, const struct symbol *source,
                                       const char *name, size_t length) {
    const struct symbol *symbol = core_intern(context, name, length);
    const struct module *file = source == NULL ? NULL : find_module(context, source);
    const struct module_name *entry = find_name(file == NULL ? &context->program : file, symbol);
    return entry == NULL ? symbol : entry->private_name;
}

void core_module_empty(struct module *module) {
    istle_free(module->names);
    istle_free(module->index);
    istle_free(module->uses);
}

void core_modules_destroy(istle_context *context) {
    core_module_empty(&context->program);
    while (context->modules != NULL) {
        struct module *next = context->modules->next;
        core_module_empty(context->modules);
        istle_free(context->modules);
        context->modules = next;
    }
}
