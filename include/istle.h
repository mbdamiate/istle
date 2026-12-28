#ifndef ISTLE_H
#define ISTLE_H

/*
 * The internal API between the core and the code around it: the libraries of the standard library,
 * and the owners of contexts, which create them, such as the istle executable, the isolation
 * library and the tests. Libraries include no other header of the core, but for the few that work
 * on values directly, with istle_values.h (ADR-083).
 *
 * All of them are built together, so it can change in any version, and nothing here is promised to
 * code outside the project (ADR-082).
 *
 * Functions that can fault return a status and leave a message in the context. A fault is a defect,
 * such as a value of the wrong type, and ends the evaluation. What can go wrong in a correct
 * program is an error instead: a value like any other, made with istle_error. Running out of memory
 * is not reported: it aborts the process.
 *
 * A context must be used by one thread at a time. Reading code and expanding macros use the C stack
 * and expect the 8 MiB that main threads usually get.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* An independent instance of the language. */
typedef struct istle_context istle_context;

/*
 * An opaque value. It stays valid until the scope it was created in closes: the innermost one
 * opened with istle_scope_open, otherwise the library call that received or created it, otherwise
 * the context. It belongs to a single context.
 */
typedef const struct istle_slot *istle_value;

/* ISTLE_INCOMPLETE is a fault that only istle_evaluate reports. */
typedef enum { ISTLE_OK, ISTLE_FAULT, ISTLE_INCOMPLETE } istle_status;

typedef enum {
    ISTLE_NIL,
    ISTLE_BOOLEAN,
    ISTLE_INTEGER,
    ISTLE_FLOAT,
    ISTLE_STRING,
    ISTLE_BUFFER,
    ISTLE_SYMBOL,
    ISTLE_KEYWORD,
    ISTLE_LIST,
    ISTLE_VECTOR,
    ISTLE_TABLE,
    ISTLE_ERROR,
    ISTLE_FUNCTION,
    ISTLE_RESOURCE,
    ISTLE_FIBER,
    ISTLE_CELL,
    ISTLE_CHANNEL
} istle_type;

/*
 * The single entry point of a library. It calls istle_library_declare first, then registers the
 * library's functions and defines its other values.
 */
typedef istle_status istle_init(istle_context *context);

/*
 * A function provided by a library. *result starts as nil. To report an error, make it the result,
 * as in return istle_error(...). To fault, return istle_fault(...) or the status of another call
 * that faulted.
 */
typedef istle_status istle_function(istle_context *context, size_t count,
                                    const istle_value *arguments, istle_value *result);

/* --- For owners --- */

#define ISTLE_SEED_SIZE 16 /* in bytes */

/*
 * The seed decides how tables spread their keys, and so the order of their pairs. Give random bytes
 * from the operating system, different for each process and kept secret: otherwise, whoever chooses
 * the keys of a table can make it slow. The bytes are copied. NULL stands for a seed that is always
 * the same, only for tests and for programs that receive no data from outside.
 */
istle_context *istle_context_create(const unsigned char seed[ISTLE_SEED_SIZE]);
void istle_context_destroy(istle_context *context);

/* Runs a library's init function. */
istle_status istle_library_load(istle_context *context, istle_init *init);

/*
 * Runs an init function of the owner itself, as istle_library_load does with those of libraries,
 * but the names that it defines have no prefix (ADR-073), so programs write them without a use.
 */
istle_status istle_owner_load(istle_context *context, istle_init *init);

/*
 * Reads all of the source, then evaluates each expression in order. *result receives the value of
 * the last one. The name identifies the source in the messages of faults. If it is NULL, faults in
 * this code point to the nearest caller that has a name, or to nowhere if there is none.
 *
 * A discarded error is a fault. The values discarded are those of all expressions but the last, and
 * that one too if result is NULL.
 *
 * Returns when the source has been evaluated, even if fibers that it started have not ended. Fibers
 * only run inside this function, istle_run and istle_wait_for. A fault in any of them ends this
 * evaluation too; the others can still go on later.
 *
 * Returns ISTLE_INCOMPLETE, having evaluated nothing, when the source ends in the middle of an
 * expression, so that more text could complete it.
 */
istle_status istle_evaluate(istle_context *context, const char *name, const char *source,
                            size_t length, istle_value *result);

