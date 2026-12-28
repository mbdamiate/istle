#ifndef ISTLE_INTERNAL_H
#define ISTLE_INTERNAL_H

/* Shared by the files of the core. Libraries never include this header. */

#include "istle_values.h"

#include <stdatomic.h>

/* The first two limits keep recursion within an 8 MiB C stack, sanitized builds included. */
#define CORE_MAX_READ_DEPTH 1000
#define CORE_MAX_NESTING 5000     /* of macro expansions, templates and fibers run from C */
#define CORE_DEFAULT_CALLS 100000 /* nested in a fiber, whose stack is not the one of C */
#define CORE_MAX_TRACED_CALLS 20  /* in the message of a fault; a longer list keeps its ends */

/* --- Values --- */

enum object_kind {
    OBJECT_STRING,
    OBJECT_NODE,
    OBJECT_VECTOR,
    OBJECT_VECTOR_NODE,
    OBJECT_TABLE,
    OBJECT_TABLE_NODE,
    OBJECT_FRAME,
    OBJECT_FUNCTION,
    OBJECT_RESOURCE,
    OBJECT_FIBER,
    OBJECT_CELL,
    OBJECT_CHANNEL,
    OBJECT_CODE
};

enum { OBJECT_KIND_COUNT = OBJECT_CODE + 1 };

#define CORE_MAX_SLOTS 65535 /* names that one form binds */

/*
 * Bytes that buffers built one piece at a time share. Each buffer sees only its own length, and the
 * bytes after the last one written can only be claimed by the buffer that ends there, so no value
 * ever sees its bytes change. The storage never moves while a buffer refers to it.
 */
struct buffer_storage {
    size_t references; /* of buffers */
    size_t used;
    size_t capacity;
    char bytes[];
};

enum special_form {
    NOT_SPECIAL,
    SPECIAL_DEFINE,
    SPECIAL_FUNCTION,
    SPECIAL_LET,
    SPECIAL_LOOP,
    SPECIAL_MATCH,
    SPECIAL_AGAIN,
    SPECIAL_IF,
    SPECIAL_DO,
    SPECIAL_TRY,
    SPECIAL_QUOTE,
    SPECIAL_MACRO,
    SPECIAL_TEMPLATE,
    SPECIAL_UNQUOTE,
    SPECIAL_UNQUOTE_SPLICING,
    SPECIAL_USE,
    SPECIAL_EXPORT,
    SPECIAL_DOCUMENTATION,
    SPECIAL_SOURCE_PATH
};

/* Unique per name within a context, so symbols are compared by address. */
struct symbol {
    struct symbol *next; /* in the same bucket */
    uint32_t hash;
    enum special_form special;
    bool defined;
    bool macro;                  /* defined as one, so the global is its function and not a value */
    bool shared;                 /* defined by the core, a library or the owner: modules see it */
    bool known;                  /* given by a define that istle_check did not evaluate (ADR-047) */
    bool prefixed;               /* with the name of its library first, which files have to use */
    uint8_t definitions;         /* the define forms that istle_check saw for it, up to two */
    uint16_t library;            /* the number of the one that shared it last, or 0 if none did */
    struct later *later;         /* what gives it a value at its first use (ADR-062); or NULL */
    struct value global;         /* meaningful when defined */
    const struct module *module; /* the one whose private name it is, if any */
    struct string *documentation; /* of the global or the special form (ADR-050); or NULL */
    size_t length;
    char name[]; /* followed by a null byte */
};

struct position {
    const struct symbol *source; /* NULL when the node does not come from source text */
    const struct symbol *macro;  /* when it made the node, and the position is that of its call */
    uint32_t line;
    uint32_t column;
};

/* A list is its first node. The position is that of the element, not of the list. */
struct node {
    struct object object;
    struct value first;
    struct node *rest;
    struct position position;
};

/* A slot of a leaf is an item; any other is a child. */
union vector_slot {
    struct value item;
    struct vector_node *child;
};

struct vector_node {
    struct object object;
    bool leaf;
    uint32_t count;
    union vector_slot slots[];
};

/* The items start at an offset in the tree, as rest leaves out the first without copying. */
struct vector {
    struct object object;
    size_t offset;
    size_t length;
    uint32_t shift;             /* of a position, to get the slot in the root */
    struct vector_node *root;   /* NULL before the first item */
    struct position *positions; /* of each item; NULL when they do not come from source text */
};

/* What makes the hashes of a context its own. */
struct hash_seed {
    uint64_t first;
    uint64_t second;
};

struct table {
    struct object object;
    size_t length;
    struct table_node *root; /* NULL before the first pair */
    uint32_t hash;           /* meaningful when hashed */
    bool hashed;
};

/* One local name. Frames are chained from the innermost name outwards. */
/* The values of the names of a call, of one turn of a loop, or of one name of a let (ADR-032). */
struct frame {
    struct object object;
    struct frame *parent;
    size_t count;
    struct value slots[]; /* nil until bound */
};

/* The same as core_check_type, for the functions of the core that work on values. */
istle_status core_check_value_type(istle_context *context, const char *name, struct value value,
                                   istle_type type);

struct function {
    struct object object;
    istle_function *native; /* of a library, or of the core through the library API */
    core_native *core;      /* on values, of the core or of a library that works on them (ADR-083);
                               both are NULL for a function in Istle */
    struct node *parameters;
    struct node *body;
    struct frame *scope;
    union {
        size_t parameter_count;           /* in Istle: the slots of the frame of a call */
        const istle_arguments *arguments; /* in C: how many it takes; NULL if it checks that */
    };
    bool rest_parameter;       /* whether the last parameter takes the other arguments */
    const struct symbol *name; /* the first that define gave it, for messages of faults; or NULL */
    struct code *code;         /* of a function in Istle run by the machine (ADR-033); or NULL */
};

struct resource {
    struct object object;
    const istle_resource_type *type;
    void *data;
    bool closed;    /* only streams close */
    size_t waiting; /* fibers that wait for it to be ready */
};

/*
 * Links every cell and channel of a context, so that destroying it can empty them and break the
 * cycles that reference counting cannot.
 */
struct state_link {
    struct object *owner;
    struct state_link *next;
    struct state_link **link; /* the pointer to this one, in the context or in the previous one */
};

/* A value that can be replaced (ADR-025). */
struct cell {
    struct object object;
    struct state_link in_context;
    struct value value;
    struct position made; /* where the program called cell, for core/statistics.c (ADR-088) */
};

/* --- Bytecode (ADR-033) --- */

/*
 * What an instruction does, with its operands a, b and c. "The value" is the one on top of the
 * stack, and a constant or a function is found by its index in those of the code.
 */
