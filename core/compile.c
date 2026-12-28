#include "internal.h"

#include <string.h>

/*
 * The compiler (ADR-033, ADR-034). It turns a top-level form, expanded and resolved (ADR-032), into
 * the bytecode that the machine runs, with every function and macro inside it, once.
 *
 * It works in two steps for each code: the form, and each function and macro in it. The first looks
 * at the forms and makes an intermediate tree, with a node for each expression, whose special forms
 * are recognised and whose local names know their bindings. A form that the tree walker would fault
 * on when it ran becomes a node that faults with the same message, so that code that never runs
 * never faults. Passes then go through the tree, and the second step writes the instructions from
 * it. A function is written as soon as it has been looked at, and its tree freed, so that only the
 * trees of the codes around the one being looked at are kept.
 *
 * Each node has the position of its form, or else that of the nearest form around it with one,
 * which is where the tree walker locates its faults. The code of a function starts without one, as
 * its call gives it at run time.
 */

/* --- The intermediate tree --- */

enum ir_kind {
    IR_CONSTANT, /* the value */
    IR_LOCAL,    /* the local name at depth and slot */
    IR_GLOBAL,   /* the global name, the symbol in value */
    IR_FAULT,    /* faults with the message in value, located already if flag */
    IR_SEQUENCE, /* the items in order, each but the last a discard; nil if there are none */
    IR_DISCARD, /* the child, whose value is dropped, and faults if an error unless flag (define) */
    IR_DEFINE,  /* names the symbol in value as the child, with the documentation in items, if any;
                   with flag, the child is a macro */
    IR_MACRO,   /* the function at index, as the macro of the define around it */
    IR_FUNCTION,      /* makes a function of the one at index */
    IR_LET,           /* the items are values, a frame each, then the child is the body */
    IR_LOOP,          /* the same, then the values share one frame in the body */
    IR_AGAIN,         /* the items are the next values of the loop, frames out */
    IR_IF,            /* the child is the condition */
    IR_TRY,           /* the child; with an error, leaves the function if flag, or else faults */
    IR_TEMPLATE,      /* fills the gaps of the form in value with the items */
    IR_VECTOR,        /* a vector of the items */
    IR_DOCUMENTATION, /* the documentation of the global name, the symbol in value */
    IR_CALL /* of the child, or of the global name in value; the items are the arguments; with
               flag, directly of a function of the core */
};

struct ir_list {
    struct ir **items;
    uint32_t count;
    uint32_t capacity;
};

/* A local name bound by a function, a let or a loop. */
struct ir_binding {
    struct ir_binding *next_made;
    uint32_t id;    /* among those of the code it belongs to */
    bool captured;  /* read by a function made in its scope, which may read it later */
    uint32_t place; /* its slot, in code with its names on the stack (ADR-078) */
    size_t name;    /* its definition among the names that the check records (ADR-049), or 0 */
    const struct symbol *symbol; /* what the source calls it, for the debugger */
};

/* Writes the instructions of a code. */
struct writer {
    istle_context *context;
    struct code *code;
    int64_t depth; /* of the values kept at this point, which instructions change */
    size_t instruction_capacity;
    size_t constant_capacity;
    size_t function_capacity;

    /* For the debugger (ADR-089), whose code has the names and the places where lines start. */
    size_t scope_capacity;
    struct position *lines; /* those that have a place where they start, on the way to this point */
    size_t line_count;
    size_t line_capacity;
    bool quiet; /* whether what comes next is a simple argument, which starts no line */
};

/* What becomes a code: a top-level form, or a function or a macro in it. */
struct ir_code {
    uint32_t binding_count;
    struct writer *writer;
};

struct ir {
    uint8_t kind;
    bool flag;
    bool tail;      /* whether its value ends the call */
    bool failed;    /* of a let or a loop whose last item faults instead of being bound */
    bool move;      /* of a local name: whether this use takes the value out of its frame */
    uint16_t depth; /* of a local name */
    uint16_t slot;
    uint32_t index; /* of again: the frames out to that of its loop, plus one; of a loop: the id of
                       its first binding, then its first instruction, once written; of a function or
                       a macro: its function */
    uint32_t inner_frames;     /* of a local name: the frames of its own code around it */
    uint32_t place;            /* of a loop on the stack: the slot of its first name */
    struct ir_binding **bound; /* of a let or a loop: the binding of each item */
    struct ir *next_made;
    struct position position;
    struct value value; /* owned by a constant, a fault and a template */
    union {
        struct ir_binding *binding; /* of a local name of the same code, if known */
        struct ir *loop;            /* of again */
        struct function *core;      /* of a direct call: the function of the core called */
    } of;
    struct ir *child;
    union {
        struct {
            struct ir *then;
            struct ir *otherwise; /* NULL when nil */
        } branches;
        struct position name_position; /* of the name of the function of a call */
        uint64_t *live; /* of a loop: the bindings that again may find read in the next turn */
    } more;
    struct ir_list items;
};

/* The names that the code being looked at sees: a frame for each, as the machine has them. */
struct ir_frame {
    struct ir_binding **bindings;
    uint32_t count;
    struct ir_code *code; /* the one that binds them */
};

/* Where a form is, which decides what its instructions do. */
struct where {
    enum place place;
    bool tail;              /* whether its value ends the call, so that a call can take its place */
    struct ir *loop;        /* the loop in whose tail position it is, where again can be */
    uint32_t loop_frames;   /* the frames of names between it and the frame of that loop */
    struct position around; /* of the nearest form around it with a position */
};

struct builder {
    istle_context *context;
    struct ir *made;             /* every node kept, to free them */
    struct ir_binding *bindings; /* every binding kept, to free them */
    struct ir_code *code;        /* the one being looked at */
    struct ir_frame *frames;
    size_t frame_count;
    size_t frame_capacity;
    bool combined;          /* whether the code gets combined instructions (ADR-066), and its names
                               stay on the stack when they can (ADR-078) */
    bool recording;         /* whether the check records the names (ADR-049) */
    struct position latest; /* the last place looked at, where a name that closes is last seen */
};

static struct ir *make(struct builder *builder, enum ir_kind kind, struct position position) {
    struct ir *node = istle_allocate(sizeof *node);
    *node = (struct ir){.kind = (uint8_t)kind, .next_made = builder->made, .position = position};
    builder->made = node;
    return node;
}

static void add(struct ir_list *list, struct ir *item) {
    if (list->count == list->capacity) {
        size_t capacity = list->capacity;
        list->items = core_make_room(list->items, list->count, &capacity, sizeof list->items[0]);
        list->capacity = (uint32_t)capacity;
    }
    list->items[list->count++] = item;
}

static struct ir *constant(struct builder *builder, struct value value, struct position position) {
    struct ir *node = make(builder, IR_CONSTANT, position);
    node->value = core_retain(value);
    return node;
}