/*
 * Runs the fibers until all of them have ended. Call it again after a fault to go on with the ones
 * left. It faults too if those left wait for each other, or if one ended with an error that no
 * program received.
 *
 * Once a limit of steps or of time was reached, it faults without running anything, so a loop that
 * calls it until there is no fault has to look at istle_limit_reached.
 */
istle_status istle_run(istle_context *context);

/* What istle_check and istle_lint report. */
typedef enum {
    ISTLE_PROBLEM,     /* something that would fault if the code ran */
    ISTLE_NOT_CHECKED, /* a top-level form that needs a value that only running computes */
    ISTLE_WARNING      /* code that runs, but likely not as meant; only from istle_lint */
} istle_finding;

/*
 * Receives what istle_check and istle_lint find: its kind, and a message that starts with the
 * place, as that of a fault does. The message is valid only during the call.
 */
typedef void istle_check_report(istle_context *context, istle_finding finding, const char *message,
                                void *data);

/*
 * Reads, expands and compiles the source without running it, and reports each problem that running
 * it would fault on, in order (ADR-047). The modules that it uses are checked once each. Only the
 * definitions of macros, of functions and of fixed values are evaluated, so the macros of the code
 * can expand; the context keeps them, and is best used for a single check. Gives ISTLE_OK when the
 * check ran, whatever it found, and ISTLE_FAULT, with a message, only if the report is NULL.
 */
istle_status istle_check(istle_context *context, const char *name, const char *source,
                         size_t length, istle_check_report *report, void *data);

/*
 * Checks the source as istle_check does, and reports only warnings about the source itself, in
 * order (ADR-054): names that are never used and forms that do nothing. A name that starts with
 * unused- gives none. The problems are left out, but for that of a source that cannot be read, and
 * a source with a malformed form gives no warnings about names. Gives ISTLE_OK when it ran,
 * whatever it found, and ISTLE_FAULT, with a message, only if the name or the report is NULL.
 */
istle_status istle_lint(istle_context *context, const char *name, const char *source, size_t length,
                        istle_check_report *report, void *data);

/* What istle_check_names reports of a name (ADR-049). */
typedef enum {
    ISTLE_NAME_BUILT_IN,  /* a global of the core, a library or the owner, or a special form */
    ISTLE_NAME_FUNCTION,  /* a global whose define gives a function */
    ISTLE_NAME_MACRO,     /* a global whose define gives a macro */
    ISTLE_NAME_VALUE,     /* any other global that a define gives */
    ISTLE_NAME_PARAMETER, /* of a function or a macro */
    ISTLE_NAME_LOCAL,     /* of a let, a loop or a pattern */
    ISTLE_NAME_USE        /* a use of a name, not a definition */
} istle_name_kind;

/* A definition or a use. The strings are valid only during the call that reports it. */
typedef struct {
    istle_name_kind kind;
    const char *name;   /* as the source writes it */
    const char *source; /* of the place; NULL for a built-in or a source without a name */
    uint32_t line;      /* of the place, from 1 */
    uint32_t column;    /* of the place, from 1, in code points */
    uint32_t end_line;  /* of a local name: the last place where it is seen; 0 for others */
    uint32_t end_column;
    const char *parameters; /* of a function or a macro written in Istle, as text; or NULL */
    /*
     * Of a use: the definition, counted from 1 in the order reported; or 0, as for a built-in, but
     * for one that the source calls by another name, which use brought in.
     */
    size_t definition;
    bool exported;             /* of a global of a module: whether the module exports it */
    const char *documentation; /* of a global or a special form (ADR-050); or NULL */
} istle_name;

/* Receives each name that istle_check_names reports. */
typedef void istle_names_report(istle_context *context, const istle_name *name, void *data);

/*
 * Checks the source as istle_check does, and reports the built-ins, then each definition, then each
 * use of a name in the source and in the modules that it uses (ADR-049). A source that cannot be
 * read gives no names, not even the built-ins. The problems go to the report, which may be NULL to
 * leave them out. Gives ISTLE_OK when the check ran, and ISTLE_FAULT, with a message, only if names
 * is NULL or if a library faults as it defines the names that it left for later.
 */
istle_status istle_check_names(istle_context *context, const char *name, const char *source,
                               size_t length, istle_check_report *report, istle_names_report *names,
                               void *data);

