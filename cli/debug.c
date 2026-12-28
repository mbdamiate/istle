#define _DEFAULT_SOURCE /* glibc hides sigaction from -std=c11 */

#include "debug.h"

#include <errno.h>
#include <inttypes.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * istle debug (ADR-089). The core says when the program stops, and this file reads commands until
 * one of them makes it go on. Commands come from the terminal itself, and what they show goes to
 * the standard error, so that the program keeps its own input and output.
 */

enum {
    LONGEST_COMMAND = 4096,
    SHOWN_CALLS = 20,
    SHOWN_LINES = 5, /* before and after the current one */
    SHOWN_VALUE = 70 /* bytes of each value in a list of names */
};

/* There is one debugger at most in a process, as a signal has to find it. */
static struct {
    istle_context *context;
    const char *program;
    FILE *input;
    bool from_file;  /* whether the commands come from a file, and not from somebody */
    bool ended;      /* whether the file ended: the program goes on without stopping again */
    bool interrupts; /* whether Ctrl-C stops the program */

    struct cli_stop_lines stops;

    istle_debug_way last_way; /* what an empty line repeats, or ISTLE_WAY_CONTINUE for nothing */

    /* While the program is stopped. */
    istle_debug_fiber *fibers;
    size_t fiber_count;
    size_t fiber;            /* the one looked at, among those */
    istle_debug_call *calls; /* of that fiber */
    size_t call_count;
    size_t call; /* the one looked at */
} debugger;

static void say(const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    vfprintf(stderr, format, arguments);
    va_end(arguments);
    fputc('\n', stderr);
}

/* --- Interrupting the program --- */

static void ask_to_stop(int number) {
    (void)number;
    istle_debug_ask(debugger.context);
}

/* The handler runs once, so that a second Ctrl-C ends a program that does not get to stop. */
static void set_interrupt(void (*handler)(int)) {
    if (debugger.interrupts) {
        struct sigaction action = {.sa_handler = handler, .sa_flags = SA_RESTART};
        if (handler == ask_to_stop) {
            action.sa_flags |= (int)SA_RESETHAND;
        }
        sigemptyset(&action.sa_mask);
        sigaction(SIGINT, &action, NULL);
    }
}

/* --- Source --- */

/* Gives a line of a text, from 1, and its length; or NULL after the last one. */
static const char *find_line(const char *text, size_t size, uint32_t number, size_t *length) {
    const char *end = text + size;
    for (; number > 1; number--) {
        const char *next = memchr(text, '\n', (size_t)(end - text));
        if (next == NULL) {
            return NULL;
        }
        text = next + 1;
    }
    if (text == end) {
        return NULL;
    }
    const char *next = memchr(text, '\n', (size_t)(end - text));
    *length = (size_t)((next == NULL ? end : next) - text);
    return text;
}

static void show_lines(const char *source, uint32_t first, uint32_t last, uint32_t current) {
    size_t size;
    char *text = cli_read_file(source, &size);
    if (text == NULL) {
        say("cannot read %s: %s", source, strerror(errno));
        return;
    }
    for (uint32_t number = first; number <= last; number++) {
        size_t length;
        const char *line = find_line(text, size, number, &length);
        if (line == NULL) {
            break;
        }
        say("%s%5" PRIu32 "  %.*s", number == current ? ">" : " ", number, (int)length, line);
    }
    free(text);
}

/* --- What the program was doing --- */

static void forget_calls(void) {
    istle_free(debugger.calls);
    debugger.calls = NULL;
    debugger.call_count = 0;
    debugger.call = 0;
}

static void forget(void) {
    forget_calls();
    istle_free(debugger.fibers);
    debugger.fibers = NULL;
    debugger.fiber_count = 0;
}

/* Looks at a fiber, in its innermost call that is not of a library. */
static void look_at(size_t fiber) {
    forget_calls();
    debugger.fiber = fiber;
    istle_debug_calls(debugger.context, debugger.fibers[fiber].fiber, &debugger.calls,
                      &debugger.call_count);
    while (debugger.call < debugger.call_count && debugger.calls[debugger.call].source == NULL) {
        debugger.call++;
    }
    if (debugger.call == debugger.call_count) {
        debugger.call = 0;
    }
}