/* Faults where the form is, with the message of the fault that a check just made. */
static struct ir *fault(struct builder *builder, struct position position) {
    istle_context *context = builder->context;
    size_t length = strlen(context->fault);
    struct string *message = core_string_new(context, length);
    memcpy(message->bytes, context->fault, length);
    struct ir *node = make(builder, IR_FAULT, position);
    node->value = core_string(message);
    node->flag = context->fault_located;
    core_clear_fault(context);
    core_lint_malformed(context);
    return node;
}

/* --- Names --- */

static void push_frame(struct builder *builder, struct ir_binding **bindings, uint32_t count) {
    if (builder->frame_count == builder->frame_capacity) {
        builder->frames = core_make_room(builder->frames, builder->frame_count,
                                         &builder->frame_capacity, sizeof builder->frames[0]);
    }
    builder->frames[builder->frame_count++] =
        (struct ir_frame){.bindings = bindings, .count = count, .code = builder->code};
}

/* A frame of this many new bindings. */
static void open_frame(struct builder *builder, uint32_t count) {
    struct ir_binding **bindings = count == 0 ? NULL : istle_allocate(count * sizeof *bindings);
    for (uint32_t i = 0; i < count; i++) {
        struct ir_binding *binding = istle_allocate(sizeof *binding);
        *binding = (struct ir_binding){.next_made = builder->bindings,
                                       .id = builder->code->binding_count++};
        builder->bindings = binding;
        bindings[i] = binding;
    }
    push_frame(builder, bindings, count);
}

static void close_frames(struct builder *builder, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        struct ir_frame *frame = &builder->frames[--builder->frame_count];
        for (uint32_t j = 0; builder->recording && j < frame->count; j++) {
            core_record_end(builder->context, frame->bindings[j]->name, builder->latest);
        }
        istle_free(frame->bindings);
    }
}

/* Records the definition of the name of the innermost binding at its slot. */
static void record_binding(struct builder *builder, uint32_t slot, istle_name_kind kind,
                           struct value name, struct position place) {
    const struct ir_frame *frame = &builder->frames[builder->frame_count - 1];
    if (builder->recording && slot < frame->count && frame->bindings != NULL) {
        frame->bindings[slot]->name =
            core_record_definition(builder->context, kind, name, place, core_nil(), core_nil());
    }
}

/* Whether the source writes the form at a place, which a macro did not make. */
static bool is_written(struct position place) {
    return place.source != NULL && place.macro == NULL;
}

/* The names of a loop, a frame each while they are bound, then all in one frame (ADR-032). */
static void join_frames(struct builder *builder, uint32_t count) {
    struct ir_binding **bindings = count == 0 ? NULL : istle_allocate(count * sizeof *bindings);
    for (uint32_t i = 0; i < count; i++) {
        bindings[i] = builder->frames[builder->frame_count - count + i].bindings[0];
    }
    close_frames(builder, count);
    push_frame(builder, bindings, count);
}

static struct ir *local(struct builder *builder, struct value name, struct position position,
                        bool written) {
    struct ir *node = make(builder, IR_LOCAL, position);
    node->depth = name.depth;
    node->slot = name.slot;
    if (name.depth <= builder->frame_count) {
        const struct ir_frame *frame = &builder->frames[builder->frame_count - name.depth];
        size_t outer = builder->frame_count;
        while (outer > 0 && builder->frames[outer - 1].code == builder->code) {
            outer--;
        }
        node->inner_frames = (uint32_t)(builder->frame_count - outer);
        if (name.slot < frame->count) {
            struct ir_binding *binding = frame->bindings[name.slot];
            if (builder->recording) {
                core_lint_read(builder->context, name, binding->name);
            }
            if (builder->recording && written) {
                core_record_use(builder->context, name, position, binding->name);
            }
            if (frame->code == builder->code) {
                node->of.binding = binding;
            } else {
                binding->captured = true;
            }
        }
    }
    return node;
}

/* --- Looking at forms --- */

static struct ir *look(struct builder *builder, const struct node *at, struct where where);

/* A form whose value goes to another one, which goes on after it. */
static struct where inner(struct where where) {
    where.tail = false;
    where.loop = NULL;
    return where;
}

/* Each value but the last is dropped, and faults if an error, unless define gave it a name. */
static struct ir *look_body(struct builder *builder, const struct node *body, struct where where) {
    struct ir *sequence = make(builder, IR_SEQUENCE, where.around);
    for (; body != NULL; body = body->rest) {
        if (body->rest == NULL) {
            add(&sequence->items, look(builder, body, where));
            break;
        }
        struct position position = body->position.source != NULL ? body->position : where.around;
        struct ir *discard = make(builder, IR_DISCARD, position);
        discard->child = look(builder, body, inner(where));
        discard->flag = core_special(body->first) == SPECIAL_DEFINE;
        if (builder->recording) {
            core_lint_dropped(builder->context, body);
        }
        add(&sequence->items, discard);
    }
    return sequence;
}

static void write(struct writer *writer, struct ir *node);
static struct code *code_new(istle_context *context);
static uint32_t emit(struct writer *writer, enum instruction_operation operation, uint32_t a,
                     uint16_t b, uint32_t c, struct position position);
static void free_made(struct builder *builder, struct ir *made, struct ir_binding *bindings);
static void find_last_uses(const struct ir_code *code, struct ir *root);
static void count_memory(struct writer *writer);
static void combine(struct code *code);
static void open_names(struct writer *writer, struct ir_binding **bindings, uint32_t count,
                       uint32_t place);
static void close_names(struct writer *writer, uint32_t first);
static void keep_names_around(const struct builder *builder, struct code *code);

/*
 * Whether the names of a code that was looked at can stay on the stack (ADR-078): only a function
 * made inside it could keep them after they end. The check reads code with frames (ADR-047).
 */
static bool can_stack(const struct builder *builder, const struct code *code) {
    return builder->combined && code->function_count == 0;
}

/*
 * Looks at the body of a function or a macro, whose parameters have been checked, and writes it as
 * a code of its own. Gives its index among the functions of the code around it.
 */
