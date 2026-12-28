#define _DEFAULT_SOURCE /* glibc hides kill and sigset_t from -std=c11 */

#include "debug.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/*
 * istle debug --connect (ADR-091): the debugger for programs, such as the adapter of
 * tools/debug-adapter. Each line received is a command, in the words of cli/debug.c, and has one
 * line of JSON as its answer. A line of JSON with an event comes when the program stops.
 *
 * A thread reads the commands, so that they also work while the program runs. It never touches the
 * context but to ask for a stop: a command that looks at the program waits for the thread of the
 * program, which runs it while it is stopped.
 */

enum {
    SHOWN_BYTES = 1000,         /* of each value in a list */
    SHOWN_BYTES_ALONE = 100000, /* of the value of one name */
    MOST_SORTED = 1000,         /* keys of a table */
    BYTES_READ = 1000,          /* at first, of the commands */
    SECONDS_TO_END = 2
};

static struct {
    istle_context *context;
    int socket;
    bool connected;
    pthread_mutex_t writing; /* one line at a time */

    pthread_mutex_t mutex; /* for what follows, up to the next comment */
    pthread_cond_t changed;
    bool running;  /* whether the core can be asked to stop */
    bool asked;    /* whether somebody asked before that */
    bool stopped;  /* whether the thread of the program takes commands */
    char *command; /* for that thread, or NULL */
    bool passes_faults;
    struct cli_stop_lines stops;

    /* Of the thread of the program, while it is stopped. */
    istle_debug_fiber *fibers;
    size_t fiber_count;
    istle_value *references; /* values whose parts can be asked for, from 1 */
    size_t reference_count;
} connection = {.writing = PTHREAD_MUTEX_INITIALIZER,
                .mutex = PTHREAD_MUTEX_INITIALIZER,
                .changed = PTHREAD_COND_INITIALIZER};

/* --- Writing JSON --- */

/* A line of JSON, which end_line sends. */
struct line {
    FILE *file;
    char *text;
    size_t length;
};

static void start_line(struct line *line) {
    line->file = open_memstream(&line->text, &line->length);
    if (line->file == NULL) {
        fprintf(stderr, "istle: cannot answer the debugger: %s\n", strerror(errno));
        exit(EXIT_FAILURE);
    }
}

/* An answer that cannot be sent is for nobody: the thread that reads finds the end. */
static void end_line(struct line *line) {
    fputc('\n', line->file);
    fclose(line->file);
    pthread_mutex_lock(&connection.writing);
#ifdef MSG_NOSIGNAL
    int flags = MSG_NOSIGNAL;
#else
    int flags = 0;
#endif
    size_t sent = 0;
    while (sent < line->length) {
        ssize_t count = send(connection.socket, line->text + sent, line->length - sent, flags);
        if (count < 0 && errno != EINTR) {
            break;
        }
        sent += count < 0 ? 0 : (size_t)count;
    }
    pthread_mutex_unlock(&connection.writing);
    free(line->text);
}

/* How many bytes the character at the start of a text takes, or 0 if it is not valid UTF-8. */
static size_t character_size(const unsigned char *text, size_t length) {
    size_t size = text[0] < 0x80                       ? 1
                  : text[0] >= 0xC2 && text[0] < 0xE0  ? 2
                  : text[0] >= 0xE0 && text[0] < 0xF0  ? 3
                  : text[0] >= 0xF0 && text[0] <= 0xF4 ? 4
                                                       : 0;
    if (size > length) {
        return 0;
    }
    for (size_t i = 1; i < size; i++) {
        if ((text[i] & 0xC0) != 0x80) {
            return 0;
        }
    }
    return size;
}