/* Looks at the fiber that was running, if there is one. */
static void look(void) {
    istle_debug_fibers(debugger.context, &debugger.fibers, &debugger.fiber_count);
    debugger.fiber = debugger.fiber_count;
    for (size_t i = 0; i < debugger.fiber_count; i++) {
        if (debugger.fibers[i].is_current) {
            look_at(i);
        }
    }
}

static bool has_call(void) {
    if (debugger.call_count > 0) {
        return true;
    }
    say(debugger.fiber_count == 0 ? "nothing is running"
        : debugger.fiber == debugger.fiber_count
            ? "every fiber waits: choose one with fiber, from the list of fibers"
            : "this fiber has no calls");
    return false;
}

/* Up to the dot of the names that are unique. */
int cli_shown_length(const char *name) { return (int)strcspn(name, "."); }

static void show_call(const istle_debug_call *call) {
    fprintf(stderr, "%.*s", call->name == NULL ? 11 : cli_shown_length(call->name),
            call->name == NULL ? "(top level)" : call->name);
    if (call->source == NULL) {
        fputs(", in a library", stderr);
        return;
    }
    fprintf(stderr, " at %s:%" PRIu32, call->source, call->line);
    if (call->macro != NULL) {
        fprintf(stderr, ", in macro %.*s", cli_shown_length(call->macro), call->macro);
    }
}

/* The call looked at, with its line. */
static void show_place(void) {
    const istle_debug_call *call = &debugger.calls[debugger.call];
    uint64_t number = debugger.fibers[debugger.fiber].number;
    show_call(call);
    if (number != 0) {
        fprintf(stderr, ", in fiber %" PRIu64, number);
    }
    fputc('\n', stderr);
    if (call->source != NULL) {
        show_lines(call->source, call->line, call->line, call->line);
    }
}

/* --- Commands that show --- */

static void show_calls(void) {
    if (!has_call()) {
        return;
    }
    for (size_t i = 0; i < debugger.call_count; i++) {
        if (i == SHOWN_CALLS && debugger.call_count > SHOWN_CALLS + 1) {
            say("        ... %zu more", debugger.call_count - i);
            return;
        }
        fprintf(stderr, "%s%5zu  ", i == debugger.call ? ">" : " ", i + 1);
        show_call(&debugger.calls[i]);
        fputc('\n', stderr);
    }
}

const char *cli_fiber_state(istle_debug_state state) {
    static const char *const states[] = {
        [ISTLE_FIBER_RUNNING] = "running",
        [ISTLE_FIBER_READY] = "ready to run",
        [ISTLE_FIBER_WAITS_TIME] = "waits for a time",
        [ISTLE_FIBER_WAITS_STREAM] = "waits for input or output",
        [ISTLE_FIBER_WAITS_FIBER] = "waits for fiber",
        [ISTLE_FIBER_WAITS_SENDING] = "waits to send to a channel",
        [ISTLE_FIBER_WAITS_RECEIVING] = "waits to receive from a channel",
    };
    return states[state];
}

static void show_fiber(const istle_debug_fiber *fiber) {
    bool is_chosen = fiber == &debugger.fibers[debugger.fiber];
    fprintf(stderr, "%s%5" PRIu64 "  %s%s", is_chosen ? ">" : " ", fiber->number,
            fiber->number == 0 ? "the program, " : "", cli_fiber_state(fiber->state));
    if (fiber->state == ISTLE_FIBER_WAITS_FIBER) {
        fprintf(stderr, " %" PRIu64, fiber->waits_for);
    }
    istle_debug_call *calls;
    size_t count;
    istle_debug_calls(debugger.context, fiber->fiber, &calls, &count);
    for (size_t i = 0; i < count; i++) {
        if (calls[i].source != NULL) {
            fputs(", ", stderr);
            show_call(&calls[i]);
            break;
        }
    }
    istle_free(calls);
    fputc('\n', stderr);
}

static void show_fibers(void) {
    if (debugger.fiber_count == 0) {
        say("nothing is running");
    }
    /* The program itself first, though each of its forms has a new fiber. */
    for (int is_started = 0; is_started <= 1; is_started++) {
        for (size_t i = 0; i < debugger.fiber_count; i++) {
            if ((debugger.fibers[i].number != 0) == (is_started != 0)) {
                show_fiber(&debugger.fibers[i]);
            }
        }
    }
}