enum instruction_operation {
    OPERATION_CONSTANT,      /* gives constant a */
    OPERATION_LOCAL,         /* gives the local name a frames out, plus one, in slot b */
    OPERATION_MOVE,          /* the same, at its last use: takes it out of the frame, leaving nil */
    OPERATION_GLOBAL,        /* gives the global name, the symbol in constant a */
    OPERATION_CALLEE,        /* the same for the function of a call of c arguments, checked */
    OPERATION_POSITION,      /* never runs: holds the position of the name of the one before */
    OPERATION_CHECK_CALL,    /* checks the value as the function of a call of c arguments, named
                                by the symbol in constant a, unless a is CORE_NO_NAME */
    OPERATION_CALL,          /* calls the function below a arguments */
    OPERATION_TAIL_CALL,     /* the same, in place of the current call (ADR-012) */
    OPERATION_CORE_CALLEE,   /* as callee, but if the symbol in constant a still holds the function
                                of the core in constant a + 1, gives nil, unchecked (ADR-034) */
    OPERATION_CORE_CALL,     /* calls that function directly below a arguments if nil is there, or
                                else as call; the same as a tail call if bit 0 of b */
    OPERATION_RETURN,        /* ends the current call with the value */
    OPERATION_JUMP,          /* goes on at instruction a */
    OPERATION_JUMP_IF_FALSE, /* takes the value, and goes on at a if it is false or nil */
    OPERATION_DISCARD,       /* takes the value, which faults if an error, unless b says define */
    OPERATION_BIND,          /* takes the value into a frame of its own, for a name of a let */
    OPERATION_UNSCOPE,       /* leaves a frames of names */
    OPERATION_JOIN,          /* puts the last a names, a frame each, into one frame of a loop */
    OPERATION_AGAIN,    /* takes b values into a new frame of the loop c frames out; goes to a */
    OPERATION_VECTOR,   /* takes a values into a vector */
    OPERATION_FILL,     /* takes c values into the gaps of the template in constant a */
    OPERATION_FUNCTION, /* gives a function of functions[a] */
    OPERATION_MACRO,    /* defines the symbol in constant a as the macro of functions[c] */
    OPERATION_DEFINE_START,  /* checks that the symbol in constant a can be defined here */
    OPERATION_DEFINE,        /* defines the symbol in constant a as the value, which it keeps */
    OPERATION_DOCUMENT,      /* gives the symbol in constant a the documentation in constant c */
    OPERATION_DOCUMENTATION, /* gives the documentation of the symbol in constant a, or nil */
    OPERATION_TRY,           /* with an error, leaves the function if b, or else faults */
    OPERATION_FAULT,         /* faults with the message in constant a, located already if b */

    /* In code with its names on the stack (ADR-078), where a slot is a place after the function. */
    OPERATION_STACK_LOCAL,   /* gives the local name in slot a */
    OPERATION_STACK_MOVE,    /* the same, at its last use: takes it out, leaving nil */
    OPERATION_STACK_UNSCOPE, /* drops the a names below the value */
    OPERATION_STACK_AGAIN,   /* takes b values into the slots of the loop from c on; goes to a */

    /*
     * Combined instructions (ADR-066). Each takes the place of the first of a sequence, whose
     * others stay after it, and does the work of all, or else what the first one did.
     */
    OPERATION_CALCULATE,      /* a core callee, two simple arguments and a core call; does
                                 calculation b */
    OPERATION_CALCULATE_LAST, /* the last argument, a simple one, and a core call; c has its
                                 operation and, from bit 8, the calculation */
    OPERATION_CALCULATE_KEPT  /* a core call with both arguments on the stack; b has the calculation
                                 from bit 1 */
};

/* What the machine calculates by itself, as the function of the core with that name does. */
enum calculation {
    NO_CALCULATION,
    CALCULATION_ADD,
    CALCULATION_SUBTRACT,
    CALCULATION_MULTIPLY,
    CALCULATION_DIVIDE,
    CALCULATION_REMAINDER,
    CALCULATION_LESS,
    CALCULATION_EQUAL
};

#define CORE_NO_NAME UINT32_MAX
#define CORE_ANY_COUNT UINT32_MAX

struct instruction {
    uint8_t operation;
    uint16_t b;
    uint32_t a;
    uint32_t c;
};

/* Names of the same frame, or next to each other on the stack, for the debugger (ADR-089). */
struct name_scope {
    uint32_t from; /* the instructions that see them, up to the one before to */
    uint32_t to;
    uint32_t place; /* the slot of the first one, in code with its names on the stack */
    uint32_t count;
    const struct symbol **names;
};

/* What only code compiled for the debugger has. */
struct code_names {
    struct name_scope *scopes; /* from the outermost one inwards */
    uint32_t scope_count;
    struct name_scope *around; /* of the frames that a function keeps, from the innermost one */
    uint32_t around_count;
};

/* The bytecode of a top-level form, or of a function or a macro in it. */
struct code {
    struct object object;
    struct instruction *instructions;
    struct position *positions; /* of each instruction, for faults */
    uint32_t count;
    struct value *constants;
    uint32_t constant_count;
    struct code **functions; /* of the function and macro forms inside */
    uint32_t function_count;
    uint32_t stack_size;     /* the most values that a call of it keeps at once */
    uint32_t exact_count;    /* the arguments it takes, or CORE_ANY_COUNT with a rest parameter */
    bool stacked;            /* whether its names are on the stack instead of in frames (ADR-078) */
    struct node *parameters; /* of a function or a macro */
    struct node *body;
    bool rest_parameter;
    struct code_names *names; /* NULL unless there is a debugger */
    size_t memory;            /* of all of it, as the context counts it */
};

/* --- Fibers --- */

/* Where an expression is. It decides what define and try can do. */
enum place { TOP_LEVEL, INSIDE_LET, INSIDE_FUNCTION };

/* What the expression does with the value that it is waiting for. */
enum work {
    WORK_START,  /* nothing yet: the expression has not started */
    WORK_BODY,   /* discards it and goes on */
    WORK_DEFINE, /* names it globally */
    WORK_LET,    /* names it locally, for let and loop */
    WORK_IF,     /* chooses a branch */
    WORK_TRY,    /* gives it, or leaves the function */
    WORK_CALL,   /* these four keep it with the others, until there are enough */
    WORK_AGAIN,
    WORK_VECTOR,
    WORK_TEMPLATE
};

/*
 * An expression in progress. It is always the first element of some node: an element of a list, of
 * a function body or of the program. Keeping that node gives every expression a position. A tail
 * call replaces the expression instead of adding another one (ADR-012).
 */
struct activation {
    enum work work;
    enum place place;
    const struct node *at;
    struct position caller;   /* where code without positions was called from, if at is such code */
    struct position call;     /* of the call of the function that it runs, if running */
    struct position entry;    /* the latest call from another source that a tail call replaced */
    const struct node *next;  /* the inner expression in progress, if it is one of many */
    struct frame *scope;      /* owned, but in code with its names on the stack that of running */
    struct function *running; /* keeps the code under evaluation alive; owned, but in code with its
                                 names on the stack the value at the base, which holds it */
    const struct node *loop;  /* the loop whose body this is in tail position of, if any */
    struct frame *loop_scope; /* owned; the scope around that loop */
    size_t base;              /* where its values start, among those of the fiber */
    struct code *code;        /* what the machine runs in this call (ADR-033), or NULL; owned if
                                 running is NULL, as a function owns its code */
    bool called_below;        /* whether call and caller are, when asked, where the one below is */
    uint32_t place_in_code;   /* the instruction in progress */
    size_t call_base;         /* with WORK_CALL in the machine: where the function to call is */
};

enum fiber_state {
    FIBER_READY,   /* in the queue */
    FIBER_RUNNING, /* also while it waits for a function in C that runs other fibers */
    FIBER_WAITING, /* for a descriptor, a deadline or another fiber */
    FIBER_ENDED,
    FIBER_FAULTED /* or left behind by the fault of another one; a supervised one ends instead */
};

struct fiber_queue {
    struct fiber *first;
    struct fiber *last;
    size_t count;
};

/* The place of a fiber in the line of a channel, to receive from it. */
struct receiver {
    struct fiber *fiber;
    struct channel *channel;
    struct receiver *previous;
    struct receiver *next;
};

enum send_outcome { SEND_ACCEPTED, SEND_CLOSED, SEND_TIMED_OUT };

