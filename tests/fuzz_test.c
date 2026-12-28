#define _DEFAULT_SOURCE   /* glibc hides parts of POSIX from -std=c11 */
#define _XOPEN_SOURCE 700 /* and these are for posix_openpt */
#define _DARWIN_C_SOURCE  /* and so does macOS */

#include "../cli/layout.h"
#include "../libraries/terminal/keys.h"
#include "../libraries/terminal/screen.h"
#include "internal.h"
#include "terminal_emulator.h"
#include "use.h"

#include <dirent.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/*
 * Runs code that nobody wrote, under the sanitizers: the programs of tests/lang/ with random
 * changes, laid out as istle format would (ADR-053), checked without running them (ADR-047), then
 * run on the machine and on the tree walker that is its oracle, which must do the same, and run
 * once more in a context of their own (ADR-056), which must never reach who called it; random
 * calls that share their values, random values that are written and read back, random patterns that
 * a second engine looks for too (ADR-059), random requests to an HTTP server, random frames of
 * WebSocket (ADR-065), random bytes as the keys of a terminal and random screens on one (ADR-068),
 * random command lines and random calls to the functions of files and processes. Runs from the root
 * of the repository.
 *
 *     fuzz_test                     a short run, as part of make test
 *     fuzz_test <seed> <count>      this many cases, from a seed on
 *     fuzz_test <seed> <seconds>s   cases for this long
 *
 * Each case depends only on its seed and on the files in tests/lang/. When one fails, its seed is
 * shown. A changed program is also saved next to the executable, and a single case of calls shows
 * each one before it runs.
 */

istle_init istle_event_loop_init;
istle_init istle_clock_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_text_init;
istle_init istle_json_init;
istle_init istle_binary_init;
istle_init istle_text_patterns_init;
istle_init istle_cryptography_init;
istle_init istle_networking_init;
istle_init istle_http_init;
istle_init istle_websockets_init;
istle_init istle_tls_init;
istle_init istle_files_init;
istle_init istle_system_init;
istle_init istle_dates_init;
istle_init istle_command_line_init;
istle_init istle_randomness_init;
istle_init istle_isolation_init;
istle_init istle_sqlite_init;
istle_init istle_compression_init;
istle_init istle_terminal_init;

/* --- Random numbers --- */

static uint64_t state;

static uint64_t next_random(void) { /* SplitMix64 */
    uint64_t bits = state += 0x9E3779B97F4A7C15;
    bits = (bits ^ bits >> 30) * 0xBF58476D1CE4E5B9;
    bits = (bits ^ bits >> 27) * 0x94D049BB133111EB;
    return bits ^ bits >> 31;
}

/* A number below the limit, which is not zero. */
static size_t below(size_t limit) { return (size_t)(next_random() % limit); }

/* --- Programs as tokens --- */

struct token {
    const char *bytes;
    size_t length;
};

struct tokens {
    struct token *items;
    size_t count;
    size_t capacity;
};

/* A range of tokens, such as a form. */
struct range {
    size_t start;
    size_t end;
};

static void add_token(struct tokens *tokens, struct token token) {
    tokens->items = core_make_room(tokens->items, tokens->count, &tokens->capacity, sizeof token);
    tokens->items[tokens->count++] = token;
}

static bool is_one_of(char byte, const char *bytes) {
    return byte != '\0' && strchr(bytes, byte) != NULL;
}

static bool is_space(struct token token) { return is_one_of(token.bytes[0], " \t\r\n;"); }

static size_t token_length(const char *bytes) {
    static const char spaces[] = " \t\r\n";
    size_t length = 1;
    if (bytes[0] == ';') {
        return strcspn(bytes, "\n");
    }
    if (is_one_of(bytes[0], spaces)) {
        return strspn(bytes, spaces);
    }
    if (bytes[0] == '"') {
        while (bytes[length] != '\0' && bytes[length] != '"') {
            length += bytes[length] == '\\' && bytes[length + 1] != '\0' ? 2 : 1;
        }
        return bytes[length] == '"' ? length + 1 : length;
    }
    if (is_one_of(bytes[0], "()[]")) {
        return 1;
    }
    while (bytes[length] != '\0' && !is_one_of(bytes[length], " \t\r\n;()[]\"")) {
        length++;
    }
    return length;
}

/* The tokens point into the source. */
static struct tokens split(const char *source) {
    static const char digits[] = "0123456789";
    struct tokens tokens = {0};
    while (*source != '\0') {
        size_t length = token_length(source);
        struct token token = {.bytes = source, .length = length};
        if (length >= 4 && length <= 7 && strspn(source, digits) == length) {
            token.length = 2; /* a smaller number, since many of these make programs repeat */
        }
        add_token(&tokens, token);
        source += length;
    }
    return tokens;
}

/* The form that starts at a token, or just that token if it starts none. */
static struct range form_at(const struct tokens *tokens, size_t start) {
    size_t depth = 0;
    for (size_t i = start; i < tokens->count; i++) {
        char first = tokens->items[i].bytes[0];
        depth += first == '(' || first == '[' ? 1 : 0;
        if ((first == ')' || first == ']') && depth > 0) {
            depth--;
        }
        if (depth == 0) {
            return (struct range){.start = start, .end = i + 1};
        }
    }
    return (struct range){.start = start, .end = start + 1};
}

static struct range random_form(const struct tokens *tokens) {
    size_t start = below(tokens->count);
    while (start + 1 < tokens->count && is_space(tokens->items[start])) {
        start++;
    }
    return form_at(tokens, start);
}

/* --- Changes --- */

enum { MAX_FILES = 256, MAX_TOKENS = 20000 };

static struct tokens files[MAX_FILES]; /* those of tests/lang/ */
static size_t file_count;

/* Values at the limits, and pieces that fit in many places. */
static const char *const interesting[] = {
    "0",
    "1",
    "-1",
    "2",
    "255",
    "256",
    "1.5",
    "-0.0",
    "1e308",
    "5e-324",
    "4611686018427387904",
    "9223372036854775807",
    "-9223372036854775808",
    "nil",
    "true",
    "false",
    "()",
    "[]",
    "(table)",
    "(cell [])",
    "(channel)",
    "(channel 2)",
    "(receive (channel) 3)",
    "(send (channel) 1 3)",
    "(receive-any [(channel) (channel 1)] 3)",
    "\"\"",
    "\"\\n\"",
    ":key",
    "(quote name)",
    "(quote (1 (2) [3]))",
    "(buffer 255 0)",
    "(error :kind \"text\")",
    "(function (x) x)",
    "(function ((rest all)) all)",
    "(start pause)",
    "(wait (start-supervised first 1))",
    "(start-supervised (function () (/ 1 0)))",
    "(pause)",
    "(cancel (start pause))",
    "(wait (start pause) 0)",
    "(wait (start clock/sleep 5) 1)",
    "(try 1)",
    "(fault \"text\")",
    "(fault \"text\" :here)",
    "(assert (= 1 1) \"text\")",
    "+",
    "first",
    "(unique-symbol (quote x))",
    "(template (a (unquote 1) (unquote-splicing [2 3])))",
    "(expand (quote (when a b)))",
    "(isolation/evaluate \"(+ 1 2)\")",
    "(isolation/evaluate \"(loop () (again))\" (table :steps 100))",
    "(isolation/evaluate \"[a (cell a)]\" (table :values (table :a 1)))",
    "(clock/sleep 1)",
    "(text/split \"a,b\" \",\")",
    "(text/slice \"abc\" 1)",
    "(text/number \"12\")",
    "(/ 7 2)",
    "(round 2.5)",
    "(loop (i 0) (if (< i 3) (again (+ i 1)) i))",
    "(again 1)",
    "[a b]",
    "[a (rest b)]",
    "[a [b c]]",
    "(table :a a)",
    "(table \"k\" [a] 1 b)",
    "(let ([a b] [1 2]) b)",
    "(let ((table :a a) (table :a 1)) a)",
    "(loop ([a b] [1 2] c b) (if (< a 3) (again [(+ a 1) b] a) c))",
    "((function ([a (rest b)]) b) [1 2 3])",
    "(expand (quote (let ([a (rest b)] c) b)))",
    "(match 1 1 2 a a)",
    "(match [1 2] [] 0 [a] a [a (rest b)] b)",
    "(match (table :a 1) (table :a (or 1 2) :b b) b (table :a a) a)",
    "(match (error :kind \"text\") (error :other) 1 (error kind message data) [kind data])",
    "(match 5 (where a (> a 9)) a (where [a] a) a a (- a))",
    "(loop (i 0) (match i 3 i n (again (+ n 1))))",
    "(expand (quote (match a [b] b (where c d) e)))",
    "(match 1 (type :float) 0 (type (or :integer :string) a) a)",
    "(match [1 [2]] [(type :integer a) (type :vector [b])] [a b] (type :list) 0)",
    "(match (error :kind \"text\") (where (type :error a) (= a 1)) 1 (type :error b) b)",
    "(type :integer a)",
    "(type (or :nil :list) [a b])",
    "(type :table (table :a a))",
    "match",
    "(or 1 :key)",
    "(error :kind a b)",
    "(where a true)",
    "(",
    ")",
    "[",
    "]",
    "'",
    "\"",
    ":",
    "quote",
    "define",
    "macro",
    "(rest x)",
    "(define x \"text\" 1)",
    "(define x \"a\n  b\" (macro () 1))",
    "(documentation x)",
    "(documentation if)",
    "documentation",
    "(use \"m\")",
    "(use \"m\" x)",
    "(use \"../m\" first)",
    "(use json)",
    "(use text trim)",
    "(use sequences sum first)",
    "(use none)",
    "terminal/take",
    "text/none",
    "(export x)",
    "(export first)",
    "use",
    "export",
};

/* Replaces a range of the program with tokens from anywhere. */
static void replace(struct tokens *program, struct range range, const struct token *with,
                    size_t count) {
    struct tokens changed = {0};
    static const struct token space = {.bytes = " ", .length = 1};
    for (size_t i = 0; i < range.start; i++) {
        add_token(&changed, program->items[i]);
    }
    add_token(&changed, space);
    for (size_t i = 0; i < count; i++) {
        add_token(&changed, with[i]);
    }
    add_token(&changed, space);
    for (size_t i = range.end; i < program->count; i++) {
        add_token(&changed, program->items[i]);
    }
    istle_free(program->items);
    *program = changed;
}

static void change(struct tokens *program) {
    struct range range = random_form(program);
    size_t choice = below(10);
    if (choice == 0) { /* leaves the form out */
        replace(program, range, NULL, 0);
        return;
    }
    if (choice <= 2) { /* puts the next one before it */
        range.end = range.start;
    }
    if (choice <= 5) {
        const char *text = interesting[below(sizeof interesting / sizeof interesting[0])];
        struct token token = {.bytes = text, .length = strlen(text)};
        replace(program, range, &token, 1);
        return;
    }
    const struct tokens *source = choice == 6 ? program : &files[below(file_count)];
    struct range form = random_form(source);
    replace(program, range, source->items + form.start, form.end - form.start);
}

/* Has the sources of the programs, which outlive the contexts that run them. */
static istle_context *program_context;

static struct string *join_tokens(const struct tokens *tokens) {
    size_t length = 0;
    for (size_t i = 0; i < tokens->count; i++) {
        length += tokens->items[i].length;
    }
    struct string *joined = core_string_new(program_context, length);
    char *end = joined->bytes;
    for (size_t i = 0; i < tokens->count; i++) {
        memcpy(end, tokens->items[i].bytes, tokens->items[i].length);
        end += tokens->items[i].length;
    }
    return joined;
}

static struct string *make_program(void) {
    struct tokens program = {0};
    const struct tokens *file = &files[below(file_count)];
    for (size_t i = 0; i < file->count; i++) {
        add_token(&program, file->items[i]);
    }
    for (size_t i = below(6) + 1; i > 0 && program.count < MAX_TOKENS; i--) {
        change(&program);
    }
    struct string *source = join_tokens(&program);
    istle_free(program.items);
    if (source->length > 0 && below(5) == 0) { /* breaks names, strings and UTF-8 */
        source->bytes[below(source->length)] = (char)next_random();
    }
    return source;
}

/* --- Running programs --- */

/*
 * What a program did: what it wrote, then its value or its fault, and the faults of the fibers it
 * left. The machine and the tree walker that is its oracle must do the same (ADR-033).
 */
static struct transcript {
    char *bytes;
    size_t length;
    size_t capacity;
} transcript;

static size_t writes; /* of the program so far, which decide when the stream is not ready */

static void note(const char *bytes, size_t length) {
    for (size_t i = 0; i < length; i++) {
        transcript.bytes =
            core_make_room(transcript.bytes, transcript.length, &transcript.capacity, 1);
        transcript.bytes[transcript.length++] = bytes[i];
    }
}

/* Accepts everything, sometimes a little at a time and after a wait. */
static istle_status write_nowhere(istle_context *context, void *data, const char *bytes,
                                  size_t length, istle_stream_answer *answer) {
    (void)context;
    (void)data;
    if (writes++ % 3 == 0) {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait.descriptor = -1;
    } else {
        answer->count = length < 7 ? length : 7;
        note(bytes, answer->count);
    }
    return ISTLE_OK;
}

/* Fails the process, and so the program, when something that must always hold does not. */
static void require(bool condition, const char *what) {
    if (!condition) {
        fprintf(stderr, "fuzz: %s\n", what);
        _exit(1);
    }
}

/* Gives a changed program as the text of almost any module, up to a number of them. */
static istle_status read_any_module(istle_context *context, const char *path, void *data,
                                    istle_value *source) {
    (void)path;
    size_t *reads = data;
    if (++*reads > 20 || below(8) == 0) {
        return istle_fault(context, "fuzz: no such module");
    }
    struct string *text = make_program();
    *source = istle_buffer(context, text->bytes, text->length);
    core_release_object(program_context, text);
    return ISTLE_OK;
}

/*
 * A clock for the programs, in milliseconds. With the real one, a busy machine could wake a fiber
 * that sleeps before or after another one writes, and the two evaluators would seem to differ. This
 * one moves by how long the event loop would sleep, by at least one at each look for events, and by
 * one each time that a program reads it, so that a program that waits for it goes on.
 */
static int64_t simulated_time;

static void pass_time(int64_t milliseconds) {
    simulated_time =
        simulated_time > INT64_MAX - milliseconds ? INT64_MAX : simulated_time + milliseconds;
}

static istle_status watch_nothing(istle_context *context, void *data, const istle_event *event,
                                  bool *always_ready) {
    (void)data;
    (void)event;
    (void)always_ready;
    return istle_fault(context, "fuzz: a program has no descriptors");
}

static istle_status wait_simulated(istle_context *context, void *data, int64_t timeout,
                                   istle_event *events, size_t capacity, size_t *count) {
    (void)data;
    (void)events;
    (void)capacity;
    (void)count;
    if (timeout < 0) {
        return istle_fault(context, "fuzz: nothing would ever end this wait");
    }
    pass_time(timeout > 0 ? timeout : 1);
    return ISTLE_OK;
}

static int64_t now_simulated(void *data) {
    (void)data;
    return simulated_time;
}