static void show_value(istle_context *context, istle_value value, size_t most) {
    const char *text;
    size_t length;
    if (istle_get_string(context, istle_to_text(context, value), &text, &length) != ISTLE_OK) {
        fputs("(cannot be shown)", stderr);
        return;
    }
    size_t shown = length;
    if (length > most) {
        shown = most;
        while (shown > 0 && ((unsigned char)text[shown] & 0xC0) == 0x80) {
            shown--; /* not in the middle of a character */
        }
    }
    fwrite(text, 1, shown, stderr);
    if (shown < length) {
        fputs(" ...", stderr);
    }
}

static const char gone[] = "(no longer kept)";

static void list_name(istle_context *context, const char *name, istle_value value, void *data) {
    size_t *count = data;
    (*count)++;
    fprintf(stderr, "  %s  ", name);
    if (value == NULL) {
        fputs(gone, stderr);
    } else {
        show_value(context, value, SHOWN_VALUE);
    }
    fputc('\n', stderr);
}

static void show_names(void) {
    if (!has_call()) {
        return;
    }
    if (debugger.calls[debugger.call].source == NULL) {
        say("this call is in a library, whose names are not kept");
        return;
    }
    size_t count = 0;
    istle_debug_names(debugger.context, debugger.fibers[debugger.fiber].fiber, debugger.call,
                      list_name, &count);
    if (count == 0) {
        say("there are no local names here");
    }
}

struct search {
    const char *name;
    bool found;
};

static void show_if_same(istle_context *context, const char *name, istle_value value, void *data) {
    struct search *search = data;
    if (strcmp(name, search->name) != 0) {
        return;
    }
    search->found = true;
    if (value == NULL) {
        fputs(gone, stderr);
    } else {
        show_value(context, value, SIZE_MAX);
    }
    fputc('\n', stderr);
}

static void show_name(const char *name) {
    if (!has_call()) {
        return;
    }
    istle_value fiber = debugger.fibers[debugger.fiber].fiber;
    struct search search = {.name = name};
    istle_debug_names(debugger.context, fiber, debugger.call, show_if_same, &search);
    if (search.found) {
        return;
    }
    istle_value value;
    if (istle_debug_global(debugger.context, fiber, debugger.call, name, &value) != ISTLE_OK) {
        say("%s", istle_fault_message(debugger.context));
        return;
    }
    show_value(debugger.context, value, SIZE_MAX);
    fputc('\n', stderr);
}

static void show_source(void) {
    if (debugger.fiber_count == 0) {
        show_lines(debugger.program, 1, 1 + 2 * SHOWN_LINES, 0);
        return;
    }
    if (!has_call()) {
        return;
    }
    const istle_debug_call *call = &debugger.calls[debugger.call];
    if (call->source == NULL) {
        say("this call is in a library");
        return;
    }
    show_lines(call->source, call->line > SHOWN_LINES ? call->line - SHOWN_LINES : 1,
               call->line + SHOWN_LINES, call->line);
}

static void show_help(void) {
    static const char help[] =
        "  stop-at file.ist:12   stop before this line runs\n"
        "  remove file.ist:12    no longer stop there\n"
        "  stops                 list where to stop\n"
        "  continue              go on to the next stop\n"
        "  step                  go on to the next line, also in functions that are called\n"
        "  next                  go on to the next line of this call, or of its caller\n"
        "  finish                go on until this call ends\n"
        "  calls                 list the calls in progress\n"
        "  call 2                look at one of them\n"
        "  names                 list the local names of the call\n"
        "  show name             show the whole value of a local or global name\n"
        "  fibers                list the fibers\n"
        "  fiber 3               look at one of them\n"
        "  source                show the lines around the call\n"
        "  exit                  end the program\n"
        "An empty line repeats the last step or next. Ctrl-C stops the program as it runs.\n";
    fputs(help, stderr);
}

/* --- Commands that choose --- */

bool cli_read_number(const char *text, uint64_t *number) {
    char *end;
    errno = 0;
    *number = strtoull(text, &end, 10);
    return *text >= '0' && *text <= '9' && *end == '\0' && errno == 0;
}