static uint32_t look_function(struct builder *builder, const struct node *operands) {
    struct code *function = code_new(builder->context);
    function->parameters = operands->first.as.list;
    function->body = operands->rest;
    core_retain_object(function->parameters);
    core_retain_object(function->body);
    uint32_t count = 0;
    for (const struct node *node = function->parameters; node != NULL; node = node->rest, count++) {
        function->rest_parameter = core_is_rest_parameter(builder->context, node->first);
    }
    struct ir *made = builder->made;
    struct ir_binding *bindings = builder->bindings;
    struct writer writer = {.context = builder->context, .code = function};
    struct ir_code code = {.writer = &writer};
    struct ir_code *outer = builder->code;
    builder->code = &code;
    keep_names_around(builder, function);
    open_frame(builder, count);
    struct ir_binding **parameters = builder->frames[builder->frame_count - 1].bindings;
    const struct node *parameter = function->parameters;
    for (uint32_t i = 0; i < count; i++, parameter = parameter->rest) {
        struct value name = parameter->first;
        parameters[i]->place = i;
        parameters[i]->symbol =
            name.type == ISTLE_LIST ? name.as.list->rest->first.as.symbol : name.as.symbol;
    }
    open_names(&writer, parameters, count, 0);
    uint32_t slot = 0;
    for (const struct node *node = function->parameters; builder->recording && node != NULL;
         node = node->rest, slot++) {
        const struct node *name = node;
        if (core_is_rest_parameter(builder->context, node->first)) {
            name = node->first.as.list->rest;
        }
        record_binding(builder, slot, ISTLE_NAME_PARAMETER, name->first, name->position);
    }
    struct ir *root =
        look_body(builder, function->body, (struct where){.place = INSIDE_FUNCTION, .tail = true});
    close_frames(builder, 1);
    builder->code = outer;
    find_last_uses(&code, root);
    function->exact_count = function->rest_parameter ? CORE_ANY_COUNT : count;
    function->stacked = can_stack(builder, function);
    if (function->stacked) { /* the arguments are there already */
        writer.depth = count;
        function->stack_size = count;
    }
    write(&writer, root);
    emit(&writer, OPERATION_RETURN, 0, 0, 0, (struct position){0});
    close_names(&writer, 0);
    istle_free(writer.lines);
    count_memory(&writer);
    if (builder->combined) {
        combine(function);
    }
    free_made(builder, made, bindings);

    struct writer *around = outer->writer;
    struct code *code_around = around->code;
    if (code_around->function_count == around->function_capacity) {
        code_around->functions =
            core_make_room(code_around->functions, code_around->function_count,
                           &around->function_capacity, sizeof code_around->functions[0]);
    }
    code_around->functions[code_around->function_count] = function;
    return code_around->function_count++;
}

/* Checks the parameters of a function or a macro as it is made. Gives NULL if they are right. */
static struct ir *check_function(struct builder *builder, const char *form,
                                 const struct node *operands, struct position position) {
    istle_context *context = builder->context;
    if (operands == NULL || operands->first.type != ISTLE_LIST) {
        core_fault(context, "%s: expected a list of parameters", form);
    } else if (core_check_parameters(context, form, operands->first.as.list) == ISTLE_OK) {
        return NULL;
    }
    return fault(builder, position);
}

/* Records the definition of a global name, by its value as written. */
static void record_global(struct builder *builder, const struct node *operands,
                          struct where where) {
    struct value value = core_defined_value(operands)->first;
    enum special_form special = core_special(value);
    istle_name_kind kind = special == SPECIAL_FUNCTION ? ISTLE_NAME_FUNCTION
                           : special == SPECIAL_MACRO  ? ISTLE_NAME_MACRO
                                                       : ISTLE_NAME_VALUE;
    struct value parameters = core_nil();
    if (kind != ISTLE_NAME_VALUE && value.as.list->rest != NULL &&
        value.as.list->rest->first.type == ISTLE_LIST) {
        parameters = value.as.list->rest->first;
    }
    struct position place = operands->position.source != NULL ? operands->position : where.around;
    struct value documentation = core_defined_documentation(builder->context, operands);
    core_record_definition(builder->context, kind, operands->first, place, parameters,
                           documentation);
    core_release(builder->context, documentation);
}

static struct ir *look_define(struct builder *builder, const struct node *operands,
                              struct where where) {
    istle_context *context = builder->context;
    size_t count = core_list_length(operands);
    if (count != 2 && count != 3) {
        core_fault(context, "define: expected a name and a value");
    } else if (where.place != TOP_LEVEL) {
        core_fault(context, "define: only allowed outside function and let");
    } else if (core_check_define(context, operands) == ISTLE_OK) {
        struct ir *define = make(builder, IR_DEFINE, where.around);
        define->value = operands->first;
        const struct node *given = core_defined_value(operands);
        struct value value = given->first;
        struct value documentation = core_defined_documentation(context, operands);
        if (documentation.type == ISTLE_STRING) {
            add(&define->items, constant(builder, documentation, where.around));
            core_release(context, documentation);
        }
        if (builder->recording) {
            record_global(builder, operands, where);
            core_lint_defining(context, operands->first.as.symbol);
        }
        if (core_special(value) == SPECIAL_MACRO) {
            define->flag = true;
            define->child = check_function(builder, "macro", value.as.list->rest, where.around);
            if (define->child == NULL) {
                define->child = make(builder, IR_MACRO, where.around);
                define->child->index = look_function(builder, value.as.list->rest);
            }
        } else {
            define->child = look(builder, given, inner(where));
        }
        if (builder->recording) {
            core_lint_defining(context, NULL);
        }
        return define;
    }
    return fault(builder, where.around);
}

/*
 * Looks at the values of a let or a loop, each followed by a frame for its name. Gives how many
 * frames it opened; after a fault, the last item faults instead of being bound.
 */
static uint32_t look_bindings(struct builder *builder, struct ir *form, const struct node *bindings,
                              struct where where) {
    uint32_t count = 0;
    for (; bindings != NULL; bindings = bindings->rest->rest) {
        if (core_check_name(builder->context, bindings->first) != ISTLE_OK) {
            add(&form->items, fault(builder, where.around));
            form->failed = true;
            return count;
        }
        add(&form->items, look(builder, bindings->rest, inner(where)));
        open_frame(builder, 1);
        form->bound = istle_reallocate(form->bound, (count + 1) * sizeof *form->bound);
        form->bound[count] = builder->frames[builder->frame_count - 1].bindings[0];
        form->bound[count]->symbol = bindings->first.as.symbol;
        struct position place =
            bindings->position.source != NULL ? bindings->position : where.around;
        record_binding(builder, 0, ISTLE_NAME_LOCAL, bindings->first, place);
        /* Taking a pattern apart puts each name and its value at the same place (ADR-044). */
        const struct position *value = &bindings->rest->position;
        if (builder->recording && (value->line != place.line || value->column != place.column)) {
            core_lint_plain(builder->context,
                            builder->frames[builder->frame_count - 1].bindings[0]->name);
        }
        count++;
    }
    return count;
}

static struct ir *look_let(struct builder *builder, const struct node *operands,
                           struct where where) {
    if (!core_has_bindings(operands)) {
        core_fault(builder->context, "let: expected a list of names and values");
        return fault(builder, where.around);
    }
    if (where.place == TOP_LEVEL) {
        where.place = INSIDE_LET;
    }
    struct ir *let = make(builder, IR_LET, where.around);
    let->tail = where.tail;
    uint32_t count = look_bindings(builder, let, operands->first.as.list, where);
    if (!let->failed) {
        struct where body = where;
        body.loop_frames += count;
        let->child = look_body(builder, operands->rest, body);
    }
    close_frames(builder, count);
    return let;
}