/* A function or an expression in progress, with its own stack (ADR-016 and ADR-017). */
struct fiber {
    struct object object;
    istle_context *context;
    struct fiber *next_in_context;
    struct fiber **link; /* the pointer to this fiber, in the context or in the previous one */
    enum fiber_state state;
    struct activation *activations; /* from the outermost one inwards */
    size_t activation_count;
    size_t activation_capacity;
    struct value *values; /* of the expressions that keep them */
    size_t value_count;
    size_t value_capacity;
    struct value result; /* nil until it ends */
    bool awaited;        /* whether the program received the result */
    bool supervised;     /* whether a fault of its own becomes its result (ADR-084) */
    struct node origin;  /* stands for the call that started it, and is not counted */

    /* A fiber is in one queue at most. */
    struct fiber_queue *queue;
    struct fiber *previous;
    struct fiber *next;
    struct fiber_queue waiters;      /* fibers that wait for this one */
    istle_wait wait;                 /* for a descriptor; -1 when it waits for none */
    struct resource *awaited_stream; /* NULL when there is none; kept alive by the values */

    /*
     * What it does with channels, which the call that it makes when it wakes keeps alive. It can
     * wait to receive from many at once (ADR-039).
     */
    struct channel *sending_to; /* while a value it sent has not been accepted */
    enum send_outcome send_outcome;
    struct receiver one_receiver; /* used when it waits for a single channel */
    struct receiver *receivers;   /* that one or an array; NULL when it waits for none */
    size_t receiver_count;
    struct channel *received_from; /* gave it a value, until it goes on; NULL when none did */
    struct value received;

    size_t timer;         /* its place in the timers of the context, from 1; 0 when in none */
    int64_t deadline;     /* by the clock of the event loop */
    uint64_t timer_order; /* tells which of two timers with the same deadline came first */

    /* Cancelled while inside a function in C that runs the others: ends at its next pause. */
    bool cancelling;

    bool expands;    /* whether it runs a macro, which the steps of the debugger go over */
    uint64_t number; /* among those that start made, from 1; 0 for the others */
};

/*
 * Values sent through a channel (ADR-025), in a ring that grows. The first ones have been accepted;
 * each one after them belongs to a sender that waits, in the same order as the senders. A channel
 * with values has no receivers in line, as each value goes to the first of them at once (ADR-039).
 */
struct channel {
    struct object object;
    struct state_link in_context;
    size_t capacity;
    struct value *items;
    size_t room; /* of the ring */
    size_t start;
    size_t count;
    size_t accepted; /* above the capacity only when a cancelled fiber gave its value back */
    bool closed;
    struct fiber_queue senders;
    struct receiver *first_receiver;
    struct receiver *last_receiver;
};

/* The fibers that wait for a descriptor, and what the event loop was told to watch. */
struct watch {
    struct fiber_queue fibers;
    bool reading;
    bool writing;
};

/* --- Modules (ADR-027) and what files use of libraries (ADR-073) --- */

/* A library that a file uses, so that it can write its names. */
struct library_use {
    uint16_t library; /* its number */
    bool read;        /* whether a name of it was written, for istle_lint */
    struct position place;
};

/* A name that a module wrote, and the unique symbol that stands for it there. */
struct module_name {
    const struct symbol *name;
    struct symbol *private_name;
    bool exported;
    bool brought_in; /* by use, from another module */
};

enum module_state { MODULE_LOADING, MODULE_LOADED, MODULE_FAILED };

/*
 * The names of a file. Besides those of modules, a context has one of these for the program, whose
 * only private names are those it defines although they were shared, and each library has one for
 * its source in Istle.
 */
struct module {
    struct module *next;
    const struct symbol *path; /* relative to the current directory; the name of its source */
    struct module *user;       /* while it loads, the module that uses it; NULL for a program */
    enum module_state state;
    struct module_name *names;
    size_t name_count;
    size_t name_capacity;
    size_t *index; /* open addressing by the hash of the name: 0 is empty, i is names[i - 1] */
    size_t index_capacity;
    struct library_use *uses;
    size_t use_count;
    size_t use_capacity;
};

/* --- Context --- */

/*
 * Pools of small objects of the core (ADR-034): one for each size, in steps of CORE_POOL_STEP
 * bytes, each a list of freed objects of at least that size. Each keeps up to CORE_POOL_LIMIT of
 * them, and all together up to CORE_POOL_EXTRA more bytes, for what comes and goes in large numbers
 * (ADR-070).
 */
#define CORE_POOL_STEP 16
#define CORE_POOL_COUNT 40 /* up to 640 bytes, so that the nodes of vectors fit */
#define CORE_POOL_LIMIT 256
#define CORE_POOL_EXTRA ((size_t)8 * 1024 * 1024)

struct pooled {
    struct pooled *next;
};

struct pool {
    struct pooled *first;
    uint32_t count;
};

struct istle_slot {
    struct value value;
};

#define CORE_SLOTS_PER_CHUNK 256

/* Slots never move, since handles point at them. A scope is the number of slots in use. */
struct slot_chunk {
    size_t before; /* slots in the previous chunks */
    struct slot_chunk *previous;
    struct slot_chunk *next;
    size_t used;
    struct istle_slot slots[CORE_SLOTS_PER_CHUNK];
};

/* A handle outside any scope. */
struct pin {
    struct istle_slot slot; /* first, since its address is the handle */
    istle_context *context;
    struct pin *next;
    struct pin **link; /* the pointer to this pin, in the list or in the previous pin */
};

/* A library that declared its name. */
struct library {
    struct library *next;
    uint16_t number;     /* in the order in which they declared their names, from 1 */
    bool prefixes;       /* whether its names start with its own name (ADR-073) */
    struct module names; /* of its source in Istle */
    char name[];
};

#define CORE_NO_LIMIT (-1)

/* What istle profile measures (ADR-086). Only profile.c and the machine in it use it. */
struct profile;
struct debug;

struct istle_context {
    /*
     * Limits (ADR-055). What each step reads comes first: how many steps are left until
     * core_find_limit has to look again, and how many bytes of memory. It looks as soon as either
     * is negative. The steps after those are in steps_left.
     */
    int64_t steps_until_look;
    int64_t memory_left;
    uint64_t allocated;   /* all the bytes counted so far, those given back included */
    int64_t memory_limit; /* INT64_MAX without a limit */
    int64_t steps_left;
    bool steps_limited;
    bool time_limited;
    uint16_t library_count; /* of those that declared a name; here only for its size */
    int64_t time_limit;     /* a moment of the clock of the event loop */
    int pending_limit;      /* found where nothing could fault yet, or CORE_NO_LIMIT */
    size_t nesting_limit;   /* of calls in a fiber */

    struct hash_seed seed;
    struct symbol **buckets;
    size_t bucket_count; /* zero or a power of two */
    size_t symbol_count;
    struct symbol *rest;
    uint64_t unique_count; /* of unique symbols created */
    struct slot_chunk *slots;
    struct pin *pins;
    size_t depth;              /* of recursion in C */
    struct library *libraries; /* those loaded */
    struct library *declared;  /* the one whose init function is running; NULL until it declares */
    struct later *later;       /* the names that libraries define at their first use (ADR-062) */
    char *fault;               /* the message; NULL when there is none */
    bool by_owner; /* whether the init function running is one of the owner of the context */
    bool fault_located;
    int reached;          /* the istle_limit that the fault is about, or CORE_NO_LIMIT */
    bool fault_at_caller; /* whether a fault of a module points to the code that called it */
    bool fault_escapes;   /* whether it is of the whole program, whatever fiber it goes through */
    size_t fault_length;  /* of the message without the calls after it; 0 before they are added */

    struct fiber *fibers;     /* every one that still exists */
    struct fiber *current;    /* the one running; NULL outside any */
    struct fiber_queue ready; /* in the order in which they run */
    size_t turns;             /* of ready fibers, until the event loop is asked again */