/*
 * Reports each special form and each global name that has a value, in the order of their names
 * (ADR-051): as ISTLE_NAME_BUILT_IN when the core, a library or the owner defined it, and otherwise
 * as a function, a macro or a value. None has a place. The private names of modules are left out.
 * Faults if the report is NULL, or if a library faults as it defines the names that it left for
 * later.
 */
istle_status istle_global_names(istle_context *context, istle_names_report *report, void *data);

/* --- Limits, for code that is not trusted (ADR-055) --- */

/* What istle_limit_set limits. A new context only has the limit of nesting. */
typedef enum {
    ISTLE_LIMIT_MEMORY, /* bytes that the values and the code of the context take */
    ISTLE_LIMIT_STEPS, /* calls and turns of loops, and elements that some functions walk through */
    ISTLE_LIMIT_TIME,  /* milliseconds from now on, even while fibers wait or nothing runs */
    ISTLE_LIMIT_NESTING /* calls in progress at once in a fiber, 100,000 unless set */
} istle_limit;

/*
 * Sets a limit, which counts from now on, and 0 takes it away, or gives nesting its usual one.
 * Going beyond a limit is a fault, which programs cannot intercept. Faults if the value is
 * negative, or if there is no event loop, which has the clock, for a limit of time.
 *
 * Once the steps or the time are over, every evaluation faults, and so does istle_run, until the
 * limit is set again. After a fault for memory, evaluation goes on as soon as less is in use. A
 * function in C is not stopped in the middle: the fault comes when it returns. What libraries
 * allocate for themselves is not counted.
 */
istle_status istle_limit_set(istle_context *context, istle_limit limit, int64_t value);

/* Whether the latest fault is about a limit, and which one. Valid as long as the message is. */
bool istle_limit_reached(const istle_context *context, istle_limit *limit);

/*
 * For functions of libraries that can take long or allocate much for what a program gives them:
 * spends this many steps, and faults if a limit was reached or if allocating this many more bytes
 * would go beyond that of memory. It allocates nothing, and either count can be 0.
 */
istle_status istle_limit_spend(istle_context *context, uint64_t steps, size_t bytes);

/* --- Profiles (ADR-086) --- */

/* A call in progress when a sample was taken. */
typedef struct {
    const char *name;   /* of the function, up to its first dot; NULL outside any */
    const char *source; /* of the place in progress in it; NULL in C and in code without places */
    uint32_t line;      /* of that place, or 0 */
    uint32_t start;     /* the line where the body of the function starts, or 0 outside any */
} istle_profile_call;

/*
 * Receives a sample: the calls in progress, from the innermost one outwards, without those that a
 * tail call replaced, and only the innermost ones if there are very many. What was done outside any
 * call has a single one, whose name is in parentheses. The strings are valid as long as the
 * context, and their addresses tell them apart. The sample is one of time if istle_profile_ask
 * asked for it, and one of memory if the bytes are not 0: those allocated since the last one of
 * memory.
 */
typedef void istle_profile_sample(void *data, const istle_profile_call *calls, size_t count,
                                  bool is_time, uint64_t bytes);

/*
 * Gives the function a sample at the next step after each call of istle_profile_ask, and another
 * each time the context has allocated a few more kilobytes, until istle_profile_stop. A function in
 * C is not interrupted: the sample comes when it returns. To call when nothing runs in the context.
 */
void istle_profile_start(istle_context *context, istle_profile_sample *sample, void *data);

/* Asks for a sample. The only function that another thread can call, before istle_profile_stop. */
void istle_profile_ask(istle_context *context);

/* The bytes that the context allocated since istle_profile_start, those given back included. */
uint64_t istle_profile_allocated(const istle_context *context);

/* Ends the profile, if there is one. To call when nothing runs in the context, or never again. */
void istle_profile_stop(istle_context *context);

/*
 * Of the library terminal, for an owner whose handler of a signal ends the process afterwards: a
 * program that has the terminal then gives it back before the handler runs, as it does for the
 * signals that nothing handles. To call before the program runs.
 */
void istle_terminal_ends_with(int number);

/* --- Debugger (ADR-089) --- */

/* Why the program stopped. */
typedef enum {
    ISTLE_STOP_LINE,  /* a line that the owner chose */
    ISTLE_STOP_STEP,  /* the end of a step */
    ISTLE_STOP_FAULT, /* before the fault ends anything; the program cannot go on from it */
    ISTLE_STOP_ASKED  /* istle_debug_ask */
} istle_debug_reason;