/* The names of a loop share one frame in its body, which again replaces (ADR-032). */
static struct ir *look_loop(struct builder *builder, const struct node *operands,
                            struct where where) {
    if (core_check_loop(builder->context, operands) != ISTLE_OK) {
        return fault(builder, where.around);
    }
    if (where.place == TOP_LEVEL) {
        where.place = INSIDE_LET;
    }
    struct ir *loop = make(builder, IR_LOOP, where.around);
    loop->tail = where.tail;
    uint32_t count = look_bindings(builder, loop, operands->first.as.list, where);
    if (loop->failed) {
        close_frames(builder, count);
        return loop;
    }
    loop->index = builder->code->binding_count - count;
    join_frames(builder, count);
    struct where body = where;
    body.loop = loop;
    body.loop_frames = 0;
    loop->child = look_body(builder, operands->rest, body);
    close_frames(builder, 1);
    return loop;
}

/* The loop has checked that again is in tail position and has a value for each name. */
static struct ir *look_again(struct builder *builder, const struct node *operands,
                             struct where where) {
    if (where.loop == NULL) {
        core_fault(builder->context, "again: only allowed in tail position of loop");
        return fault(builder, where.around);
    }
    struct ir *again = make(builder, IR_AGAIN, where.around);
    again->of.loop = where.loop;
    again->index = where.loop_frames + 1;
    for (const struct node *node = operands; node != NULL; node = node->rest) {
        add(&again->items, look(builder, node, inner(where)));
    }
    return again;
}

static struct ir *look_if(struct builder *builder, const struct node *operands,
                          struct where where) {
    size_t count = core_list_length(operands);
    if (count != 2 && count != 3) {
        core_fault(builder->context, "if: expected a condition and one or two expressions");
        return fault(builder, where.around);
    }
    struct ir *node = make(builder, IR_IF, where.around);
    node->tail = where.tail;
    node->child = look(builder, operands, inner(where));
    node->more.branches.then = look(builder, operands->rest, where);
    if (operands->rest->rest != NULL) {
        node->more.branches.otherwise = look(builder, operands->rest->rest, where);
    }
    return node;
}

/* Faults unless a form has a single operand. */
static bool check_single(struct builder *builder, const struct node *operands,
                         const char *message) {
    if (core_list_length(operands) == 1) {
        return true;
    }
    core_fault(builder->context, "%s", message);
    return false;
}

static struct ir *look_template(struct builder *builder, const struct node *operands,
                                struct where where) {
    struct node *gaps;
    if (!check_single(builder, operands, "template: expected one form") ||
        core_template_gaps(builder->context, operands->first, &gaps) != ISTLE_OK) {
        return fault(builder, where.around);
    }
    struct ir *template = make(builder, IR_TEMPLATE, where.around);
    for (const struct node *gap = gaps; gap != NULL; gap = gap->rest) {
        add(&template->items, look(builder, gap, inner(where)));
    }
    core_release_object(builder->context, gaps);
    template->value = core_retain(operands->first);
    if (builder->recording) {
        core_lint_mention(builder->context, operands->first);
    }
    return template;
}

/* The function is checked before the arguments are evaluated. */
static struct ir *look_call(struct builder *builder, const struct node *call, struct where where) {
    struct ir *node = make(builder, IR_CALL, where.around);
    node->tail = where.tail;
    struct value function = call->first;
    node->value = function.type == ISTLE_SYMBOL ? function : core_nil();
    if (function.type == ISTLE_SYMBOL && function.depth == 0) {
        node->more.name_position = call->position.source != NULL ? call->position : where.around;
        if (builder->recording) {
            core_lint_read(builder->context, function, 0);
            core_lint_table(builder->context, call);
        }
        if (builder->recording && is_written(call->position)) {
            core_record_use(builder->context, function, call->position, 0);
        }
        /*
         * A direct call, which checks when it runs that the name still holds the function, but not
         * how many arguments it has: with a wrong count, it is a call like any other, which faults.
         */
        const struct symbol *symbol = function.as.symbol;
        if (symbol->defined && !symbol->macro && symbol->special == NOT_SPECIAL &&
            symbol->global.type == ISTLE_FUNCTION && symbol->global.as.function->core != NULL &&
            core_accepts(symbol->global.as.function, core_list_length(call->rest))) {
            node->flag = true;
            node->of.core = symbol->global.as.function;
        }
    } else {
        node->child = look(builder, call, inner(where));
    }
    for (const struct node *argument = call->rest; argument != NULL; argument = argument->rest) {
        add(&node->items, look(builder, argument, inner(where)));
    }
    return node;
}

static struct ir *look_list(struct builder *builder, const struct node *list, struct where where) {
    istle_context *context = builder->context;
    const struct node *operands = list->rest;
    enum special_form special =
        list->first.type == ISTLE_SYMBOL ? list->first.as.symbol->special : NOT_SPECIAL;
    switch (special) {
    case SPECIAL_DEFINE:
        return look_define(builder, operands, where);
    case SPECIAL_FUNCTION: {
        struct ir *checked = check_function(builder, "function", operands, where.around);
        if (checked != NULL) {
            return checked;
        }
        struct ir *function = make(builder, IR_FUNCTION, where.around);
        function->index = look_function(builder, operands);
        return function;
    }
    case SPECIAL_LET:
        return look_let(builder, operands, where);
    case SPECIAL_LOOP:
        return look_loop(builder, operands, where);
    case SPECIAL_MATCH: /* a wrong one, as expansion takes out the others */
        core_check_match(context, operands);
        break;
    case SPECIAL_AGAIN:
        return look_again(builder, operands, where);
    case SPECIAL_IF:
        if (builder->recording) {
            core_lint_condition(context, list);
        }
        return look_if(builder, operands, where);
    case SPECIAL_DO:
        return look_body(builder, operands, where);
    case SPECIAL_QUOTE:
        if (check_single(builder, operands, "quote: expected one form")) {
            if (builder->recording) {
                core_lint_mention(context, operands->first);
            }
            return constant(builder, operands->first, where.around);
        }
        break;
    case SPECIAL_TRY:
        if (check_single(builder, operands, "try: expected one expression")) {
            if (builder->recording) {
                core_lint_try(context, list, where.around);
            }
            struct ir *try = make(builder, IR_TRY, where.around);
            try->child = look(builder, operands, inner(where));
            try->flag = where.place == INSIDE_FUNCTION;
            return try;
        }
        break;
    case SPECIAL_MACRO:
        core_fault(context, "macro: only allowed as the value of define");
        break;
    case SPECIAL_TEMPLATE:
        return look_template(builder, operands, where);
    case SPECIAL_UNQUOTE:
    case SPECIAL_UNQUOTE_SPLICING:
        core_fault(context, "%s: only allowed inside template", list->first.as.symbol->name);
        break;
    case SPECIAL_USE:
    case SPECIAL_EXPORT:
        core_fault(context, "%s: only allowed at the top level", list->first.as.symbol->name);
        break;
    case SPECIAL_DOCUMENTATION:
        if (core_check_documentation(context, operands) == ISTLE_OK) {
            struct ir *documentation = make(builder, IR_DOCUMENTATION, where.around);
            documentation->value = operands->first;
            if (builder->recording) {
                core_lint_read(context, operands->first, 0);
            }
            if (builder->recording && is_written(operands->position)) {
                core_record_use(context, operands->first, operands->position, 0);
            }
            return documentation;
        }
        break;
    case SPECIAL_SOURCE_PATH:
        core_fault_source_path(context, operands);
        break;
    case NOT_SPECIAL:
        return look_call(builder, list, where);
    }
    return fault(builder, where.around);
}

