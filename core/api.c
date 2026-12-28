#include "internal.h"

#include <math.h>
#include <string.h>

/* The API of istle.h, apart from creating and destroying contexts (context.c). */

/* --- Libraries --- */

static istle_status load(istle_context *context, istle_init *init, bool by_owner) {
    struct library *outer = context->declared;
    bool outer_by_owner = context->by_owner;
    context->declared = NULL;
    context->by_owner = by_owner;
    istle_scope scope = istle_scope_open(context);
    core_clear_fault(context);
    istle_status status = init(context);
    if (status != ISTLE_OK && context->fault == NULL) {
        core_fault(context, "library faulted without a message");
    } else if (status == ISTLE_OK && context->declared == NULL) {
        status = core_fault(context, "library did not declare its name");
    }
    if (status == ISTLE_OK) {
        context->declared->next = context->libraries;
        context->libraries = context->declared;
    } else if (context->declared != NULL) {
        core_later_forget(context, context->declared);
        core_library_free(context->declared);
    }
    istle_scope_close(context, scope);
    context->declared = outer;
    context->by_owner = outer_by_owner;
    return status == ISTLE_OK ? ISTLE_OK : ISTLE_FAULT;
}

istle_status istle_library_load(istle_context *context, istle_init *init) {
    return load(context, init, false);
}

istle_status istle_owner_load(istle_context *context, istle_init *init) {
    return load(context, init, true);
}

istle_status istle_library_declare(istle_context *context, const char *name) {
    if (context->declared != NULL && core_has_later(context, context->declared)) {
        return core_fault(context, "library %s was declared already", context->declared->name);
    }
    if (!core_is_symbol_name(name) || strchr(name, '/') != NULL) {
        return core_fault(context, "a library cannot have the name: %s", name);
    }
    size_t size = strlen(name) + 1;
    struct library *library = istle_allocate(sizeof *library + size);
    *library = (struct library){
        .number = ++context->library_count,
        .prefixes = !context->by_owner && strcmp(name, "prelude") != 0,
    };
    memcpy(library->name, name, size);
    core_library_free(context->declared);
    context->declared = library;
    return ISTLE_OK;
}

istle_status istle_library_require(istle_context *context, const char *name) {
    if (context->declared == NULL) {
        return core_fault(context, "cannot require %s before istle_library_declare", name);
    }
    for (const struct library *library = context->libraries; library != NULL;
         library = library->next) {
        if (strcmp(library->name, name) == 0) {
            return ISTLE_OK;
        }
    }
    return core_fault(context, "library %s needs %s, which is not loaded", context->declared->name,
                      name);
}

struct symbol *core_own_name(istle_context *context, const char *name) {
    if (!core_is_symbol_name(name)) {
        return NULL;
    }
    const struct library *library = context->declared;
    struct symbol *symbol;
    if (library == NULL || !library->prefixes) {
        symbol = core_intern(context, name, strlen(name));
    } else if (strchr(name, '/') != NULL) {
        return NULL;
    } else {
        size_t prefix = strlen(library->name);
        size_t length = strlen(name);
        char *whole = istle_allocate(prefix + 1 + length + 1);
        memcpy(whole, library->name, prefix);
        whole[prefix] = '/';
        memcpy(whole + prefix + 1, name, length + 1);
        symbol = core_intern(context, whole, prefix + 1 + length);
        istle_free(whole);
    }
    return symbol->special == NOT_SPECIAL ? symbol : NULL;
}