    const istle_event_loop *event_loop; /* NULL when there is none */
    void *event_loop_data;
    struct watch **watches; /* by descriptor; NULL where nothing ever waited */
    size_t watch_capacity;
    size_t watched; /* fibers waiting for a descriptor */

    struct fiber **timers; /* those with a deadline, in a binary heap with the earliest first */
    size_t timer_count;
    size_t timer_capacity;
    uint64_t timers_created;
    uint64_t fibers_started;

    /*
     * Errors that ended fibers and that nobody can receive anymore, with the positions where the
     * fibers started. Each one becomes a fault.
     */
    struct node *lost_errors;

    struct state_link *states; /* every cell and channel that still exists */
    struct pool pools[CORE_POOL_COUNT];
    size_t pool_extra;                  /* the bytes in the pools beyond the limit of each one */
    uint64_t living[OBJECT_KIND_COUNT]; /* objects that were made and not freed yet (ADR-088) */

    istle_module_reader *module_reader; /* NULL when there is none */
    void *module_reader_data;
    istle_package_finder *package_finder; /* NULL when there is none (ADR-090) */
    void *package_finder_data;
    istle_path_checker *path_checker;
    void *path_checker_data;
    struct module *modules;  /* every one used so far, loaded or loading */
    struct module *module;   /* whose code is being evaluated; NULL in a program */
    struct module program;   /* the names of the program */
    struct checker *checker; /* while istle_check runs (ADR-047); NULL otherwise */
    struct profile *profile; /* after istle_profile_start (ADR-086); NULL otherwise */
    struct debug *debug;     /* after istle_debug_start (ADR-089); NULL otherwise */
#ifdef CORE_ORACLE
    bool tree_walker; /* whether code runs on the tree walker instead of the machine (ADR-033) */
#endif
};

/* value.c: the constructors that istle_values.h leaves out, inline as they are everywhere. */
static inline struct value core_list(struct node *list) {
    return (struct value){.type = ISTLE_LIST, .as.list = list};
}

static inline struct value core_symbol_value(struct symbol *symbol) {
    return (struct value){.type = ISTLE_SYMBOL, .as.symbol = symbol};
}

static inline struct value core_keyword(struct symbol *name) {
    return (struct value){.type = ISTLE_KEYWORD, .as.symbol = name};
}

static inline struct value core_function(struct function *function) {
    return (struct value){.type = ISTLE_FUNCTION, .as.function = function};
}

static inline struct value core_fiber(struct fiber *fiber) {
    return (struct value){.type = ISTLE_FIBER, .as.fiber = fiber};
}

static inline struct value core_cell(struct cell *cell) {
    return (struct value){.type = ISTLE_CELL, .as.cell = cell};
}

static inline struct value core_channel(struct channel *channel) {
    return (struct value){.type = ISTLE_CHANNEL, .as.channel = channel};
}

/* The constructors below take over the references they are given. */

/* Leaves out the end of a string that was just made, which may move. */
struct string *core_string_shorten(istle_context *context, struct string *string, size_t length);

/*
 * A buffer of the bytes of the first one followed by more, which the caller writes at the end. When
 * the first ends where its storage ends and there is room, the new one shares the storage.
 */
struct string *core_buffer_extend(istle_context *context, const struct string *first, size_t more);
struct node *core_node_new(istle_context *context, struct value first, struct node *rest);
struct frame *core_frame_new(istle_context *context, struct frame *parent,
                             size_t count); /* takes over the parent */

/* The same, with the values given, which it takes over. */
struct frame *core_frame_from(istle_context *context, struct frame *parent, size_t count,
                              const struct value *values);
struct function *core_function_new(istle_context *context, istle_function *native,
                                   struct node *parameters, struct node *body, struct frame *scope);

/*
 * Memory for an object of the core of this size, from a pool of the context when there is one,
 * which counts it.
 */
void *core_allocate_object(istle_context *context, size_t size);

/* The same for memory that never comes from a pool. The size given back is the one allocated. */
void *core_allocate(istle_context *context, size_t size);
void core_free(istle_context *context, void *memory, size_t size);

/* Moves an object of the core to memory of another size, as istle_reallocate does. */
void *core_resize_object(istle_context *context, void *memory, size_t size, size_t new_size);

/* Gives back memory of this size, to a pool of the context if it has room. */
void core_free_object(istle_context *context, void *memory, size_t size);

/* Frees every object in the pools of the context. */
void core_pools_destroy(istle_context *context);

/* The size of the memory that an object of the core of this size takes. */
size_t core_object_room(size_t size);

/* The start of a new object, with one reference, which counts it among the living ones. */
static inline struct object core_object(istle_context *context, enum object_kind kind) {
    context->living[kind]++;
    return (struct object){.references = 1, .kind = (uint8_t)kind};
}

const char *core_type_name(istle_type type); /* with its article */
const char *core_type_word(istle_type type); /* as type-of gives it */

bool core_is_sequence(struct value value);   /* a list or a vector */
bool core_is_collection(struct value value); /* a sequence or a table */
bool core_has_elements(struct value value);  /* a collection or an error */
bool core_is_stream(struct value value);

/* The special form that a form is a call of, if any. */
enum special_form core_special(struct value form);

/* Whether the parameter is (rest name), which takes the remaining arguments. */
bool core_is_rest_parameter(const istle_context *context, struct value parameter);

struct node *core_list_copy(istle_context *context,
                            const struct node *list); /* with the positions */

/* Makes room for one more item in an array, which it may move. */
void *core_make_room(void *items, size_t count, size_t *capacity, size_t item_size);

/* The same, counted by the context. */
void *core_make_counted_room(istle_context *context, void *items, size_t count, size_t *capacity,
                             size_t item_size);

/*
 * vector.c: updates take over the vector and the item, and return the new vector. They reuse
 * whatever nothing else refers to.
 */
struct vector *core_vector_new(istle_context *context);
struct vector *core_vector_append(istle_context *context, struct vector *vector, struct value item);

struct vector *core_vector_put(istle_context *context, struct vector *vector, size_t index,
                               struct value item);

/* The index must exist. Gives no reference to the item. */
struct value core_vector_get(const struct vector *vector, size_t index);

/* A new vector with all but the first item, if any, which shares the tree of this one. */
struct vector *core_vector_rest(istle_context *context, const struct vector *vector);

/* These copy the positions too. */
struct vector *core_vector_from_list(istle_context *context, const struct node *list);
struct node *core_vector_to_list(istle_context *context, const struct vector *vector);

/* Frees the positions, if any, before the vector changes or goes. */
void core_vector_free_positions(istle_context *context, struct vector *vector);

struct vector_cursor core_vector_cursor(const struct vector *vector);
const struct value *core_vector_next(struct vector_cursor *cursor); /* NULL at the end */

/* table.c: updates work like those of vectors, except that core_table_remove only reads the key. */
struct table *core_table_new(istle_context *context);

struct table *core_table_put(istle_context *context, struct table *table, struct value key,
                             struct value value);
struct table *core_table_remove(istle_context *context, struct table *table, struct value key);

/* NULL when the table does not have the key. */
const struct value *core_table_get(istle_context *context, const struct table *table,
                                   struct value key);

/*
 * Finds the only pair whose key may be equal to this one, which the caller checks. It allows
 * comparing nested tables without recursion, unless different keys have the same hash.
 */
bool core_table_candidate(istle_context *context, const struct table *table, struct value key,
                          struct pair *pair);

/* The memory of a node, as release gives it back. */
size_t core_vector_node_size(const struct vector_node *node);
size_t core_table_node_size(const struct object *node);