/*
 * How to go on after a stop. The steps, from the second to the fourth, only stop in the same fiber,
 * while it lasts.
 */
typedef enum {
    ISTLE_WAY_CONTINUE, /* until the next stop */
    ISTLE_WAY_STEP,     /* to the next line, also in the functions that it calls */
    ISTLE_WAY_NEXT,     /* to the next line of the same call, or of its caller once it ends */
    ISTLE_WAY_FINISH,   /* to the caller, once the call ends */
    ISTLE_WAY_AS_BEFORE /* as if it had not stopped: a step in progress goes on */
} istle_debug_way;

/*
 * Called when the program stops, with the message of the fault or NULL. Nothing else runs until it
 * returns how to go on. Meanwhile, the functions below tell what the program was doing.
 */
typedef istle_debug_way istle_debug_report(istle_context *context, istle_debug_reason reason,
                                           const char *fault, void *data);

/* Whether to stop at a line that is about to run. Called for each of them, so it has to be fast. */
typedef bool istle_debug_line(const char *source, uint32_t line, void *data);

/*
 * Starts to debug what the context evaluates from here on, in the way given for the first stop,
 * until istle_debug_stop. To call before the context evaluates any source of the program: code that
 * exists already, as that of the libraries, never stops and has no names to show.
 */
void istle_debug_start(istle_context *context, istle_debug_way way, istle_debug_report *report,
                       istle_debug_line *line, void *data);

/*
 * Asks the program to stop at its next step, or while it waits. The only function that a handler of
 * a signal or another thread can call. A function in C is not interrupted.
 */
void istle_debug_ask(istle_context *context);

/* Ends the debugger, if there is one. To call when nothing runs in the context. */
void istle_debug_stop(istle_context *context);

/* What a fiber was doing when the program stopped. */
typedef enum {
    ISTLE_FIBER_RUNNING,
    ISTLE_FIBER_READY,
    ISTLE_FIBER_WAITS_TIME,
    ISTLE_FIBER_WAITS_STREAM,
    ISTLE_FIBER_WAITS_FIBER,
    ISTLE_FIBER_WAITS_SENDING,
    ISTLE_FIBER_WAITS_RECEIVING
} istle_debug_state;

typedef struct {
    istle_value fiber; /* for the functions below, valid until the report returns */
    uint64_t number;   /* in the order in which start made them, from 1; 0 for the program itself */
    istle_debug_state state;
    bool is_current;    /* whether it was running when the program stopped */
    uint64_t waits_for; /* the number of the fiber that it waits for */
} istle_debug_fiber;

/* The fibers that have not ended, the oldest first. To free with istle_free. */
void istle_debug_fibers(istle_context *context, istle_debug_fiber **fibers, size_t *count);

/* A call in progress. */
typedef struct {
    const char *name;   /* of the function, up to its first dot; NULL outside any */
    const char *source; /* of the place in progress; NULL in code of a library */
    uint32_t line;
    uint32_t column;
    const char *macro; /* when it made the code at that place, which is where it was called */
} istle_debug_call;

/* The calls of a fiber, from the innermost one outwards. To free with istle_free. */
void istle_debug_calls(istle_context *context, istle_value fiber, istle_debug_call **calls,
                       size_t *count);

/* Receives a local name, with NULL for a value that is no longer kept, after its last use. */
typedef void istle_debug_name(istle_context *context, const char *name, istle_value value,
                              void *data);

/*
 * Tells the local names that a call sees, by its place among the calls, from the innermost scope
 * outwards. Names that others hide, and those that macros made unique, are left out.
 */
void istle_debug_names(istle_context *context, istle_value fiber, size_t call,
                       istle_debug_name *report, void *data);

/* Gives the value of a global name as the file of a call sees it. Faults if it has none. */
istle_status istle_debug_global(istle_context *context, istle_value fiber, size_t call,
                                const char *name, istle_value *value);

/* --- Statistics of memory (ADR-088) --- */

/* What istle_memory_read counts, each with the name that istle_living_name gives. */
enum { ISTLE_LIVING_COUNT = 11 };