static void choose_call(const char *text) {
    uint64_t number;
    if (!has_call()) {
        return;
    }
    if (!cli_read_number(text, &number) || number == 0 || number > debugger.call_count) {
        say("there is no call %s", text);
        return;
    }
    debugger.call = (size_t)number - 1;
    show_place();
}

static void choose_fiber(const char *text) {
    uint64_t number;
    bool is_number = cli_read_number(text, &number);
    for (size_t i = debugger.fiber_count; is_number && i > 0; i--) {
        if (debugger.fibers[i - 1].number == number) {
            look_at(i - 1);
            if (has_call()) {
                show_place();
            }
            return;
        }
    }
    say("there is no fiber %s", text);
}

/* --- Where to stop --- */

static const char *without_dot(const char *path) {
    return strncmp(path, "./", 2) == 0 ? path + 2 : path;
}

/* Whether a source is a file, given by its whole path or by the last parts of it. */
static bool is_same_file(const char *source, const char *file) {
    source = without_dot(source);
    size_t length = strlen(source);
    size_t end = strlen(file);
    return length >= end && strcmp(source + length - end, file) == 0 &&
           (length == end || source[length - end - 1] == '/');
}

bool cli_stops_have(const struct cli_stop_lines *stops, const char *source, uint32_t line) {
    for (size_t i = 0; i < stops->count; i++) {
        if (stops->items[i].line == line && is_same_file(source, stops->items[i].source)) {
            return true;
        }
    }
    return false;
}

size_t cli_stops_find(const struct cli_stop_lines *stops, const char *source, uint32_t line) {
    size_t i = 0;
    while (i < stops->count &&
           (stops->items[i].line != line || strcmp(stops->items[i].source, source) != 0)) {
        i++;
    }
    return i;
}

void cli_stops_add(struct cli_stop_lines *stops, const char *source, uint32_t line) {
    stops->items = istle_reallocate(stops->items, (stops->count + 1) * sizeof *stops->items);
    stops->items[stops->count++] =
        (struct cli_stop_line){.source = cli_join(source, ""), .line = line};
}

void cli_stops_remove(struct cli_stop_lines *stops, size_t position) {
    istle_free(stops->items[position].source);
    stops->count--;
    memmove(stops->items + position, stops->items + position + 1,
            (stops->count - position) * sizeof *stops->items);
}

void cli_stops_free(struct cli_stop_lines *stops) {
    for (size_t i = 0; i < stops->count; i++) {
        istle_free(stops->items[i].source);
    }
    istle_free(stops->items);
    *stops = (struct cli_stop_lines){0};
}

bool cli_read_place(char *text, const char **source, uint32_t *line) {
    char *colon = strrchr(text, ':');
    uint64_t number;
    if (colon == NULL || colon == text || !cli_read_number(colon + 1, &number) || number == 0 ||
        number > UINT32_MAX) {
        return false;
    }
    *colon = '\0';
    *source = without_dot(text);
    *line = (uint32_t)number;
    return true;
}

enum cli_line_kind cli_line_kind(const char *source, uint32_t number) {
    size_t size;
    char *text = cli_read_file(source, &size);
    if (text == NULL) {
        return CLI_LINE_OF_NO_FILE;
    }
    size_t length = 0;
    const char *line = find_line(text, size, number, &length);
    size_t blank = 0;
    while (blank < length && strchr(" \t\r)", line[blank]) != NULL) {
        blank++;
    }
    bool has_code = line != NULL && blank < length && line[blank] != ';';
    free(text);
    return has_code ? CLI_LINE_HAS_CODE : CLI_LINE_HAS_NO_CODE;
}

static bool stops_at(const char *source, uint32_t line, void *data) {
    (void)data;
    return !debugger.ended && cli_stops_have(&debugger.stops, source, line);
}

static bool read_place(char *text, const char **source, uint32_t *line) {
    if (cli_read_place(text, source, line)) {
        return true;
    }
    say("expected a file and a line, as in main.ist:12");
    return false;
}