static struct ir *look(struct builder *builder, const struct node *at, struct where where) {
    if (at->position.source != NULL) {
        where.around = at->position;
        struct position latest = builder->latest;
        if (at->position.line > latest.line ||
            (at->position.line == latest.line && at->position.column > latest.column)) {
            builder->latest = at->position;
        }
    }
    struct value form = at->first;
    if (form.type == ISTLE_SYMBOL && form.depth != 0) {
        return local(builder, form, where.around, is_written(at->position));
    }
    if (form.type == ISTLE_SYMBOL) {
        struct ir *global = make(builder, IR_GLOBAL, where.around);
        global->value = form;
        if (builder->recording) {
            core_lint_read(builder->context, form, 0);
        }
        if (builder->recording && is_written(at->position)) {
            core_record_use(builder->context, form, at->position, 0);
        }
        return global;
    }
    if (form.type == ISTLE_VECTOR) {
        struct ir *vector = make(builder, IR_VECTOR, where.around);
        struct node *items = core_vector_to_list(builder->context, form.as.vector);
        for (const struct node *item = items; item != NULL; item = item->rest) {
            add(&vector->items, look(builder, item, inner(where)));
        }
        core_release_object(builder->context, items);
        return vector;
    }
    if (form.type == ISTLE_LIST && form.as.list != NULL) {
        return look_list(builder, form.as.list, where);
    }
    return constant(builder, form, where.around);
}

/* --- Last uses (ADR-034) --- */

/*
 * Going backwards from the end of a code, a set holds the bindings that something after the current
 * point may still read. A use of a binding that is not in it is the last one, which takes the value
 * out of its frame, so that what it gives finds a single reference. A binding read by a function
 * made in its scope is never taken, as the function may read it later.
 */

struct live_set {
    uint64_t *words;
    size_t count;
};

static bool live_has(const struct live_set *set, uint32_t id) {
    return (set->words[id / 64] >> (id % 64) & 1u) != 0;
}

static void live_add(struct live_set *set, uint32_t id) {
    set->words[id / 64] |= (uint64_t)1 << (id % 64);
}

static uint64_t *live_copy(const struct live_set *set) {
    uint64_t *words = istle_allocate(set->count * sizeof *words);
    memcpy(words, set->words, set->count * sizeof *words);
    return words;
}

/* Adds the bindings read in a node from before the binding with this id. */
static void add_reads_before(struct live_set *set, const struct ir *node, uint32_t first) {
    if (node == NULL) {
        return;
    }
    if (node->kind == IR_LOCAL) {
        if (node->of.binding != NULL && node->of.binding->id < first) {
            live_add(set, node->of.binding->id);
        }
        return;
    }
    add_reads_before(set, node->child, first);
    if (node->kind == IR_IF) {
        add_reads_before(set, node->more.branches.then, first);
        add_reads_before(set, node->more.branches.otherwise, first);
    }
    for (uint32_t i = 0; i < node->items.count; i++) {
        add_reads_before(set, node->items.items[i], first);
    }
}

static void mark(struct live_set *live, struct ir *node);

static void mark_items(struct live_set *live, const struct ir_list *items) {
    for (uint32_t i = items->count; i > 0; i--) {
        mark(live, items->items[i - 1]);
    }
}

/*
 * The body of a loop runs again after each again, which therefore finds the bindings from before
 * the loop that its body reads, as well as those read after the loop. Before the body, the joining
 * of the frames of the names reads them all.
 */
static void mark_loop(struct live_set *live, struct ir *loop) {
    if (!loop->failed) {
        struct live_set again = {.words = live_copy(live), .count = live->count};
        uint32_t first = loop->index;
        add_reads_before(&again, loop->child, first);
        loop->more.live = again.words;
        mark(live, loop->child);
        loop->more.live = NULL;
        istle_free(again.words);
        for (uint32_t i = 0; i < loop->items.count; i++) {
            live_add(live, first + i);
        }
    }
    mark_items(live, &loop->items);
}

/* Takes what is read after a node, and leaves what is read from its start. */
static void mark(struct live_set *live, struct ir *node) {
    switch ((enum ir_kind)node->kind) {
    case IR_LOCAL: {
        struct ir_binding *binding = node->of.binding;
        if (binding != NULL && !binding->captured) {
            node->move = !live_has(live, binding->id);
            live_add(live, binding->id);
        }
        return;
    }
    case IR_SEQUENCE:
    case IR_VECTOR:
    case IR_TEMPLATE:
        mark_items(live, &node->items);
        return;
    case IR_DISCARD:
    case IR_TRY:
    case IR_DEFINE:
        mark(live, node->child);
        return;
    case IR_CALL:
        mark_items(live, &node->items);
        if (node->child != NULL) {
            mark(live, node->child);
        }
        return;
    case IR_IF: {
        uint64_t *after = live_copy(live);
        mark(live, node->more.branches.then);
        uint64_t *then = live->words;
        live->words = after;
        if (node->more.branches.otherwise != NULL) {
            mark(live, node->more.branches.otherwise);
        }
        for (size_t i = 0; i < live->count; i++) {
            live->words[i] |= then[i];
        }
        istle_free(then);
        mark(live, node->child);
        return;
    }
    case IR_LET:
        if (!node->failed) {
            mark(live, node->child);
        }
        mark_items(live, &node->items);
        return;
    case IR_LOOP:
        mark_loop(live, node);
        return;
    case IR_AGAIN:
        memcpy(live->words, node->of.loop->more.live, live->count * sizeof live->words[0]);
        mark_items(live, &node->items);
        return;
    case IR_CONSTANT:
    case IR_GLOBAL:
    case IR_DOCUMENTATION:
    case IR_FAULT:
    case IR_MACRO:
    case IR_FUNCTION:
        return;
    }
}

static void find_last_uses(const struct ir_code *code, struct ir *root) {
    if (code->binding_count == 0) {
        return;
    }
    struct live_set live = {.count = (code->binding_count + 63) / 64};
    live.words = istle_allocate(live.count * sizeof live.words[0]);
    memset(live.words, 0, live.count * sizeof live.words[0]);
    mark(&live, root);
    istle_free(live.words);
}

/* --- Writing --- */

