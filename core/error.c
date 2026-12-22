#include "internal.h"

#include <string.h>

/*
 * Errors as values. An error is the list of its kind, its message and, if it has one, the table of
 * its context. Only the type tells it from that list.
 */

struct value core_error(istle_context *context, struct value kind, struct value message,
                        const struct value *details) {
    struct node *list =
        details == NULL ? NULL : core_node_new(context, core_retain(*details), NULL);
    list = core_node_new(context, core_retain(message), list);
    list = core_node_new(context, core_retain(kind), list);
    return (struct value){.type = ISTLE_ERROR, .as.list = list};
}

struct value core_error_data(istle_context *context, struct value error) {
    static const char *const names[] = {"kind", "message", "context"};
    struct table *table = core_table_new(context);
    const struct node *node = error.as.list;
    for (size_t i = 0; node != NULL; i++, node = node->rest) {
        struct value key = core_keyword(core_intern(context, names[i], strlen(names[i])));
        table = core_table_put(context, table, key, core_retain(node->first));
    }
    return core_table(table);
}

istle_status core_fault_uncaught(istle_context *context, struct value error) {
    struct value text = core_to_text(context, error);
    if (core_spend(context, 0, 0) != ISTLE_OK) { /* the text ended early */
        core_release(context, text);
        return ISTLE_FAULT;
    }
    core_fault(context, "uncaught error: %s", text.as.string->bytes);
    core_release(context, text);
    return ISTLE_FAULT;
}