/* Writes a string, up to a number of bytes. Paths can have bytes that are not UTF-8. */
static void write_string(FILE *file, const char *text, size_t length, size_t most) {
    const unsigned char *bytes = (const unsigned char *)text;
    size_t i = 0;
    fputc('"', file);
    while (i < length) {
        size_t size = character_size(bytes + i, length - i);
        if (i + (size == 0 ? 1 : size) > most) {
            fputs(" ...", file);
            break;
        }
        if (size == 0) {
            fputs("\\ufffd", file);
            size = 1;
        } else if (bytes[i] < 0x20) {
            fprintf(file, "\\u%04x", bytes[i]);
        } else {
            if (bytes[i] == '"' || bytes[i] == '\\') {
                fputc('\\', file);
            }
            fwrite(bytes + i, 1, size, file);
        }
        i += size;
    }
    fputc('"', file);
}

static void write_text(FILE *file, const char *text) {
    write_string(file, text, strlen(text), SIZE_MAX);
}

static void answer_nothing(void) {
    struct line line;
    start_line(&line);
    fputs("{}", line.file);
    end_line(&line);
}

static void answer_error(const char *message) {
    struct line line;
    start_line(&line);
    fputs("{\"error\":", line.file);
    write_text(line.file, message);
    fputc('}', line.file);
    end_line(&line);
}

/* --- Values --- */

/* What the parts of a value come from: the value itself, or the table of an error. */
static istle_value parted(istle_value value) {
    istle_value data;
    if (istle_type_of(value) == ISTLE_ERROR &&
        istle_error_data(connection.context, value, &data) == ISTLE_OK) {
        return data;
    }
    return value;
}

struct pair {
    istle_value key;
    istle_value value;
    const char *text; /* of the key */
};

/* Integers come in their order, and before the others, which are in the order of their texts. */
static int compare_pairs(const void *a, const void *b) {
    const struct pair *first = a;
    const struct pair *second = b;
    int64_t one;
    int64_t other;
    bool is_integer = istle_type_of(first->key) == ISTLE_INTEGER;
    if (is_integer != (istle_type_of(second->key) == ISTLE_INTEGER)) {
        return is_integer ? -1 : 1;
    }
    if (is_integer && istle_get_integer(connection.context, first->key, &one) == ISTLE_OK &&
        istle_get_integer(connection.context, second->key, &other) == ISTLE_OK) {
        return (one > other) - (one < other);
    }
    return strcmp(first->text, second->text);
}

/* Tables have no order, but each look at one should show the same. */
static void sort_pairs(istle_value *parts, size_t count) {
    istle_scope scope = istle_scope_open(connection.context);
    struct pair *pairs = istle_allocate(count * sizeof *pairs);
    for (size_t i = 0; i < count; i++) {
        pairs[i] = (struct pair){parts[2 * i], parts[2 * i + 1], ""};
        size_t length;
        (void)istle_get_string(connection.context, istle_to_text(connection.context, pairs[i].key),
                               &pairs[i].text, &length);
    }
    qsort(pairs, count, sizeof *pairs, compare_pairs);
    for (size_t i = 0; i < count; i++) {
        parts[2 * i] = pairs[i].key;
        parts[2 * i + 1] = pairs[i].value;
    }
    istle_free(pairs);
    istle_scope_close(connection.context, scope);
}

/*
 * Gives the parts of a value, to free with istle_free: the elements of a sequence, or each key of a
 * table and its value. Other values have none.
 */
static istle_value *find_parts(istle_value value, size_t *count, bool *is_table) {
    istle_value *parts = NULL;
    value = parted(value);
    *count = 0;
    *is_table = istle_type_of(value) == ISTLE_TABLE;
    if (*is_table) {
        (void)istle_get_pairs(connection.context, value, count, &parts);
    } else if (istle_type_of(value) == ISTLE_VECTOR || istle_type_of(value) == ISTLE_LIST) {
        (void)istle_get_elements(connection.context, value, count, &parts);
    }
    return parts;
}