static struct code *code_new(istle_context *context) {
    struct code *code = istle_allocate(sizeof *code);
    *code = (struct code){.object = core_object(context, OBJECT_CODE)};
    if (context->debug != NULL) {
        code->names = istle_allocate(sizeof *code->names);
        *code->names = (struct code_names){0};
    }
    return code;
}

/* How many values an instruction leaves on the stack, less those it takes. */
static int64_t effect(enum instruction_operation operation, uint32_t a, uint16_t b, uint32_t c) {
    switch (operation) {
    case OPERATION_CONSTANT:
    case OPERATION_LOCAL:
    case OPERATION_MOVE:
    case OPERATION_STACK_LOCAL:
    case OPERATION_STACK_MOVE:
    case OPERATION_GLOBAL:
    case OPERATION_CALLEE:
    case OPERATION_CORE_CALLEE:
    case OPERATION_FUNCTION:
    case OPERATION_MACRO:
    case OPERATION_DOCUMENTATION:
    case OPERATION_FAULT: /* in place of the value of the form */
        return 1;
    case OPERATION_CALL:
    case OPERATION_TAIL_CALL:
    case OPERATION_CORE_CALL:
        return -(int64_t)a;
    case OPERATION_RETURN:
    case OPERATION_JUMP_IF_FALSE:
    case OPERATION_DISCARD:
    case OPERATION_BIND:
        return -1;
    case OPERATION_STACK_UNSCOPE:
        return -(int64_t)a;
    case OPERATION_STACK_AGAIN:
    case OPERATION_AGAIN: /* in place of the value of the form */
        return 1 - (int64_t)b;
    case OPERATION_VECTOR:
        return 1 - (int64_t)a;
    case OPERATION_FILL:
        return 1 - (int64_t)c;
    case OPERATION_POSITION:
    case OPERATION_CHECK_CALL:
    case OPERATION_JUMP:
    case OPERATION_UNSCOPE:
    case OPERATION_JOIN:
    case OPERATION_DEFINE_START:
    case OPERATION_DEFINE:
    case OPERATION_DOCUMENT:
    case OPERATION_TRY:
    case OPERATION_CALCULATE: /* combined instructions only take the place of others, later */
    case OPERATION_CALCULATE_LAST:
    case OPERATION_CALCULATE_KEPT:
        break;
    }
    return 0;
}

static uint32_t emit(struct writer *writer, enum instruction_operation operation, uint32_t a,
                     uint16_t b, uint32_t c, struct position position) {
    struct code *code = writer->code;
    if (code->count == writer->instruction_capacity) {
        size_t capacity = writer->instruction_capacity;
        code->instructions = core_make_room(code->instructions, code->count, &capacity,
                                            sizeof code->instructions[0]);
        code->positions = core_make_room(code->positions, code->count,
                                         &writer->instruction_capacity, sizeof code->positions[0]);
    }
    code->instructions[code->count] =
        (struct instruction){.operation = (uint8_t)operation, .a = a, .b = b, .c = c};
    code->positions[code->count] = position;
    writer->depth += effect(operation, a, b, c);
    if (writer->depth > (int64_t)code->stack_size) {
        code->stack_size = (uint32_t)writer->depth;
    }
    return code->count++;
}

/* Counts the memory of the code, whose arrays no longer grow. */
static void count_memory(struct writer *writer) {
    struct code *code = writer->code;
    code->memory =
        sizeof *code +
        writer->instruction_capacity * (sizeof code->instructions[0] + sizeof code->positions[0]) +
        writer->constant_capacity * sizeof code->constants[0] +
        writer->function_capacity * sizeof(struct code *);
    core_count_memory(writer->context, code->memory);
}

/* Makes a jump that was written before go to the next instruction. */
static void land(struct writer *writer, uint32_t jump) {
    writer->code->instructions[jump].a = writer->code->count;
}

/* Takes over the value. */
static uint32_t add_constant(struct writer *writer, struct value value) {
    struct code *code = writer->code;
    if (code->constant_count == writer->constant_capacity) {
        code->constants = core_make_room(code->constants, code->constant_count,
                                         &writer->constant_capacity, sizeof code->constants[0]);
    }
    code->constants[code->constant_count] = value;
    return code->constant_count++;
}

/* A symbol, which is not counted. */
static uint32_t add_symbol(struct writer *writer, struct value name) {
    name.depth = 0;
    name.slot = 0;
    return add_constant(writer, name);
}

/* Gives the value of a node to the code, which keeps it. */
static uint32_t take_constant(struct writer *writer, struct ir *node) {
    uint32_t index = add_constant(writer, node->value);
    node->value = core_nil();
    return index;
}

/* --- For the debugger (ADR-089) --- */

static bool is_debugged(const struct writer *writer) { return writer->context->debug != NULL; }

/* The names of these bindings are there from the next instruction on. */
static void open_names(struct writer *writer, struct ir_binding **bindings, uint32_t count,
                       uint32_t place) {
    if (!is_debugged(writer)) {
        return;
    }
    struct code_names *names = writer->code->names;
    names->scopes = core_make_room(names->scopes, names->scope_count, &writer->scope_capacity,
                                   sizeof names->scopes[0]);
    struct name_scope *scope = &names->scopes[names->scope_count++];
    *scope = (struct name_scope){.from = writer->code->count,
                                 .to = UINT32_MAX,
                                 .place = place,
                                 .count = count,
                                 .names = istle_allocate((count + 1) * sizeof scope->names[0])};
    for (uint32_t i = 0; i < count; i++) {
        scope->names[i] = bindings[i]->symbol;
    }
}

/* Those opened since the first are gone from the next instruction on. */
static void close_names(struct writer *writer, uint32_t first) {
    struct code_names *names = writer->code->names;
    for (uint32_t i = first; names != NULL && i < names->scope_count; i++) {
        if (names->scopes[i].to == UINT32_MAX) {
            names->scopes[i].to = writer->code->count;
        }
    }
}

static uint32_t count_names(const struct writer *writer) {
    return is_debugged(writer) ? writer->code->names->scope_count : 0;
}

/* The frames that a function made here keeps, the innermost first. */
static void keep_names_around(const struct builder *builder, struct code *code) {
    if (code->names == NULL || builder->frame_count == 0) {
        return;
    }
    struct code_names *names = code->names;
    names->around = istle_allocate(builder->frame_count * sizeof names->around[0]);
    for (size_t i = builder->frame_count; i > 0; i--) {
        const struct ir_frame *frame = &builder->frames[i - 1];
        struct name_scope *scope = &names->around[names->around_count++];
        *scope = (struct name_scope){
            .count = frame->count,
            .names = istle_allocate((frame->count + 1) * sizeof scope->names[0])};
        for (uint32_t j = 0; j < frame->count; j++) {
            scope->names[j] = frame->bindings[j]->symbol;
        }
    }
}

static bool has_line(const struct writer *writer, struct position position) {
    for (size_t i = writer->line_count; i > 0; i--) {
        const struct position *line = &writer->lines[i - 1];
        if (line->line == position.line && line->source == position.source) {
            return true;
        }
    }
    return false;
}