/* Receives when to stop waiting. */
static istle_status sleep_until(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    (void)result;
    int64_t deadline;
    if (istle_get_integer(context, arguments[0], &deadline) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (deadline <= simulated_time) {
        return ISTLE_OK;
    }
    istle_wait wait = {.descriptor = -1, .timeout = deadline - simulated_time};
    return istle_pause(context, &wait, sleep_until, count, arguments);
}

static istle_status sleep_simulated(istle_context *context, size_t count,
                                    const istle_value *arguments, istle_value *result) {
    int64_t milliseconds;
    if (count != 1) {
        return istle_fault(context, "clock/sleep: expected an integer, the number of milliseconds");
    }
    if (istle_get_integer(context, arguments[0], &milliseconds) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (milliseconds <= 0) {
        return ISTLE_OK;
    }
    istle_value deadline = istle_integer(context, milliseconds > INT64_MAX - simulated_time
                                                      ? INT64_MAX
                                                      : simulated_time + milliseconds);
    return sleep_until(context, 1, &deadline, result);
}

static istle_status time_simulated(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    (void)arguments;
    if (count != 0) {
        return istle_fault(context, "expected no arguments");
    }
    pass_time(1);
    *result = istle_integer(context, simulated_time);
    return ISTLE_OK;
}

/* In place of the event loop and the clock. */
static istle_status simulated_clock_init(istle_context *context) {
    static const istle_event_loop event_loop = {
        .watch = watch_nothing, .wait = wait_simulated, .now = now_simulated};
    simulated_time = 0;
    if (istle_library_declare(context, "clock") != ISTLE_OK ||
        istle_event_loop_set(context, &event_loop, NULL) != ISTLE_OK ||
        istle_function_register(context, "sleep", sleep_simulated) != ISTLE_OK ||
        istle_function_register(context, "running-time", time_simulated) != ISTLE_OK ||
        istle_function_register(context, "current-time", time_simulated) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return ISTLE_OK;
}

/* The library standard-streams, with an output that takes everything and writes it nowhere. */
static istle_status silent_streams_init(istle_context *context) {
    static const istle_stream_operations operations = {.write = write_nowhere};
    static const istle_resource_type type = {.name = "nowhere", .stream = &operations};
    if (istle_library_declare(context, "standard-streams") != ISTLE_OK ||
        istle_global_define(context, "output", istle_resource(context, &type, NULL)) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "print", print_nothing);
}

/*
 * For a program, which must do the same on both evaluators, or for calls, which also have
 * randomness, cryptography and the real clock.
 */
static istle_context *create_context(bool tree_walker, bool for_calls) {
    static size_t module_reads;
    istle_context *context = istle_context_create(NULL);
    context->tree_walker = tree_walker;
    module_reads = 0;
    istle_set_module_reader(context, read_any_module, &module_reads);
    require((for_calls ? istle_library_load(context, istle_event_loop_init) == ISTLE_OK &&
                             load_and_use(context, istle_clock_init, "clock") == ISTLE_OK
                       : load_and_use(context, simulated_clock_init, "clock") == ISTLE_OK) &&
                istle_library_load(context, istle_prelude_init) == ISTLE_OK &&
                load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK &&
                load_and_use(context, istle_text_init, "text") == ISTLE_OK &&
                load_and_use(context, istle_json_init, "json") == ISTLE_OK &&
                load_and_use(context, istle_binary_init, "binary") == ISTLE_OK &&
                load_and_use(context, istle_text_patterns_init, "text-patterns") == ISTLE_OK &&
                load_and_use(context, istle_dates_init, "dates") == ISTLE_OK &&
                load_and_use(context, istle_command_line_init, "command-line") == ISTLE_OK &&
                load_and_use(context, istle_isolation_init, "isolation") == ISTLE_OK &&
                load_and_use(context, istle_compression_init, "compression") == ISTLE_OK &&
                (!for_calls ||
                 (load_and_use(context, istle_randomness_init, "randomness") == ISTLE_OK &&
                  load_and_use(context, istle_cryptography_init, "cryptography") == ISTLE_OK)) &&
                load_and_use(context, silent_streams_init, "standard-streams") == ISTLE_OK,
            "cannot prepare the context");
    return context;
}

static void note_fault(istle_context *context) {
    const char *message = istle_fault_message(context);
    require(message[0] != '\0', "a fault has no message");
    note("\nfault: ", 8);
    note(message, strlen(message));
}

/* The names that a program left, without places (ADR-051). */
static void global_name_report(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    require(name->name != NULL && name->name[0] != '\0' && name->kind <= ISTLE_NAME_VALUE &&
                name->source == NULL,
            "a global name is not well formed");
    (*(size_t *)data)++;
}

/* A sequence of its own, so that the program finds the same random numbers in the debugger. */
static uint64_t debug_state;

static size_t debug_below(size_t limit) {
    debug_state = debug_state * UINT64_C(6364136223846793005) + UINT64_C(1442695040888963407);
    return (size_t)((debug_state >> 33) % limit);
}

static void look_at_name(istle_context *context, const char *name, istle_value value, void *data) {
    (void)data;
    require(name[0] != '\0', "a local name is not well formed");
    if (value != NULL) {
        const char *text;
        size_t length;
        require(istle_get_string(context, istle_to_text(context, value), &text, &length) ==
                    ISTLE_OK,
                "a local value has no text");
    }
}

/* Looks at everything that the debugger tells, which must change nothing in the program. */
static istle_debug_way look_around(istle_context *context, istle_debug_reason reason,
                                   const char *fault, void *data) {
    (void)data;
    require((reason == ISTLE_STOP_FAULT) == (fault != NULL), "a stop has the wrong reason");
    istle_debug_fiber *fibers;
    size_t fiber_count;
    istle_debug_fibers(context, &fibers, &fiber_count);
    for (size_t i = 0; i < fiber_count && i < 4; i++) {
        istle_debug_call *calls;
        size_t call_count;
        istle_debug_calls(context, fibers[i].fiber, &calls, &call_count);
        for (size_t j = 0; j < call_count && j < 4; j++) {
            istle_debug_names(context, fibers[i].fiber, j, look_at_name, NULL);
        }
        istle_free(calls);
    }
    istle_free(fibers);
    if (debug_below(20) == 0) {
        istle_debug_ask(context);
    }
    return (istle_debug_way)debug_below(ISTLE_WAY_AS_BEFORE + 1);
}

static bool stops_sometimes(const char *source, uint32_t line, void *data) {
    (void)data;
    return source != NULL && line > 0 && debug_below(16) == 0;
}

enum evaluator { MACHINE, TREE_WALKER, DEBUGGED_MACHINE };

/* Runs the program on one evaluator, and leaves in the transcript what it did. */
static void run_on(const struct string *source, enum evaluator evaluator, int64_t steps,
                   int64_t bytes) {
    bool tree_walker = evaluator == TREE_WALKER;
    transcript.length = 0;
    writes = 0;
    istle_context *context = create_context(tree_walker, false);
    /*
     * The tree walker has every name of the libraries from the start, and the machine only once
     * something uses one, which programs must not notice (ADR-062). Limited memory is left out,
     * since it tells them apart, and those runs are not compared.
     */
    require(!tree_walker || bytes > 0 || core_define_all_pending(context) == ISTLE_OK,
            "a library cannot define its names");
    require(istle_limit_set(context, ISTLE_LIMIT_STEPS, steps) == ISTLE_OK &&
                istle_limit_set(context, ISTLE_LIMIT_MEMORY, bytes) == ISTLE_OK,
            "cannot set the limits");
    if (evaluator == DEBUGGED_MACHINE) {
        debug_state = source->length;
        istle_debug_start(context, ISTLE_WAY_STEP, look_around, stops_sometimes, NULL);
    }
    istle_value result;
    istle_status status = istle_evaluate(context, "fuzz", source->bytes, source->length, &result);
    if (status == ISTLE_OK) {
        const char *text;
        size_t length;
        istle_get_string(context, istle_to_text(context, result), &text, &length);
        note("\nvalue: ", 8);
        note(text, length);
    } else {
        note_fault(context);
    }
    /* Half of the programs leave their fibers behind. */
    for (int faults = 0; source->length % 2 == 0 && faults < 100; faults++) {
        if (istle_run(context) == ISTLE_OK) {
            break;
        }
        note_fault(context);
    }
    /* Both evaluators spend the same steps, whatever is left of them. */
    char left[32];
    int written = snprintf(left, sizeof left, "\nsteps left: %lld",
                           (long long)(context->steps_left + context->steps_until_look));
    note(left, (size_t)written);
    require(istle_limit_set(context, ISTLE_LIMIT_STEPS, 0) == ISTLE_OK &&
                istle_limit_set(context, ISTLE_LIMIT_MEMORY, 0) == ISTLE_OK,
            "cannot take the limits away");
    /* Whatever happened, the context goes on working, once the errors lost by fibers are over. */
    require(context->depth == 0, "the depth is wrong");
    int64_t number = 0;
    status = ISTLE_FAULT;
    for (int i = 0; i < 100000 && status != ISTLE_OK; i++) {
        status = istle_evaluate(context, "after", "42", 2, &result);
    }
    require(status == ISTLE_OK && istle_get_integer(context, result, &number) == ISTLE_OK &&
                number == 42,
            "the context no longer works");
    size_t names = 0;
    require(istle_global_names(context, global_name_report, &names) == ISTLE_OK && names > 100,
            "the global names are missing");
    istle_context_destroy(context);
}

/*
 * The tree walker counts expressions toward the limit of nesting, and the machine only calls, so a
 * program that reaches it may do different things on each (ADR-033).
 */
static bool reaches_depth(void) {
    static const char limit[] = "evaluation is nested too deeply";
    return transcript.length >= sizeof limit - 1 &&
           memmem(transcript.bytes, transcript.length, limit, sizeof limit - 1) != NULL;
}

/*
 * The tree walker defines the names of the libraries at once, which takes numbers of unique names,
 * so a program that shows one of them, such as `x.2`, shows another number on each.
 */
static bool shows_unique_name(void) {
    for (size_t i = 1; i + 1 < transcript.length; i++) {
        unsigned char before = (unsigned char)transcript.bytes[i - 1];
        unsigned char after = (unsigned char)transcript.bytes[i + 1];
        if (transcript.bytes[i] == '.' && before > ' ' && !(before >= '0' && before <= '9') &&
            after >= '0' && after <= '9') {
            return true;
        }
    }
    return false;
}

static void check_report(istle_context *context, istle_finding finding, const char *message,
                         void *data) {
    (void)context;
    require(finding == ISTLE_PROBLEM || finding == ISTLE_NOT_CHECKED, "a finding has no kind");
    require(message[0] != '\0', "a finding has no message");
    (*(size_t *)data)++;
}

/* Only the source given gets warnings, and a problem only when it cannot be read (ADR-054). */
static void lint_report(istle_context *context, istle_finding finding, const char *message,
                        void *data) {
    (void)context;
    require(finding == ISTLE_PROBLEM || finding == ISTLE_WARNING, "a warning has no kind");
    require(finding == ISTLE_PROBLEM || strncmp(message, "fuzz:", 5) == 0,
            "a warning has no place");
    (*(size_t *)data)++;
}

/* What istle_check_names reported: the definitions so far, and whether a use came. */
struct reported_names {
    size_t definitions;
    bool uses;
};

/* Each definition comes before the uses, and each use refers to one that came (ADR-049). */
static void names_report(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    struct reported_names *reported = data;
    require(name->name != NULL && name->name[0] != '\0', "a name has no text");
    if (name->kind == ISTLE_NAME_USE) {
        reported->uses = true;
        require(name->definition <= reported->definitions, "a use refers to no definition");
        require(name->source != NULL && name->line > 0 && name->column > 0, "a use has no place");
        return;
    }
    require(!reported->uses, "a definition came after a use");
    reported->definitions++;
    bool local = name->kind == ISTLE_NAME_PARAMETER || name->kind == ISTLE_NAME_LOCAL;
    require(!local || name->end_line > name->line ||
                (name->end_line == name->line && name->end_column >= name->column),
            "a local name ends before its place");
}

/* Checks the program without running it (ADR-047), which must leave the context working. */
static void check_on(const struct string *source, bool tree_walker) {
    istle_context *context = create_context(tree_walker, false);
    size_t findings = 0;
    require(istle_check(context, "fuzz", source->bytes, source->length, check_report, &findings) ==
                ISTLE_OK,
            "the check faulted");
    require(context->depth == 0 && context->checker == NULL && context->module == NULL,
            "the check left the context wrong");
    istle_value result;
    require(istle_evaluate(context, "after", "42", 2, &result) == ISTLE_OK,
            "the context no longer works after the check");
    istle_context_destroy(context);
    /* And gives the names in it, from a context of their own. */
    context = create_context(tree_walker, false);
    struct reported_names reported = {0, false};
    require(istle_check_names(context, "fuzz", source->bytes, source->length, NULL, names_report,
                              &reported) == ISTLE_OK,
            "the names of the check faulted");
    require(context->depth == 0 && context->checker == NULL && context->module == NULL,
            "the names of the check left the context wrong");
    require(istle_evaluate(context, "after", "42", 2, &result) == ISTLE_OK,
            "the context no longer works after the names of the check");
    istle_context_destroy(context);
    /* And warns about it, in the same way. */
    context = create_context(tree_walker, false);
    size_t warnings = 0;
    require(istle_lint(context, "fuzz", source->bytes, source->length, lint_report, &warnings) ==
                ISTLE_OK,
            "the linter faulted");
    require(context->depth == 0 && context->checker == NULL && context->module == NULL,
            "the linter left the context wrong");
    require(istle_evaluate(context, "after", "42", 2, &result) == ISTLE_OK,
            "the context no longer works after the linter");
    istle_context_destroy(context);
}

/* Reads a source and gives what it says, or false when it cannot be read. */
static bool read_text(istle_context *context, const char *bytes, size_t length,
                      struct value *text) {
    struct node *program;
    if (core_read(context, NULL, bytes, length, &program) != ISTLE_OK) {
        return false;
    }
    *text = core_to_text(context, core_list(program));
    core_release_object(context, program);
    return true;
}

/*
 * The layout refuses no program that can be read and makes none of what cannot, keeps what a
 * program says, and leaves its own result as it is.
 */
static void lay_out(const struct string *source) {
    istle_context *context = istle_context_create(NULL);
    struct value before;
    struct value after;
    bool readable = read_text(context, source->bytes, source->length, &before);
    size_t length;
    struct layout_problem problem;
    char *result = cli_layout(source->bytes, source->length, &length, &problem);
    require(result != NULL || !readable, "the layout refused a program that can be read");
    if (result != NULL) {
        require(read_text(context, result, length, &after) == readable,
                "the layout changed whether a program can be read");
        if (readable) {
            require(core_equal(context, before, after), "the layout changed a program");
            core_release(context, after);
        }
        size_t again_length;
        char *again = cli_layout(result, length, &again_length, &problem);
        require(again != NULL && again_length == length && memcmp(again, result, length) == 0,
                "the layout of a layout differs");
        istle_free(again);
        istle_free(result);
    }
    if (readable) {
        core_release(context, before);
    }
    istle_context_destroy(context);
}

/*
 * On the machine, in the debugger (ADR-089) and on the tree walker, from the same random numbers.
 * Some programs have a limit of steps, which both reach at the same place, or one of memory, of
 * which each evaluator takes its own amount, so that they may differ.
 */
static void run_program(const struct string *source) {
    lay_out(source);
    uint64_t start = state;
    check_on(source, false);
    check_on(source, true);
    state = start;
    size_t limits = below(4);
    int64_t steps = limits == 1 ? (int64_t)below(3000) + 1 : 0;
    int64_t bytes = limits == 2 ? (int64_t)below(1000000) + 1 : 0;
    start = state;
    run_on(source, MACHINE, steps, bytes);
    char *machine = istle_allocate(transcript.length + 1);
    size_t machine_length = transcript.length;
    memcpy(machine, transcript.bytes, transcript.length);
    bool incomparable = reaches_depth() || shows_unique_name();
    state = start;
    run_on(source, DEBUGGED_MACHINE, steps, bytes);
    if (bytes == 0 && !incomparable &&
        (machine_length != transcript.length ||
         memcmp(machine, transcript.bytes, machine_length) != 0)) {
        fprintf(stderr, "fuzz: on the machine:\n%.*s\nfuzz: in the debugger:\n%.*s\n",
                (int)machine_length, machine, (int)transcript.length, transcript.bytes);
        require(false, "a program does something else in the debugger");
    }
    state = start;
    run_on(source, TREE_WALKER, steps, bytes);
    if (bytes == 0 && !incomparable && !reaches_depth() && !shows_unique_name() &&
        (machine_length != transcript.length ||
         memcmp(machine, transcript.bytes, machine_length) != 0)) {
        fprintf(stderr, "fuzz: on the machine:\n%.*s\nfuzz: on the tree walker:\n%.*s\n",
                (int)machine_length, machine, (int)transcript.length, transcript.bytes);
        require(false, "the machine and the tree walker differ");
    }
    istle_free(machine);
    istle_free(transcript.bytes);
    transcript = (struct transcript){0};
}

/*
 * A changed program in a context of its own (ADR-056) gives a value or an error, never a fault, and
 * always ends, whatever it does.
 */
static void run_isolated(void) {
    static const char call[] =
        "(isolation/evaluate program (table :steps 5000 :memory memory :values (table :a [1 :b])))";
    istle_context *context = create_context(below(2) == 0, false);
    struct string *program = make_program();
    istle_value result;
    require(
        istle_global_define(context, "program",
                            istle_buffer(context, program->bytes, program->length)) == ISTLE_OK &&
            istle_global_define(context, "memory",
                                istle_integer(context, (int64_t)below(4000000) + 1)) == ISTLE_OK,
        "cannot define the program");
    if (istle_evaluate(context, "isolated", call, sizeof call - 1, &result) != ISTLE_OK) {
        fprintf(stderr, "fuzz: %s\n%.*s\n", istle_fault_message(context), (int)program->length,
                program->bytes);
        require(false, "isolated code made its caller fault");
    }
    core_release_object(program_context, program);
    istle_context_destroy(context);
}

/* --- Calls that share values --- */

enum { VALUES = 8, LARGEST_TEXT = 2000 };

/*
 * randomness/buffer is left out: given an integer such as a time, it asks for more memory than
 * there is, which ends the process by design (ADR-006).
 */
static const char *const functions[] = {
    "first",
    "rest",
    "prepend",
    "append",
    "put",
    "put",
    "put",
    "remove",
    "remove",
    "get",
    "has?",
    "keys",
    "values",
    "list",
    "vector",
    "table",
    "table",
    "length",
    "empty?",
    "+",
    "-",
    "*",
    "=",
    "<",
    "type-of",
    "error",
    "error?",
    "error-data",
    "fault",
    "buffer",
    "string",
    "unique-symbol",
    "expand",
    "start",
    "start-supervised",
    "wait",
    "or",
    "when",
    "map",
    "filter",
    "reduce",
    "each",
    "sequences/sort",
    "sequences/reverse",
    "sequences/concatenate",
    "sequences/take",
    "sequences/drop",
    "sequences/sum",
    "sequences/minimum",
    "sequences/maximum",
    "sequences/group-by",
    "group-by type-of",
    "sequences/count-by",
    "count-by type-of",
    "sequences/reduce-by",
    "reduce-by type-of append []",
    "sequences/sort-by",
    "sequences/sort-by type-of (function (a b) false)",
    "sequences/pairs",
    "sequences/table-from-pairs",
    "sequences/table-from-pairs (sequences/pairs (table 1 2))",
    "sequences/map-values",
    "map-values type-of",
    "sequences/update",
    "update nil 1 type-of",
    "sequences/get-in",
    "sequences/get-in [[1 2] (table 1 2)]",
    "sequences/put-in",
    "sequences/put-in nil [1 2]",
    "sequences/update-in",
    "sequences/update-in [[1 2]] [0 1]",
    "text/number",
    "text/slice",
    "text/position-of",
    "text/split",
    "text/join",
    "text/of",
    "/",
    "quotient",
    "remainder",
    "round",
    "floor",
    "ceiling",
    "truncate",
    "float",
    "cell",
    "cell-value",
    "set-cell",
    "channel",
    "send",
    "receive",
    "receive-any",
    "receive-any",
    "close",
    "json/parse",
    "json/of",
    "binary/parse",
    "binary/of",
    "text-patterns/match",
    "text-patterns/find",
    "text-patterns/find-all",
    "text-patterns/replace",
    "binary/size",
    "binary/checksum",
    "binary/hexadecimal-of",
    "binary/parse-hexadecimal",
    "binary/base64-of",
    "binary/parse-base64",
    "binary/base64-url-of",
    "binary/parse-base64-url",
    "cryptography/digest",
    "digest :sha-256",
    "authentication-code :sha-512",
    "cryptography/derive-key (buffer 1 2)",
    "encrypt (cryptography/digest :sha-256 v1)",
    "decrypt (cryptography/digest :sha-256 v1)",
    "cryptography/password-matches?",
    "cryptography/same-bytes?",
    "compression/compress",
    "compress (buffer \"text\")",
    "compress v1 :gzip",
    "compression/decompress",
    "decompress v1 :gzip",
    "decompress v1 :zstd",
    "text/upper-case",
    "text/lower-case",
    "text/trim",
    "text/replace",
    "dates/of",
    "dates/time-of",
    "dates/text",
    "cancel",
    "wait",
    "randomness/shuffle",
    "randomness/shuffle",
    "randomness/generator",
    "randomness/integer",
    "randomness/float",
    "command-line/help",
    "command-line/help (table :name \"x\" :options [(table :name :a :many true)])",
    "command-line/parse-arguments",
    "command-line/parse-arguments (table :name \"x\" :arguments [(table :name :a :many true)])",
};

static const char *const arguments[] = {
    "0",
    "1",
    "2",
    "-1",
    "1.5",
    "nil",
    "true",
    "()",
    "[]",
    "(table)",
    "(cell 1)",
    "(channel 1)",
    "[(channel) (channel 1)]",
    ":a",
    ":b",
    "(quote a)",
    "\"text\"",
    "(string \"new\" \" text\")",
    "(buffer 1 2)",
    "[(string \"in\" \"side\")]",
    "<",
    "+",
    "put",
    "append",
    "vector",
    "error",
    "(function (x) [x x])",
    "(function (a b) (put a b a))",
    "(function (a b) (do (pause) b))",
    "(table 1 (string \"o\" \"ne\") 2 [2])",
    "\"日本\"",
    "\"-12.5e3\"",
    "\",\"",
    "(buffer \",\")",
    "[\"a\" \"b\"]",
    "\"[1, {\\\"a\\\": null}]\"",
    "(buffer \"{\\\"k\\\": [1.5]}\")",
    "3",
    "\" a\\tB \"",
    "-180",
    "253402300799999",
    "\"2026-12-16T09:07:18.5-03:00\"",
    "\"2024-02-29t00:00:00z\"",
    "(table :year 2024 :month 2 :day 29 :offset 90)",
    "(table :year 0 :month 1 :day 1 :hour 23)",
    "(randomness/generator 7)",
    "(start receive (channel))",
    "(start send (channel) 1)",
    "(start receive-any [(channel) (channel)] 5)",
    "(start pause)",
    "[:a :unsigned-8 :b [:buffer :a]]",
    "[:a :integer-16-little :b [:repeat 2 :float-32]]",
    "(table :b (buffer 1 2))",
    "(table :a 1 :b [1.5 2.5])",
    "[:one-or-more [:one-of \"ab\" :digit]]",
    "[[:name :a :letter] [:optional [:name :b :any]]]",
    "(function (found) (get found :text))",
    ":gzip",
    ":zstd",
    "(table :level 9)",
    "(table :size-limit 100)",
    "(compression/compress (buffer \"text\") :gzip)",
    "(compression/compress (buffer 1 2) :zstd)",
};

/* Writes a call such as (put v1 2 v3), with arguments that are often those of the function. */
static void write_call(char *source, size_t size) {
    size_t length = (size_t)snprintf(source, size, "(%s",
                                     functions[below(sizeof functions / sizeof functions[0])]);
    for (size_t count = below(8) == 0 ? below(7) : below(3) + 1; count > 0; count--) {
        if (below(3) > 0) {
            length += (size_t)snprintf(source + length, size - length, " v%zu", below(VALUES));
        } else {
            length += (size_t)snprintf(source + length, size - length, " %s",
                                       arguments[below(sizeof arguments / sizeof arguments[0])]);
        }
    }
    snprintf(source + length, size - length, ")");
}

/* Gives a value to one of the names, and writes down its text. */
static void keep(istle_context *context, size_t index, istle_value value, struct value *text) {
    char name[8];
    snprintf(name, sizeof name, "v%zu", index);
    require(istle_global_define(context, name, value) == ISTLE_OK, "cannot define a name");
    core_release(context, *text);
    *text = core_to_text(context, value->value);
}

/*
 * wait, send, receive and receive-any with a limit of at most a few milliseconds: any integer can
 * be the limit, and one such as a time would wait for thousands of years for what never comes.
 */
static const char short_waits[] =
    "(define shorten (function (whole place)"
    "  (function ((rest all))"
    "    (let (count (length all)"
    "          limit (if (> count place) (get all place) nil)"
    "          short (if (= (type-of limit) :integer) (remainder limit 10) limit))"
    "      (if (= count 0) (whole)"
    "        (if (= count 1) (whole (get all 0))"
    "          (if (= count 2) (whole (get all 0) (if (= place 1) short (get all 1)))"
    "            (if (= count 3) (whole (get all 0) (get all 1) short)"
    "              (whole all all all all)))))))))"
    "(define any-wait wait) (define wait (shorten any-wait 1))"
    "(define any-send send) (define send (shorten any-send 2))"
    "(define any-receive receive) (define receive (shorten any-receive 1))"
    "(define any-receive-any receive-any) (define receive-any (shorten any-receive-any 1))";

/* A value never changes, whatever is made from it, so its text stays the same. */
static void run_calls(bool verbose) {
    istle_context *context = create_context(false, true);
    require(istle_evaluate(context, "waits", short_waits, sizeof short_waits - 1, NULL) == ISTLE_OK,
            "cannot limit the waits");
    struct value texts[VALUES];
    for (size_t i = 0; i < VALUES; i++) {
        texts[i] = core_nil();
        keep(context, i, istle_nil(context), &texts[i]);
    }
    for (int step = 0; step < 300; step++) {
        istle_scope scope = istle_scope_open(context);
        char source[512];
        istle_value result;
        write_call(source, sizeof source);
        if (verbose) {
            fprintf(stderr, "%s\n", source);
        }
        if (istle_evaluate(context, "calls", source, strlen(source), &result) == ISTLE_OK) {
            size_t index = below(VALUES);
            keep(context, index, result, &texts[index]);
            if (texts[index].as.string->length > LARGEST_TEXT) { /* it would double every time */
                keep(context, index, istle_nil(context), &texts[index]);
            }
        }
        for (size_t i = 0; i < VALUES; i++) {
            char name[8];
            istle_value value;
            snprintf(name, sizeof name, "v%zu", i);
            require(istle_global_get(context, name, &value) == ISTLE_OK, "a name is gone");
            struct value text = core_to_text(context, value->value);
            require(core_equal(context, text, texts[i]), "a value has changed");
            core_release(context, text);
        }
        istle_scope_close(context, scope);
    }
    for (size_t i = 0; i < VALUES; i++) {
        core_release(context, texts[i]);
    }
    istle_context_destroy(context);
}

/* --- Values written and read back --- */

static struct value random_text(istle_context *context, istle_type type) {
    struct value text = {.type = type};
    if (type == ISTLE_BUFFER) {
        text.as.string = core_string_new(context, below(20));
        for (size_t i = 0; i < text.as.string->length; i++) {
            text.as.string->bytes[i] = (char)next_random();
        }
        return text;
    }
    /* Whatever UTF-8 is in random bytes, with more of the characters that need care. */
    char bytes[80];
    size_t length = 0;
    for (size_t count = below(20); count > 0; count--) {
        size_t size = below(4) + 1;
        for (size_t i = 0; i < size; i++) {
            static const char special[] = "\"\\\n\t\r;()'";
            size_t choice = below(3);
            bytes[length + i] = choice == 0
                                    ? special[below(sizeof special)]
                                    : (char)(next_random() | (i == 0 && size > 1 ? 0xC0 : 0));
            if (i > 0 && choice != 0) {
                bytes[length + i] = (char)((bytes[length + i] & 0x3F) | 0x80);
            }
        }
        if (core_utf8_prefix(bytes + length, size) == size) {
            length += size;
        }
    }
    text.as.string = core_string_new(context, length);
    memcpy(text.as.string->bytes, bytes, length);
    return text;
}

static struct value random_float(void) {
    double number;
    do {
        uint64_t bits = next_random();
        memcpy(&number, &bits, sizeof number);
    } while (!isfinite(number));
    return core_float(below(3) == 0 ? (double)below(1000) / 8 : number);
}

static struct value random_name(istle_context *context, istle_type type) {
    static const char *const names[] = {"a",     "name", "empty?", "->",      "é",
                                        "quote", "x1",   "*",      "function"};
    const char *name = names[below(sizeof names / sizeof names[0])];
    struct symbol *symbol = core_intern(context, name, strlen(name));
    return type == ISTLE_SYMBOL ? core_symbol_value(symbol) : core_keyword(symbol);
}

static struct value random_value(istle_context *context, bool quoted, size_t depth);

static struct value random_collection(istle_context *context, bool quoted, size_t depth) {
    size_t count = below(8) == 0 ? below(100) : below(5);
    size_t choice = below(quoted ? 2 : 3);
    if (quoted && choice == 0) {
        struct node *list = NULL;
        for (; count > 0; count--) {
            list = core_node_new(context, random_value(context, quoted, depth - 1), list);
        }
        return core_list(list);
    }
    if (choice == 1) {
        struct table *table = core_table_new(context);
        for (; !quoted && count > 0; count--) {
            struct value key = random_value(context, quoted, depth - 1);
            table = core_table_put(context, table, key, random_value(context, quoted, depth - 1));
        }
        if (!quoted) {
            return core_table(table);
        }
        core_release_object(context, table);
    }
    if (choice == 2 && below(2) == 0) {
        struct value kind = random_name(context, ISTLE_KEYWORD);
        struct value message = random_text(context, ISTLE_STRING);
        struct table *table = core_table_new(context);
        struct value details =
            core_table(core_table_put(context, table, random_name(context, ISTLE_KEYWORD),
                                      random_value(context, quoted, depth - 1)));
        struct value error = core_error(context, kind, message, below(2) == 0 ? &details : NULL);
        core_release(context, message);
        core_release(context, details);
        return error;
    }
    struct vector *vector = core_vector_new(context);
    for (; count > 0; count--) {
        vector = core_vector_append(context, vector, random_value(context, quoted, depth - 1));
    }
    return core_vector(vector);
}

/*
 * A value whose text gives it back: when it is quoted, or else when it is evaluated. Lists and
 * symbols are the values that need to be quoted, and those that functions create cannot be.
 */
static struct value random_value(istle_context *context, bool quoted, size_t depth) {
    if (depth > 0 && below(2) == 0) {
        return random_collection(context, quoted, depth);
    }
    switch (below(8)) {
    case 0:
        return core_nil();
    case 1:
        return core_boolean(below(2) == 0);
    case 2:
        return core_integer((int64_t)next_random() >> below(64));
    case 3:
        return random_float();
    case 4:
        return random_name(context, quoted ? ISTLE_SYMBOL : ISTLE_KEYWORD);
    case 5:
        return random_text(context, quoted ? ISTLE_STRING : ISTLE_BUFFER);
    case 6:
        return core_list(NULL);
    default:
        return random_text(context, ISTLE_STRING);
    }
}

static struct string *run_value(void) {
    istle_context *context = istle_context_create(NULL);
    bool quoted = below(2) == 0;
    struct value value = random_value(context, quoted, 5);
    struct value text = core_to_text(context, value);
    static const char opening[] = "(quote ";
    size_t before = quoted ? sizeof opening - 1 : 0;
    struct string *source =
        core_string_new(program_context, before + text.as.string->length + quoted);
    memcpy(source->bytes, opening, before);
    memcpy(source->bytes + before, text.as.string->bytes, text.as.string->length);
    if (quoted) {
        source->bytes[source->length - 1] = ')';
    }
    istle_value result;
    if (istle_evaluate(context, "value", source->bytes, source->length, &result) != ISTLE_OK) {
        fprintf(stderr, "%s\n", istle_fault_message(context));
        require(false, "a value was not read back");
    }
    require(core_equal(context, value, result->value), "a value was read back as another one");
    require(core_hash(context, value) == core_hash(context, result->value),
            "equal values have different hashes");
    core_release(context, value);
    core_release(context, text);
    istle_context_destroy(context);
    return source;
}

/* --- JSON --- */

/* Pieces of JSON, valid and not, that random documents are made of. */
static const char *const json_pieces[] = {
    "[",
    "]",
    "{",
    "}",
    ",",
    ":",
    "\"",
    "\"key\"",
    "\"text\"",
    "\\",
    "\\u",
    "d83d",
    "de00",
    "00e9",
    "\\n",
    "0",
    "-",
    "1",
    "12",
    "-0.5",
    "1e5",
    "E-3",
    ".",
    "true",
    "false",
    "null",
    " ",
    "\n",
    "\xC3\xA9",
    "\xFF",
    "\xED\xA0\x80",
    "9223372036854775808",
    "1e400",
    "\t",
    "x",
};

/* A random float in digits, which JSON reads as strtod does. */
static void run_json_number(istle_context *context) {
    char text[64];
    size_t length = 0;
    if (below(2) == 0) {
        text[length++] = '-';
    }
    text[length++] = (char)('1' + below(9));
    for (size_t digits = below(20); digits > 0; digits--) {
        text[length++] = (char)('0' + below(10));
    }
    text[length++] = '.';
    for (size_t digits = 1 + below(20); digits > 0; digits--) {
        text[length++] = (char)(below(4) == 0 ? '0' : '0' + below(10));
    }
    text[length] = '\0';
    istle_value result;
    double number = 0;
    require(
        istle_global_define(context, "document", istle_buffer(context, text, length)) == ISTLE_OK &&
            istle_evaluate(context, "json", "(json/parse document)", 21, &result) == ISTLE_OK &&
            istle_get_float(context, result, &number) == ISTLE_OK && number == strtod(text, NULL),
        "a number of JSON was read as another one");
}

/* A random string, which reads back as itself, as a key too. */
static void run_json_text(istle_context *context) {
    static const char source[] = "(let (value [text (table text [text]) (table text text)])"
                                 "  (= (json/parse (json/of value)) value))";
    struct value text = random_text(context, ISTLE_STRING);
    istle_value handle = core_handle(context, text);
    istle_value result;
    bool same = false;
    require(istle_global_define(context, "text", handle) == ISTLE_OK &&
                istle_evaluate(context, "json", source, sizeof source - 1, &result) == ISTLE_OK &&
                istle_get_boolean(context, result, &same) == ISTLE_OK && same,
            "a string was not read back from JSON as itself");
}

/*
 * A document of random pieces, read as JSON in a string or a buffer: it gives a value or an error
 * of the kind :invalid-json, never a fault. A value written back as JSON reads back as itself.
 */
static void run_json(void) {
    istle_context *context = istle_context_create(NULL);
    require(load_and_use(context, istle_json_init, "json") == ISTLE_OK, "cannot load json");
    char bytes[512];
    size_t length = 0;
    for (size_t pieces = below(40); pieces > 0; pieces--) {
        const char *piece = json_pieces[below(sizeof json_pieces / sizeof json_pieces[0])];
        size_t size = strlen(piece);
        if (length + size > sizeof bytes) {
            break;
        }
        memcpy(bytes + length, piece, size);
        length += size;
    }
    istle_value document = istle_buffer(context, bytes, length);
    istle_value text;
    if (below(2) == 0 && istle_string(context, bytes, length, &text) == ISTLE_OK) {
        document = text;
    }
    require(istle_global_define(context, "document", document) == ISTLE_OK, "cannot define");
    static const char source[] =
        "(let (value (json/parse document))"
        "  (if (error? value) (get (error-data value) :kind)"
        "    (if (= (json/parse (json/of value)) value) :same :different)))";
    istle_value result;
    const char *kind = "";
    if (istle_evaluate(context, "json", source, strlen(source), &result) != ISTLE_OK) {
        fprintf(stderr, "%.*s\n%s\n", (int)length, bytes, istle_fault_message(context));
        require(false, "parse-json faulted");
    }
    require(istle_get_keyword(context, result, &kind) == ISTLE_OK &&
                (strcmp(kind, "invalid-json") == 0 || strcmp(kind, "same") == 0),
            "a JSON value was not read back as itself");
    run_json_number(context);
    run_json_text(context);
    istle_context_destroy(context);
}

/* --- Binary data --- */

/* Adds text to a source, which always has room for it. */
static void add_text(char *source, size_t size, const char *text) {
    size_t length = strlen(source);
    require(length + strlen(text) < size, "a source is too long");
    snprintf(source + length, size - length, "%s", text);
}

/* Writes a valid format. Its sizes are small integers, or in the field before. */
static void add_format(char *source, size_t size, size_t depth) {
    static const char *const numbers[] = {
        ":integer-8",         ":integer-16",         ":integer-32",         ":integer-64",
        ":unsigned-8",        ":unsigned-16",        ":unsigned-32",        ":unsigned-64",
        ":float-32",          ":float-64",           ":integer-16-little",  ":integer-32-little",
        ":integer-64-little", ":unsigned-16-little", ":unsigned-32-little", ":unsigned-64-little",
        ":float-32-little",   ":float-64-little",
    };
    static const char *const sizes[] = {":integer-8", ":unsigned-8", ":unsigned-16",
                                        ":unsigned-32-little", ":integer-64"};
    add_text(source, size, "[");
    for (size_t i = 0, count = below(4) + 1; i < count; i++) {
        char text[128];
        const char *number = numbers[below(sizeof numbers / sizeof numbers[0])];
        char length[24];
        snprintf(length, sizeof length, "%zu", below(5));
        if (below(2) == 0) {
            snprintf(text, sizeof text, ":n%zu %s ", i, sizes[below(sizeof sizes / sizeof *sizes)]);
            add_text(source, size, text);
            snprintf(length, sizeof length, ":n%zu", i);
        }
        size_t choice = below(depth > 0 ? 5 : 3);
        if (choice == 0) {
            snprintf(text, sizeof text, ":f%zu %s ", i, number);
        } else if (choice == 1) {
            snprintf(text, sizeof text, ":f%zu [%s %s] ", i, below(2) == 0 ? ":buffer" : ":string",
                     length);
        } else if (choice == 2) {
            snprintf(text, sizeof text, ":f%zu [:repeat %s %s] ", i, length, number);
        } else if (choice == 3) {
            snprintf(text, sizeof text, ":f%zu [:record ", i);
        } else {
            /* The first field makes sure that the record takes some bytes. */
            snprintf(text, sizeof text,
                     ":f%zu [:repeat %s [:record [:first :unsigned-8 :rest"
                     " [:record ",
                     i, length);
        }
        add_text(source, size, text);
        if (choice >= 3) {
            add_format(source, size, depth - 1);
            add_text(source, size, choice == 3 ? "] " : "]]]] ");
        }
    }
    add_text(source, size, "]");
}

/*
 * Random bytes read with a random format: they give a value or one of two errors, never a fault. A
 * value written back gives the same bytes, and as many as binary/size says.
 */
static void run_binary(void) {
    istle_context *context = istle_context_create(NULL);
    require(load_and_use(context, istle_binary_init, "binary") == ISTLE_OK &&
                load_and_use(context, istle_text_init, "text") == ISTLE_OK,
            "cannot load binary");
    char bytes[256];
    size_t length = below(sizeof bytes + 1);
    bool small = below(4) > 0; /* small numbers make sizes that the bytes can hold */
    for (size_t i = 0; i < length; i++) {
        bytes[i] = (char)(small ? below(3) : next_random());
    }
    char source[8192] = "(define format ";
    add_format(source, sizeof source, 2);
    add_text(source, sizeof source,
             ")(let (value (binary/parse format bytes 0))"
             "  (if (error? value) (get (error-data value) :kind)"
             "    (let (written (binary/of format value))"
             "      (if (= written (text/slice bytes 0 (length written)))"
             "        (if (= (binary/size format value) (length written)) :same :size)"
             "        :different))))");
    istle_value result;
    const char *kind = "";
    require(istle_global_define(context, "bytes", istle_buffer(context, bytes, length)) == ISTLE_OK,
            "cannot define");
    if (istle_evaluate(context, "binary", source, strlen(source), &result) != ISTLE_OK) {
        fprintf(stderr, "%s\n%s\n", source, istle_fault_message(context));
        require(false, "a valid format faulted");
    }
    bool good = istle_get_keyword(context, result, &kind) == ISTLE_OK &&
                (strcmp(kind, "invalid-binary") == 0 || strcmp(kind, "incomplete-binary") == 0 ||
                 strcmp(kind, "same") == 0);
    if (!good) {
        fprintf(stderr, "%s\n%s\n", source, kind);
        require(false, "a value was not written back as its bytes");
    }
    istle_context_destroy(context);
}

/* --- The command line --- */

static const char *const item_pieces[] = {
    ":type :string",
    ":type :integer",
    ":type :float",
    ":type :boolean",
    ":many true",
    ":many false",
    ":required true",
    ":optional true",
    ":default \"a\"",
    ":default 1",
    ":default [\"a\"]",
    ":default []",
    ":default true",
    ":choices [\"a\" \"b\"]",
    ":type :integer :choices [1 2]",
    ":variable \"V\"",
    ":variable \"N\"",
    ":short \"a\"",
    ":short \"b\"",
    ":short \"h\"",
    ":description \"text\\nand more\"",
    ":description \"\"",
    ":other 1",
};

static const char *const command_arguments[] = {
    "a",        "1",    "-1",        "1.5",   "",     "-",        "--",           "--a",
    "--a=1",    "-a",   "--b",       "--b=a", "--b=", "--c=true", "--c=\xc3\xa9", "--c",
    "-b",       "-b=1", "-",         "--=",   "=",    "--help",   "-h",           "--help=1",
    "\xc3\xa9", "true", "-\xc3\xa9",
};

/* A vector of items, named after letters from the one given on. */
static void add_items(char *source, size_t size, char letter) {
    add_text(source, size, "[");
    for (size_t count = below(4); count > 0; count--) {
        char name[] = "(table :name :a ";
        name[14] = letter++;
        add_text(source, size, name);
        for (size_t pieces = below(3); pieces > 0; pieces--) {
            add_text(source, size, item_pieces[below(sizeof item_pieces / sizeof item_pieces[0])]);
            add_text(source, size, " ");
        }
        add_text(source, size, ")");
    }
    add_text(source, size, "]");
}

/*
 * A random command that reads random arguments. A description that is wrong is a fault; with any
 * other, whatever the arguments are, the result is the help, a value for each name or an error.
 */
static void run_command_line(void) {
    static const char check[] =
        "(let (result (command-line/parse-arguments command arguments"
        "               (function (name) (if (= name \"V\") \"1\" nil)))"
        "      items (sequences/concatenate (get command :options) (get command :arguments)))"
        "  (if (error? result)"
        "    (= (get (error-data result) :kind) :invalid-arguments)"
        "    (or (= result (table :help true))"
        "        (and (= (get result :help) false)"
        "             (= (length result) (+ (length items) 1))"
        "             (reduce (function (found item) (and found (has? result (get item :name))))"
        "                     true items)))))";
    char source[2048] = "(define command (table :name \"x\" :options ";
    istle_context *context = create_context(below(2) == 0, false);
    add_items(source, sizeof source, 'a');
    add_text(source, sizeof source, " :arguments ");
    add_items(source, sizeof source, 'd');
    add_text(source, sizeof source, ")) (define arguments [");
    for (size_t count = below(6); count > 0; count--) {
        add_text(source, sizeof source, "\"");
        add_text(source, sizeof source,
                 command_arguments[below(sizeof command_arguments / sizeof command_arguments[0])]);
        add_text(source, sizeof source, "\" ");
    }
    add_text(source, sizeof source, "])");
    istle_value result;
    bool holds;
    require(istle_evaluate(context, "command", source, strlen(source), NULL) == ISTLE_OK,
            "cannot define a command");
    static const char help[] = "(command-line/help command)";
    if (istle_evaluate(context, "help", help, sizeof help - 1, NULL) == ISTLE_OK) {
        if (istle_evaluate(context, "check", check, sizeof check - 1, &result) != ISTLE_OK ||
            istle_get_boolean(context, result, &holds) != ISTLE_OK || !holds) {
            fprintf(stderr, "%s\n%s\n", source, istle_fault_message(context));
            require(false, "the values of a command line are not complete");
        }
    } else {
        require(strstr(istle_fault_message(context), "command-line/help: ") != NULL,
                "a wrong command has a fault of its own");
    }
    istle_context_destroy(context);
}

/* --- Text patterns --- */

/*
 * The oracle of libraries/text-patterns/: an engine that tries each choice and goes back when what
 * follows fails, as ADR-059 describes the matches. It takes exponential time, so it gives up after
 * some work, and only sees small patterns and texts. A character is a byte of a buffer.
 */

enum piece_kind {
    PIECE_TEXT,
    PIECE_SET,
    PIECE_START,
    PIECE_END,
    PIECE_SEQUENCE,
    PIECE_OR,
    PIECE_STAR, /* zero or more */
    PIECE_PLUS, /* one or more */
    PIECE_REPEAT,
    PIECE_NAME
};

struct piece_node {
    enum piece_kind kind;
    char characters[16]; /* those of a text or a set, whose text for "\xC3\xA9" is 'e' */
    bool negated;
    size_t least; /* of a repeat, or the index of a name */
    size_t most;
    size_t count;
    struct piece_node *parts[3];
};

/* What is left to accept after the current piece. */
struct rest {
    enum { REST_PIECE, REST_TURN, REST_TIMES, REST_CLOSE } kind;
    const struct piece_node *piece;
    size_t number; /* where a turn or a name started, or how many times a piece was repeated */
    const struct rest *next;
};

enum { ORACLE_NAMES = 4, ORACLE_WORK = 200000, NO_PLACE = 1000 };

static struct {
    const char *text; /* with 'e' for the character of two bytes, one byte for each character */
    size_t length;
    bool whole;
    size_t work;
    size_t end;
    size_t starts[ORACLE_NAMES];
    size_t ends[ORACLE_NAMES]; /* NO_PLACE for a name that took no part */
} oracle;

static bool oracle_piece(const struct piece_node *piece, size_t at, const struct rest *next);

static bool oracle_rest(size_t at, const struct rest *rest) {
    if (rest == NULL) {
        oracle.end = at;
        return !oracle.whole || at == oracle.length;
    }
    const struct piece_node *piece = rest->piece;
    if (rest->kind == REST_PIECE) {
        return oracle_piece(piece, at, rest->next);
    }
    if (rest->kind == REST_CLOSE) {
        size_t start = oracle.starts[piece->least];
        size_t end = oracle.ends[piece->least];
        oracle.starts[piece->least] = rest->number;
        oracle.ends[piece->least] = at;
        if (oracle_rest(at, rest->next)) {
            return true;
        }
        oracle.starts[piece->least] = start;
        oracle.ends[piece->least] = end;
        return false;
    }
    if (rest->kind == REST_TURN) { /* a turn that accepts nothing does not count */
        if (rest->number == at) {
            return false;
        }
        struct rest turn = {REST_TURN, piece, at, rest->next};
        return oracle_piece(piece->parts[0], at, &turn) || oracle_rest(at, rest->next);
    }
    struct rest again = {REST_TIMES, piece, rest->number + 1, rest->next};
    if (rest->number < piece->most && oracle_piece(piece->parts[0], at, &again)) {
        return true;
    }
    return rest->number >= piece->least && oracle_rest(at, rest->next);
}

static bool oracle_piece(const struct piece_node *piece, size_t at, const struct rest *next) {
    if (++oracle.work > ORACLE_WORK) {
        return false;
    }
    size_t length = strlen(piece->characters);
    switch (piece->kind) {
    case PIECE_TEXT:
        return length <= oracle.length - at &&
               memcmp(oracle.text + at, piece->characters, length) == 0 &&
               oracle_rest(at + length, next);
    case PIECE_SET:
        return at < oracle.length &&
               is_one_of(oracle.text[at], piece->characters) != piece->negated &&
               oracle_rest(at + 1, next);
    case PIECE_START:
        return at == 0 && oracle_rest(at, next);
    case PIECE_END:
        return at == oracle.length && oracle_rest(at, next);
    case PIECE_SEQUENCE: {
        struct rest rests[3];
        for (size_t i = piece->count; i-- > 0;) {
            rests[i] = (struct rest){REST_PIECE, piece->parts[i], 0, next};
            next = &rests[i];
        }
        return oracle_rest(at, next);
    }
    case PIECE_OR:
        for (size_t i = 0; i < piece->count; i++) {
            if (oracle_piece(piece->parts[i], at, next)) {
                return true;
            }
        }
        return false;
    case PIECE_STAR: {
        struct rest turn = {REST_TURN, piece, at, next};
        return oracle_piece(piece->parts[0], at, &turn) || oracle_rest(at, next);
    }
    case PIECE_PLUS: { /* the first turn can accept nothing */
        struct piece_node star = *piece;
        star.kind = PIECE_STAR;
        struct rest others = {REST_PIECE, &star, 0, next};
        return oracle_piece(piece->parts[0], at, &others);
    }
    case PIECE_REPEAT: {
        struct rest times = {REST_TIMES, piece, 0, next};
        return oracle_rest(at, &times);
    }
    default: {
        struct rest close = {REST_CLOSE, piece, at, next};
        return oracle_piece(piece->parts[0], at, &close);
    }
    }
}

static bool may_be_empty(const struct piece_node *piece) {
    switch (piece->kind) {
    case PIECE_TEXT:
        return piece->characters[0] == '\0';
    case PIECE_SET:
        return false;
    case PIECE_SEQUENCE:
        for (size_t i = 0; i < piece->count; i++) {
            if (!may_be_empty(piece->parts[i])) {
                return false;
            }
        }
        return true;
    case PIECE_OR:
        for (size_t i = 0; i < piece->count; i++) {
            if (may_be_empty(piece->parts[i])) {
                return true;
            }
        }
        return false;
    case PIECE_REPEAT:
        return piece->least == 0 || may_be_empty(piece->parts[0]);
    case PIECE_PLUS:
    case PIECE_NAME:
        return may_be_empty(piece->parts[0]);
    default:
        return true;
    }
}

static void free_piece(struct piece_node *piece) {
    for (size_t i = 0; i < piece->count; i++) {
        free_piece(piece->parts[i]);
    }
    istle_free(piece);
}

/* Writes characters between quotes, with the one of two bytes in place of each 'e'. */
static void add_characters(char *source, size_t size, const char *characters) {
    add_text(source, size, "\"");
    for (const char *next = characters; *next != '\0'; next++) {
        char text[2] = {*next, '\0'};
        add_text(source, size, *next == 'e' ? "\xC3\xA9" : text);
    }
    add_text(source, size, "\"");
}

static void random_characters(char *characters, size_t count, bool wide) {
    for (size_t i = 0; i < count; i++) {
        characters[i] = "ab1e"[below(wide ? 4 : 3)];
    }
    characters[count] = '\0';
}

/* Makes a pattern and writes it. The names at each depth differ, so none is inside itself. */
static struct piece_node *random_piece(char *source, size_t size, size_t depth, bool wide) {
    static const char *const names[] = {":n0", ":n1", ":n2", ":n3"};
    struct piece_node *piece = istle_allocate(sizeof *piece);
    *piece = (struct piece_node){.kind = PIECE_TEXT};
    size_t choice = below(depth > 0 ? 13 : 6);
    char text[64];
    if (choice < 2) {
        random_characters(piece->characters, choice == 0 ? 1 : below(3), wide);
        add_characters(source, size, piece->characters);
        return piece;
    }
    if (choice < 5) {
        piece->kind = PIECE_SET;
        if (choice == 2) {
            piece->negated = true;
            add_text(source, size, ":any");
        } else if (choice == 3) {
            strcpy(piece->characters, below(2) == 0 ? "ab" : "1");
            add_text(source, size, piece->characters[0] == '1' ? ":digit" : ":letter");
        } else {
            piece->negated = below(2) == 0;
            random_characters(piece->characters, 1 + below(2), wide);
            add_text(source, size, piece->negated ? "[:none-of " : "[:one-of ");
            add_characters(source, size, piece->characters);
            add_text(source, size, "]");
        }
        return piece;
    }
    if (choice == 5) {
        piece->kind = below(2) == 0 ? PIECE_START : PIECE_END;
        add_text(source, size, piece->kind == PIECE_START ? ":start" : ":end");
        return piece;
    }
    piece->count = 1;
    if (choice < 8) {
        piece->kind = PIECE_SEQUENCE;
        piece->count = below(4);
        add_text(source, size, "[");
    } else if (choice == 8) {
        piece->kind = PIECE_OR;
        piece->count = 1 + below(3);
        add_text(source, size, "[:or ");
    } else if (choice == 9) {
        piece->kind = below(2) == 0 ? PIECE_STAR : PIECE_PLUS;
        add_text(source, size, piece->kind == PIECE_STAR ? "[:zero-or-more " : "[:one-or-more ");
    } else if (choice == 10) {
        piece->kind = PIECE_REPEAT;
        piece->most = 1;
        add_text(source, size, "[:optional ");
    } else if (choice == 11) {
        piece->kind = PIECE_REPEAT;
        piece->least = below(3);
        piece->most = piece->least + below(3);
        snprintf(text, sizeof text, "[:repeat %zu %zu ", piece->least, piece->most);
        add_text(source, size, text);
    } else {
        piece->kind = PIECE_NAME;
        piece->least = depth;
        snprintf(text, sizeof text, "[:name %s ", names[depth]);
        add_text(source, size, text);
    }
    for (size_t i = 0; i < piece->count; i++) {
        piece->parts[i] = random_piece(source, size, depth - 1, wide);
        add_text(source, size, " ");
    }
    add_text(source, size, "]");
    return piece;
}

/* The position in bytes of a character. */
static size_t bytes_before(const char *text, size_t count) {
    size_t bytes = 0;
    for (size_t i = 0; i < count; i++) {
        bytes += text[i] == 'e' ? 2 : 1;
    }
    return bytes;
}

static void add_part(char *source, size_t size, const char *text, size_t start, size_t end,
                     bool buffer) {
    char part[32];
    snprintf(part, sizeof part, "%.*s", (int)(end - start), text + start);
    add_text(source, size, buffer ? "(buffer " : "");
    add_characters(source, size, part);
    add_text(source, size, buffer ? ")" : "");
}

/* Writes the match that the oracle found from a position on. */
static void add_match(char *source, size_t size, size_t start, bool buffer) {
    char text[128];
    snprintf(text, sizeof text, " (table :start %zu :end %zu :text ",
             bytes_before(oracle.text, start), bytes_before(oracle.text, oracle.end));
    add_text(source, size, text);
    add_part(source, size, oracle.text, start, oracle.end, buffer);
    add_text(source, size, " :parts (table");
    for (size_t i = 0; i < ORACLE_NAMES; i++) {
        if (oracle.ends[i] != NO_PLACE) {
            snprintf(text, sizeof text, " :n%zu ", i);
            add_text(source, size, text);
            add_part(source, size, oracle.text, oracle.starts[i], oracle.ends[i], buffer);
        }
    }
    add_text(source, size, "))");
}

/* Where the first match from a position on starts, or NO_PLACE. */
static size_t oracle_find(const struct piece_node *piece, size_t from, bool whole) {
    oracle.whole = whole;
    for (size_t start = from; start <= (whole ? from : oracle.length); start++) {
        for (size_t i = 0; i < ORACLE_NAMES; i++) {
            oracle.ends[i] = NO_PLACE;
        }
        if (oracle_piece(piece, start, NULL)) {
            return start;
        }
    }
    return NO_PLACE;
}

/*
 * A random pattern looked for in a random text by the library and by the oracle, which must find
 * the same: in the whole text, from a position on, every match, and each one replaced.
 */
static void run_text_patterns(void) {
    char text[12];
    char pattern[4096] = "";
    char source[16384] = "(let (text ";
    char part[64];
    bool buffer = below(4) == 0;
    size_t length = below(sizeof text);
    random_characters(text, length, !buffer);
    struct piece_node *piece = random_piece(pattern, sizeof pattern, 3, !buffer);
    oracle.text = text;
    oracle.length = length;
    oracle.work = 0;

    add_part(source, sizeof source, text, 0, length, buffer);
    add_text(source, sizeof source, " pattern ");
    add_text(source, sizeof source, pattern);
    add_text(source, sizeof source, ") (list (= (text-patterns/match text pattern)");
    if (oracle_find(piece, 0, true) == NO_PLACE) {
        add_text(source, sizeof source, " nil");
    } else {
        add_match(source, sizeof source, 0, buffer);
    }
    size_t from = below(length + 1);
    size_t start = oracle_find(piece, from, false);
    snprintf(part, sizeof part, ") (= (text-patterns/find text pattern %zu)",
             bytes_before(text, from));
    add_text(source, sizeof source, part);
    if (start == NO_PLACE) {
        add_text(source, sizeof source, " nil");
    } else {
        add_match(source, sizeof source, start, buffer);
    }
    add_text(source, sizeof source, ")");
    if (!may_be_empty(piece)) {
        char replaced[4 * sizeof text] = "";
        size_t end = 0;
        add_text(source, sizeof source, " (= (text-patterns/find-all text pattern) [");
        while ((start = oracle_find(piece, end, false)) != NO_PLACE) {
            size_t written = strlen(replaced);
            snprintf(replaced + written, sizeof replaced - written, "%.*s--", (int)(start - end),
                     text + end);
            add_match(source, sizeof source, start, buffer);
            end = oracle.end;
        }
        add_text(replaced, sizeof replaced, text + end);
        add_text(source, sizeof source, "]) (= (text-patterns/replace text pattern ");
        add_part(source, sizeof source, "--", 0, 2, buffer);
        add_text(source, sizeof source, ") ");
        add_part(source, sizeof source, replaced, 0, strlen(replaced), buffer);
        add_text(
            source, sizeof source,
            ") (= (text-patterns/replace text pattern (function (found) (get found :text))) text)");
    }
    add_text(source, sizeof source, "))");
    free_piece(piece);
    if (oracle.work > ORACLE_WORK) {
        return;
    }

    istle_context *context = istle_context_create(NULL);
    istle_value result;
    const char *written = "";
    size_t written_length;
    require(load_and_use(context, istle_text_patterns_init, "text-patterns") == ISTLE_OK,
            "cannot load text-patterns");
    if (istle_evaluate(context, "text-patterns", source, strlen(source), &result) != ISTLE_OK) {
        fprintf(stderr, "%s\n%s\n", source, istle_fault_message(context));
        require(false, "a valid pattern faulted");
    }
    require(istle_get_string(context, istle_to_text(context, result), &written, &written_length) ==
                ISTLE_OK,
            "cannot write the result");
    if (strstr(written, "false") != NULL) {
        fprintf(stderr, "%s\n%s\n", source, written);
        require(false, "a search differs from its oracle");
    }
    istle_context_destroy(context);
}

/* --- Cryptography and bytes as text --- */

/*
 * Random bytes are written as text and encrypted, which gives them back, and read as each of the
 * two and as the hash of a password, which gives a value or an error, never a fault. A text that
 * can be read is the only one for its bytes. One case in many computes the hash of a password.
 */
static void run_cryptography(void) {
    istle_context *context = create_context(false, true);
    static const char digits[] = "0aF+/-_=Zz9";
    char bytes[200];
    size_t length = below(sizeof bytes + 1);
    bool text = below(2) == 0; /* mostly what the encodings can have */
    for (size_t i = 0; i < length; i++) {
        bytes[i] = text ? digits[below(sizeof digits - 1)] : (char)next_random();
    }
    require(
        istle_global_define(context, "bytes", istle_buffer(context, bytes, length)) == ISTLE_OK &&
            istle_global_define(context, "slow", istle_boolean(context, below(64) == 0)) ==
                ISTLE_OK &&
            istle_global_define(context, "place",
                                istle_integer(context, (int64_t)below(length + 28))) == ISTLE_OK,
        "cannot define");
    static const char source[] =
        "(define key (randomness/buffer 32))"
        "(define kind (function (value) (if (error? value) (get (error-data value) :kind) :read)))"
        "(define reads-one? (function (parse write) (let (value (parse bytes))"
        "  (or (error? value) (= (buffer (write value)) bytes)))))"
        "(define message (cryptography/encrypt key bytes bytes))"
        "(define changed (buffer (text/slice message 0 place) (remainder (+ (get message place) 1) "
        "256)"
        "  (text/slice message (+ place 1))))"
        "(and (= (binary/parse-hexadecimal (binary/hexadecimal-of bytes)) bytes)"
        "  (= (binary/parse-base64 (binary/base64-of bytes)) bytes)"
        "  (= (binary/parse-base64-url (binary/base64-url-of bytes)) bytes)"
        "  (reads-one? binary/parse-base64 binary/base64-of) (reads-one? binary/parse-base64-url "
        "binary/base64-url-of)"
        "  (or (error? (binary/parse-hexadecimal bytes)) true)"
        "  (= (cryptography/decrypt key message bytes) bytes)"
        "  (= (kind (cryptography/decrypt key changed bytes)) :cannot-decrypt)"
        "  (= (kind (cryptography/decrypt key bytes)) :cannot-decrypt)"
        "  (= (kind (cryptography/password-matches? \"\" (string \"$scrypt$\" (binary/base64-of "
        "bytes))))"
        "    :invalid-password-hash)"
        "  (or (not slow) (cryptography/password-matches? bytes (cryptography/hash-password "
        "bytes))))";
    istle_value result;
    bool good = false;
    if (istle_evaluate(context, "cryptography", source, strlen(source), &result) != ISTLE_OK) {
        fprintf(stderr, "%s\n", istle_fault_message(context));
        require(false, "cryptography faulted");
    }
    require(istle_get_boolean(context, result, &good) == ISTLE_OK && good,
            "bytes were not given back, or a changed message was");
    istle_context_destroy(context);
}

/* --- Compression --- */

/* A stream in memory, which takes and gives a few bytes at a time and is often not ready. */
struct store {
    char *bytes;
    size_t length;
    size_t position;
};

/* How many bytes to go through, or 0, with the answer, when the store is not ready. */
static size_t store_count(size_t most, istle_stream_answer *answer) {
    if (below(8) == 0) {
        answer->state = ISTLE_STREAM_NOT_READY;
        return 0;
    }
    size_t count = 1 + below(below(2) == 0 ? 10 : 100000);
    return count < most ? count : most;
}

static istle_status read_store(istle_context *context, void *data, char *bytes, size_t capacity,
                               istle_stream_answer *answer) {
    (void)context;
    struct store *store = data;
    size_t left = store->length - store->position;
    if (left == 0) {
        answer->state = ISTLE_STREAM_END;
        return ISTLE_OK;
    }
    answer->count = store_count(left < capacity ? left : capacity, answer);
    memcpy(bytes, store->bytes + store->position, answer->count);
    store->position += answer->count;
    return ISTLE_OK;
}

static istle_status write_store(istle_context *context, void *data, const char *bytes,
                                size_t length, istle_stream_answer *answer) {
    (void)context;
    struct store *store = data;
    answer->count = store_count(length, answer);
    store->bytes = istle_reallocate(store->bytes, store->length + answer->count + 1);
    memcpy(store->bytes + store->length, bytes, answer->count);
    store->length += answer->count;
    return ISTLE_OK;
}

static void release_store(void *data) {
    struct store *store = data;
    istle_free(store->bytes);
    istle_free(store);
}

static const istle_stream_operations store_operations = {.read = read_store, .write = write_store};
static const istle_resource_type store_type = {
    .name = "store", .release = release_store, .stream = &store_operations};

/* (store buffer): a stream that gives these bytes, and to which others can be added. */
static istle_status create_store(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    const char *bytes;
    size_t length;
    if (count != 1 || istle_get_buffer(context, arguments[0], &bytes, &length) != ISTLE_OK) {
        return istle_fault(context, "store: expected a buffer");
    }
    struct store *store = istle_allocate(sizeof *store);
    *store = (struct store){.bytes = istle_allocate(length + 1), .length = length};
    memcpy(store->bytes, bytes, length);
    *result = istle_resource(context, &store_type, store);
    return ISTLE_OK;
}

/* (store-bytes store): all that it has. */
static istle_status store_bytes(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    void *data;
    if (count != 1 || istle_get_resource(context, arguments[0], &store_type, &data) != ISTLE_OK) {
        return istle_fault(context, "store-bytes: expected a store");
    }
    const struct store *store = data;
    *result = istle_buffer(context, store->bytes, store->length);
    return ISTLE_OK;
}

static istle_status store_init(istle_context *context) {
    if (istle_library_declare(context, "store") != ISTLE_OK ||
        istle_function_register(context, "store-bytes", store_bytes) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "store", create_store);
}

/* Changes compressed bytes: some of them, where they end, or what comes after. */
static size_t damage(char *bytes, size_t length, size_t capacity) {
    for (size_t count = below(4); count > 0 && length > 0; count--) {
        /* Often in the header, which decides the most. */
        bytes[below(below(2) == 0 && length > 20 ? 20 : length)] = (char)next_random();
    }
    if (below(4) == 0) {
        length = below(length + 1);
    }
    if (below(4) == 0) {
        size_t start = below(length + 1);
        size_t added = below(length - start + 1);
        added = added < capacity - length ? added : capacity - length;
        memmove(bytes + length, bytes + start, added);
        length += added;
    }
    return length;
}

/*
 * Random bytes are compressed, whole and through streams, and give themselves back. Once damaged,
 * they give the same data or the same kind of error in both ways, and never a fault.
 */
static void run_compression(void) {
    enum { LARGEST = 300000 };
    istle_context *context = create_context(false, true);
    char *bytes = istle_allocate(2 * LARGEST);
    size_t length = below(below(4) == 0 ? LARGEST : 300);
    size_t distance = 1 + below(1000);
    unsigned variety = 1 + (unsigned)below(200); /* how often a byte does not repeat another */
    for (size_t i = 0; i < length; i++) {
        bytes[i] = i < distance || below(variety) == 0 ? (char)next_random() : bytes[i - distance];
    }
    bool gzip = below(2) == 0;
    istle_value format;
    require(
        istle_owner_load(context, store_init) == ISTLE_OK &&
            istle_keyword(context, gzip ? "gzip" : "zstd", &format) == ISTLE_OK &&
            istle_global_define(context, "format", format) == ISTLE_OK &&
            istle_global_define(context, "level", istle_integer(context, 1 + (int64_t)below(9))) ==
                ISTLE_OK &&
            istle_global_define(context, "bytes", istle_buffer(context, bytes, length)) == ISTLE_OK,
        "cannot define");
    static const char source[] =
        "(define options (table :level level))"
        "(define kind (function (value) (if (error? value) (get (error-data value) :kind) value)))"
        "(define expand-all (function (packed options)"
        "  (kind (read-all (compression/reader (store packed) format options)))))"
        "(define same? (function (packed options)"
        "  (= (kind (compression/decompress packed format options)) (expand-all packed options))))"
        "(define below (store (buffer)))"
        "(define writer (compression/writer below format options))"
        "(write-all writer bytes)"
        "(close writer)";
    static const char given_back[] = "(define packed (compression/compress bytes format options))"
                                     "(if (and (= (compression/decompress packed format) bytes)"
                                     "      (= (expand-all (store-bytes below) (table)) bytes)"
                                     "      (= (expand-all packed (table)) bytes)) packed false)";
    static const char agrees[] =
        "(and (same? damaged (table)) (same? damaged (table :size-limit (length bytes))))";
    istle_value result = NULL;
    const char *packed;
    bool good = false;
    if (istle_evaluate(context, "compression", source, sizeof source - 1, NULL) != ISTLE_OK ||
        istle_evaluate(context, "compression", given_back, sizeof given_back - 1, &result) !=
            ISTLE_OK) {
        fprintf(stderr, "%s\n", istle_fault_message(context));
        require(false, "compression faulted");
    }
    require(istle_get_buffer(context, result, &packed, &length) == ISTLE_OK &&
                length <= LARGEST * 2,
            "bytes were not given back");
    memcpy(bytes, packed, length);
    length = damage(bytes, length, (size_t)LARGEST * 2);
    require(istle_global_define(context, "damaged", istle_buffer(context, bytes, length)) ==
                ISTLE_OK,
            "cannot define");
    if (istle_evaluate(context, "compression", agrees, sizeof agrees - 1, &result) != ISTLE_OK) {
        fprintf(stderr, "%s\n", istle_fault_message(context));
        require(false, "damaged data faulted");
    }
    require(istle_get_boolean(context, result, &good) == ISTLE_OK && good,
            "damaged data gave different results");
    istle_free(bytes);
    istle_context_destroy(context);
}

/* --- HTTP --- */

/* Pieces of requests, valid and not, that random requests are made of. */
static const char *const http_pieces[] = {
    "GET",
    "POST",
    "HEAD",
    " ",
    "/",
    "/path?query",
    "HTTP/1.1",
    "HTTP/1.0",
    "HTTP/2",
    "\r\n",
    "\r\n\r\n",
    "\n",
    "Host: x",
    "Content-Length: ",
    "Transfer-Encoding: chunked",
    "Transfer-Encoding: gzip",
    "Expect: 100-continue",
    "Connection: close",
    "Connection: keep-alive",
    ":",
    ";",
    ",",
    "0",
    "5",
    "1f",
    "ffffffffffffffff",
    "-1",
    "HTTP/1.1 200 OK\r\n",
    "HTTP/1.1 302 Found\r\n",
    "Transfer-Encoding: chunked\r\n\r\n",
    "Set-Cookie: a=1; Expires=Wed, 09 Jun 2027 10:00:00 GMT\r\n",
    "set-cookie:",
    "Location: /next?a#b",
    "5\r\nhello\r\n",
    "0\r\n\r\n",
    "\r",
    "abc",
    "hello",
    "\t",
    "\xC3\xA9",
    "\xFF",
    "",
    "Accept-Encoding: gzip;q=",
    "Accept-Encoding: zstd, *;q=0.1",
    "Content-Encoding: gzip",
    "Content-Encoding: zstd\r\n",
};

/* Random pieces next to each other. */
static size_t join_pieces(const char *const *pieces, size_t piece_count, char *bytes,
                          size_t capacity) {
    size_t length = 0;
    for (size_t left = below(40); left > 0; left--) {
        const char *piece = pieces[below(piece_count)];
        size_t size = strlen(piece);
        if (length + size > capacity) {
            break;
        }
        memcpy(bytes + length, piece, size);
        length += size;
    }
    return length;
}

/* Evaluates the source, which must not fault, and gives the name of the keyword that it gives. */
static const char *keyword_of(istle_context *context, const char *source, const char *bytes,
                              size_t length) {
    istle_value result;
    const char *name = "";
    if (istle_evaluate(context, "http", source, strlen(source), &result) != ISTLE_OK) {
        fprintf(stderr, "%.*s\n%s\n", (int)length, bytes, istle_fault_message(context));
        require(false, "http faulted");
    }
    require(istle_get_keyword(context, result, &name) == ISTLE_OK, "http gave no keyword");
    return name;
}

static istle_context *create_http_context(void) {
    istle_context *context = istle_context_create(NULL);
    require(istle_library_load(context, istle_event_loop_init) == ISTLE_OK &&
                load_and_use(context, istle_networking_init, "networking") == ISTLE_OK &&
                load_and_use(context, istle_text_init, "text") == ISTLE_OK &&
                istle_library_load(context, istle_prelude_init) == ISTLE_OK &&
                load_and_use(context, istle_http_init, "http") == ISTLE_OK &&
                load_and_use(context, istle_compression_init, "compression") == ISTLE_OK &&
                load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK,
            "cannot load http");
    return context;
}

/*
 * A request of random pieces, written over a connection to http/serve: the server never faults,
 * and answers with HTTP or with nothing. Its listener waits only a little for each read, so that a
 * request that never ends closes the connection soon. Half of the servers receive bodies as
 * streams, and send them back as they come.
 */
static void run_http(void) {
    istle_context *context = create_http_context();
    char bytes[512];
    size_t length =
        join_pieces(http_pieces, sizeof http_pieces / sizeof http_pieces[0], bytes, sizeof bytes);
    require(
        istle_global_define(context, "request", istle_buffer(context, bytes, length)) == ISTLE_OK &&
            istle_global_define(context, "end-early", istle_boolean(context, below(2))) ==
                ISTLE_OK &&
            istle_global_define(context, "streaming", istle_boolean(context, below(2))) == ISTLE_OK,
        "cannot define");
    /* Half of the clients end their writing side, so the server reads the end at once. */
    static const char source[] =
        "(let (listener (networking/listen \"127.0.0.1\" 0 50)"
        "      server (start http/serve listener"
        "                    (function (request)"
        "                      (table :status 200 :compress true :body (get request :body)))"
        "                    (table :body-limit 64 :stream streaming))"
        "      connection (networking/connect \"127.0.0.1\" (networking/listening-port listener) "
        "2000)"
        "      written (write-all connection request)"
        "      ended (if end-early (networking/close-writing connection) nil)"
        "      answer (read-all connection)"
        "      closed (close listener)"
        "      served (wait server))"
        "  (if (error? answer) (get (error-data answer) :kind)"
        "    (if (or (empty? answer) (= (text/position-of answer (buffer \"HTTP/1.1 \")) 0))"
        "      :valid :invalid)))";
    const char *kind = keyword_of(context, source, bytes, length);
    require(strcmp(kind, "valid") == 0 || strcmp(kind, "connection-closed") == 0,
            "serve-http did not answer with HTTP");
    istle_context_destroy(context);
}

/*
 * A response of random pieces, most of them after a head that is valid: http/request gives a
 * response or an error, whether it reads the body as a stream or not, decompresses it or not, and
 * uses the connection again or not.
 */
static void run_http_response(void) {
    static const char *const heads[] = {
        "", "HTTP/1.1 200 OK\r\n\r\n", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n", "HTTP/1.1 307 Moved\r\nLocation: "};
    istle_context *context = create_http_context();
    char bytes[512];
    const char *head = heads[below(sizeof heads / sizeof heads[0])];
    size_t length = strlen(head);
    memcpy(bytes, head, length);
    length += join_pieces(http_pieces, sizeof http_pieces / sizeof http_pieces[0], bytes + length,
                          sizeof bytes - length);
    require(istle_global_define(context, "response", istle_buffer(context, bytes, length)) ==
                    ISTLE_OK &&
                istle_global_define(context, "decompressing", istle_boolean(context, below(2))) ==
                    ISTLE_OK &&
                istle_global_define(context, "streaming", istle_boolean(context, below(2))) ==
                    ISTLE_OK,
            "cannot define");
    /* It answers twice in each connection, which the client keeps when it can. */
    static const char source[] =
        "(let (listener (networking/listen \"127.0.0.1\" 0 500)"
        "      answer (function ()"
        "               (loop ()"
        "                 (let (connection (networking/accept listener))"
        "                   (if (or (not connection) (error? connection))"
        "                     nil"
        "                     (let (served (loop (left 2)"
        "                                    (if (and (> left 0) (= (type-of (read connection)) "
        ":buffer)"
        "                                             (= (write-all connection response) nil))"
        "                                      (again (- left 1))"
        "                                      nil))"
        "                           closed (close connection))"
        "                       (again))))))"
        "      server (start answer)"
        "      port (text/of (networking/listening-port listener))"
        "      pool (http/connections)"
        "      ask (function ()"
        "            (let (got (http/request (table :url (string \"http://127.0.0.1:\" port "
        "\"/a/b\")"
        "                                           :stream streaming :body-limit 64 :redirects 2"
        "                                           :decompress decompressing :connections pool"
        "                                           :limit 500))"
        "                  body (if (error? got) nil (get got :body))"
        "                  all (if (and streaming body) (read-all body) body)"
        "                  ended (if (and streaming body) (close body) nil))"
        "              (or (error? got) (error? all) (<= (length all) 64))))"
        "      first-good (ask)"
        "      second-good (ask)"
        "      emptied (close pool)"
        "      closed (close listener)"
        "      served (wait server))"
        "  (if (and first-good second-good) :valid :invalid))";
    require(strcmp(keyword_of(context, source, bytes, length), "valid") == 0,
            "request-http gave more than its limit");
    istle_context_destroy(context);
}

/*
 * A form of random pieces, valid and not: it gives the same parts, or the same error, whole and as
 * a stream that comes in pieces of any size. A form written from random parts reads back the same.
 */
static void run_multipart(void) {
    static const char *const pieces[] = {
        "--b",
        "--b\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\n",
        "\r\n--b\r\nContent-Disposition: form-data; name=\"a\"; filename=\"b\"\r\n\r\n",
        "\r\n--b--",
        "\r\n--b",
        "\r\n",
        "\r\n\r\n",
        "\r",
        "\n",
        "-",
        "--",
        " ",
        "Content-Disposition: ",
        "form-data",
        "; name=",
        ";",
        "\"",
        "name",
        "=",
        "\\",
        "x: y",
        ":",
        "hello",
        "\xC3\xA9",
        "\xFF",
    };
    istle_context *context = create_http_context();
    char bytes[1024];
    size_t length = join_pieces(pieces, sizeof pieces / sizeof pieces[0], bytes, sizeof bytes);
    require(istle_global_define(context, "form", istle_buffer(context, bytes, length)) ==
                    ISTLE_OK &&
                istle_global_define(context, "size", istle_integer(context, below(40) + 1)) ==
                    ISTLE_OK &&
                istle_global_define(context, "part-limit", istle_integer(context, below(30))) ==
                    ISTLE_OK,
            "cannot define");
    static const char source[] =
        "(define request"
        "  (function (body)"
        "    (table :headers (table \"content-type\" \"multipart/form-data; boundary=b\") :body "
        "body)))"
        "(define outcome"
        "  (function (parts) (if (error? parts) (get (error-data parts) :kind) parts)))"
        "(define options (table :part-limit part-limit :count-limit 3))"
        "(define listener (networking/listen \"127.0.0.1\" 0))"
        "(define connecting"
        "  (start networking/connect \"127.0.0.1\" (networking/listening-port listener)))"
        "(define stream (networking/accept listener))"
        "(define writing (wait connecting))"
        "(close listener)"
        "(start (function ()"
        "         (loop (left form)"
        "           (let (some (if (< (length left) size) (length left) size)"
        "                 sent (if (= some 0) nil (write-all writing (text/slice left 0 some))))"
        "             (pause)"
        "             (if (or (= some 0) (error? sent))"
        "               (let (closed (close writing)) nil)"
        "               (again (text/slice left some)))))))"
        "(define whole (outcome (http/parse-multipart (request form) options)))"
        "(define pieces (outcome (http/parse-multipart (request stream) options)))"
        "(close stream)"
        "(define parts [(table :name \"x\" :headers (table \"x\" \"y\") :body form)"
        "               (table :name \"y\" :file-name \"z\" :headers (table) :body (buffer))])"
        "(define back (http/parse-multipart (http/multipart-of parts)))"
        "(if (= whole pieces) (if (= back parts) :valid :not-read-back) :different)";
    const char *kind = keyword_of(context, source, bytes, length);
    if (strcmp(kind, "valid") != 0) {
        fprintf(stderr, "%s\n%.*s\n", kind, (int)length, bytes);
        require(false, "a form was not read the same");
    }
    istle_context_destroy(context);
}

/* --- Datagrams and Unix sockets --- */

/*
 * A datagram of random bytes, of any size around the limits, to a host of random pieces: it arrives
 * whole from the port that sent it, or gives an error. A path of random pieces never faults either;
 * none of them leads to a directory that exists.
 */
static void run_datagram(void) {
    static const char *const hosts[] = {"127.0.0.1", "::1",      "::ffff:", "::",       "0",
                                        "1.",        "%lo0",     "fe80::",  ":",        " ",
                                        "ffff",      "\xc3\xa9", "\x01",    "localhost"};
    static const size_t sizes[] = {0, 1, 1472, 9216, 65507, 65508, 65527, 65528, 70000};
    static char bytes[70000];
    enum { PIECES = sizeof hosts / sizeof hosts[0] };
    istle_context *context = create_http_context();
    char host[128];
    char path[256];
    istle_value host_value;
    istle_value path_value;
    size_t size = below(2) ? sizes[below(sizeof sizes / sizeof sizes[0])] : below(2000);
    for (size_t i = 0; i < size; i += 1 + below(64)) {
        bytes[i] = (char)below(256);
    }
    size_t length = below(2) ? 0 : join_pieces(hosts, PIECES, host, sizeof host - 1);
    if (length == 0) {
        const char *local = hosts[below(2)];
        length = strlen(local);
        memcpy(host, local, length);
    } else if (below(8) == 0) {
        host[length++] = '\0';
    }
    static const char prefix[] = "build/no-such-directory/";
    size_t path_length = below(2) ? 0 : sizeof prefix - 1;
    memcpy(path, prefix, path_length);
    if (path_length > 0) {
        path_length += join_pieces(hosts, PIECES, path + path_length, sizeof path - path_length);
    }
    require(istle_string(context, host, length, &host_value) == ISTLE_OK &&
                istle_string(context, path, path_length, &path_value) == ISTLE_OK &&
                istle_global_define(context, "host", host_value) == ISTLE_OK &&
                istle_global_define(context, "path", path_value) == ISTLE_OK &&
                istle_global_define(context, "bytes", istle_buffer(context, bytes, size)) ==
                    ISTLE_OK,
            "cannot define");
    static const char source[] =
        "(let (four (networking/open-datagram-socket \"127.0.0.1\" 0)"
        "      six (networking/open-datagram-socket \"::1\" 0)"
        "      send-to (function (from to)"
        "                (if (or (error? from) (error? to))"
        "                  :valid"
        "                  (let (sent (networking/send-datagram from bytes host "
        "(networking/listening-port to))"
        "                        got (if (error? sent) nil (networking/receive-datagram to 0)))"
        "                    (if (or (error? sent) (error? got) (= (get got :bytes) bytes))"
        "                      :valid"
        "                      :invalid))))"
        "      outcomes [(send-to four four) (send-to six six)])"
        "  (if (and (= outcomes [:valid :valid])"
        "           (error? (networking/listen-unix path))"
        "           (error? (networking/connect-unix path 1)))"
        "    :valid"
        "    :invalid))";
    require(strcmp(keyword_of(context, source, host, length), "valid") == 0,
            "a datagram changed on its way, or a path that cannot be used was");
    istle_context_destroy(context);
}

/* --- WebSockets --- */

/* A frame with random bytes, masked if it is of a client. Gives its length. */
static size_t make_frame(char *frame, unsigned first, const char *payload, size_t length,
                         bool client) {
    size_t used = 0;
    unsigned char mask[4] = {0};
    frame[used++] = (char)first;
    frame[used++] = (char)((client ? 0x80 : 0) | (length < 126 ? length : 126));
    if (length >= 126) {
        frame[used++] = (char)(length >> 8);
        frame[used++] = (char)(length & 0xff);
    }
    if (client) {
        for (size_t i = 0; i < 4; i++) {
            mask[i] = (unsigned char)below(256);
            frame[used++] = (char)mask[i];
        }
    }
    for (size_t i = 0; i < length; i++) {
        frame[used++] = (char)((unsigned char)payload[i] ^ mask[i % 4]);
    }
    return used;
}

/*
 * Messages in random fragments, with control frames between them and an end, that arrive in random
 * pieces at a server or at a client: it receives the same messages. With some bytes changed, it
 * still ends, with nothing or with an error, and never faults.
 */
static void run_websocket(void) {
    enum { MESSAGE_LIMIT = 300, FRAMES = 12 };
    istle_context *context = create_http_context();
    require(load_and_use(context, istle_websockets_init, "websockets") == ISTLE_OK,
            "cannot load websockets");
    bool client = below(2) == 0; /* whether the frames are those of a client */
    bool changed = below(2) == 0;
    char bytes[FRAMES * (2 * MESSAGE_LIMIT + 64)];
    char payload[MESSAGE_LIMIT];
    size_t length = 0;
    size_t message_length = 0; /* of the message in progress */
    bool in_message = false;
    istle_value messages[FRAMES];
    char message[MESSAGE_LIMIT];
    size_t message_count = 0;
    for (size_t i = 0; i < FRAMES; i++) {
        if (below(3) == 0) {
            size_t size = below(126);
            memset(payload, 'p', size);
            length += make_frame(bytes + length, 0x89 + (unsigned)below(2), payload, size, client);
            continue;
        }
        size_t size = below(MESSAGE_LIMIT - message_length + 1);
        for (size_t j = 0; j < size; j++) {
            payload[j] = (char)below(256);
        }
        bool final = below(2) == 0;
        memcpy(message + message_length, payload, size);
        message_length += size;
        length += make_frame(bytes + length, (final ? 0x80 : 0) | (in_message ? 0 : 2), payload,
                             size, client);
        in_message = !final;
        if (final) {
            messages[message_count++] = istle_buffer(context, message, message_length);
            message_length = 0;
        }
    }
    length += make_frame(bytes + length, 0x88, "\x03\xE8", 2, client);
    for (size_t left = changed ? 1 + below(4) : 0; left > 0; left--) {
        bytes[below(length)] = (char)below(256);
    }
    require(
        istle_global_define(context, "frames", istle_buffer(context, bytes, length)) == ISTLE_OK &&
            istle_global_define(context, "sent", istle_vector(context, message_count, messages)) ==
                ISTLE_OK &&
            istle_global_define(context, "step", istle_integer(context, 1 + (int64_t)below(400))) ==
                ISTLE_OK &&
            istle_global_define(context, "client", istle_boolean(context, client)) == ISTLE_OK &&
            istle_global_define(context, "changed", istle_boolean(context, changed)) == ISTLE_OK,
        "cannot define");
    static const char source[] =
        "(define results (channel 1))"
        "(define write-frames"
        "  (function (stream)"
        "    (let (reading (start read-all stream)"
        "          written (loop (i 0)"
        "                    (if (< i (length frames))"
        "                      (let (end (+ i step)"
        "                            end (if (< end (length frames)) end (length frames))"
        "                            outcome (write-all stream (text/slice frames i end)))"
        "                        (do (pause) (if (error? outcome) nil (again end))))"
        "                      nil)))"
        /* Changed bytes can announce a frame that never comes, so the end is not waited for. */
        "      (let (ended (if changed (wait reading 20) (wait reading)))"
        "        (do (cancel reading) (close stream))))))"
        "(define receive-all"
        "  (function (websocket)"
        "    (loop (received [])"
        "      (let (message (websockets/receive-message websocket))"
        "        (if (or (= message nil) (error? message))"
        "          (do (send results [received message]) nil)"
        "          (again (append received message)))))))"
        "(define listener (networking/listen \"127.0.0.1\" 0 2000))"
        "(define server"
        "  (start http/serve listener"
        "    (function (request)"
        "      (let (answer (websockets/accept request receive-all (table :message-limit 300)))"
        "        (if client answer (put answer :upgrade write-frames))))))"
        "(define address (string \"//127.0.0.1:\" (text/of (networking/listening-port listener)) "
        "\"/\"))"
        "(if client"
        "  (write-frames"
        "    (get (http/request"
        "           (table :url (string \"http:\" address) :upgrade \"websocket\""
        "                  :headers (table \"sec-websocket-version\" \"13\""
        "                                  \"sec-websocket-key\" \"dGhlIHNhbXBsZSBub25jZQ==\")))"
        "         :body))"
        "  (receive-all (websockets/open (string \"ws:\" address) (table :message-limit 300))))"
        "(define result (receive results))"
        "(close listener)"
        "(wait server)"
        "(let ([received end] result)"
        "  (if (or (and changed"
        "               (or (= end nil)"
        "                   (has? (table :websocket-closed true :invalid-websocket true"
        "                                :message-too-large true)"
        "                         (get (error-data end) :kind))))"
        "          (and (= received sent) (= end nil)))"
        "    :valid :invalid))";
    require(strcmp(keyword_of(context, source, bytes, length), "valid") == 0,
            "a websocket did not receive what was sent");
    istle_context_destroy(context);
}

/* --- URLs --- */

/* Random paths and queries: what they mean stays the same when it is written and read again. */
static void run_urls(void) {
    static const char *const pieces[] = {"/",   "//", "&", "=", "+",      "%",        "%2F",
                                         "%2f", "%C", "a", "?", "%C3%A9", "\xC3\xA9", "\xFF",
                                         "%00", "..", "b", "#", " ",      "%E2%82%AC"};
    istle_context *context = create_http_context();
    char bytes[256];
    size_t length = join_pieces(pieces, sizeof pieces / sizeof pieces[0], bytes, sizeof bytes);
    require(istle_global_define(context, "text", istle_buffer(context, bytes, length)) == ISTLE_OK,
            "cannot define");
    static const char source[] =
        "(let (path (http/parse-url-path text)"
        "      pairs (http/query-pairs text)"
        "      values (http/parse-query text))"
        "  (if (and (or (error? path) (= path (http/parse-url-path (http/url-path-of path))))"
        "           (or (error? pairs) (= pairs (http/query-pairs (http/query-of pairs))))"
        "           (or (error? values) (= values (http/parse-query (http/query-of values))))"
        "           (= (error? pairs) (error? values)))"
        "    :valid :invalid))";
    require(strcmp(keyword_of(context, source, bytes, length), "valid") == 0,
            "a URL is not the same after it is written and read again");
    istle_context_destroy(context);
}

/* --- TLS --- */

/* Pieces of what a client of TLS could send: headers of records and of messages, and others. */
struct piece {
    const char *bytes;
    size_t length; /* some have null bytes */
};

#define PIECE(bytes) {bytes, sizeof bytes - 1}

static const struct piece tls_pieces[] = {
    PIECE("\x16\x03\x01"),
    PIECE("\x16\x03\x03"),
    PIECE("\x15\x03\x03"),
    PIECE("\x17\x03\x03"),
    PIECE("\x14\x03\x03"),
    PIECE("\x16\x03\x04"),
    PIECE("\x16\x02\x00"),
    PIECE("\x00\x05"),
    PIECE("\x00\x30"),
    PIECE("\x01\x00"),
    PIECE("\x40\x00"),
    PIECE("\xff\xff"),
    PIECE("\x01\x00\x00\x2c"),
    PIECE("\x03\x03"),
    PIECE("\x00\x02\x13\x01"),
    PIECE("\x00\x00"),
    PIECE("\x01"),
    PIECE("\x00"),
    PIECE("\xff"),
    PIECE("GET / HTTP/1.1\r\n\r\n"),
    PIECE("\x80\x2e\x01\x03\x01"),
};

/*
 * Random bytes, partly made of the pieces above, sent to a TLS server: the handshake gives an
 * error, never a fault. Its listener waits only a little for each read, so that bytes that never
 * end a record close the connection soon.
 */
static void run_tls(void) {
    istle_context *context = istle_context_create(NULL);
    require(istle_library_load(context, istle_event_loop_init) == ISTLE_OK &&
                load_and_use(context, istle_networking_init, "networking") == ISTLE_OK &&
                istle_library_load(context, istle_prelude_init) == ISTLE_OK &&
                load_and_use(context, istle_tls_init, "tls") == ISTLE_OK,
            "cannot load tls");
    char bytes[512];
    size_t length = 0;
    for (size_t pieces = below(40); pieces > 0; pieces--) {
        char random_byte = (char)below(256);
        struct piece piece = below(3) == 0
                                 ? (struct piece){&random_byte, 1}
                                 : tls_pieces[below(sizeof tls_pieces / sizeof tls_pieces[0])];
        if (length + piece.length > sizeof bytes) {
            break;
        }
        memcpy(bytes + length, piece.bytes, piece.length);
        length += piece.length;
    }
    require(istle_global_define(context, "request", istle_buffer(context, bytes, length)) ==
                ISTLE_OK,
            "cannot define");
    static const char source[] =
        "(let (listener (networking/listen \"127.0.0.1\" 0 50)"
        "      server (start (function ()"
        "               (let (connection (try (networking/accept listener)))"
        "                 (tls/server connection"
        "                             (table :certificate \"tests/tls/server.pem\""
        "                                    :key \"tests/tls/server-key.pem\")))))"
        "      connection (networking/connect \"127.0.0.1\" (networking/listening-port listener) "
        "2000)"
        "      written (write-all connection request)"
        "      closed (close connection)"
        "      outcome (wait server)"
        "      done (close listener))"
        "  (if (error? outcome) (get (error-data outcome) :kind) :accepted))";
    istle_value result;
    const char *kind = "";
    if (istle_evaluate(context, "tls", source, strlen(source), &result) != ISTLE_OK) {
        fprintf(stderr, "%s\n", istle_fault_message(context));
        require(false, "tls-server faulted");
    }
    require(istle_get_keyword(context, result, &kind) == ISTLE_OK &&
                (strcmp(kind, "tls-failure") == 0 || strcmp(kind, "connection-closed") == 0 ||
                 strcmp(kind, "timed-out") == 0),
            "tls-server did not give an error of TLS");
    istle_context_destroy(context);
}

/* --- Files and processes --- */

#define DELETE_TREE "files/delete-tree"

static const char *const system_functions[] = {
    "files/list-directory",
    "files/create-directory",
    "files/delete-directory",
    "files/create-directories",
    DELETE_TREE,
    "files/rename",
    "files/details",
    "files/exists?",
    "files/open",
    "files/open",
    "files/read-at",
    "files/write-at",
    "files/resize",
    "files/lock",
    "files/persist",
    "files/persist-directory",
    "system/start-process",
    "system/start-process",
    "system/wait-process",
    "system/stop-process",
    "system/environment-variable",
    "get",
    "read-all",
    "close",
};

/* Programs that always end soon, whatever their arguments. */
static const char *const system_arguments[] = {
    "\"a\"",
    "\"a/b\"",
    "\"a/b/c/d\"",
    "\"b\"",
    "\"\"",
    "\".\"",
    "\"none\"",
    "\"true\"",
    "\"false\"",
    "\"echo\"",
    "\"no-such-program\"",
    "\"HOME\"",
    "(string (buffer 97 0))",
    "[\"x\" \"y\"]",
    "[(string (buffer 0))]",
    "[1]",
    "[]",
    "(table)",
    "(table :directory \"a\")",
    "(table :directory \"none\")",
    "(table :environment (table \"K\" \"V\"))",
    "(table :environment (table \"=\" \"V\"))",
    "(files/open \"b\" :update)",
    "(files/open \"c\" :append)",
    "(files/open \"c\")",
    "(buffer \"text\")",
    ":create",
    ":update",
    ":append",
    "0",
    "-1",
    "70000",
    ":force",
    ":itself",
    ":process",
    ":output",
    ":error",
    ":input",
    "1",
    "nil",
};

/* Removes a directory and all that it holds, without following links. */
static bool remove_tree(const char *path) {
    struct stat status;
    if (lstat(path, &status) != 0) {
        return false;
    }
    if (S_ISDIR(status.st_mode)) {
        DIR *directory = opendir(path);
        if (directory == NULL) {
            return false;
        }
        const struct dirent *entry;
        bool removed = true;
        while ((entry = readdir(directory)) != NULL) {
            if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
                char inside[1024];
                snprintf(inside, sizeof inside, "%s/%s", path, entry->d_name);
                removed = remove_tree(inside) && removed;
            }
        }
        closedir(directory);
        return removed && rmdir(path) == 0;
    }
    return unlink(path) == 0;
}

/*
 * Random calls to the functions of files and processes, in a directory of their own, whose
 * results become the arguments of the next calls. They give errors or fault, and never crash. A
 * tree is deleted only by one of the paths above, all inside the directory, since a result can be
 * any path, such as what HOME has.
 */
static void run_system(void) {
    char directory[] = "/tmp/istle-fuzz-XXXXXX";
    require(mkdtemp(directory) != NULL && chdir(directory) == 0, "cannot use a directory");
    require(setenv("HOME", directory, 1) == 0, "cannot set HOME");
    istle_context *context = istle_context_create(NULL);
    require(istle_library_load(context, istle_event_loop_init) == ISTLE_OK &&
                istle_library_load(context, istle_prelude_init) == ISTLE_OK &&
                load_and_use(context, istle_files_init, "files") == ISTLE_OK &&
                load_and_use(context, istle_system_init, "system") == ISTLE_OK,
            "cannot load files and system");
    for (size_t i = 0; i < VALUES; i++) {
        char name[8];
        snprintf(name, sizeof name, "v%zu", i);
        require(istle_global_define(context, name, istle_nil(context)) == ISTLE_OK,
                "cannot define a name");
    }
    for (int step = 0; step < 100; step++) {
        istle_scope scope = istle_scope_open(context);
        char source[512];
        size_t size = sizeof source;
        const char *function =
            system_functions[below(sizeof system_functions / sizeof system_functions[0])];
        bool only_known = strcmp(function, DELETE_TREE) == 0;
        size_t length = (size_t)snprintf(source, size, "(%s", function);
        for (size_t count = below(4); count > 0; count--) {
            if (!only_known && below(3) == 0) {
                length += (size_t)snprintf(source + length, size - length, " v%zu", below(VALUES));
            } else {
                length += (size_t)snprintf(
                    source + length, size - length, " %s",
                    system_arguments[below(sizeof system_arguments / sizeof system_arguments[0])]);
            }
        }
        snprintf(source + length, size - length, ")");
        istle_value result;
        if (istle_evaluate(context, "system", source, strlen(source), &result) == ISTLE_OK) {
            char name[8];
            snprintf(name, sizeof name, "v%zu", below(VALUES));
            require(istle_global_define(context, name, result) == ISTLE_OK, "cannot define");
        } else {
            require(istle_fault_message(context)[0] != '\0', "a fault has no message");
        }
        istle_scope_close(context, scope);
    }
    istle_context_destroy(context);
    require(chdir("/") == 0 && remove_tree(directory), "cannot remove the directory");
}

/* --- Databases --- */

static const char *const database_functions[] = {
    "query-database d",         "query-database d",     "execute-statement d",
    "execute-statement d",      "sqlite/open-database", "sqlite/query-database",
    "sqlite/execute-statement", "run-transaction d",    "close",
};

static const char *const database_words[] = {
    "select",
    "insert into",
    "values",
    "t",
    "u",
    "a",
    "b",
    "*",
    "from",
    "where",
    "(",
    ")",
    ",",
    ";",
    "?",
    ":a",
    "?2",
    "1",
    "x'ff'",
    "'text'",
    "null",
    "=",
    "+",
    "as",
    "begin",
    "commit",
    "sequences/update",
    "set",
    "rollback",
    "delete",
    "union",
    "1e999",
    "returning",
    "savepoint s",
    "--",
    "count(*)",
    "/*",
    "order by",
    "drop table",
    "create table",
};

static const char *const database_arguments[] = {
    "nil",
    ":memory",
    "\"file.db\"",
    "\"\"",
    "[1]",
    "[nil 1.5]",
    "[\"text\" (buffer 0 255)]",
    "(table :a 1)",
    "(table \"a\" true :b 2)",
    "(table :mode :read)",
    "(table :busy-limit 0)",
    "\"select 1 as a\"",
    "\"select * from t\"",
    "\"select ? as a, ? as b\"",
    "\"insert into t values (?, ?)\"",
    "\"update t set a = :a\"",
    "\"create table u (a, b)\"",
    "\"with recursive c(x) as (select 1 union all select x + 1 from c) select x from c\"",
    "(function (t) (sqlite/execute-statement t \"insert into t values (1, 2)\"))",
    "(function (t) (do (sqlite/execute-statement t \"delete from t\") (error :no \"no\")))",
    "(function (t) (do (pause) (sqlite/query-database t \"select * from t\")))",
    "(function (t) t)",
};

/* A string of Istle with a random statement of SQL, which is rarely valid. */
static size_t write_statement(char *text, size_t size) {
    size_t length = (size_t)snprintf(text, size, " \"");
    for (size_t count = below(12); count > 0; count--) {
        length += (size_t)snprintf(
            text + length, size - length, "%s ",
            database_words[below(sizeof database_words / sizeof database_words[0])]);
    }
    return length + (size_t)snprintf(text + length, size - length, "\"");
}

/*
 * Random calls to the functions of databases, in fibers that are cancelled at random, with their
 * results as arguments of the next calls. They give errors or fault, and never crash or stay stuck.
 */
static void run_sqlite(void) {
    char directory[] = "/tmp/istle-fuzz-XXXXXX";
    require(mkdtemp(directory) != NULL && chdir(directory) == 0, "cannot use a directory");
    istle_context *context = istle_context_create(NULL);
    require(istle_library_load(context, istle_event_loop_init) == ISTLE_OK &&
                istle_library_load(context, istle_prelude_init) == ISTLE_OK &&
                load_and_use(context, istle_sqlite_init, "sqlite") == ISTLE_OK,
            "cannot load sqlite");
    static const char setup[] = "(define d (sqlite/open-database \"file.db\"))"
                                "(sqlite/execute-statement d \"create table t (a unique, b)\")";
    require(istle_evaluate(context, "sqlite", setup, sizeof setup - 1, NULL) == ISTLE_OK,
            "cannot create a database");
    for (size_t i = 0; i < VALUES; i++) {
        char name[8];
        snprintf(name, sizeof name, "v%zu", i);
        require(istle_global_define(context, name, istle_nil(context)) == ISTLE_OK,
                "cannot define a name");
    }
    for (int step = 0; step < 60; step++) {
        istle_scope scope = istle_scope_open(context);
        char source[1024];
        size_t size = sizeof source;
        size_t length = (size_t)snprintf(
            source, size, "(let (f (start (function () (%s",
            database_functions[below(sizeof database_functions / sizeof database_functions[0])]);
        for (size_t count = below(4); count > 0; count--) {
            size_t choice = below(4);
            if (choice == 0) {
                length += (size_t)snprintf(source + length, size - length, " v%zu", below(VALUES));
            } else if (choice == 1) {
                length += write_statement(source + length, size - length);
            } else {
                length += (size_t)snprintf(source + length, size - length, " %s",
                                           database_arguments[below(sizeof database_arguments /
                                                                    sizeof database_arguments[0])]);
            }
        }
        snprintf(source + length, size - length,
                 ")))) (let (r (wait f %zu)) (do (cancel f) (if (error? r) (wait f) r))))",
                 below(8));
        istle_value result;
        if (istle_evaluate(context, "sqlite", source, strlen(source), &result) == ISTLE_OK) {
            char name[8];
            snprintf(name, sizeof name, "v%zu", below(VALUES));
            require(istle_global_define(context, name, result) == ISTLE_OK, "cannot define");
        } else {
            require(istle_fault_message(context)[0] != '\0', "a fault has no message");
        }
        istle_scope_close(context, scope);
    }
    istle_context_destroy(context);
    require(chdir("/") == 0 && remove_tree(directory), "cannot remove the directory");
}

/* --- The runs --- */

static int compare_names(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static char *read_source(const char *path) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    char *bytes = istle_allocate(1 << 16);
    bytes[fread(bytes, 1, (1 << 16) - 1, file)] = '\0';
    fclose(file);
    return bytes;
}

/* Adds the paths of the programs in a directory. */
static bool list_files(const char *path, char *names[MAX_FILES], size_t *count) {
    DIR *directory = opendir(path);
    if (directory == NULL) {
        return false;
    }
    const struct dirent *entry;
    while ((entry = readdir(directory)) != NULL && *count < MAX_FILES) {
        const char *extension = strrchr(entry->d_name, '.');
        if (extension != NULL && strcmp(extension, ".ist") == 0) {
            size_t size = strlen(path) + strlen(entry->d_name) + 2;
            names[*count] = istle_allocate(size);
            snprintf(names[(*count)++], size, "%s/%s", path, entry->d_name);
        }
    }
    closedir(directory);
    return true;
}

/*
 * Reads the programs of tests/lang/ and of its modules in a fixed order. Their tokens point into
 * the sources.
 */
static bool read_files(char *sources[MAX_FILES]) {
    char *names[MAX_FILES];
    size_t count = 0;
    if (!list_files("tests/lang", names, &count) ||
        !list_files("tests/lang/modules", names, &count)) {
        return false;
    }
    qsort(names, count, sizeof names[0], compare_names);
    for (size_t i = 0; i < count; i++) {
        sources[i] = read_source(names[i]);
        istle_free(names[i]);
        if (sources[i] != NULL && sources[i][0] != '\0') {
            files[file_count++] = split(sources[i]);
        }
    }
    return file_count > 0;
}

/* Whether the seed stands for a changed program, the only case that may never end. */
static bool is_program(uint64_t seed) { return seed % 4 >= 2; }

/* --- The terminal --- */

struct string_of_keys {
    char text[8192];
    size_t length;
};

/* What type-keys writes to the terminal, in pieces. It goes on reading until it is cancelled. */
static const char *typed_bytes;
static size_t typed_length;
static int typed_terminal;

static istle_status type_keys(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    (void)count;
    (void)arguments;
    (void)result;
    /* What the program draws has to go somewhere. */
    char ignored[4096];
    struct pollfd ready = {.fd = typed_terminal, .events = POLLIN};
    while (poll(&ready, 1, 0) == 1 && read(typed_terminal, ignored, sizeof ignored) > 0) {
    }
    size_t length = typed_length < 40 ? typed_length : 1 + below(40);
    require(length == 0 || write(typed_terminal, typed_bytes, length) == (ssize_t)length,
            "cannot type");
    typed_bytes += length;
    typed_length -= length;
    istle_wait wait = {.descriptor = -1, .timeout = 1 + (int64_t)below(3)};
    return istle_pause(context, &wait, type_keys, 0, NULL);
}

static istle_status typing_init(istle_context *context) {
    if (istle_library_declare(context, "typing") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "type-keys", type_keys);
}

/* Bytes of which many are a part of the sequences that keys send. */
static size_t random_keys(char *bytes, size_t most) {
    static const char likely[] = "\x1b\x1b\x1b[[[OO0123456789;;~$^ABCDEFHMPZad\r\x7f";
    size_t length = 1 + below(most);
    for (size_t i = 0; i < length; i++) {
        bytes[i] = below(4) != 0 ? likely[below(sizeof likely - 1)] : (char)next_random();
    }
    return length;
}

static void add_key(struct string_of_keys *keys, const struct key *key) {
    int length =
        snprintf(keys->text + keys->length, sizeof keys->text - keys->length, "%s%s/%d%d%d ",
                 key->name == NULL ? "" : ":", key->name == NULL ? key->text : key->name,
                 key->control, key->alt, key->shift);
    keys->length += (size_t)length;
    require(keys->length < sizeof keys->text, "the keys do not fit");
}

/* Whatever comes, all of it is taken, and it is the same however it was cut on the way. */
static void run_keys(void) {
    static struct string_of_keys whole;
    static struct string_of_keys in_parts;
    char bytes[256];
    size_t length = random_keys(bytes, sizeof bytes);
    whole.length = 0;
    in_parts.length = 0;
    for (size_t start = 0; start < length;) {
        struct key key;
        bool known;
        size_t taken = key_read(bytes + start, length - start, true, &key, &known);
        require(taken > 0 && taken <= length - start, "a key took no bytes or too many");
        if (known) {
            require((key.name == NULL) != (key.text[0] == '\0'), "a key is not one thing");
            add_key(&whole, &key);
        }
        start += taken;
    }
    size_t start = 0;
    for (size_t end = 1; end <= length; end++) {
        size_t taken = 1;
        while (start < end && taken > 0) {
            struct key key;
            bool known;
            taken = key_read(bytes + start, end - start, end == length, &key, &known);
            if (known) {
                add_key(&in_parts, &key);
            }
            start += taken;
        }
    }
    require(start == length && whole.length == in_parts.length &&
                memcmp(whole.text, in_parts.text, whole.length) == 0,
            "keys that came in parts are others");
}

/* The same bytes through a terminal, which is left as it was. */
static void run_terminal(void) {
    int terminal = posix_openpt(O_RDWR | O_NOCTTY);
    require(terminal >= 0 && grantpt(terminal) == 0 && unlockpt(terminal) == 0, "no terminal");
    int inner = open(ptsname(terminal), O_RDWR | O_NOCTTY);
    int input = dup(STDIN_FILENO);
    int output = dup(STDOUT_FILENO);
    struct termios before;
    struct termios after;
    fflush(stdout);
    require(inner >= 0 && tcgetattr(inner, &before) == 0 && dup2(inner, STDIN_FILENO) >= 0 &&
                dup2(inner, STDOUT_FILENO) >= 0,
            "cannot use the terminal");
    setenv("TERM", "xterm", 1);
    istle_context *context = istle_context_create(NULL);
    require(istle_library_load(context, istle_event_loop_init) == ISTLE_OK &&
                load_and_use(context, istle_terminal_init, "terminal") == ISTLE_OK,
            "cannot load the terminal");
    char bytes[300];
    size_t length = random_keys(bytes, 256);
    /* The first ones may be in the terminal before it is taken, where a line could edit them. */
    static const char source[] =
        "(define keys (terminal/take (function (terminal)"
        "  (let (writer (start (function () (type-keys))))"
        "    (loop (count 0)"
        "      (let (key (terminal/read-key terminal 100))"
        "        (if (error? key) (do (cancel writer) count)"
        "          (do (terminal/draw-screen terminal [\"k\"]) (again (+ count 1))))))))"
        "  (table :interrupt false)))"
        "(if (error? keys) -1 keys)";
    typed_bytes = bytes;
    typed_length = length;
    typed_terminal = terminal;
    istle_value result;
    bool passed =
        istle_owner_load(context, typing_init) == ISTLE_OK &&
        istle_evaluate(context, "terminal", source, sizeof source - 1, &result) == ISTLE_OK;
    if (!passed) {
        fprintf(stderr, "%s\n", istle_fault_message(context));
    }
    int64_t count = -1;
    require(passed && istle_get_integer(context, result, &count) == ISTLE_OK && count >= 0,
            "reading keys faulted");
    istle_context_destroy(context);
    require(tcgetattr(inner, &after) == 0 &&
                (after.c_lflag & (tcflag_t)(ICANON | ECHO | ISIG)) ==
                    (before.c_lflag & (tcflag_t)(ICANON | ECHO | ISIG)),
            "the terminal was not restored");
    dup2(input, STDIN_FILENO);
    dup2(output, STDOUT_FILENO);
    close(input);
    close(output);
    close(inner);
    close(terminal);
}

/* A line of a screen, with characters of every width and some that a terminal would obey. */
static istle_value random_line(istle_context *context) {
    static const char *const parts[] = {
        "a",        "b",  " ",       "  ", "\xe6\xbc\xa2",
        "\xcc\x81", "\t", "\x1b[2J", "\n", "\xf0\x9f\x91\xa9\xe2\x80\x8d",
        "word"};
    static const char *const colors[] = {"red", "bright-blue", "black"};
    istle_value pieces[5];
    size_t count = below(5);
    for (size_t i = 0; i < count; i++) {
        char text[256] = "";
        for (size_t left = below(12); left > 0; left--) {
            strcat(text, parts[below(sizeof parts / sizeof parts[0])]);
        }
        istle_value pairs[8];
        size_t pair_count = 1;
        istle_keyword(context, "text", &pairs[0]);
        istle_string(context, text, strlen(text), &pairs[1]);
        pieces[i] = pairs[1];
        if (below(2) == 0) {
            continue;
        }
        if (below(2) == 0) {
            istle_keyword(context, "color", &pairs[2 * pair_count]);
            istle_keyword(context, colors[below(3)], &pairs[2 * pair_count + 1]);
            pair_count++;
        }
        if (below(2) == 0) {
            istle_keyword(context, "background", &pairs[2 * pair_count]);
            pairs[2 * pair_count + 1] = istle_integer(context, (int64_t)below(256));
            pair_count++;
        }
        if (below(2) == 0) {
            istle_keyword(context, "underline", &pairs[2 * pair_count]);
            pairs[2 * pair_count + 1] = istle_boolean(context, true);
            pair_count++;
        }
        pieces[i] = istle_table(context, pair_count, pairs);
    }
    return istle_vector(context, count, pieces);
}

/* Writing only what changed from one screen to the next shows the same as writing all of it. */
static void run_screens(void) {
    static struct emulator changed;
    static struct emulator whole;
    static const struct palette palette = {.has_colors = true, .has_all = true};
    istle_context *context = istle_context_create(NULL);
    istle_value lines[EMULATOR_ROWS + 2];
    size_t count = 0;
    struct screen before = {0};
    emulator_start(&changed);
    for (int i = 0; i < 8; i++) {
        if (below(4) == 0) {
            count = below(EMULATOR_ROWS + 3);
        }
        for (size_t j = 0; j < sizeof lines / sizeof lines[0]; j++) {
            if (i == 0 || below(3) == 0) {
                lines[j] = random_line(context);
            }
        }
        struct screen after;
        struct bytes output = {0};
        require(screen_create(context, istle_vector(context, count, lines), EMULATOR_COLUMNS,
                              EMULATOR_ROWS, &after) == ISTLE_OK,
                "cannot lay out a screen");
        screen_change(i == 0 ? NULL : &before, &after, &palette, &output);
        emulator_write(&changed, output.bytes, output.length);
        output.length = 0;
        screen_change(NULL, &after, &palette, &output);
        emulator_start(&whole);
        emulator_write(&whole, output.bytes, output.length);
        require(!changed.failed && !whole.failed, "a screen has what no terminal understands");
        require(emulator_same(&changed, &whole), "a screen that changed is another one");
        istle_free(output.bytes);
        screen_free(&before);
        before = after;
    }
    screen_free(&before);
    istle_context_destroy(context);
}

/* In a process of its own, since it may crash or never end. */
static void run_seed(uint64_t seed, bool verbose) {
    /*
     * In seconds. Some changes make a program repeat forever, so a program stops soon. The other
     * cases always end. Both limits are of the time of the processor, which other processes do not
     * use up on a busy machine; the last one, of the time that passes, ends a case that waits
     * forever for something.
     */
    enum { LONGEST_PROGRAM = 2, LONGEST = 30, LONGEST_WAIT = 300 };
    const time_t longest = is_program(seed) ? LONGEST_PROGRAM : LONGEST;
    const struct itimerval limit = {.it_value.tv_sec = longest};
    state = seed;
    require(setitimer(ITIMER_PROF, &limit, NULL) == 0, "cannot limit the time of the processor");
    alarm(LONGEST_WAIT);
    if (seed % 4 == 0) {
        for (int i = 0; i < 10; i++) {
            core_release_object(program_context, run_value());
            run_json();
            run_binary();
            run_text_patterns();
            run_isolated();
            run_command_line();
            run_keys();
            run_screens();
        }
        run_terminal();
        run_cryptography();
        run_compression();
        run_http();
        run_datagram();
        run_http_response();
        run_multipart();
        run_urls();
        run_websocket();
        run_tls();
        run_system();
        run_sqlite(); /* last, as run_system, since they leave the root of the repository */
        return;
    }
    if (seed % 4 == 1) {
        run_calls(verbose);
        return;
    }
    struct string *source = make_program();
    run_program(source);
    core_release_object(program_context, source);
}

static void report(const char *executable, uint64_t seed, int status) {
    fprintf(stderr, "fuzz: seed %llu failed with status %d. To repeat it: %s %llu 1\n",
            (unsigned long long)seed, status, executable, (unsigned long long)seed);
    if (!is_program(seed)) {
        return;
    }
    size_t size = strlen(executable) + 32;
    char *path = istle_allocate(size);
    snprintf(path, size, "%s-%llu.ist", executable, (unsigned long long)seed);
    state = seed;
    struct string *source = make_program();
    FILE *file = fopen(path, "wb");
    if (file != NULL) {
        fwrite(source->bytes, 1, source->length, file);
        fclose(file);
        fprintf(stderr, "fuzz: the program is in %s\n", path);
    }
    core_release_object(program_context, source);
    istle_free(path);
}

int main(int argc, char **argv) {
    static char *sources[MAX_FILES];
    if (!read_files(sources)) {
        fprintf(stderr, "fuzz: cannot read tests/lang; run it from the root of the repository\n");
        return 1;
    }
    program_context = istle_context_create(NULL);
    uint64_t seed = argc > 2 ? strtoull(argv[1], NULL, 10) : 1;
    char *unit = "";
    unsigned long long limit = argc > 2 ? strtoull(argv[2], &unit, 10) : 400;
    time_t end = time(NULL) + (time_t)limit;
    int failures = 0;
    unsigned long long unfinished = 0;
    unsigned long long count = 0;
    while (failures < 10 && (unit[0] == 's' ? time(NULL) < end : count < limit)) {
        fflush(NULL);
        pid_t process = fork();
        if (process == 0) {
            run_seed(seed, argc > 2 && limit == 1);
            istle_context_destroy(program_context);
            exit(0); /* which also looks for leaks, on Linux */
        }
        int status = -1;
        waitpid(process, &status, 0);
        bool is_out_of_time =
            WIFSIGNALED(status) && (WTERMSIG(status) == SIGPROF || WTERMSIG(status) == SIGALRM);
        if (is_out_of_time && is_program(seed)) {
            unfinished++;
            printf("fuzz: seed %llu never ended\n", (unsigned long long)seed);
        } else if (status != 0) {
            failures++;
            report(argv[0], seed, status);
        }
        seed++;
        count++;
    }
    istle_context_destroy(program_context);
    for (size_t i = 0; i < file_count; i++) {
        istle_free(files[i].items);
    }
    for (size_t i = 0; i < MAX_FILES; i++) {
        istle_free(sources[i]);
    }
    printf("fuzz: %llu runs, %llu never ended, %d failed\n", count, unfinished, failures);
    return failures == 0 ? 0 : 1;
}