static void write_value_text(FILE *file, istle_value value, size_t most) {
    istle_scope scope = istle_scope_open(connection.context);
    const char *text;
    size_t length;
    if (istle_get_string(connection.context, istle_to_text(connection.context, value), &text,
                         &length) == ISTLE_OK) {
        write_string(file, text, length, most);
    } else {
        write_text(file, "(cannot be shown)");
    }
    istle_scope_close(connection.context, scope);
}

/* Writes the fields of a value, or of one that is gone when it is NULL. */
static void write_value(FILE *file, istle_value value, size_t most) {
    fputs("\"value\":", file);
    if (value == NULL) {
        fputs("null", file);
        return;
    }
    write_value_text(file, value, most);
    istle_scope scope = istle_scope_open(connection.context);
    size_t count;
    bool is_table;
    istle_free(find_parts(value, &count, &is_table));
    istle_scope_close(connection.context, scope);
    if (count > 0) {
        connection.references =
            istle_reallocate(connection.references,
                             (connection.reference_count + 1) * sizeof *connection.references);
        connection.references[connection.reference_count++] = value;
        fprintf(file, ",\"parts\":%zu,\"reference\":%zu", count, connection.reference_count);
    }
}

/* --- Looking at the program --- */

static void forget(void) {
    istle_free(connection.fibers);
    istle_free(connection.references);
    connection.fibers = NULL;
    connection.references = NULL;
    connection.fiber_count = 0;
    connection.reference_count = 0;
}

/*
 * The fiber with a number. The program itself, 0, can have one for each file that is loading: the
 * one that was running, or else the newest.
 */
static const istle_debug_fiber *find_fiber(uint64_t number) {
    const istle_debug_fiber *found = NULL;
    for (size_t i = 0; i < connection.fiber_count; i++) {
        const istle_debug_fiber *fiber = &connection.fibers[i];
        if (fiber->number == number) {
            found = fiber;
            if (fiber->is_current) {
                break;
            }
        }
    }
    return found;
}

/* The fiber to show first: the one that was running, the program itself, or any. */
static const istle_debug_fiber *find_first_fiber(void) {
    for (size_t i = 0; i < connection.fiber_count; i++) {
        if (connection.fibers[i].is_current) {
            return &connection.fibers[i];
        }
    }
    const istle_debug_fiber *program = find_fiber(0);
    return program != NULL || connection.fiber_count == 0 ? program : &connection.fibers[0];
}

static void write_function(FILE *file, const char *name) {
    if (name == NULL) {
        write_text(file, "(top level)");
    } else {
        write_string(file, name, (size_t)cli_shown_length(name), SIZE_MAX);
    }
}

/* Takes the next number of a command. */
static bool take_number(char **text, uint64_t *number) {
    char *word = *text + strspn(*text, " ");
    char *end = word + strcspn(word, " ");
    if (*end != '\0') {
        *end++ = '\0';
    }
    *text = end;
    return cli_read_number(word, number);
}

static void show_fibers(char *operands) {
    (void)operands;
    struct line line;
    start_line(&line);
    fputs("{\"fibers\":[", line.file);
    bool is_first = true;
    for (size_t i = 0; i < connection.fiber_count; i++) {
        const istle_debug_fiber *fiber = &connection.fibers[i];
        if (find_fiber(fiber->number) != fiber) {
            continue;
        }
        fprintf(line.file, "%s{\"number\":%" PRIu64 ",\"state\":\"%s", is_first ? "" : ",",
                fiber->number, cli_fiber_state(fiber->state));
        is_first = false;
        if (fiber->state == ISTLE_FIBER_WAITS_FIBER) {
            fprintf(line.file, " %" PRIu64, fiber->waits_for);
        }
        fputs("\",\"function\":", line.file);
        istle_debug_call *calls;
        size_t count;
        istle_debug_calls(connection.context, fiber->fiber, &calls, &count);
        size_t shown = 0;
        while (shown < count && calls[shown].source == NULL) {
            shown++;
        }
        if (shown == count) {
            fputs("null", line.file);
        } else {
            write_function(line.file, calls[shown].name);
        }
        istle_free(calls);
        fputc('}', line.file);
    }
    fputs("]}", line.file);
    end_line(&line);
}