static void add_line(struct writer *writer, struct position position) {
    writer->lines = core_make_room(writer->lines, writer->line_count, &writer->line_capacity,
                                   sizeof writer->lines[0]);
    writer->lines[writer->line_count++] = position;
}

/* Marks where a line starts to run: at the first of its forms that is more than an argument. */
static void start_line(struct writer *writer, const struct ir *node) {
    bool quiet = writer->quiet;
    writer->quiet = false;
    if (quiet || !is_debugged(writer) || node->position.source == NULL ||
        has_line(writer, node->position)) {
        return;
    }
    add_line(writer, node->position);
    emit(writer, OPERATION_POSITION, 0, true, 0, node->position);
}

/* Marks the start of each turn of a loop, which the first one skips if its line has started. */
static void start_turns(struct writer *writer, struct ir *loop) {
    struct position position = loop->position;
    const struct ir_list *body = &loop->child->items;
    if (body->count > 0 && body->items[0]->position.source != NULL) {
        position = body->items[0]->position;
    }
    loop->index = writer->code->count;
    if (!is_debugged(writer) || position.source == NULL) {
        return;
    }
    if (!has_line(writer, position)) {
        add_line(writer, position);
        emit(writer, OPERATION_POSITION, 0, true, 0, position);
        return;
    }
    uint32_t first = emit(writer, OPERATION_JUMP, 0, 0, 0, position);
    loop->index = writer->code->count;
    emit(writer, OPERATION_POSITION, 0, true, 0, position);
    land(writer, first);
}

/* --- Expressions --- */

/* Gives how many names were bound; after a fault, the last item is not. */
static uint32_t write_bindings(struct writer *writer, struct ir *form) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < form->items.count; i++) {
        write(writer, form->items.items[i]);
        if (form->failed && i == form->items.count - 1) {
            break;
        }
        if (writer->code->stacked) { /* the value stays where it is */
            form->bound[i]->place = (uint32_t)writer->depth - 1;
        } else {
            emit(writer, OPERATION_BIND, 0, 0, 0, form->position);
        }
        open_names(writer, &form->bound[i], 1, form->bound[i]->place);
        count++;
    }
    return count;
}

static void write_items(struct writer *writer, const struct ir_list *items) {
    for (uint32_t i = 0; i < items->count; i++) {
        write(writer, items->items[i]);
    }
}

static void write_arguments(struct writer *writer, const struct ir_list *items) {
    for (uint32_t i = 0; i < items->count; i++) {
        uint8_t kind = items->items[i]->kind;
        writer->quiet = kind == IR_CONSTANT || kind == IR_LOCAL || kind == IR_GLOBAL;
        write(writer, items->items[i]);
    }
}

static void write_call(struct writer *writer, struct ir *call) {
    uint32_t count = call->items.count;
    if (call->flag) {
        uint32_t name = add_symbol(writer, call->value);
        uint32_t core = add_constant(writer, core_retain(core_function(call->of.core)));
        emit(writer, OPERATION_CORE_CALLEE, name, 0, count, call->position);
        emit(writer, OPERATION_POSITION, 0, 0, 0, call->more.name_position);
        write_arguments(writer, &call->items);
        emit(writer, OPERATION_CORE_CALL, count, call->tail, core, call->position);
        return;
    }
    if (call->child == NULL) {
        emit(writer, OPERATION_CALLEE, add_symbol(writer, call->value), 0, count, call->position);
        emit(writer, OPERATION_POSITION, 0, 0, 0, call->more.name_position);
    } else {
        write(writer, call->child);
        uint32_t name =
            call->value.type == ISTLE_SYMBOL ? add_symbol(writer, call->value) : CORE_NO_NAME;
        emit(writer, OPERATION_CHECK_CALL, name, 0, count, call->position);
    }
    write_arguments(writer, &call->items);
    emit(writer, call->tail ? OPERATION_TAIL_CALL : OPERATION_CALL, count, 0, 0, call->position);
}

static void write_if(struct writer *writer, struct ir *node) {
    write(writer, node->child);
    uint32_t otherwise = emit(writer, OPERATION_JUMP_IF_FALSE, 0, 0, 0, node->position);
    int64_t depth = writer->depth; /* where each branch starts */
    size_t line_count = writer->line_count;
    write(writer, node->more.branches.then);
    /* In tail position, nothing comes after the if but the end of the call. */
    uint32_t end =
        emit(writer, node->tail ? OPERATION_RETURN : OPERATION_JUMP, 0, 0, 0, node->position);
    land(writer, otherwise);
    writer->depth = depth;
    /* The lines that started in one branch did not in the other one. */
    size_t then_count = writer->line_count - line_count;
    struct position *then_lines = NULL;
    if (then_count > 0) {
        then_lines = istle_allocate(then_count * sizeof *then_lines);
        memcpy(then_lines, writer->lines + line_count, then_count * sizeof *then_lines);
        writer->line_count = line_count;
    }
    if (node->more.branches.otherwise != NULL) {
        write(writer, node->more.branches.otherwise);
    } else {
        emit(writer, OPERATION_CONSTANT, add_constant(writer, core_nil()), 0, 0, node->position);
    }
    if (!node->tail) {
        land(writer, end);
    }
    for (size_t i = 0; i < then_count; i++) {
        add_line(writer, then_lines[i]);
    }
    istle_free(then_lines);
}

static void write_define(struct writer *writer, struct ir *node) {
    uint32_t name = add_symbol(writer, node->value);
    emit(writer, OPERATION_DEFINE_START, name, 0, 0, node->position);
    if (node->child->kind == IR_MACRO) {
        emit(writer, OPERATION_MACRO, name, 0, node->child->index, node->position);
    } else {
        write(writer, node->child);
        if (node->flag) { /* the child faults */
            return;
        }
        emit(writer, OPERATION_DEFINE, name, 0, 0, node->position);
    }
    if (node->items.count > 0) {
        uint32_t documentation = take_constant(writer, node->items.items[0]);
        emit(writer, OPERATION_DOCUMENT, name, 0, documentation, node->position);
    }
}

/* A let or a loop: its names, then its body, then leaving them if the call goes on. */
static void write_scope(struct writer *writer, struct ir *node) {
    bool stacked = writer->code->stacked;
    int64_t depth = writer->depth;
    node->place = (uint32_t)depth;
    uint32_t first_names = count_names(writer);
    uint32_t count = write_bindings(writer, node);
    if (!node->failed) {
        if (node->kind == IR_LOOP) {
            if (!stacked) {
                emit(writer, OPERATION_JOIN, count, 0, 0, node->position);
                close_names(writer, first_names);
                open_names(writer, node->bound, count, 0);
                count = 1;
            }
            start_turns(writer, node);
        }
        write(writer, node->child);
        if (!node->tail && count > 0) {
            emit(writer, stacked ? OPERATION_STACK_UNSCOPE : OPERATION_UNSCOPE, count, 0, 0,
                 node->position);
        }
    }
    close_names(writer, first_names);
    /* One that faults leaves its names, but the code after the if around it counts without them. */
    writer->depth = depth + 1;
}