/* Visits every object that a node refers to, and NULL where there is none. */
void core_table_node_visit(struct object *node, void (*visit)(void *object, void *data),
                           void *data);

/* limits.c (ADR-055) */

void core_limits_start(istle_context *context); /* without limits, but that of nesting */

/*
 * Gives the limit that was reached, or that this many more bytes would go beyond, or CORE_NO_LIMIT.
 * For limits.c, once core_must_look says so.
 */
int core_find_limit(istle_context *context, size_t bytes);
istle_status core_fault_limit(istle_context *context, int limit);
istle_status core_look(istle_context *context, size_t bytes); /* faults with what it finds */
bool core_stop_walk(istle_context *context, size_t bytes);

/* Whether anything has to be looked at before taking this many more bytes. */
static inline bool core_must_look(const istle_context *context, size_t bytes) {
    /* In one comparison, since each call does it. */
    return (context->steps_until_look | context->memory_left) < 0 ||
           (bytes > 0 && bytes > (uint64_t)context->memory_left);
}

/* The bytes that the context counts. */
static inline int64_t core_memory_in_use(const istle_context *context) {
    return context->memory_limit - context->memory_left;
}

static inline void core_count_memory(istle_context *context, size_t bytes) {
    context->memory_left -= (int64_t)bytes;
    context->allocated += bytes;
}

static inline void core_count_steps(istle_context *context, uint64_t steps) {
    context->steps_until_look -= steps > INT64_MAX / 2 ? INT64_MAX / 2 : (int64_t)steps;
}

/* Spends steps, and faults if a limit was reached or if this many more bytes would go beyond. */
static inline istle_status core_spend(istle_context *context, uint64_t steps, size_t bytes) {
    core_count_steps(context, steps);
    return core_must_look(context, bytes) ? core_look(context, bytes) : ISTLE_OK;
}

/*
 * The same where nothing can fault, as in the middle of comparing two values. Gives false when the
 * caller must stop, with whatever result: the next core_spend faults, and nobody sees it.
 */
static inline bool core_walk(istle_context *context, uint64_t steps, size_t bytes) {
    core_count_steps(context, steps);
    return !core_must_look(context, bytes) || core_stop_walk(context, bytes);
}

/* Faults if a limit was reached before, or if the time is over. */
istle_status core_check_limits(istle_context *context);

/* The limits of steps, time and nesting, and what is left of them. */
struct core_limits_state {
    int64_t steps_until_look;
    int64_t steps_left;
    int64_t time_limit;
    size_t nesting_limit;
    int pending_limit;
    bool steps_limited;
    bool time_limited;
};

/* Takes these limits away until core_limits_resume, which puts them back as they were. */
struct core_limits_state core_limits_suspend(istle_context *context);
void core_limits_resume(istle_context *context, const struct core_limits_state *state);

/* later.c: names that libraries define at their first use (ADR-062) */

/* Whether the name gets its value only when something asks for it with core_define_pending. */
bool core_is_pending(const struct symbol *symbol);

/*
 * Gives a pending name its value, and does nothing for any other. It can run while anything else
 * does, and faults only if the library does, as when it reaches the limit of memory.
 */
istle_status core_define_pending(istle_context *context, const struct symbol *symbol);
istle_status core_define_all_pending(istle_context *context);

/*
 * To call before a name gets another value. The libraries loaded after it was defined could see it,
 * so those that still have pending names define them now, and find what they would have found when
 * they were loaded.
 */
istle_status core_prepare_definition(istle_context *context, const struct symbol *symbol);

/* Forgets the pending names of a library that could not be loaded, or of all of them with NULL. */
void core_later_forget(istle_context *context, const struct library *library);

/* Whether a library has pending names, or is defining them. */
bool core_has_later(const istle_context *context, const struct library *library);

/* error.c */

/* Takes a keyword, a string and a table, which may be NULL, without taking over the references. */
struct value core_error(istle_context *context, struct value kind, struct value message,
                        const struct value *details);

/* A new table that describes an error. */
struct value core_error_data(istle_context *context, struct value error);

/* Faults because nothing handles the error. */
istle_status core_fault_uncaught(istle_context *context, struct value error);

/* compare.c */
bool core_equal(istle_context *context, struct value a, struct value b);
bool core_string_less(const struct string *a, const struct string *b); /* by code points */
struct hash_seed core_hash_seed(const unsigned char bytes[ISTLE_SEED_SIZE]);
uint32_t core_hash(istle_context *context, struct value value);
uint64_t core_hash_bytes(const struct hash_seed *seed, const char *bytes, size_t length);

/* number.c */

/* Reads digits, with or without a fraction and an exponent. False if it does not fit in a float. */
bool core_parse_float(const char *bytes, size_t length, double *result);

#define CORE_FLOAT_TEXT_SIZE 32

/* Writes the shortest text that reads back as the same float, and never as an integer. */
void core_format_float(double number, char text[CORE_FLOAT_TEXT_SIZE]);

/* Writes the integer in decimal, followed by a null byte, and gives its length. */
#define CORE_INTEGER_TEXT_SIZE 21
int core_format_integer(int64_t integer, char text[CORE_INTEGER_TEXT_SIZE]);

double core_to_float(struct value number);      /* rounds large integers */
bool core_less(struct value a, struct value b); /* compares two numbers exactly */

/* context.c */
struct symbol *core_intern(istle_context *context, const char *name, size_t length);
void core_define(istle_context *context, struct symbol *symbol,
                 struct value value);                              /* takes over the value */
void core_undefine(istle_context *context, struct symbol *symbol); /* as before any value */

/* Shows a name to modules, as one of the library that is being loaded, if any. */
void core_share(const istle_context *context, struct symbol *symbol);
void core_define_macro(istle_context *context, struct symbol *symbol,
                       struct value function); /* takes it over */
void core_define_native(istle_context *context, const char *name, istle_function *function);
void core_define_core(istle_context *context, const char *name, core_native *function);

/* documentation.c (ADR-050) */

/* Checks the name, the documentation and the value of a define, whose place is right. */
istle_status core_check_define(istle_context *context, const struct node *operands);

/* The value of a define, or NULL when the operands are not those of one. */
const struct node *core_defined_value(const struct node *operands);

/* The documentation that a right define gives, without its indentation, or nil. */
struct value core_defined_documentation(istle_context *context, const struct node *operands);

/* Gives a name its documentation, a string or nil, which it takes over. */
void core_document(istle_context *context, struct symbol *symbol, struct value documentation);

/* Checks the operands of documentation, then finds the text of a name, or nil. */
istle_status core_check_documentation(istle_context *context, const struct node *operands);
istle_status core_documentation(istle_context *context, const struct symbol *symbol,
                                struct value *result);

/* Documents the special forms and the functions of the core. */
void core_document_built_ins(istle_context *context);

/* A new symbol, named after another, that no source text can write. */
struct symbol *core_unique_symbol(istle_context *context, const struct symbol *name);

/* Moves a value into the current scope and returns its handle. */
istle_value core_handle(istle_context *context, struct value value);

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
istle_status core_fault(istle_context *context, const char *format, ...);
void core_clear_fault(istle_context *context);

/* Writes the message of the fault again, which the arguments may include, and keeps the rest. */
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
void core_extend_fault(istle_context *context, const char *format, ...);

/* Goes one level deeper, up to a limit. After ISTLE_OK, the caller decrements the depth. */
istle_status core_enter(istle_context *context, const char *activity);

/* Puts a position before the message, unless it already has one. */
void core_locate_fault(istle_context *context, struct position position);