/* Takes the number of a fiber, or answers that there is none. */
static const istle_debug_fiber *take_fiber(char **operands) {
    uint64_t number;
    const istle_debug_fiber *fiber = take_number(operands, &number) ? find_fiber(number) : NULL;
    if (fiber == NULL) {
        answer_error("there is no such fiber");
    }
    return fiber;
}

/* Takes where to start and how many to give, up to the total. No count, or 0, is all of them. */
static void take_range(char **operands, size_t total, size_t *start, size_t *end) {
    uint64_t first = 0;
    uint64_t count = 0;
    if (!take_number(operands, &first) || first > total) {
        first = first > total ? total : 0;
    }
    if (!take_number(operands, &count) || count == 0 || count > total - first) {
        count = total - first;
    }
    *start = (size_t)first;
    *end = (size_t)(first + count);
}

static void show_calls(char *operands) {
    const istle_debug_fiber *fiber = take_fiber(&operands);
    if (fiber == NULL) {
        return;
    }
    istle_debug_call *calls;
    size_t total;
    size_t start;
    size_t end;
    istle_debug_calls(connection.context, fiber->fiber, &calls, &total);
    take_range(&operands, total, &start, &end);
    struct line line;
    start_line(&line);
    fprintf(line.file, "{\"total\":%zu,\"calls\":[", total);
    for (size_t i = start; i < end; i++) {
        fputs(i == start ? "{\"name\":" : ",{\"name\":", line.file);
        write_function(line.file, calls[i].name);
        if (calls[i].source != NULL) {
            fputs(",\"source\":", line.file);
            write_text(line.file, calls[i].source);
            fprintf(line.file, ",\"line\":%" PRIu32 ",\"column\":%" PRIu32, calls[i].line,
                    calls[i].column);
        }
        if (calls[i].macro != NULL) {
            fputs(",\"macro\":", line.file);
            write_function(line.file, calls[i].macro);
        }
        fputc('}', line.file);
    }
    fputs("]}", line.file);
    end_line(&line);
    istle_free(calls);
}

struct listing {
    FILE *file;
    size_t count;
};

static void list_name(istle_context *context, const char *name, istle_value value, void *data) {
    (void)context;
    struct listing *listing = data;
    fputs(listing->count++ == 0 ? "{\"name\":" : ",{\"name\":", listing->file);
    write_text(listing->file, name);
    fputc(',', listing->file);
    write_value(listing->file, value, SHOWN_BYTES);
    fputc('}', listing->file);
}

/* Takes a fiber and the number of one of its calls, from 1, or answers that there is none. */
static const istle_debug_fiber *take_call(char **operands, size_t *call) {
    const istle_debug_fiber *fiber = take_fiber(operands);
    uint64_t number;
    if (fiber == NULL) {
        return NULL;
    }
    if (!take_number(operands, &number) || number == 0) {
        answer_error("there is no such call");
        return NULL;
    }
    *call = (size_t)number - 1;
    return fiber;
}

static void show_names(char *operands) {
    size_t call;
    const istle_debug_fiber *fiber = take_call(&operands, &call);
    if (fiber == NULL) {
        return;
    }
    struct line line;
    start_line(&line);
    fputs("{\"names\":[", line.file);
    struct listing listing = {.file = line.file};
    istle_debug_names(connection.context, fiber->fiber, call, list_name, &listing);
    fputs("]}", line.file);
    end_line(&line);
}

struct search {
    const char *name;
    istle_value value;
    bool found;
};

static void find_name(istle_context *context, const char *name, istle_value value, void *data) {
    (void)context;
    struct search *search = data;
    if (!search->found && strcmp(name, search->name) == 0) {
        search->found = true;
        search->value = value;
    }
}