static void add_stop(char *text) {
    const char *source;
    uint32_t line;
    if (!read_place(text, &source, &line)) {
        return;
    }
    if (cli_stops_find(&debugger.stops, source, line) < debugger.stops.count) {
        say("it stops there already");
        return;
    }
    enum cli_line_kind kind = cli_line_kind(source, line);
    if (kind == CLI_LINE_HAS_NO_CODE) {
        say("%s:%" PRIu32 " has no code", source, line);
        return;
    }
    if (kind == CLI_LINE_OF_NO_FILE) {
        say("there is no file %s here, so this is for a module whose path ends like it", source);
    }
    cli_stops_add(&debugger.stops, source, line);
}

static void remove_stop(char *text) {
    const char *source;
    uint32_t line;
    if (!read_place(text, &source, &line)) {
        return;
    }
    size_t found = cli_stops_find(&debugger.stops, source, line);
    if (found == debugger.stops.count) {
        say("it does not stop there");
        return;
    }
    cli_stops_remove(&debugger.stops, found);
}

static void show_stops(void) {
    if (debugger.stops.count == 0) {
        say("there are no stops");
    }
    for (size_t i = 0; i < debugger.stops.count; i++) {
        say("  %s:%" PRIu32, debugger.stops.items[i].source, debugger.stops.items[i].line);
    }
}

/* --- Reading commands --- */

static void exit_program(void) {
    fflush(NULL);
    exit(EXIT_SUCCESS);
}

/* Reads a line without its end. Gives false when there are no more. */
static bool read_command(char *command) {
    fputs("debug> ", stderr);
    fflush(stderr);
    if (fgets(command, LONGEST_COMMAND, debugger.input) == NULL) {
        fputc('\n', stderr);
        return false;
    }
    size_t length = strcspn(command, "\n");
    if (command[length] == '\0') { /* what did not fit */
        int byte = 0;
        while (byte != '\n' && byte != EOF) {
            byte = fgetc(debugger.input);
        }
    }
    command[length] = '\0';
    if (debugger.from_file) {
        say("%s", command);
    }
    return true;
}

/* Runs a command with an operand, if it is one. */
static bool run_with_operand(const char *name, char *operand) {
    static const struct {
        const char *name;
        void (*run)(char *operand);
        const char *example;
    } changes[] = {{"stop-at", add_stop, "main.ist:12"}, {"remove", remove_stop, "main.ist:12"}};
    static const struct {
        const char *name;
        void (*run)(const char *operand);
        const char *example;
    } choices[] = {
        {"call", choose_call, "2"}, {"fiber", choose_fiber, "3"}, {"show", show_name, "name"}};
    const char *example = NULL;
    for (size_t i = 0; i < sizeof changes / sizeof changes[0]; i++) {
        if (strcmp(name, changes[i].name) == 0) {
            example = changes[i].example;
            if (*operand != '\0') {
                changes[i].run(operand);
            }
        }
    }
    for (size_t i = 0; i < sizeof choices / sizeof choices[0]; i++) {
        if (strcmp(name, choices[i].name) == 0) {
            example = choices[i].example;
            if (*operand != '\0') {
                choices[i].run(operand);
            }
        }
    }
    if (example != NULL && *operand == '\0') {
        say("%s needs more, as in %s %s", name, name, example);
    }
    return example != NULL;
}

static const struct {
    const char *name;
    void (*run)(void);
} commands_alone[] = {{"stops", show_stops},   {"calls", show_calls},   {"names", show_names},
                      {"fibers", show_fibers}, {"source", show_source}, {"help", show_help},
                      {"exit", exit_program}};

static const struct {
    const char *name;
    istle_debug_way way;
} ways[] = {{"continue", ISTLE_WAY_CONTINUE},
            {"step", ISTLE_WAY_STEP},
            {"next", ISTLE_WAY_NEXT},
            {"finish", ISTLE_WAY_FINISH}};

static bool run_alone(const char *name) {
    for (size_t i = 0; i < sizeof commands_alone / sizeof commands_alone[0]; i++) {
        if (strcmp(name, commands_alone[i].name) == 0) {
            commands_alone[i].run();
            return true;
        }
    }
    return false;
}

