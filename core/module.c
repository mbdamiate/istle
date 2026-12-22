#include "internal.h"

#include <string.h>

/*
 * Modules (ADR-027). Before the code of a module is expanded, each name it writes becomes a unique
 * symbol of that module, except the globals that the core, plugins and the embedder share, unless
 * the module defines them. use loads a module once, and copies the values of the names it exports
 * into the names of whoever uses it.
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

/* The private name of a module for a name, made the first time. */
static struct module_name *add_name(istle_context *context, struct module *module,
                                    const struct symbol *name) {
    if (2 * (module->name_count + 1) > module->index_capacity) {
        grow_index(module);
    }
    size_t *slot = index_slot(module, name);
    if (*slot == 0) {
        module->names = core_make_room(module->names, module->name_count, &module->name_capacity,
                                       sizeof module->names[0]);
        struct symbol *private_name = core_unique_symbol(context, name);
        private_name->module = module;
        module->names[module->name_count++] =
            (struct module_name){.name = name, .private_name = private_name};
        *slot = module->name_count;
    }
    return &module->names[*slot - 1];
}

/* --- Renaming --- */

/* The symbol that stands for a name in the current module. Definitions always make it private. */
static struct value rename_symbol(istle_context *context, struct symbol *name, bool defining) {
    struct module *module = context->module;
    if (name->special != NOT_SPECIAL) {
        return core_symbol_value(name);
    }
    struct module_name *entry = find_name(module, name);
    if (entry == NULL && (defining || !name->shared)) {
        entry = add_name(context, module, name);
    }
    return core_symbol_value(entry == NULL ? name : entry->private_name);
}

/* A new node with the position of another. Takes over the references. */
static struct node *copy_node(istle_context *context, const struct node *element,
                              struct value first, struct node *rest) {
    struct node *copy = core_node_new(context, first, rest);
    copy->position = element->position;
    return copy;
}

static struct value rename_form(istle_context *context, struct value form);

static struct node *rename_elements(istle_context *context, const struct node *elements) {
    struct node *first = NULL;
    struct node **tail = &first;
    for (; elements != NULL; elements = elements->rest) {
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

struct node *core_rename(istle_context *context, const struct node *at) {
    return copy_node(context, at, rename_form(context, at->first), NULL);
}

/* --- Paths --- */

/* Resolves the segments . and .. as text, where it can, and leaves out empty ones. */
static void normalize(char *path) {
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

/* The path of a module, from the directory of the source that uses it, if it has one. */
static const struct symbol *resolve(istle_context *context, const struct symbol *source,
                                    const struct string *path) {
    static const char extension[] = ".ist";
    const char *slash = source == NULL ? NULL : strrchr(source->name, '/');
    size_t directory =
        path->bytes[0] == '/' || slash == NULL ? 0 : (size_t)(slash - source->name) + 1;
    size_t size = directory + path->length + sizeof extension;
    char *text = istle_allocate(size);
    memcpy(text, source == NULL ? "" : source->name, directory);
    memcpy(text + directory, path->bytes, path->length);
    memcpy(text + directory + path->length, extension, sizeof extension);
    normalize(text);
    const struct symbol *symbol = core_intern(context, text, strlen(text));
    istle_free(text);
    return symbol;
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
    if (link == NULL) { /* used again by code that a plugin evaluates */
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

/* Gives the module at a path, which it loads unless it already has. */
static istle_status load(istle_context *context, const struct symbol *source,
                         const struct string *path, struct module **result) {
    const struct symbol *resolved = resolve(context, source, path);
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

static istle_status check_use(istle_context *context, const struct node *operands) {
    if (operands == NULL || operands->first.type != ISTLE_STRING) {
        return core_fault(context, "use: expected the path of a module, as a string");
    }
    const struct string *path = operands->first.as.string;
    if (path->length == 0 || memchr(path->bytes, '\0', path->length) != NULL) {
        return core_fault(context, "use: the path of a module cannot be empty or have a null byte");
    }
    for (const struct node *node = operands->rest; node != NULL; node = node->rest) {
        if (check_name_operand(context, "use", node->first) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* Copies the value of each name that the module exports into the names of the current code. */
static istle_status bring_in(istle_context *context, const struct module *module,
                             const struct node *names) {
    for (; names != NULL; names = names->rest) {
        struct symbol *name = names->first.as.symbol;
        const struct module_name *exported = find_name(module, name);
        if (exported == NULL || !exported->exported) {
            return core_fault(context, "use: module %s does not export %s", module->path->name,
                              name->name);
        }
        struct symbol *target = name;
        bool defined = name->defined || name->known || name->later != NULL;
        if (context->module != NULL) {
            const struct module_name *own = find_name(context->module, name);
            defined = name->shared ||
                      (own != NULL && (own->private_name->defined || own->private_name->known));
            struct module_name *entry = add_name(context, context->module, name);
            entry->brought_in = true;
            target = entry->private_name;
        }
        if (defined) {
            return core_fault(context, "use: %s is already defined", name->name);
        }
        if (context->checker != NULL && context->checker->names != NULL) { /* ADR-049 */
            core_record_alias(context, target, exported->private_name);
            core_record_use(context, core_symbol_value(target), names->position, 0);
            core_lint_brought(context, target, names->position);
        }
        if (!exported->private_name->defined) { /* known only, under istle_check */
            target->known = true;
            continue;
        }
        struct value value = core_retain(exported->private_name->global);
        if (exported->private_name->macro) {
            core_define_macro(context, target, value);
        } else {
            core_define(context, target, value);
        }
        if (exported->private_name->documentation != NULL) {
            core_retain_object(exported->private_name->documentation);
            core_document(context, target, core_string(exported->private_name->documentation));
        }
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
    struct module *module = NULL;
    istle_status status = check_use(context, operands);
    if (status == ISTLE_OK) {
        status = load(context, source, operands->first.as.string, &module);
    }
    if (status == ISTLE_OK && module != NULL) { /* load gives one unless it faults */
        status = bring_in(context, module, operands->rest);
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

void core_modules_destroy(istle_context *context) {
    while (context->modules != NULL) {
        struct module *next = context->modules->next;
        istle_free(context->modules->names);
        istle_free(context->modules->index);
        istle_free(context->modules);
        context->modules = next;
    }
}