typedef struct {
    uint64_t in_use;                     /* bytes, as the limit of memory counts them */
    uint64_t living[ISTLE_LIVING_COUNT]; /* objects that exist, by type */
    uint64_t pool_objects;               /* freed ones, kept for the next of their size */
    uint64_t pool_bytes;
} istle_memory_statistics;

/* The name of a type: that of type-of without the colon, or frame or code. */
const char *istle_living_name(size_t index);

/* Only reads counters, so it takes no longer in a context that keeps much. */
void istle_memory_read(const istle_context *context, istle_memory_statistics *statistics);

/* The cells made by the same line. */
typedef struct {
    const char *source; /* valid as long as the context; NULL when no line of a source made them */
    uint32_t line;
    uint64_t count;
    uint64_t bytes; /* of the cells and of what they keep */
} istle_cell_place;

/*
 * Walks through what every cell keeps, and gives a line for each place that made cells, those that
 * keep the most first. *places has to be freed with istle_free. When it spends, it takes a step for
 * each object and can fault for a limit. Otherwise it never faults, so it can follow a fault.
 */
istle_status istle_cells_measure(istle_context *context, bool spends, istle_cell_place **places,
                                 size_t *count);

/* The message of the latest fault, valid until the next call that takes the context. */
const char *istle_fault_message(const istle_context *context);

/*
 * Gives the text of the module at a path, which use has already made relative to the current
 * directory, as a string or a buffer in *source. To refuse, it faults with a message that names the
 * path and says why. The data is the one given to istle_set_module_reader.
 */
typedef istle_status istle_module_reader(istle_context *context, const char *path, void *data,
                                         istle_value *source);

/* Sets the function that use calls to read a module (ADR-027). Without one, use faults. */
void istle_set_module_reader(istle_context *context, istle_module_reader *reader, void *data);

/*
 * Finds a module of a package for the source with this name, which uses it (ADR-090). The module is
 * the path that use gives after the name of the package, or NULL for the main one. Gives the path
 * of its file, from the current directory, as a string in *path, or faults.
 */
typedef istle_status istle_package_finder(istle_context *context, const char *source,
                                          const char *package, const char *module, void *data,
                                          istle_value *path);

/*
 * Resolves the segments . and .. of a path in place, as text and where it can, and leaves out empty
 * ones, as use does. The current directory becomes an empty path.
 */
void istle_path_normalize(char *path);

/* Sets the function that use calls to find packages. Without one, using them faults. */
void istle_set_package_finder(istle_context *context, istle_package_finder *finder, void *data);

/*
 * Faults if the source with this name cannot name a path, which use or source-path has already made
 * relative to the current directory (ADR-092).
 */
typedef istle_status istle_path_checker(istle_context *context, const char *source,
                                        const char *path, void *data);

/* Sets the function that looks at the paths in sources. Without one, any path will do. */
void istle_set_path_checker(istle_context *context, istle_path_checker *checker, void *data);

/*
 * Reads a source as data, and gives a list of its forms without evaluating any. A name in it is a
 * symbol, whatever it means in code.
 */
istle_status istle_read(istle_context *context, const char *name, const char *source, size_t length,
                        istle_value *forms);

/*
 * Faults with a message that starts with the place of an element, counted from 0, of a list or a
 * vector that came from istle_read. Without a place, the message is alone.
 */
istle_status istle_fault_at(istle_context *context, istle_value sequence, size_t index,
                            const char *message);

/* --- Scopes --- */

/*
 * Closing a scope releases every value created since it was opened. Scopes nest, and closing one
 * closes those opened after it. A library function closes only the scopes it opened; those left
 * open close when it returns.
 */
typedef size_t istle_scope;

istle_scope istle_scope_open(const istle_context *context);
void istle_scope_close(istle_context *context, istle_scope scope);

/*
 * Keeps a value beyond the scope it belongs to. Returns another handle to it, valid until
 * istle_unpin or the end of the context, which releases the values still pinned.
 */
istle_value istle_pin(istle_context *context, istle_value value);

/* Takes a handle that istle_pin returned, or NULL, which it ignores. */
void istle_unpin(istle_value pinned);

/* --- Memory --- */

/* The allocator of the core, shared by all contexts. These never return NULL. */
void *istle_allocate(size_t size);
void *istle_reallocate(void *memory, size_t size); /* memory may be NULL */
void istle_free(void *memory);                     /* ignores NULL */