/* reader.c: gives ISTLE_INCOMPLETE when the source ends in the middle of a form. */
istle_status core_read(istle_context *context, const struct symbol *source, const char *bytes,
                       size_t length, struct node **program);
bool core_is_name(const char *name);        /* of a symbol or a keyword */
bool core_is_symbol_name(const char *name); /* leaves out nil, true and false */

/* eval.c: what the machine and the tree walker share */

size_t core_list_length(const struct node *list);
static inline bool core_is_true(struct value value) {
    return value.type != ISTLE_NIL && !(value.type == ISTLE_BOOLEAN && !value.as.boolean);
}

/* How much of a name to show in a message: a unique one without its number. */
int core_shown_length(const struct symbol *name);

/* Finds a local name by its place (ADR-032), or a global one by its symbol. */
istle_status core_look_up(istle_context *context, struct value name, const struct frame *scope,
                          struct value *result);
istle_status core_check_name(istle_context *context, struct value name);

/* Checks a list of parameters, which only the last one may follow with (rest name). */
istle_status core_check_parameters(istle_context *context, const char *form,
                                   const struct node *parameters);

/* pattern.c: the vectors and tables that give names to the parts of a value (ADR-044) */

bool core_is_pattern(struct value form); /* whether it is written as one, right or wrong */
bool core_is_table_pattern(struct value form);
bool core_is_error_pattern(struct value form); /* only in match, as the next two */
bool core_is_type_pattern(struct value form);  /* (type :integer pattern) */
bool core_is_where_pattern(struct value form); /* (where pattern condition) */
bool core_is_rest_pattern(struct value form);  /* (rest name), at the end of a vector */
istle_status core_check_pattern(istle_context *context, struct value pattern);
istle_status core_check_parameter_patterns(istle_context *context, const char *form,
                                           const struct node *parameters);

/*
 * The let, loop, function or macro, which has a list of names, written without patterns. Gives NULL
 * when it has none, or when one is wrong, which is a fault only where the form runs.
 */
struct node *core_simplify_patterns(istle_context *context, const struct node *call);

/* Checks the operands of a match (ADR-045). */
istle_status core_check_match(istle_context *context, const struct node *operands);

/*
 * The match written as a let around an if for each pattern, or NULL when it is wrong. A value that
 * fits none of them is a fault at the position.
 */
struct node *core_simplify_match(istle_context *context, const struct node *call,
                                 struct position position);
void core_register_patterns(istle_context *context);

/* Whether the operands of a let or a loop start with a list of names and values. */
bool core_has_bindings(const struct node *operands);

/* Checks that again is only in tail position of the loop, with a value for each name. */
istle_status core_check_loop(istle_context *context, const struct node *operands);

/*
 * Whether a function in C takes this many arguments, as far as the core knows: those of the core
 * and some others check it themselves.
 */
static inline bool core_accepts(const struct function *function, size_t count) {
    const istle_arguments *arguments = function->arguments;
    return arguments == NULL || (count >= arguments->minimum && count <= arguments->maximum);
}

/* Faults because a function in C was given a count of arguments that it does not accept. */
istle_status core_fault_count(istle_context *context, const struct function *function);

/* Checks the function of a call before its arguments are evaluated. The name may be NULL. */
istle_status core_check_call(istle_context *context, struct value function,
                             const struct symbol *name, size_t count);

/*
 * Gives names to the arguments, which are the last values of the fiber from the base, and takes
 * them over. Those of a macro also come as the list of them in the code, which has their positions.
 */
struct frame *core_bind_arguments(struct fiber *fiber, const struct function *function, size_t base,
                                  const struct node *code);

/* The stacks of a fiber. Push takes over the scope, and moves the activations. */
void core_push(struct fiber *fiber, enum work work, enum place place, const struct node *at,
               struct frame *scope);
void core_pop(struct fiber *fiber);

static inline void core_keep_value(struct fiber *fiber, struct value value) {
    if (fiber->value_count == fiber->value_capacity) {
        fiber->values = core_make_counted_room(fiber->context, fiber->values, fiber->value_count,
                                               &fiber->value_capacity, sizeof fiber->values[0]);
    }
    fiber->values[fiber->value_count++] = value;
}

void core_drop_values(struct fiber *fiber, size_t base);

/* Of an activation: that of its expression, or of where it was called from. */
struct position core_position_of(const struct activation *activation);

/* Adds to the message of the fault a line for each call in progress. */
void core_trace_callers(istle_context *context, const struct fiber *fiber);

/*
 * Prepares a fiber to evaluate the first element of a node, which must outlive it and whose
 * position locates faults.
 */
void core_prepare_expression(struct fiber *fiber, const struct node *at);

/*
 * Prepare a fiber to call a function. A new one does it from the place of its origin, and one that
 * pauses in a call does it in place of that call. They take over the references.
 */
void core_prepare_call(struct fiber *fiber, struct value function);
void core_prepare_argument(struct fiber *fiber, struct value argument);

/* Runs a fiber until it pauses, ends or faults, which its state tells. */
void core_step(istle_context *context, struct fiber *fiber);

/* Keeps, for a tail call from this position, where the code of its source was called from. */
void core_replace_position(struct activation *activation, struct position call);

/* Of the innermost expression in progress that has one. */
struct position core_fiber_position(const struct fiber *fiber);

/* Drops everything that the fiber was doing. Its innermost position locates the current fault. */
void core_unwind(istle_context *context, struct fiber *fiber);

/*
 * Faults if a function does not accept this many arguments. The message starts with the subject and
 * the separator, such as "f" and ": ".
 */
istle_status core_check_argument_count(istle_context *context, const char *subject,
                                       const char *separator, const struct function *function,
                                       size_t count);

/* Calls the macro that the first element names with the others, which are not evaluated. */
istle_status core_apply_macro(istle_context *context, const struct node *call,
                              struct position position, struct value *result);

/* Releases the value of an expression, which nobody will see. Faults if it is an error. */
istle_status core_discard(istle_context *context, const struct node *at, struct value value);

/*
 * compile.c: compiles the first element of a node, resolved, into bytecode (ADR-033), with combined
 * instructions (ADR-066) unless the code is only to be read.
 */
struct code *core_compile(istle_context *context, const struct node *at, bool combined);

/* module.c: how many modules are being loaded, one inside the other. */
size_t core_modules_loading(const istle_context *context);

/* The symbol that a name written in the file with this source stands for. */
const struct symbol *core_name_in_file(istle_context *context, const struct symbol *source,
                                       const char *name, size_t length);

/* builtins.c: which calculation of two numbers a function of the core does. */
enum calculation core_calculation_of(core_native *function);

/* machine.c: runs the bytecode of the fiber (ADR-033). */
void core_machine_step(istle_context *context, struct fiber *fiber);

/*
 * machine_profiled.c: the same machine, compiled again with places where it takes samples, so that
 * programs that are not profiled pay nothing for them (ADR-086).
 */
void core_machine_profiled_step(istle_context *context, struct fiber *fiber);

/* profile.c (ADR-086) */

struct profile {
    atomic_bool asked;   /* by another thread, for a sample of time */
    uint64_t next_bytes; /* the count of allocated bytes that asks for a sample of them */
    uint64_t bytes_at_start;
    uint64_t random;       /* the state of the numbers that vary the bytes between samples */
    uint64_t bytes_before; /* those that samples already told */
    istle_profile_sample *sample;
    void *data;
    istle_profile_call *calls; /* room for those of a sample */
};

/* Whether to call core_take_sample. Only for a context with a profile. */
static inline bool core_must_sample(const istle_context *context) {
    const struct profile *profile = context->profile;
    return atomic_load_explicit(&profile->asked, memory_order_relaxed) ||
           context->allocated >= profile->next_bytes;
}

