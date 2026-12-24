#include "repl.h"

#include <string.h>

/* The text that describe writes (ADR-051). */

struct search {
    const char *name;
    const char *documentation; /* or NULL */
    struct text *text;
};

/*
 * Adds the parameters of the name, as in (name parameter ...). A private name of a module can be
 * the same as a global one, whose parameters are not its own, so the documentation must be too.
 */
static void add_call(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    const struct search *search = data;
    if (name->parameters == NULL || strcmp(name->name, search->name) != 0 ||
        (name->documentation == NULL) != (search->documentation == NULL) ||
        (name->documentation != NULL && strcmp(name->documentation, search->documentation) != 0)) {
        return;
    }
    size_t length = strlen(name->parameters);
    repl_add(search->text, "(", 1);
    repl_add(search->text, name->name, strlen(name->name));
    if (length > 2) { /* more than the parentheses */
        repl_add(search->text, " ", 1);
        repl_add(search->text, name->parameters + 1, length - 2);
    }
    repl_add(search->text, ")", 1);
}

/* Whether the documentation starts with how the name is called, as those of functions in C do. */
static bool starts_with_call(const char *documentation, const char *name) {
    size_t length = strlen(name);
    return strncmp(documentation, "`(", 2) == 0 && strncmp(documentation + 2, name, length) == 0 &&
           documentation[2 + length] != '\0' && strchr(" )", documentation[2 + length]) != NULL;
}

istle_status name_description(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    istle_type type = count == 2 ? istle_type_of(arguments[1]) : ISTLE_ERROR;
    if (count != 2 || istle_type_of(arguments[0]) != ISTLE_SYMBOL ||
        (type != ISTLE_STRING && type != ISTLE_NIL)) {
        return istle_fault(context,
                           "repl/name-description: expected a symbol and its documentation or nil");
    }
    const char *name;
    const char *documentation = NULL;
    size_t length;
    if (istle_get_string(context, istle_to_text(context, arguments[0]), &name, &length) !=
            ISTLE_OK ||
        (type == ISTLE_STRING &&
         istle_get_string(context, arguments[1], &documentation, &length) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    struct text text = {0};
    if (documentation == NULL || !starts_with_call(documentation, name)) {
        struct search search = {.name = name, .documentation = documentation, .text = &text};
        istle_global_names(context, add_call, &search);
        if (text.length == 0) {
            repl_add(&text, name, strlen(name));
        }
        repl_add(&text, "\n", 1);
    }
    if (documentation == NULL) {
        documentation = "It has no documentation.";
        length = strlen(documentation);
    }
    repl_add(&text, documentation, length);
    istle_status status = istle_string(context, text.bytes, text.length, result);
    istle_free(text.bytes);
    return status;
}