/* --- For init functions --- */

/*
 * Every name that the library defines from here on, in C or in Istle, starts with this name and a
 * slash (ADR-073): slice of the library text is text/slice. Programs write it after (use text). The
 * functions below that define a name take it without the prefix, and those that read one take the
 * whole name. Only the names of the library prelude have no prefix. The name is that of a symbol,
 * without a slash.
 */
istle_status istle_library_declare(istle_context *context, const char *name);

/*
 * Faults unless the library with this name is already loaded. A library that uses the names of
 * another calls this right after istle_library_declare.
 */
istle_status istle_library_require(istle_context *context, const char *name);

/*
 * How many arguments a function takes, and the whole message of the fault when a call gives another
 * count, as in "text/slice: expected a text, a start and perhaps an end". The core checks it when
 * the call runs, before the function does, and istle_check without running it (ADR-083).
 */
typedef struct {
    size_t minimum;
    size_t maximum; /* ISTLE_ANY_COUNT for no limit */
    const char *fault;
} istle_arguments;

#define ISTLE_ANY_COUNT SIZE_MAX

/* A function that a library defines. The documentation is as istle_documentation_set takes it. */
typedef struct {
    const char *name;
    istle_function *function;
    istle_arguments arguments;
    const char *documentation; /* or NULL */
} istle_definition;

/* Registers functions. The definitions must outlive the context, so they are usually static. */
istle_status istle_functions_register(istle_context *context, size_t count,
                                      const istle_definition *definitions);

/* Registers a function that checks by itself how many arguments it was given. */
istle_status istle_function_register(istle_context *context, const char *name,
                                     istle_function *function);

/*
 * Lists names that the library defines only when something first uses one of them (ADR-062), which
 * saves the time of evaluating a source that most programs do not need. The function defines all of
 * them then, as an init function does, but without istle_library_declare. Until that, nothing tells
 * them from names with values, but that their memory is not taken yet. They are also defined before
 * anything gives another value to a name that was there when the library was loaded.
 *
 * The function can run in the middle of an evaluation, whose limits of steps and of time it does
 * not spend. If it faults, so does what used the name, and the next use runs it again. It faults if
 * one of the names is left without a value. The names are copied. If one of them already has a
 * value, the function runs at once.
 */
istle_status istle_names_define_later(istle_context *context, size_t count,
                                      const char *const *names, istle_init *define);

/* --- Global names --- */

/*
 * Gives the name a value, which programs see as one of the language. In an init function the name
 * gets the prefix of the library. Faults if the name is not valid.
 */
istle_status istle_global_define(istle_context *context, const char *name, istle_value value);

/* Gives the value of a whole name, as text/slice. Faults if it has none. */
istle_status istle_global_get(istle_context *context, const char *name, istle_value *result);

/*
 * Says what a global name is for, as the text of a define does (ADR-050), until the name gets
 * another value. In an init function the name gets the prefix of the library. The text is Markdown,
 * and is copied. Faults if the name has no value, or if the text is not valid UTF-8.
 */
istle_status istle_documentation_set(istle_context *context, const char *name, const char *text);

/* --- Values --- */

istle_type istle_type_of(istle_value value);

istle_value istle_nil(istle_context *context);
istle_value istle_boolean(istle_context *context, bool value);
istle_value istle_integer(istle_context *context, int64_t value);

/* Faults if the number is infinite or not a number, which the language does not have. */
istle_status istle_float(istle_context *context, double value, istle_value *result);

/* Copies the bytes. Faults if they are not valid UTF-8. */
istle_status istle_string(istle_context *context, const char *bytes, size_t length,
                          istle_value *result);

/* Copies the bytes, which can be any. */
istle_value istle_buffer(istle_context *context, const char *bytes, size_t length);

/* Copies the name, which comes without the colon. Faults if a keyword cannot have it. */
istle_status istle_keyword(istle_context *context, const char *name, istle_value *result);

/* The elements may be NULL when there are none. */
istle_value istle_vector(istle_context *context, size_t count, const istle_value *elements);

/* The pairs are each key followed by its value. When a key repeats, the last value stays. */
istle_value istle_table(istle_context *context, size_t pair_count, const istle_value *pairs);