static void show_name(char *operands) {
    size_t call;
    const istle_debug_fiber *fiber = take_call(&operands, &call);
    if (fiber == NULL) {
        return;
    }
    struct search search = {.name = operands};
    istle_debug_names(connection.context, fiber->fiber, call, find_name, &search);
    if (!search.found && istle_debug_global(connection.context, fiber->fiber, call, operands,
                                            &search.value) != ISTLE_OK) {
        answer_error(istle_fault_message(connection.context));
        return;
    }
    struct line line;
    start_line(&line);
    fputc('{', line.file);
    write_value(line.file, search.value, SHOWN_BYTES_ALONE);
    fputc('}', line.file);
    end_line(&line);
}

static void show_parts(char *operands) {
    uint64_t reference;
    if (!take_number(&operands, &reference) || reference == 0 ||
        reference > connection.reference_count) {
        answer_error("there is no such value");
        return;
    }
    size_t total;
    size_t start;
    size_t end;
    bool is_table;
    istle_value *parts = find_parts(connection.references[reference - 1], &total, &is_table);
    if (is_table && total <= MOST_SORTED) {
        sort_pairs(parts, total);
    }
    take_range(&operands, total, &start, &end);
    struct line line;
    start_line(&line);
    fputs("{\"parts\":[", line.file);
    for (size_t i = start; i < end; i++) {
        fputs(i == start ? "{\"name\":" : ",{\"name\":", line.file);
        if (is_table) {
            write_value_text(line.file, parts[2 * i], SHOWN_BYTES);
        } else {
            fprintf(line.file, "\"%zu\"", i);
        }
        fputc(',', line.file);
        write_value(line.file, parts[is_table ? 2 * i + 1 : i], SHOWN_BYTES);
        fputc('}', line.file);
    }
    fputs("]}", line.file);
    end_line(&line);
    istle_free(parts);
}

/* --- Commands while the program is stopped --- */

static bool read_way(const char *command, istle_debug_way *way) {
    static const struct {
        const char *name;
        istle_debug_way way;
    } ways[] = {{"continue", ISTLE_WAY_CONTINUE},
                {"step", ISTLE_WAY_STEP},
                {"next", ISTLE_WAY_NEXT},
                {"finish", ISTLE_WAY_FINISH}};
    for (size_t i = 0; i < sizeof ways / sizeof ways[0]; i++) {
        if (strcmp(command, ways[i].name) == 0) {
            *way = ways[i].way;
            return true;
        }
    }
    return false;
}

static void look(char *command) {
    static const struct {
        const char *name;
        void (*run)(char *operands);
    } commands[] = {{"fibers", show_fibers},
                    {"calls", show_calls},
                    {"names", show_names},
                    {"show", show_name},
                    {"parts", show_parts}};
    char *operands = command + strcspn(command, " ");
    if (*operands != '\0') {
        *operands++ = '\0';
    }
    for (size_t i = 0; i < sizeof commands / sizeof commands[0]; i++) {
        if (strcmp(command, commands[i].name) == 0) {
            commands[i].run(operands);
            return;
        }
    }
    answer_error("there is no such command");
}

/* Runs the commands that the other thread hands over, until one makes the program go on. */
static istle_debug_way run_commands(void) {
    for (;;) {
        pthread_mutex_lock(&connection.mutex);
        connection.stopped = true;
        while (connection.command == NULL) {
            pthread_cond_wait(&connection.changed, &connection.mutex);
        }
        char *command = connection.command;
        istle_debug_way way;
        bool goes_on = read_way(command, &way);
        /* Before the answer, so that the next command finds the program running. */
        connection.stopped = !goes_on;
        connection.command = NULL;
        pthread_cond_broadcast(&connection.changed);
        pthread_mutex_unlock(&connection.mutex);
        if (goes_on) {
            forget();
            answer_nothing();
        } else {
            look(command);
        }
        istle_free(command);
        if (goes_on) {
            return way;
        }
    }
}