/* Whether a command makes the program go on, and how. */
static bool read_way(const char *command, istle_debug_way *way) {
    if (*command == '\0' && debugger.last_way != ISTLE_WAY_CONTINUE) {
        *way = debugger.last_way;
        return true;
    }
    for (size_t i = 0; i < sizeof ways / sizeof ways[0]; i++) {
        if (strcmp(command, ways[i].name) == 0) {
            *way = ways[i].way;
            debugger.last_way =
                *way == ISTLE_WAY_STEP || *way == ISTLE_WAY_NEXT ? *way : ISTLE_WAY_CONTINUE;
            return true;
        }
    }
    return false;
}

/* Whether it is the name of a command that takes no operand. */
static bool is_alone(const char *name) {
    for (size_t i = 0; i < sizeof commands_alone / sizeof commands_alone[0]; i++) {
        if (strcmp(name, commands_alone[i].name) == 0) {
            return true;
        }
    }
    for (size_t i = 0; i < sizeof ways / sizeof ways[0]; i++) {
        if (strcmp(name, ways[i].name) == 0) {
            return true;
        }
    }
    return false;
}

/* Reads and runs commands until one makes the program go on. */
static istle_debug_way read_commands(void) {
    char line[LONGEST_COMMAND];
    for (;;) {
        if (!read_command(line)) {
            if (!debugger.from_file) {
                exit_program();
            }
            debugger.ended = true;
            return ISTLE_WAY_CONTINUE;
        }
        char *command = line + strspn(line, " \t");
        size_t length = strlen(command);
        while (length > 0 && strchr(" \t\r", command[length - 1]) != NULL) {
            command[--length] = '\0';
        }
        istle_debug_way way;
        if (read_way(command, &way)) {
            return way;
        }
        if (*command == '\0' || run_alone(command)) {
            continue;
        }
        size_t name_length = strcspn(command, " \t");
        char *operand = command + name_length;
        operand += strspn(operand, " \t");
        command[name_length] = '\0';
        if (is_alone(command)) {
            say("%s takes nothing after it", command);
        } else if (!run_with_operand(command, operand)) {
            say("there is no command %s: help lists them", command);
        }
    }
}

static istle_debug_way report(istle_context *context, istle_debug_reason reason, const char *fault,
                              void *data) {
    (void)context;
    (void)data;
    if (debugger.ended) {
        return ISTLE_WAY_CONTINUE;
    }
    set_interrupt(SIG_IGN);
    look();
    if (reason == ISTLE_STOP_FAULT) {
        say("Fault: %s", fault);
    } else if (reason == ISTLE_STOP_ASKED) {
        say(debugger.call_count > 0 ? "Stopped." : "Stopped while every fiber waits.");
    }
    if (debugger.call_count > 0) {
        show_place();
    }
    istle_debug_way way = read_commands();
    forget();
    set_interrupt(debugger.ended ? SIG_DFL : ask_to_stop);
    return way;
}

/* --- From the start to the end --- */

bool cli_debug_start(istle_context *context, const char *name, const char *commands,
                     const char *connection) {
    if (connection != NULL) {
        return cli_connection_start(context, connection);
    }
    debugger.context = context;
    debugger.program = name;
    debugger.from_file = commands != NULL;
    debugger.input = fopen(commands == NULL ? "/dev/tty" : commands, "re");
    if (debugger.input == NULL) {
        if (commands == NULL) {
            fprintf(stderr, "istle: debug needs a terminal, or --commands with a file\n");
        } else {
            fprintf(stderr, "istle: cannot read %s: %s\n", commands, strerror(errno));
        }
        return false;
    }
    /* A signal that whoever started the process ignores stays ignored. */
    struct sigaction before;
    debugger.interrupts = sigaction(SIGINT, NULL, &before) == 0 && before.sa_handler == SIG_DFL;
    set_interrupt(SIG_IGN);
    say("%s is about to start. Write help for the commands.", name);
    istle_debug_way way = read_commands();
    istle_debug_start(context, way, report, stops_at, NULL);
    set_interrupt(debugger.ended ? SIG_DFL : ask_to_stop);
    return true;
}

void cli_debug_stop(bool succeeded) {
    cli_connection_stop();
    if (debugger.input == NULL) {
        return;
    }
    set_interrupt(SIG_DFL);
    istle_debug_stop(debugger.context);
    if (succeeded) {
        say("The program ended.");
    }
    cli_stops_free(&debugger.stops);
    fclose(debugger.input);
    debugger.input = NULL;
}