/* Defines a function in C, which is one of the two and is NULL as the other. */
static istle_status register_function(istle_context *context, const char *name,
                                      istle_function *native, core_native *core,
                                      const istle_arguments *arguments) {
    if (context->declared == NULL) {
        return core_fault(context, "cannot register %s before istle_library_declare", name);
    }
    struct symbol *symbol = core_own_name(context, name);
    if (symbol == NULL) {
        return core_fault(context, "cannot register a function with the name: %s", name);
    }
    if (core_prepare_definition(context, symbol) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct function *function = core_function_new(context, native, NULL, NULL, NULL);
    function->core = core;
    function->name = symbol;
    function->arguments = arguments;
    core_define(context, symbol, core_function(function));
    core_share(context, symbol);
    return ISTLE_OK;
}

istle_status istle_function_register(istle_context *context, const char *name,
                                     istle_function *function) {
    return register_function(context, name, function, NULL, NULL);
}

static istle_status document(istle_context *context, const char *name, const char *documentation) {
    return documentation == NULL ? ISTLE_OK : istle_documentation_set(context, name, documentation);
}

istle_status istle_functions_register(istle_context *context, size_t count,
                                      const istle_definition *definitions) {
    for (size_t i = 0; i < count; i++) {
        const istle_definition *definition = &definitions[i];
        if (register_function(context, definition->name, definition->function, NULL,
                              &definition->arguments) != ISTLE_OK ||
            document(context, definition->name, definition->documentation) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

istle_status core_functions_register(istle_context *context, size_t count,
                                     const struct core_definition *definitions) {
    for (size_t i = 0; i < count; i++) {
        const struct core_definition *definition = &definitions[i];
        if (register_function(context, definition->name, NULL, definition->function,
                              &definition->arguments) != ISTLE_OK ||
            document(context, definition->name, definition->documentation) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

/* --- Global names --- */

istle_status istle_global_define(istle_context *context, const char *name, istle_value value) {
    struct symbol *symbol = core_own_name(context, name);
    if (symbol == NULL) {
        return core_fault(context, "cannot define a value with the name: %s", name);
    }
    if (core_prepare_definition(context, symbol) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    core_define(context, symbol, core_retain(value->value));
    core_share(context, symbol);
    return ISTLE_OK;
}

istle_status istle_global_get(istle_context *context, const char *name, istle_value *result) {
    const struct symbol *symbol = core_intern(context, name, strlen(name));
    if (core_define_pending(context, symbol) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!symbol->defined) {
        return core_fault(context, "undefined name: %s", name);
    }
    if (symbol->macro) {
        return core_fault(context, "%s is a macro, not a value", name);
    }
    *result = core_handle(context, core_retain(symbol->global));
    return ISTLE_OK;
}

/* --- Evaluation --- */

istle_status core_evaluate_source(istle_context *context, const struct symbol *name,
                                  const char *source, size_t length, struct value *last) {
    struct node *program;
    istle_status status = core_read(context, name, source, length, &program);
    if (status != ISTLE_OK) {
        return status;
    }
    core_own_definitions(context, program);
    struct value value = core_nil();
    for (const struct node *node = program; node != NULL; node = node->rest) {
        enum special_form special = core_special(node->first);
        if (special == SPECIAL_USE || special == SPECIAL_EXPORT) {
            status =
                special == SPECIAL_USE ? core_use(context, name, node) : core_export(context, node);
            if (status != ISTLE_OK) {
                break;
            }
            continue; /* both give nil, which needs no discarding */
        }
        struct node *renamed;
        struct node *expanded = NULL;
        status = core_rename(context, node, &renamed);
        if (status == ISTLE_OK) {
            status = core_expand(context, renamed, true, &expanded);
        }
        core_release_object(context, renamed);
        if (status != ISTLE_OK) {
            break;
        }
        status = core_evaluate(context, expanded, &value);
        if (status == ISTLE_OK && (node->rest != NULL || last == NULL)) {
            status = core_discard(context, expanded, value);
            value = core_nil();
        }
        core_release_object(context, expanded);
        if (status != ISTLE_OK) {
            break;
        }
    }
    core_release_object(context, program);
    if (status == ISTLE_OK) {
        status = core_check_lost_errors(context);
    }
    if (status != ISTLE_OK) {
        core_forget_names(context);
    }
    if (status == ISTLE_OK && last != NULL) {
        *last = value;
    } else {
        core_release(context, value);
    }
    return status;
}

istle_status istle_evaluate(istle_context *context, const char *name, const char *source,
                            size_t length, istle_value *result) {
    core_clear_fault(context);
    if (core_check_limits(context) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct symbol *source_name =
        name == NULL ? NULL : core_intern(context, name, strlen(name));
    struct module *outer = context->module; /* a library may evaluate code while a module loads */
    context->module = NULL;
    struct value last;
    istle_status status =
        core_evaluate_source(context, source_name, source, length, result == NULL ? NULL : &last);
    context->module = outer;
    if (status == ISTLE_OK && result != NULL) {
        *result = core_handle(context, last);
    }
    return status;
}

void istle_set_module_reader(istle_context *context, istle_module_reader *reader, void *data) {
    context->module_reader = reader;
    context->module_reader_data = data;
}

void istle_set_package_finder(istle_context *context, istle_package_finder *finder, void *data) {
    context->package_finder = finder;
    context->package_finder_data = data;
}

void istle_set_path_checker(istle_context *context, istle_path_checker *checker, void *data) {
    context->path_checker = checker;
    context->path_checker_data = data;
}

istle_status istle_read(istle_context *context, const char *name, const char *source, size_t length,
                        istle_value *forms) {
    struct node *program;
    core_clear_fault(context);
    if (core_read(context, core_intern(context, name, strlen(name)), source, length, &program) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *forms = core_handle(context, core_list(program));
    return ISTLE_OK;
}

istle_status istle_fault_at(istle_context *context, istle_value sequence, size_t index,
                            const char *message) {
    struct position position = {0};
    if (sequence->value.type == ISTLE_LIST) {
        const struct node *node = sequence->value.as.list;
        for (size_t i = 0; i < index && node != NULL; i++) {
            node = node->rest;
        }
        if (node != NULL) {
            position = node->position;
        }
    } else if (sequence->value.type == ISTLE_VECTOR) {
        const struct vector *vector = sequence->value.as.vector;
        if (vector->positions != NULL && index < vector->length) {
            position = vector->positions[index];
        }
    }
    core_clear_fault(context);
    core_fault(context, "%s", message);
    core_locate_fault(context, position);
    return ISTLE_FAULT;
}

const char *istle_fault_message(const istle_context *context) {
    return context->fault == NULL ? "" : context->fault;
}

istle_status istle_fault(istle_context *context, const char *message) {
    return core_fault(context, "%s", message);
}

/* --- Values --- */

istle_type istle_type_of(istle_value value) { return value->value.type; }

istle_value istle_nil(istle_context *context) { return core_handle(context, core_nil()); }

istle_value istle_boolean(istle_context *context, bool value) {
    return core_handle(context, core_boolean(value));
}

istle_value istle_integer(istle_context *context, int64_t value) {
    return core_handle(context, core_integer(value));
}

istle_status istle_float(istle_context *context, double value, istle_value *result) {
    if (!isfinite(value)) {
        return core_fault(context, "float is not a finite number");
    }
    *result = core_handle(context, core_float(value));
    return ISTLE_OK;
}

static struct string *copy_bytes(istle_context *context, const char *bytes, size_t length) {
    struct string *copy = core_string_new(context, length);
    if (length > 0) { /* bytes may be NULL when there are none */
        memcpy(copy->bytes, bytes, length);
    }
    return copy;
}

istle_status core_copy_text(istle_context *context, istle_type type, const char *bytes,
                            size_t length, struct value *result) {
    if (type == ISTLE_STRING && core_utf8_prefix(bytes, length) != length) {
        return core_fault(context, "string is not valid UTF-8");
    }
    *result = (struct value){.type = type, .as.string = copy_bytes(context, bytes, length)};
    return ISTLE_OK;
}

istle_status istle_string(istle_context *context, const char *bytes, size_t length,
                          istle_value *result) {
    struct value string = core_nil();
    if (core_copy_text(context, ISTLE_STRING, bytes, length, &string) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_handle(context, string);
    return ISTLE_OK;
}

istle_value istle_buffer(istle_context *context, const char *bytes, size_t length) {
    return core_handle(context, core_buffer(copy_bytes(context, bytes, length)));
}

struct value core_keyword_named(istle_context *context, const char *name) {
    return core_keyword(core_intern(context, name, strlen(name)));
}

const char *core_keyword_name(struct value keyword, size_t *length) {
    *length = keyword.as.symbol->length;
    return keyword.as.symbol->name;
}

istle_status istle_keyword(istle_context *context, const char *name, istle_value *result) {
    if (!core_is_name(name)) {
        return core_fault(context, "invalid name for a keyword: %s", name);
    }
    *result = core_handle(context, core_keyword_named(context, name));
    return ISTLE_OK;
}

enum { FEW_VALUES = 64 }; /* for which an array on the C stack is enough */

/* The values of these handles, retained, in the few or in a new array, to give to free_values. */
static struct value *retain_all(size_t count, const istle_value *handles, struct value *few) {
    few[0] = core_nil(); /* so that GCC does not take it for uninitialized when there are none */
    struct value *values = count <= FEW_VALUES ? few : istle_allocate(count * sizeof *values);
    for (size_t i = 0; i < count; i++) {
        values[i] = core_retain(handles[i]->value);
    }
    return values;
}

static void free_values(struct value *values, size_t count) {
    if (count > FEW_VALUES) {
        istle_free(values);
    }
}

istle_value istle_vector(istle_context *context, size_t count, const istle_value *elements) {
    struct value few[FEW_VALUES];
    struct value *values = retain_all(count, elements, few);
    struct vector *vector = core_vector_of(context, count, values);
    free_values(values, count);
    return core_handle(context, core_vector(vector));
}

istle_value istle_table(istle_context *context, size_t pair_count, const istle_value *pairs) {
    struct value few[FEW_VALUES];
    struct value *values = retain_all(2 * pair_count, pairs, few);
    struct table *table = core_table_of(context, pair_count, values);
    free_values(values, 2 * pair_count);
    return core_handle(context, core_table(table));
}

static istle_status expect_type(istle_context *context, istle_value value, istle_type type) {
    if (value->value.type == type) {
        return ISTLE_OK;
    }
    return core_fault(context, "expected %s, got %s", core_type_name(type),
                      core_type_name(value->value.type));
}

istle_status istle_get_boolean(istle_context *context, istle_value value, bool *result) {
    if (expect_type(context, value, ISTLE_BOOLEAN) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = value->value.as.boolean;
    return ISTLE_OK;
}

istle_status istle_get_integer(istle_context *context, istle_value value, int64_t *result) {
    if (expect_type(context, value, ISTLE_INTEGER) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = value->value.as.integer;
    return ISTLE_OK;
}

istle_status istle_get_float(istle_context *context, istle_value value, double *result) {
    if (expect_type(context, value, ISTLE_FLOAT) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = value->value.as.floating;
    return ISTLE_OK;
}

static istle_status get_bytes(istle_context *context, istle_value value, istle_type type,
                              const char **bytes, size_t *length) {
    if (expect_type(context, value, type) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *bytes = value->value.as.string->bytes;
    *length = value->value.as.string->length;
    return ISTLE_OK;
}

istle_status istle_get_string(istle_context *context, istle_value value, const char **bytes,
                              size_t *length) {
    return get_bytes(context, value, ISTLE_STRING, bytes, length);
}

istle_status istle_get_buffer(istle_context *context, istle_value value, const char **bytes,
                              size_t *length) {
    return get_bytes(context, value, ISTLE_BUFFER, bytes, length);
}

istle_status istle_get_keyword(istle_context *context, istle_value value, const char **name) {
    if (expect_type(context, value, ISTLE_KEYWORD) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *name = value->value.as.symbol->name;
    return ISTLE_OK;
}

istle_status istle_get_elements(istle_context *context, istle_value sequence, size_t *count,
                                istle_value **elements) {
    if (!core_is_sequence(sequence->value)) {
        return core_fault(context, "expected a list or a vector, got %s",
                          core_type_name(sequence->value.type));
    }
    /* A vector knows its length, unlike a list. */
    bool is_vector = sequence->value.type == ISTLE_VECTOR;
    size_t capacity = is_vector ? sequence->value.as.vector->length : 0;
    *count = 0;
    *elements = capacity == 0 ? NULL : istle_allocate(capacity * sizeof **elements);
    struct cursor cursor = core_cursor(sequence->value);
    struct value element;
    while (core_cursor_next(&cursor, &element)) {
        *elements = core_make_room(*elements, *count, &capacity, sizeof **elements);
        (*elements)[(*count)++] = core_handle(context, core_retain(element));
    }
    return ISTLE_OK;
}

istle_status istle_get_pairs(istle_context *context, istle_value table, size_t *pair_count,
                             istle_value **pairs) {
    if (expect_type(context, table, ISTLE_TABLE) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t count = 0;
    *pair_count = table->value.as.table->length;
    *pairs = *pair_count == 0 ? NULL : istle_allocate(2 * *pair_count * sizeof **pairs);
    struct table_cursor cursor = core_table_cursor(table->value.as.table);
    struct pair pair;
    while (count < 2 * *pair_count && core_table_next(&cursor, &pair)) {
        (*pairs)[count++] = core_handle(context, core_retain(*pair.key));
        (*pairs)[count++] = core_handle(context, core_retain(*pair.value));
    }
    return ISTLE_OK;
}

istle_status istle_table_get(istle_context *context, istle_value table, istle_value key,
                             istle_value *result) {
    if (expect_type(context, table, ISTLE_TABLE) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct value *value = core_table_get(context, table->value.as.table, key->value);
    *result = core_handle(context, value == NULL ? core_nil() : core_retain(*value));
    return ISTLE_OK;
}

/* --- Resources --- */

istle_value istle_resource(istle_context *context, const istle_resource_type *type, void *data) {
    struct resource *resource = core_allocate(context, sizeof *resource);
    *resource = (struct resource){
        .object = core_object(context, OBJECT_RESOURCE), .type = type, .data = data};
    return core_handle(context, (struct value){.type = ISTLE_RESOURCE, .as.resource = resource});
}

istle_status istle_get_resource(istle_context *context, istle_value value,
                                const istle_resource_type *type, void **data) {
    if (value->value.type != ISTLE_RESOURCE) {
        return core_fault(context, "expected a resource of the type %s, got %s", type->name,
                          core_type_name(value->value.type));
    }
    const struct resource *resource = value->value.as.resource;
    if (resource->type != type) {
        return core_fault(context, "expected a resource of the type %s, got one of the type %s",
                          type->name, resource->type->name);
    }
    *data = resource->data;
    return ISTLE_OK;
}

/* --- Errors --- */

istle_status istle_error(istle_context *context, const char *kind, const char *message,
                         istle_value details, istle_value *result) {
    istle_value keyword = NULL;
    istle_value string = NULL;
    if (istle_keyword(context, kind, &keyword) != ISTLE_OK ||
        istle_string(context, message, strlen(message), &string) != ISTLE_OK ||
        (details != NULL && expect_type(context, details, ISTLE_TABLE) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    const struct value *table = details == NULL ? NULL : &details->value;
    /* NOLINTNEXTLINE(clang-analyzer-core.NullDereference): core_fault always faults */
    *result = core_handle(context, core_error(context, keyword->value, string->value, table));
    return ISTLE_OK;
}

istle_status core_error_with(istle_context *context, const char *kind, const char *message,
                             struct table *details, struct value *result) {
    struct value table = core_table(details);
    struct value text = core_nil();
    istle_status status = core_copy_text(context, ISTLE_STRING, message, strlen(message), &text);
    if (status == ISTLE_OK) {
        *result = core_error(context, core_keyword_named(context, kind), text, &table);
        core_release(context, text);
    }
    core_release(context, table);
    return status;
}

istle_status istle_error_data(istle_context *context, istle_value error, istle_value *result) {
    if (expect_type(context, error, ISTLE_ERROR) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = core_handle(context, core_error_data(context, error->value));
    return ISTLE_OK;
}

istle_value istle_to_text(istle_context *context, istle_value value) {
    return core_handle(context, core_to_text(context, value->value));
}