/*
 * Gives a sample to whoever asked for the profile: the calls in progress of the fiber, which has
 * its place in its innermost activation, inside a call of the function in C with this name, if it
 * is not NULL. Without a fiber, the name is all there is.
 */
void core_take_sample(istle_context *context, const struct fiber *fiber, const char *name);

/*
 * machine_debugged.c: the same machine again, with places where it can stop (ADR-089).
 */
void core_machine_debugged_step(istle_context *context, struct fiber *fiber);

/* debug.c (ADR-089) */

struct debug {
    atomic_bool asked; /* by a signal or another thread, to stop */
    bool stepping;     /* whether to stop as below; otherwise only where the owner says */
    istle_debug_way way;
    const struct fiber *fiber; /* the one that the step follows, or NULL for any */
    size_t calls;              /* in progress in it when the step started */
    size_t most_calls;         /* that can be in progress where the step stops */
    size_t modules;            /* that can be loading where the step stops, without a fiber */
    istle_debug_report *report;
    istle_debug_line *line;
    void *data;
};

/* In a slot whose value was taken at its last use. It is a nil, which programs never see. */
#define CORE_TAKEN 1

/* Whether the machine has to look at each instruction, and not only where lines start. */
static inline bool core_debug_watches(const struct debug *debug) {
    return debug->stepping || atomic_load_explicit(&debug->asked, memory_order_relaxed);
}

/* Before an instruction, while the machine has to look at each. */
void core_debug_instruction(istle_context *context, const struct fiber *fiber,
                            enum instruction_operation operation);

/* Where a line starts. */
void core_debug_line(istle_context *context, const struct fiber *fiber);

/* Before a tail call takes the place of the innermost call. */
void core_debug_tail_call(istle_context *context, const struct fiber *fiber,
                          const struct function *function);

/* When a fiber ended, or was cancelled. */
void core_debug_fiber_end(istle_context *context, const struct fiber *fiber);

/* Before the program waits. Stops if somebody asked. */
void core_debug_wait(istle_context *context);

/* Stops at the fault of the context, once. The fiber, if any, still has its calls. */
void core_debug_fault(istle_context *context);

/* Tells the debugger, if there is one, about a fault that the machine does not see. */
static inline void core_tell_fault(istle_context *context) {
    if (context->debug != NULL) {
        core_debug_fault(context);
    }
}

void core_names_free(struct code_names *names);

#ifdef CORE_ORACLE
/* tree.c: walks the code tree instead, as the oracle of the machine (ADR-016, ADR-033). */
void core_tree_step(istle_context *context, struct fiber *fiber);
#endif

/* fiber.c */

/* Puts a fiber at the end of a queue, or takes it out of its queue and puts it in the ready one. */
void core_fiber_enqueue(struct fiber_queue *queue, struct fiber *fiber);
void core_fiber_wake(struct fiber *fiber);

/* Wakes a fiber that is waiting after this many milliseconds. There must be an event loop. */
void core_fiber_limit(istle_context *context, struct fiber *fiber, int64_t timeout);

/* An error of the core, of a kind and with a message. */
struct value core_make_error(istle_context *context, const char *kind, const char *message);

/* The caller prepares it, and then runs it or puts it in the queue. */
struct fiber *core_fiber_new(istle_context *context);
void core_fiber_start(struct fiber *fiber); /* puts it in the queue, which takes it over */

/* Runs a fiber to its end, and others whenever it pauses. Takes over the fiber. */
istle_status core_fiber_run(istle_context *context, struct fiber *fiber, const char *activity,
                            struct value *result);

/* Evaluates the first element of a node at the top level, in a fiber of its own. */
istle_status core_evaluate(istle_context *context, const struct node *at, struct value *result);

/*
 * Pauses the current fiber until a stream may be ready. Then it calls a function with these
 * arguments, whose result takes the place of the one of the current call. Only for functions of the
 * core, which return the status right away.
 */
istle_status core_pause_for_stream(istle_context *context, istle_value stream,
                                   const istle_wait *wait, istle_function *next, size_t count,
                                   const istle_value *arguments);

/* Undoes the pause of the current fiber, whose function faulted after asking for it. */
void core_cancel_pause(istle_context *context, struct fiber *fiber);

/* Wakes the fibers that wait for a stream about to close. */
istle_status core_wake_waiters(istle_context *context, struct resource *stream);

/* Faults if an error was lost, and forgets it. */
istle_status core_check_lost_errors(istle_context *context);

/* Frees the parts of a fiber that nothing refers to. Returns its result, left to the caller. */
struct value core_fiber_free(struct fiber *fiber);
void core_fibers_destroy(istle_context *context);

/* The functions start, start-supervised, wait, cancel and pause (ADR-017, ADR-035, ADR-084). */
istle_function core_start;
istle_function core_start_supervised;
istle_function core_wait;
istle_function core_cancel;
istle_function core_pause;

/* expand.c: copies a node by itself, with the macros in its first element expanded. */
/*
 * Copies the expression with its macros expanded. To evaluate it, the copy is also resolved: its
 * local names become their places in the frames (ADR-032).
 */
istle_status core_expand(istle_context *context, const struct node *at, bool resolve,
                         struct node **result);

/* template.c */

/*
 * Gives a list with the expressions in the gaps of a form, in order. Each one has the position that
 * it has in the gap.
 */
istle_status core_template_gaps(istle_context *context, struct value form, struct node **result);

/* Copies the form with the values in its gaps, which it only reads. */
istle_status core_fill_template(istle_context *context, struct value form,
                                const struct value *values, struct value *result);

/* state.c: cells and channels */
void core_register_state(istle_context *context);
istle_status core_channel_close(istle_context *context, struct channel *channel);

/*
 * Undoes what a fiber left behind was doing with channels: takes back the value that it waits to
 * send, so nobody receives it, or gives back the one that it was given and never saw.
 */
void core_channel_withdraw(struct fiber *fiber);

/* Does the same for a fiber whose limit of time ran out, before it wakes. */
void core_channel_time_out(struct fiber *fiber);

/* Takes the fiber out of the lines of the channels that it waits to receive from. */
void core_channel_leave_lines(struct fiber *fiber);

/* Frees what a cell or a channel holds, which is about to be freed itself. */
void core_cell_free(struct cell *cell, void (*drop)(void *object, void *data), void *data);
void core_channel_free(istle_context *context, struct channel *channel,
                       void (*drop)(void *object, void *data), void *data);

/* Empties every cell and channel, after the fibers are gone. */
void core_states_destroy(istle_context *context);

/* api.c */

/*
 * The symbol of a global that the init function of a library or the owner defines, which starts
 * with the name of the library (ADR-073). Gives NULL if the name is not valid.
 */
struct symbol *core_own_name(istle_context *context, const char *name);

void core_library_free(struct library *library);

/* Reads and evaluates source text, as istle_evaluate does, in the current module. */
istle_status core_evaluate_source(istle_context *context, const struct symbol *name,
                                  const char *source, size_t length, struct value *last);

/* check.c: istle_check (ADR-047) */

/*
 * Checks source text, in the current module, without running it. Gives ISTLE_FAULT, with the fault
 * of reading it in the context, only when it cannot be read, which it has already reported.
 */
istle_status core_check_source(istle_context *context, const struct symbol *name,
                               const char *source, size_t length);

/* A problem or a form not checked, kept until its source ends, to report them in order. */
struct finding {
    char *message;
    istle_finding kind;
    uint32_t line;
    uint32_t column;
    size_t order; /* in which it was found, between two at the same place */
};