/* The getters fault when the value has another type; integers and floats do not convert. */
istle_status istle_get_boolean(istle_context *context, istle_value value, bool *result);
istle_status istle_get_integer(istle_context *context, istle_value value, int64_t *result);
istle_status istle_get_float(istle_context *context, istle_value value, double *result);

/*
 * The bytes live as long as the value. A null byte follows them, but they may also contain null
 * bytes.
 */
istle_status istle_get_string(istle_context *context, istle_value value, const char **bytes,
                              size_t *length);

/* The bytes live as long as the value. */
istle_status istle_get_buffer(istle_context *context, istle_value value, const char **bytes,
                              size_t *length);

/* The name has no colon and lives as long as the context. */
istle_status istle_get_keyword(istle_context *context, istle_value value, const char **name);

/*
 * The elements of a list or a vector, in order. *elements is a new array of *count handles, or NULL
 * when there are none, which the caller frees with istle_free. Faults if the value is neither.
 */
istle_status istle_get_elements(istle_context *context, istle_value sequence, size_t *count,
                                istle_value **elements);

/*
 * The pairs of a table, each key followed by its value, in no particular order. *pairs is a new
 * array of 2 * *pair_count handles, or NULL when there are none, which the caller frees with
 * istle_free. Faults if the value is not a table.
 */
istle_status istle_get_pairs(istle_context *context, istle_value table, size_t *pair_count,
                             istle_value **pairs);

/* *result is nil when the table does not have the key. */
istle_status istle_table_get(istle_context *context, istle_value table, istle_value key,
                             istle_value *result);

/*
 * A string with the value written as in source code; a string gets quotes and escapes. When it
 * would go beyond a limit, it ends early, and the next step of the program faults.
 */
istle_value istle_to_text(istle_context *context, istle_value value);

/* --- Streams --- */

typedef enum {
    ISTLE_STREAM_READY,     /* count bytes were read or written, or the stream was closed */
    ISTLE_STREAM_END,       /* there is nothing more to read */
    ISTLE_STREAM_NOT_READY, /* nothing was done yet; wait says what to watch */
    ISTLE_STREAM_ERROR      /* error holds the value that says what went wrong */
} istle_stream_state;

/*
 * What a stream that is not ready waits for, or any other wait. With both a descriptor and a
 * timeout, whichever comes first ends it, and whoever waited finds out which by trying again.
 */
typedef struct {
    int descriptor;  /* of the operating system; -1 when there is none to watch */
    bool writing;    /* whether to wait until it can be written, instead of read */
    int64_t timeout; /* the longest wait, in milliseconds; 0 for no limit, and never negative */
} istle_wait;

typedef struct {
    istle_stream_state state;
    size_t count;
    istle_wait wait;
    istle_value error;
} istle_stream_answer;

/*
 * How a library implements a stream. The operations never block. They fill in the answer, which
 * starts as ready, with a count of 0, nothing to wait for and no error, and they return ISTLE_OK
 * unless they fault.
 *
 * read and write are NULL when the stream does not support them. They are only called with room for
 * at least one byte, or with at least one byte to write, and ready then means a count of at least
 * one. None of them is called again once the stream is closed, which happens when close answers
 * anything but not ready. A NULL close has nothing to do.
 */
typedef struct {
    istle_status (*read)(istle_context *context, void *data, char *bytes, size_t capacity,
                         istle_stream_answer *answer);
    istle_status (*write)(istle_context *context, void *data, const char *bytes, size_t length,
                          istle_stream_answer *answer);
    istle_status (*close)(istle_context *context, void *data, istle_stream_answer *answer);
} istle_stream_operations;

/*
 * Use a stream from C, as libraries that build one stream on top of another do. They fault if the
 * value is not a stream, if it is closed or if it does not support the operation. Closing a closed
 * stream does nothing.
 */
istle_status istle_stream_read(istle_context *context, istle_value stream, char *bytes,
                               size_t capacity, istle_stream_answer *answer);
istle_status istle_stream_write(istle_context *context, istle_value stream, const char *bytes,
                                size_t length, istle_stream_answer *answer);
istle_status istle_stream_close(istle_context *context, istle_value stream,
                                istle_stream_answer *answer);

/* --- Waiting --- */

/*
 * Pauses the fiber that called the current function until the wait is over, while the others run.
 * Then it calls next with these arguments, and the result of next takes the place of the one of
 * the current function. next can pause again. With nothing to wait for, or without an event loop,
 * the others only get a turn, so next has to check whether it can go on.
 *
 * Only for an istle_function, which must return the status right away, as in
 * return istle_pause(...). An operation of a stream answers that it is not ready instead.
 */