static istle_debug_way report(istle_context *context, istle_debug_reason reason, const char *fault,
                              void *data) {
    (void)data;
    static const char *const reasons[] = {
        [ISTLE_STOP_LINE] = "line",
        [ISTLE_STOP_STEP] = "step",
        [ISTLE_STOP_FAULT] = "fault",
        [ISTLE_STOP_ASKED] = "pause",
    };
    if (reason == ISTLE_STOP_FAULT) {
        pthread_mutex_lock(&connection.mutex);
        bool passes = connection.passes_faults;
        pthread_mutex_unlock(&connection.mutex);
        if (passes) {
            return ISTLE_WAY_AS_BEFORE;
        }
    }
    istle_debug_fibers(context, &connection.fibers, &connection.fiber_count);
    /* The editor can ask at once, before the event is read and the commands are waited for. */
    pthread_mutex_lock(&connection.mutex);
    connection.stopped = true;
    pthread_mutex_unlock(&connection.mutex);
    struct line line;
    start_line(&line);
    fprintf(line.file, "{\"event\":\"stopped\",\"reason\":\"%s\"", reasons[reason]);
    const istle_debug_fiber *first = find_first_fiber();
    if (first != NULL) {
        fprintf(line.file, ",\"fiber\":%" PRIu64, first->number);
    }
    if (fault != NULL) {
        fputs(",\"message\":", line.file);
        write_text(line.file, fault);
    }
    fputc('}', line.file);
    end_line(&line);
    return run_commands();
}

static bool stops_at(const char *source, uint32_t line, void *data) {
    (void)data;
    pthread_mutex_lock(&connection.mutex);
    bool stops = cli_stops_have(&connection.stops, source, line);
    pthread_mutex_unlock(&connection.mutex);
    return stops;
}

/* --- The thread that reads --- */

/*
 * Ends the program by a signal, so that a terminal that it took is given back. Whoever started it
 * may have made it ignore that one.
 */
static void end_program(void) {
    kill(getpid(), SIGTERM);
    sleep(SECONDS_TO_END);
    _exit(128 + SIGTERM);
}

static void change_stops(char *place, bool adds) {
    const char *source;
    uint32_t line;
    if (!cli_read_place(place, &source, &line)) {
        answer_error("expected a file and a line, as in main.ist:12");
        return;
    }
    if (adds && cli_line_kind(source, line) == CLI_LINE_HAS_NO_CODE) {
        answer_error("this line has no code");
        return;
    }
    pthread_mutex_lock(&connection.mutex);
    size_t found = cli_stops_find(&connection.stops, source, line);
    bool exists = found < connection.stops.count;
    if (adds && !exists) {
        cli_stops_add(&connection.stops, source, line);
    } else if (!adds && exists) {
        cli_stops_remove(&connection.stops, found);
    }
    pthread_mutex_unlock(&connection.mutex);
    answer_nothing();
}

static void pause_program(void) {
    pthread_mutex_lock(&connection.mutex);
    if (connection.running && !connection.stopped) {
        istle_debug_ask(connection.context);
    } else if (!connection.stopped) {
        connection.asked = true;
    }
    pthread_mutex_unlock(&connection.mutex);
    answer_nothing();
}

/* Gives a command to the thread of the program, once it has taken the one before. */
static void hand_over(const char *command) {
    pthread_mutex_lock(&connection.mutex);
    while (connection.command != NULL) {
        pthread_cond_wait(&connection.changed, &connection.mutex);
    }
    bool stopped = connection.stopped;
    if (stopped) {
        connection.command = cli_join(command, "");
        pthread_cond_broadcast(&connection.changed);
    }
    pthread_mutex_unlock(&connection.mutex);
    if (!stopped) {
        answer_error("the program is running");
    }
}