/* A definition or a use of a name that istle_check_names reports (ADR-049). */
struct name_record {
    istle_name_kind kind;
    const struct symbol *symbol; /* the name */
    struct position place;       /* NULL source for a built-in */
    struct position end;         /* of a local name: the last place where it is seen */
    char *parameters;            /* of a function or a macro, as text; or NULL */
    char *documentation;         /* of a global or a special form; or NULL */
    size_t definition;           /* of a use: of a local name, the definition, from 1; or 0 */
    bool global;                 /* of a use: whether of a global name, found once the check ends */
    bool plain;                  /* of a local name: whether a let or a loop binds it as written */
    bool used;                   /* of a local name, under istle_lint: whether code reads it */
};

struct name_records {
    struct name_record *items;
    size_t count;
    size_t capacity;
};

/* A name that use brought in, with the private name of the module that it stands for. */
struct alias {
    const struct symbol *name;
    const struct symbol *target;
};

/* The parameters of a define of a function or a macro, as the form being checked writes them. */
struct written_parameters {
    const struct symbol *name;
    char *text;
};

struct names {
    struct name_records definitions; /* the built-ins first */
    struct name_records uses;
    struct alias *aliases;
    size_t alias_count;
    size_t alias_capacity;
    struct written_parameters *written; /* of the form being compiled */
    size_t written_count;
    size_t written_capacity;
    bool compiling; /* whether the check is compiling a form, whose names it then records */
};

/* A name that use brought in, where the use writes it. */
struct brought_name {
    const struct symbol *name;
    struct position place;
};

/* What istle_lint keeps besides the names (ADR-054). */
struct lint {
    const struct symbol *source; /* the one given, which alone gets warnings */
    const struct symbol **read;  /* the global names that code reads, or that data writes */
    size_t read_count;
    size_t read_capacity;
    struct brought_name *brought;
    size_t brought_count;
    size_t brought_capacity;
    const struct symbol *defining; /* the name of the define being compiled, or NULL */
    bool malformed;                /* whether a form is wrong, so that its names are not known */
};

struct checker {
    istle_check_report *report; /* NULL to leave the problems out */
    struct names *names;        /* under istle_check_names and istle_lint; NULL otherwise */
    struct lint *lint;          /* under istle_lint; NULL otherwise */
    void *data;
    struct finding *findings; /* of the sources being checked, each after those that use it */
    size_t finding_count;
    size_t finding_capacity;
    bool reported;               /* whether the fault of the latest use was already reported */
    size_t sources;              /* started, the first of them being the one given */
    bool unreadable;             /* whether the source given cannot be read */
    const struct symbol *needed; /* a name that is only known, whose value code needed */
};

/* The names that the check records, while it compiles a form; NULL otherwise. */
struct names *core_recorded_names(const istle_context *context);

/*
 * Records a definition of a name at a place, with its parameters, a list of them when it is a
 * function or a macro and nil otherwise, and its documentation, a string or nil. Gives its number,
 * from 1, or 0 when the name is not recorded.
 */
size_t core_record_definition(istle_context *context, istle_name_kind kind, struct value name,
                              struct position place, struct value parameters,
                              struct value documentation);

/* Sets the last place where a local name that was recorded is seen. */
void core_record_end(istle_context *context, size_t definition, struct position end);

/* Records a use of a local name at a place, with its definition, or else of a global name. */
void core_record_use(istle_context *context, struct value name, struct position place,
                     size_t definition);

/* Records that a name that use brought in stands for the private name of a module. */
void core_record_alias(istle_context *context, const struct symbol *name,
                       const struct symbol *target);

/* Keeps the fault of the context, found at a place, which it then clears. */
void core_keep_finding(istle_context *context, istle_finding kind, struct position position);

/* Runs a check with this checker, which the caller filled, and frees its findings. */
void core_check(istle_context *context, struct checker *checker, const char *name,
                const char *source, size_t length);

/* Frees the names that a check recorded. */
void core_free_names(struct names *names);

/* A number, a string, a keyword, a boolean, nil, a quoted form or a vector of those. */
bool core_is_fixed(struct value form);

/* Whether the module whose private name a global is exports it. */
bool core_is_exported(const struct name_record *record);

/* The fault of a name that istle_check knows but did not give a value. */
istle_status core_fault_unknown_value(istle_context *context, const struct symbol *symbol);

/* lint.c: istle_lint (ADR-054). Without it running, these do nothing. */

/* A name that code reads, whoever wrote it: a local one by its definition, or else a global. */
void core_lint_read(istle_context *context, struct value name, size_t definition);

/* Every name in a form that is data, or that could not be compiled, as if code read it. */
void core_lint_mention(istle_context *context, struct value form);

/* A name that use brought in. */
void core_lint_brought(istle_context *context, const struct symbol *name, struct position place);

/* The global name whose define is being compiled, which does not count as read there, or NULL. */
void core_lint_defining(istle_context *context, const struct symbol *name);

/* A form that is wrong, whose names are therefore not known. */
void core_lint_malformed(istle_context *context);

/* A value that let or loop binds to a name that the source writes there, not inside a pattern. */
void core_lint_plain(istle_context *context, size_t definition);

/* Warnings about forms, given the elements that the source writes. */
void core_lint_condition(istle_context *context, const struct node *form);
void core_lint_dropped(istle_context *context, const struct node *element);
void core_lint_try(istle_context *context, const struct node *form, struct position place);
void core_lint_table(istle_context *context, const struct node *call);

/* Warns about a library that the source uses, at a place, without writing any of its names. */
void core_lint_unused_library(istle_context *context, const char *name, struct position place);

/* Finds the names that are never used, once the source given has been checked. */
void core_lint_names(istle_context *context);

/* module.c */

/*
 * Copies a node by itself, with the names in its first element made those of the current file.
 * Faults if one is of a library that the file does not use, but gives the copy all the same.
 */
istle_status core_rename(istle_context *context, const struct node *at, struct node **renamed);

/*
 * Before the source of a library runs, makes each name that a define at its top level gives stand
 * for the one that starts with the name of the library. Does nothing for other sources.
 */
void core_own_definitions(istle_context *context, const struct node *program);

/*
 * After a fault in a program, gives back the names of the core or of the prelude that it was about
 * to define, so that those who go on, as the REPL does, still have them.
 */
void core_forget_names(istle_context *context);

/* Faults unless the code being evaluated can define a name: that of its file (ADR-027, ADR-073). */
istle_status core_check_definition(istle_context *context, const struct symbol *name);

/* Warns, under istle_lint, about each library that the current file uses in vain. */
void core_lint_uses(istle_context *context);

/* Carry out use and export, written at the top level of the source with this name, if any. */
istle_status core_use(istle_context *context, const struct symbol *source, const struct node *at);
istle_status core_export(istle_context *context, const struct node *at);

/* Faults for a source-path that stayed in the code, so was wrong or made by a macro (ADR-090). */
istle_status core_fault_source_path(istle_context *context, const struct node *operands);

/* Checks the source of a module by itself (ADR-047). Faults if it does not define an export. */
istle_status core_check_module(istle_context *context, const struct symbol *path,
                               const char *source, size_t length);

/* Whether a source is that of a module. */
bool core_is_module(const istle_context *context, const struct symbol *source);

/* Frees what a module holds, but not the module. */
void core_module_empty(struct module *module);

void core_modules_destroy(istle_context *context);

/* builtins.c */
void core_register_builtins(istle_context *context);

/* Fault unless a function received this many arguments, or a value of this type. */
istle_status core_check_count(istle_context *context, const char *name, size_t count,
                              size_t expected);
istle_status core_check_type(istle_context *context, const char *name, istle_value value,
                             istle_type type);

#endif