istle_status istle_pause(istle_context *context, const istle_wait *wait, istle_function *next,
                         size_t count, const istle_value *arguments);

/*
 * Runs the other fibers until the wait is over. With nothing to wait for, or without an event loop,
 * each of them only gets a turn. Faults if one of them does, and can then be called again.
 *
 * The function that calls this does not pause. If another one calls it meanwhile, this only returns
 * after that one does. Where a fiber can pause, prefer istle_pause.
 */
istle_status istle_wait_for(istle_context *context, const istle_wait *wait);

/*
 * Ends the wait of every fiber that waits for this descriptor, as if it were ready, so that they
 * try again. Call it right before closing a descriptor that istle_pause or istle_wait_for may be
 * waiting for, or they could wait forever. Whoever waits for a stream needs no help: closing the
 * stream already does this.
 */
istle_status istle_wake(istle_context *context, int descriptor);

/* What can be done with a descriptor. */
typedef struct {
    int descriptor;
    bool reading;
    bool writing;
} istle_event;

/*
 * How a library implements an event loop. It knows nothing about fibers: the core tells it which
 * descriptors to watch and how long to wait, and it tells the core which ones are ready.
 *
 * watch replaces what is watched about a descriptor, which is nothing when the event has neither
 * reading nor writing. The descriptor may already be closed. It sets *always_ready, which starts as
 * false, if the descriptor cannot be watched because it never has to wait, as that of a file.
 *
 * wait fills in up to capacity events, which are at least one, and their count, which starts as 0.
 * A descriptor that failed is ready for everything. It sleeps until there is some event or the
 * timeout passes, though it may also return earlier without any. The timeout is in milliseconds: 0
 * does not sleep at all, and -1 has no limit.
 *
 * now reads the clock that timeouts follow, in whole milliseconds since any moment. It is never
 * negative and never goes back.
 *
 * release, which may be NULL, is called when the context is destroyed. Of this API, it can only use
 * istle_unpin and istle_free.
 */
typedef struct {
    istle_status (*watch)(istle_context *context, void *data, const istle_event *event,
                          bool *always_ready);
    istle_status (*wait)(istle_context *context, void *data, int64_t timeout, istle_event *events,
                         size_t capacity, size_t *count);
    int64_t (*now)(void *data);
    void (*release)(void *data);
} istle_event_loop;

/*
 * Gives the context its event loop, which must outlive it and takes over the data. Faults if there
 * is one already. Without any, a fiber that waits tries again after the others.
 */
istle_status istle_event_loop_set(istle_context *context, const istle_event_loop *event_loop,
                                  void *data);

/* --- Resources --- */

/*
 * A type of value that belongs to a library, such as a file. It must outlive the contexts that use
 * it, so it is usually static. Its address tells it from the others.
 *
 * release, which may be NULL, is called exactly once, when nothing refers to the resource anymore.
 * If the resource is a stream, it may not have been closed. Of this API, release can only use
 * istle_unpin and istle_free.
 */
typedef struct {
    const char *name; /* such as "file", for messages */
    void (*release)(void *data);
    const istle_stream_operations *stream; /* NULL when it is not a stream */
} istle_resource_type;

/* Creates a resource, which takes over the data. */
istle_value istle_resource(istle_context *context, const istle_resource_type *type, void *data);

/* Faults if the value is not a resource of this type. */
istle_status istle_get_resource(istle_context *context, istle_value value,
                                const istle_resource_type *type, void **data);

/* --- Errors and faults --- */

/*
 * Creates an error. The kind names a keyword, such as "not-found", the message is UTF-8, and the
 * details are a table, or NULL for none. Faults if any of them is not valid.
 */
istle_status istle_error(istle_context *context, const char *kind, const char *message,
                         istle_value details, istle_value *result);

/* A table with the keys :kind, :message and, if the error has details, :context. */
istle_status istle_error_data(istle_context *context, istle_value error, istle_value *result);

/* Records the message of a fault, which is copied, and returns ISTLE_FAULT. */
istle_status istle_fault(istle_context *context, const char *message);

#ifdef __cplusplus
}
#endif

#endif