static void write(struct writer *writer, struct ir *node) {
    start_line(writer, node);
    switch ((enum ir_kind)node->kind) {
    case IR_CONSTANT:
        emit(writer, OPERATION_CONSTANT, take_constant(writer, node), 0, 0, node->position);
        return;
    case IR_LOCAL:
        if (writer->code->stacked && node->of.binding != NULL) {
            emit(writer, node->move ? OPERATION_STACK_MOVE : OPERATION_STACK_LOCAL,
                 node->of.binding->place, 0, 0, node->position);
            return;
        }
        if (writer->code->stacked) { /* a name from around the function, which has no frames */
            node->depth = (uint16_t)(node->depth - node->inner_frames);
        }
        emit(writer, node->move ? OPERATION_MOVE : OPERATION_LOCAL, node->depth, node->slot, 0,
             node->position);
        return;
    case IR_GLOBAL:
        emit(writer, OPERATION_GLOBAL, add_symbol(writer, node->value), 0, 0, node->position);
        return;
    case IR_DOCUMENTATION:
        emit(writer, OPERATION_DOCUMENTATION, add_symbol(writer, node->value), 0, 0,
             node->position);
        return;
    case IR_FAULT:
        emit(writer, OPERATION_FAULT, take_constant(writer, node), node->flag, 0, node->position);
        return;
    case IR_SEQUENCE:
        if (node->items.count == 0) {
            emit(writer, OPERATION_CONSTANT, add_constant(writer, core_nil()), 0, 0,
                 node->position);
        }
        write_items(writer, &node->items);
        return;
    case IR_DISCARD:
        write(writer, node->child);
        emit(writer, OPERATION_DISCARD, 0, node->flag, 0, node->position);
        return;
    case IR_DEFINE:
        write_define(writer, node);
        return;
    case IR_MACRO: /* written by its define */
        return;
    case IR_FUNCTION:
        emit(writer, OPERATION_FUNCTION, node->index, 0, 0, node->position);
        return;
    case IR_LET:
    case IR_LOOP:
        write_scope(writer, node);
        return;
    case IR_AGAIN:
        write_arguments(writer, &node->items);
        if (writer->code->stacked) {
            emit(writer, OPERATION_STACK_AGAIN, node->of.loop->index, (uint16_t)node->items.count,
                 node->of.loop->place, node->position);
            return;
        }
        emit(writer, OPERATION_AGAIN, node->of.loop->index, (uint16_t)node->items.count,
             node->index, node->position);
        return;
    case IR_IF:
        write_if(writer, node);
        return;
    case IR_TRY:
        write(writer, node->child);
        emit(writer, OPERATION_TRY, 0, node->flag, 0, node->position);
        return;
    case IR_TEMPLATE: {
        write_arguments(writer, &node->items);
        uint32_t count = node->items.count;
        emit(writer, OPERATION_FILL, take_constant(writer, node), 0, count, node->position);
        return;
    }
    case IR_VECTOR:
        write_arguments(writer, &node->items);
        emit(writer, OPERATION_VECTOR, node->items.count, 0, 0, node->position);
        return;
    case IR_CALL:
        write_call(writer, node);
        return;
    }
}

/* --- Combining (ADR-066) --- */

/*
 * A pass over the finished instructions finds the calls that the machine can calculate by itself,
 * and changes the operation of the first instruction of each sequence. The others stay where they
 * were, so jumps, positions and pauses find them as before, and the machine goes through them when
 * the sequence is not the usual case.
 */

/* Whether an argument only copies a value, which runs nothing. A global name may also fault. */
static bool is_simple(const struct instruction *instruction) {
    return instruction->operation == OPERATION_CONSTANT ||
           instruction->operation == OPERATION_LOCAL || instruction->operation == OPERATION_MOVE ||
           instruction->operation == OPERATION_STACK_LOCAL ||
           instruction->operation == OPERATION_STACK_MOVE ||
           instruction->operation == OPERATION_GLOBAL;
}

static void combine(struct code *code) {
    for (uint32_t i = 0; i < code->count; i++) {
        struct instruction *call = &code->instructions[i];
        if (call->operation != OPERATION_CORE_CALL || call->a != 2) {
            continue;
        }
        enum calculation calculation =
            core_calculation_of(code->constants[call->c].as.function->core);
        if (calculation == NO_CALCULATION) {
            continue;
        }
        /* Before a call of two arguments, there are its callee, a position and the arguments. */
        struct instruction *last = call - 1;
        struct instruction *callee = call - 4;
        if (callee->operation == OPERATION_CORE_CALLEE && callee->a + 1 == call->c &&
            is_simple(last - 1) && is_simple(last)) {
            callee->operation = OPERATION_CALCULATE;
            callee->b = (uint16_t)calculation;
        } else if (is_simple(last) && last->operation != OPERATION_GLOBAL) {
            last->c = last->operation | (uint32_t)calculation << 8;
            last->operation = OPERATION_CALCULATE_LAST;
        } else {
            call->operation = OPERATION_CALCULATE_KEPT;
            call->b |= (uint16_t)(calculation << 1);
        }
    }
}

/* --- Compiling --- */

/* Frees the nodes and bindings made since these were the last ones. */
static void free_made(struct builder *builder, struct ir *made, struct ir_binding *bindings) {
    while (builder->made != made) {
        struct ir *node = builder->made;
        builder->made = node->next_made;
        if (node->kind == IR_CONSTANT || node->kind == IR_FAULT || node->kind == IR_TEMPLATE) {
            core_release(builder->context, node->value);
        }
        istle_free(node->items.items);
        istle_free(node->bound);
        istle_free(node);
    }
    while (builder->bindings != bindings) {
        struct ir_binding *binding = builder->bindings;
        builder->bindings = binding->next_made;
        istle_free(binding);
    }
}

struct code *core_compile(istle_context *context, const struct node *at, bool combined) {
    struct code *code = code_new(context);
    struct writer writer = {.context = context, .code = code};
    struct ir_code top = {.writer = &writer};
    struct builder builder = {.context = context,
                              .code = &top,
                              .combined = combined,
                              .recording = core_recorded_names(context) != NULL};
    struct ir *root = look(&builder, at, (struct where){.place = TOP_LEVEL, .tail = true});
    find_last_uses(&top, root);
    code->stacked = can_stack(&builder, code);
    write(&writer, root);
    emit(&writer, OPERATION_RETURN, 0, 0, 0, (struct position){0});
    close_names(&writer, 0);
    istle_free(writer.lines);
    count_memory(&writer);
    if (combined) {
        combine(code);
    }
    free_made(&builder, NULL, NULL);
    istle_free(builder.frames);
    return code;
}