static void receive(char *command) {
    static const char adds[] = "stop-at ";
    static const char removes[] = "remove ";
    if (strncmp(command, adds, sizeof adds - 1) == 0) {
        change_stops(command + sizeof adds - 1, true);
    } else if (strncmp(command, removes, sizeof removes - 1) == 0) {
        change_stops(command + sizeof removes - 1, false);
    } else if (strcmp(command, "faults stop") == 0 || strcmp(command, "faults pass") == 0) {
        pthread_mutex_lock(&connection.mutex);
        connection.passes_faults = strcmp(command, "faults pass") == 0;
        pthread_mutex_unlock(&connection.mutex);
        answer_nothing();
    } else if (strcmp(command, "pause") == 0) {
        pause_program();
    } else if (strcmp(command, "exit") == 0) {
        end_program();
    } else {
        hand_over(command);
    }
}

/*
 * The program does not outlive whoever debugs it. This reads from the socket itself, not through a
 * FILE: exit takes the lock of each of them, which a thread that waits in getline holds, so with
 * glibc the program would never end.
 */
static void *read_commands(void *data) {
    (void)data;
    size_t capacity = BYTES_READ;
    size_t length = 0;
    char *received = istle_allocate(capacity);
    for (;;) {
        if (length == capacity) {
            capacity *= 2;
            received = istle_reallocate(received, capacity);
        }
        ssize_t count = read(connection.socket, received + length, capacity - length);
        if (count <= 0) { /* never interrupted: signals go to the other thread */
            break;
        }
        char *unread = received + length; /* what came before has no end of a line */
        char *start = received;
        length += (size_t)count;
        char *end;
        while ((end = memchr(unread, '\n', (size_t)(received + length - unread))) != NULL) {
            *end = '\0';
            receive(start);
            start = end + 1;
            unread = start;
        }
        length -= (size_t)(start - received);
        memmove(received, start, length);
    }
    istle_free(received);
    end_program();
    return NULL;
}

/* --- From the start to the end --- */

static bool connect_to(const char *path) {
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    if (strlen(path) >= sizeof address.sun_path) {
        errno = ENAMETOOLONG;
        return false;
    }
    memcpy(address.sun_path, path, strlen(path) + 1);
    connection.socket = socket(AF_UNIX, SOCK_STREAM, 0);
    if (connection.socket < 0) {
        return false;
    }
    /* The processes that the program starts do not get it. */
    fcntl(connection.socket, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    int yes = 1;
    setsockopt(connection.socket, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof yes);
#endif
    return connect(connection.socket, (struct sockaddr *)&address, sizeof address) == 0;
}

bool cli_connection_start(istle_context *context, const char *path) {
    if (!connect_to(path)) {
        fprintf(stderr, "istle: cannot connect to %s: %s\n", path, strerror(errno));
        return false;
    }
    connection.context = context;
    connection.connected = true;
    connection.stopped = true;
    /* Signals go to the program, which may have handlers of its own for them. */
    sigset_t all;
    sigset_t before;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &before);
    pthread_t thread;
    int outcome = pthread_create(&thread, NULL, read_commands, NULL);
    pthread_sigmask(SIG_SETMASK, &before, NULL);
    if (outcome != 0) {
        fprintf(stderr, "istle: cannot start the debugger: %s\n", strerror(outcome));
        close(connection.socket);
        return false;
    }
    pthread_detach(thread);
    istle_debug_way way = run_commands();
    istle_debug_start(context, way, report, stops_at, NULL);
    pthread_mutex_lock(&connection.mutex);
    connection.running = true;
    if (connection.asked) {
        istle_debug_ask(context);
    }
    pthread_mutex_unlock(&connection.mutex);
    return true;
}

/* The connection closes with the process, after what the program still has to write. */
void cli_connection_stop(void) {
    if (!connection.connected) {
        return;
    }
    pthread_mutex_lock(&connection.mutex);
    connection.running = false;
    pthread_mutex_unlock(&connection.mutex);
    istle_debug_stop(connection.context);
}
