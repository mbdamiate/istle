#define _DEFAULT_SOURCE /* glibc hides parts of POSIX from -std=c11 */

#include "device.h"
#include "istle.h"
#include "keys.h"
#include "screen.h"
#include "width.h"

#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/*
 * The terminal library (ADR-068): keys as they are pressed, colors, and the whole screen.
 *
 * A program receives the terminal inside the action of terminal/take. Whoever takes it has a hold
 * on it too, which only terminal.ist sees: the terminal is given back when the hold is released,
 * however the action ended.
 */

#define ESCAPE_TIME 50     /* milliseconds after which Escape is not the start of a sequence */
#define TURN_TIME 5        /* and between the tries of a fiber while another one draws */
#define MOST_CELLS 1000000 /* in case a terminal says a size that makes no sense */

/* The terminal while a program has it. Its hold, the program and what it draws refer to it. */
struct terminal {
    size_t references;
    struct device device;
    bool has_screen;
    bool is_held; /* until it is given back */
    char keys[LONGEST_KEY * 2];
    size_t key_length;
    int64_t key_time; /* when the latest of them arrived */
    bool is_drawing;
    struct screen shown;
    bool is_known; /* whether shown is what the screen has */
};

static void let_go(struct terminal *terminal) {
    if (--terminal->references == 0) {
        device_close(&terminal->device);
        screen_free(&terminal->shown);
        istle_free(terminal);
    }
}

static void release_terminal(void *data) { let_go(data); }

static void give_back(struct terminal *terminal) {
    if (terminal->is_held) {
        terminal->is_held = false;
        device_give_back(&terminal->device);
    }
}

static void release_hold(void *data) {
    give_back(data);
    let_go(data);
}

static const istle_resource_type terminal_type = {.name = "terminal", .release = release_terminal};
static const istle_resource_type hold_type = {.name = "terminal-hold", .release = release_hold};

static istle_value refer_to(istle_context *context, const istle_resource_type *type,
                            struct terminal *terminal) {
    terminal->references++;
    return istle_resource(context, type, terminal);
}

static istle_status fault_in(istle_context *context, const char *function, const char *problem) {
    char message[256];
    snprintf(message, sizeof message, "%s: %s", function, problem);
    istle_fault(context, message);
    return ISTLE_FAULT; /* as istle_fault does, but visible to static analysis */
}

/* Puts the name of the function before the current fault, but for that of a limit. */
static istle_status locate_fault(istle_context *context, const char *function) {
    char problem[200];
    istle_limit limit;
    if (istle_limit_reached(context, &limit)) {
        return ISTLE_FAULT;
    }
    snprintf(problem, sizeof problem, "%s", istle_fault_message(context));
    return fault_in(context, function, problem);
}

static istle_status get_terminal(istle_context *context, const char *function, size_t count,
                                 const istle_value *arguments, struct terminal **terminal) {
    void *data;
    if (count == 0 ||
        istle_get_resource(context, arguments[0], &terminal_type, &data) != ISTLE_OK) {
        return fault_in(context, function, "expected a terminal");
    }
    *terminal = data;
    if (!(*terminal)->is_held) {
        return fault_in(context, function, "the terminal was already given back");
    }
    return ISTLE_OK;
}

/* Gives the value of an option, or nil. */
static istle_status get_option(istle_context *context, istle_value options, const char *name,
                               istle_value *value) {
    istle_value key;
    if (istle_keyword(context, name, &key) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_table_get(context, options, key, value);
}

/* Leaves *option alone when the options do not have it. */
static istle_status get_switch(istle_context *context, istle_value options, const char *name,
                               bool *option) {
    istle_value value;
    if (get_option(context, options, name, &value) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_type_of(value) == ISTLE_NIL) {
        return ISTLE_OK;
    }
    if (istle_type_of(value) != ISTLE_BOOLEAN) {
        char problem[64];
        snprintf(problem, sizeof problem, "expected :%s to be true or false", name);
        return istle_fault(context, problem);
    }
    return istle_get_boolean(context, value, option);
}

/* Faults if the options are not a table with only these names, of which there are up to two. */
static istle_status check_options(istle_context *context, istle_value options, const char *first,
                                  const char *second) {
    if (istle_type_of(options) != ISTLE_TABLE) {
        return istle_fault(context, "expected the options in a table");
    }
    size_t count;
    istle_value *pairs;
    if (istle_get_pairs(context, options, &count, &pairs) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        const char *name = "";
        if (istle_type_of(pairs[2 * i]) == ISTLE_KEYWORD) {
            status = istle_get_keyword(context, pairs[2 * i], &name);
        }
        if (status == ISTLE_OK && strcmp(name, first) != 0 && strcmp(name, second) != 0) {
            char problem[64];
            snprintf(problem, sizeof problem, "the only options are :%s and :%s", first, second);
            status = istle_fault(context, problem);
        }
    }
    istle_free(pairs);
    return status;
}

/* --- Taking the terminal --- */

static istle_status take_error(istle_context *context, enum take_outcome outcome, int number,
                               istle_value *result) {
    if (outcome == DEVICE_IN_USE) {
        return istle_error(context, "terminal-in-use", "something else already has the terminal",
                           NULL, result);
    }
    if (outcome == DEVICE_NO_TERMINAL) {
        return istle_error(context, "not-a-terminal",
                           "the standard input and output are not a terminal that can be taken",
                           NULL, result);
    }
    char message[160];
    snprintf(message, sizeof message, "cannot take the terminal: %s", strerror(number));
    return istle_error(context, "terminal-failed", message, NULL, result);
}

/* Receives a list with the options, which is empty when there are none. */
static istle_status take(istle_context *context, istle_value more, istle_value *result) {
    bool screen = true;
    bool interrupt = true;
    size_t count;
    istle_value *options;
    if (istle_get_elements(context, more, &count, &options) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    if (count > 1) {
        status = istle_fault(context, "expected a function and, optionally, a table of options");
    } else if (count == 1 &&
               (check_options(context, options[0], "screen", "interrupt") != ISTLE_OK ||
                get_switch(context, options[0], "screen", &screen) != ISTLE_OK ||
                get_switch(context, options[0], "interrupt", &interrupt) != ISTLE_OK)) {
        status = ISTLE_FAULT;
    }
    istle_free(options);
    if (status != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct device device;
    enum take_outcome outcome = device_take(&device, screen, interrupt);
    if (outcome != DEVICE_TAKEN) {
        return take_error(context, outcome, errno, result);
    }
    struct terminal *terminal = istle_allocate(sizeof *terminal);
    *terminal = (struct terminal){.device = device, .has_screen = screen, .is_held = true};
    istle_value both[2];
    both[1] = refer_to(context, &hold_type, terminal);
    both[0] = refer_to(context, &terminal_type, terminal);
    *result = istle_vector(context, 2, both);
    return ISTLE_OK;
}

/*
 * What terminal.ist needs: (step :take action options) gives a vector with the terminal and its
 * hold, and (step :give-back hold) gives nil.
 */
static istle_status step_terminal(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    static const char function[] = "terminal/take";
    void *data;
    if (count == 2) {
        if (istle_get_resource(context, arguments[1], &hold_type, &data) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        give_back(data);
        return ISTLE_OK;
    }
    if (count != 3 || istle_type_of(arguments[1]) != ISTLE_FUNCTION) {
        return fault_in(context, function, "expected a function that receives the terminal");
    }
    return take(context, arguments[2], result) == ISTLE_OK ? ISTLE_OK
                                                           : locate_fault(context, function);
}

/* --- Keys --- */

static int64_t read_time(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

/* A table that always has the same four keys. */
static istle_status key_table(istle_context *context, const struct key *key, istle_value *result) {
    istle_value pairs[8];
    if (istle_keyword(context, "key", &pairs[0]) != ISTLE_OK ||
        istle_keyword(context, "control", &pairs[2]) != ISTLE_OK ||
        istle_keyword(context, "alt", &pairs[4]) != ISTLE_OK ||
        istle_keyword(context, "shift", &pairs[6]) != ISTLE_OK ||
        (key->name != NULL
             ? istle_keyword(context, key->name, &pairs[1])
             : istle_string(context, key->text, strlen(key->text), &pairs[1])) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pairs[3] = istle_boolean(context, key->control);
    pairs[5] = istle_boolean(context, key->alt);
    pairs[7] = istle_boolean(context, key->shift);
    *result = istle_table(context, 4, pairs);
    return ISTLE_OK;
}

/* Takes a key out of what arrived, if there is a whole one or nothing else will follow it. */
static bool take_key(struct terminal *terminal, bool final, struct key *key) {
    while (terminal->key_length > 0) {
        bool known;
        bool full = terminal->key_length == sizeof terminal->keys;
        size_t taken = key_read(terminal->keys, terminal->key_length, final || full, key, &known);
        if (taken == 0) {
            return false;
        }
        terminal->key_length -= taken;
        memmove(terminal->keys, terminal->keys + taken, terminal->key_length);
        if (known) {
            return true;
        }
    }
    return false;
}

enum arrival { KEYS_ARRIVED, KEYS_NONE, KEYS_ENDED, KEYS_FAILED };

static enum arrival receive_keys(struct terminal *terminal) {
    struct pollfd request = {.fd = STDIN_FILENO, .events = POLLIN};
    if (poll(&request, 1, 0) <= 0) {
        return KEYS_NONE;
    }
    ssize_t count = read(STDIN_FILENO, terminal->keys + terminal->key_length,
                         sizeof terminal->keys - terminal->key_length);
    if (count > 0) {
        terminal->key_length += (size_t)count;
        terminal->key_time = read_time();
        return KEYS_ARRIVED;
    }
    if (count == 0 || errno == EIO) { /* which Linux gives when the terminal is gone */
        return KEYS_ENDED;
    }
    return errno == EINTR || errno == EAGAIN ? KEYS_NONE : KEYS_FAILED;
}

/* Receives the terminal and when to give up, or -1 for never. */
static istle_status wait_key(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    struct terminal *terminal;
    int64_t deadline;
    if (get_terminal(context, "terminal/read-key", count, arguments, &terminal) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &deadline) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct key key = {.name = "resized"};
    enum arrival arrival = KEYS_ARRIVED;
    bool has_key = device_was_resized(&terminal->device);
    while (!has_key && arrival == KEYS_ARRIVED) {
        has_key = take_key(terminal, false, &key);
        if (!has_key) {
            arrival = receive_keys(terminal);
        }
    }
    /* Only now, as a program that was busy finds the rest of a sequence long after it arrived. */
    if (!has_key && (arrival == KEYS_ENDED ||
                     (arrival == KEYS_NONE && read_time() - terminal->key_time >= ESCAPE_TIME))) {
        has_key = take_key(terminal, true, &key);
    }
    if (has_key) {
        /* Others may wait for a key that already arrived. */
        if (terminal->key_length > 0 && istle_wake(context, terminal->device.queue) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        return key_table(context, &key, result);
    }
    if (arrival == KEYS_ENDED) {
        return ISTLE_OK;
    }
    if (arrival == KEYS_FAILED) {
        return istle_error(context, "read-failed", "cannot read from the terminal", NULL, result);
    }
    int64_t now = read_time();
    int64_t left = deadline < 0 ? 0 : deadline - now;
    if (deadline >= 0 && left <= 0) {
        return istle_error(context, "timed-out", "no key was pressed in time", NULL, result);
    }
    if (terminal->key_length > 0) {
        int64_t rest = terminal->key_time + ESCAPE_TIME - now;
        rest = rest < 1 ? 1 : rest;
        left = left == 0 || rest < left ? rest : left;
    }
    istle_wait wait = {.descriptor = terminal->device.queue, .timeout = left};
    return istle_pause(context, &wait, wait_key, 2, arguments);
}

static istle_status read_key(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    static const char function[] = "terminal/read-key";
    struct terminal *terminal;
    int64_t limit = -1;
    if (count > 2) {
        return fault_in(context, function, "expected a terminal and, optionally, a limit");
    }
    if (get_terminal(context, function, count, arguments, &terminal) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (count == 2) {
        if (istle_type_of(arguments[1]) == ISTLE_INTEGER &&
            istle_get_integer(context, arguments[1], &limit) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (limit < 0) {
            return fault_in(context, function,
                            "expected the limit as an integer of milliseconds, 0 or more");
        }
        int64_t now = read_time();
        limit = limit > INT64_MAX - now ? INT64_MAX : now + limit;
    }
    const istle_value next[2] = {arguments[0], istle_integer(context, limit)};
    return wait_key(context, 2, next, result);
}

/* --- Drawing --- */

/* What is being written to the screen. Only one at a time has the terminal. */
struct drawing {
    struct terminal *terminal;
    struct bytes output;
    size_t written;
};

/* If the fiber was cancelled in the middle, nobody knows what the screen has. */
static void release_drawing(void *data) {
    struct drawing *drawing = data;
    drawing->terminal->is_drawing = false;
    let_go(drawing->terminal);
    istle_free(drawing->output.bytes);
    istle_free(drawing);
}

static const istle_resource_type drawing_type = {.name = "drawing", .release = release_drawing};

/* Receives the terminal and the drawing. */
static istle_status write_drawing(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    struct terminal *terminal;
    void *data;
    if (get_terminal(context, "terminal/draw-screen", count, arguments, &terminal) != ISTLE_OK ||
        istle_get_resource(context, arguments[1], &drawing_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct drawing *drawing = data;
    while (drawing->written < drawing->output.length) {
        struct pollfd request = {.fd = STDOUT_FILENO, .events = POLLOUT};
        size_t left = drawing->output.length - drawing->written;
        ssize_t written = -1;
        errno = EAGAIN;
        if (poll(&request, 1, 0) > 0) {
            written = write(STDOUT_FILENO, drawing->output.bytes + drawing->written,
                            left < PIPE_BUF ? left : PIPE_BUF);
        }
        if (written > 0) {
            drawing->written += (size_t)written;
        } else if (written < 0 && (errno == EAGAIN || errno == EINTR)) {
            istle_wait wait = {.descriptor = STDOUT_FILENO, .writing = true};
            return istle_pause(context, &wait, write_drawing, 2, arguments);
        } else {
            terminal->is_drawing = false;
            return istle_error(context, "write-failed", "cannot write to the terminal", NULL,
                               result);
        }
    }
    terminal->is_known = true;
    terminal->is_drawing = false;
    return ISTLE_OK;
}

/* Reads [column row], counted from 0, or gives false without a cursor. */
static istle_status read_cursor(istle_context *context, istle_value value, bool *has_cursor,
                                int64_t position[2]) {
    static const char problem[] = "expected :cursor as a vector with its column and its row, "
                                  "integers from 0 on";
    *has_cursor = false;
    if (istle_type_of(value) == ISTLE_NIL) {
        return ISTLE_OK;
    }
    if (istle_type_of(value) != ISTLE_VECTOR) {
        return istle_fault(context, problem);
    }
    size_t count;
    istle_value *elements;
    if (istle_get_elements(context, value, &count, &elements) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    bool is_valid = count == 2;
    for (size_t i = 0; i < 2 && is_valid; i++) {
        is_valid = istle_type_of(elements[i]) == ISTLE_INTEGER &&
                   istle_get_integer(context, elements[i], &position[i]) == ISTLE_OK &&
                   position[i] >= 0;
    }
    istle_free(elements);
    *has_cursor = is_valid;
    return is_valid ? ISTLE_OK : istle_fault(context, problem);
}

/* Starts writing what turns the screen into these lines. */
static istle_status draw(istle_context *context, struct terminal *terminal, size_t count,
                         const istle_value *arguments, istle_value *result) {
    bool redraws = false;
    bool has_cursor = false;
    int64_t position[2] = {0, 0};
    if (count == 3) {
        istle_value cursor;
        if (check_options(context, arguments[2], "cursor", "redraw") != ISTLE_OK ||
            get_switch(context, arguments[2], "redraw", &redraws) != ISTLE_OK ||
            get_option(context, arguments[2], "cursor", &cursor) != ISTLE_OK ||
            read_cursor(context, cursor, &has_cursor, position) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    size_t columns = 80;
    size_t rows = 24;
    if (device_size(&columns, &rows) && columns * rows > MOST_CELLS) {
        columns = 80;
        rows = 24;
    }
    struct screen screen;
    if (screen_create(context, arguments[1], columns, rows, &screen) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    bool was_lost = device_was_lost();
    bool keeps = terminal->is_known && !was_lost && !redraws &&
                 terminal->shown.columns == columns && terminal->shown.rows == rows;
    struct palette palette = palette_of_environment();
    struct drawing *drawing = istle_allocate(sizeof *drawing);
    *drawing = (struct drawing){.terminal = terminal};
    /* Terminals that know these two show everything between them at once. */
    static const char start[] = "\x1b[?2026h\x1b[?25l";
    static const char end[] = "\x1b[?2026l";
    bytes_add(&drawing->output, start, sizeof start - 1);
    screen_change(keeps ? &terminal->shown : NULL, &screen, &palette, &drawing->output);
    if (has_cursor && (uint64_t)position[0] < columns && (uint64_t)position[1] < rows) {
        char place[64];
        int length = snprintf(place, sizeof place, "\x1b[%d;%dH\x1b[?25h", (int)position[1] + 1,
                              (int)position[0] + 1);
        bytes_add(&drawing->output, place, (size_t)length);
    }
    bytes_add(&drawing->output, end, sizeof end - 1);
    screen_free(&terminal->shown);
    terminal->shown = screen;
    terminal->is_known = false; /* until all of it is written */
    terminal->is_drawing = true;
    terminal->references++;
    const istle_value next[2] = {arguments[0], istle_resource(context, &drawing_type, drawing)};
    return write_drawing(context, 2, next, result);
}

static istle_status draw_screen(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    static const char function[] = "terminal/draw-screen";
    struct terminal *terminal;
    if (get_terminal(context, function, count, arguments, &terminal) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (count < 2 || count > 3) {
        return fault_in(context, function,
                        "expected a terminal, the lines and, optionally, a table of options");
    }
    if (!terminal->has_screen) {
        return fault_in(context, function, "the terminal was taken without its screen");
    }
    if (terminal->is_drawing) {
        istle_wait wait = {.descriptor = -1, .timeout = TURN_TIME};
        return istle_pause(context, &wait, draw_screen, count, arguments);
    }
    return draw(context, terminal, count, arguments, result) == ISTLE_OK
               ? ISTLE_OK
               : locate_fault(context, function);
}

/* --- Without taking the terminal --- */

static istle_status terminal_size(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    (void)arguments;
    size_t columns;
    size_t rows;
    if (count != 0) {
        return istle_fault(context, "terminal/size: expected no arguments");
    }
    if (!device_size(&columns, &rows)) {
        return ISTLE_OK;
    }
    istle_value pairs[4];
    if (istle_keyword(context, "columns", &pairs[0]) != ISTLE_OK ||
        istle_keyword(context, "rows", &pairs[2]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    pairs[1] = istle_integer(context, (int64_t)columns);
    pairs[3] = istle_integer(context, (int64_t)rows);
    *result = istle_table(context, 2, pairs);
    return ISTLE_OK;
}

static istle_status styled_text(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    static const char function[] = "terminal/styled-text";
    if (count < 1 || count > 2) {
        return fault_in(context, function, "expected a line and, optionally, a table of options");
    }
    bool has_styles = device_shows_styles();
    if (count == 2 && (check_options(context, arguments[1], "styles", "styles") != ISTLE_OK ||
                       get_switch(context, arguments[1], "styles", &has_styles) != ISTLE_OK)) {
        return locate_fault(context, function);
    }
    struct palette palette = palette_of_environment();
    struct bytes output = {0};
    istle_status status =
        screen_style_line(context, arguments[0], has_styles ? &palette : NULL, &output);
    if (status == ISTLE_OK) {
        status = istle_limit_spend(context, 0, output.length);
    }
    if (status == ISTLE_OK) {
        status =
            istle_string(context, output.length == 0 ? "" : output.bytes, output.length, result);
    }
    istle_free(output.bytes);
    return status == ISTLE_OK ? ISTLE_OK : locate_fault(context, function);
}

static istle_status text_width(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    const char *text;
    size_t length;
    if (count != 1 || istle_type_of(arguments[0]) != ISTLE_STRING) {
        return istle_fault(context, "terminal/text-width: expected a string");
    }
    if (istle_get_string(context, arguments[0], &text, &length) != ISTLE_OK ||
        istle_limit_spend(context, length / 16, 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int64_t width = 0;
    for (size_t i = 0; i < length;) {
        size_t size = character_size(text[i]);
        /* terminal/draw-screen shows a tab as a space. */
        width += text[i] == '\t' ? 1 : (int64_t)width_of(character_at(text + i, size));
        i += size;
    }
    *result = istle_integer(context, width);
    return ISTLE_OK;
}

/* --- The library --- */

static const unsigned char source[] = {
#include "terminal_source.inc"
};

istle_init istle_terminal_init;

/* Defined when one of them is first used (ADR-062), in the order of the functions below. */
static const char *const names[] = {"take", "read-key",    "draw-screen",
                                    "size", "styled-text", "text-width"};

enum { NAME_COUNT = sizeof names / sizeof names[0] };

/* The source gives terminal/take. It has no name, so that faults point to the program. */
static istle_status define_names(istle_context *context) {
    static const struct {
        istle_function *function;
        const char *documentation;
    } functions[NAME_COUNT] = {
        {step_terminal,
         "`(terminal/take action options)`: takes the terminal, calls the action with it and gives "
         "its value, once the terminal is as it was. The options, a table, are optional: with "
         "`:screen false` only the keys are taken, and with `:interrupt false` Ctrl-C and Ctrl-Z "
         "are keys."},
        {read_key,
         "`(terminal/read-key terminal limit)`: waits for a key and gives a table with its `:key`, "
         "`:control`, `:alt` and `:shift`. The limit, in milliseconds, is optional."},
        {draw_screen,
         "`(terminal/draw-screen terminal lines options)`: shows the lines on the whole screen, "
         "and gives "
         "`nil`. The options, a table, are optional: `:cursor` is a vector with a column and a "
         "row, and `:redraw` writes even what did not change."},
        {terminal_size,
         "`(terminal/size)`: a table with the `:columns` and the `:rows` of the terminal, or `nil` "
         "if the standard output is not one."},
        {styled_text,
         "`(terminal/styled-text line options)`: a line of `terminal/draw-screen` as a string, "
         "with its styles if "
         "the standard output is a terminal. With `:styles` in the optional table, that decides."},
        {text_width,
         "`(terminal/text-width text)`: how many columns the string takes in a terminal."},
    };
    istle_value take_terminal;
    for (size_t i = 0; i < NAME_COUNT; i++) {
        if (istle_function_register(context, names[i], functions[i].function) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    if (istle_evaluate(context, NULL, (const char *)source, sizeof source, &take_terminal) !=
            ISTLE_OK ||
        istle_global_define(context, names[0], take_terminal) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < NAME_COUNT; i++) {
        if (istle_documentation_set(context, names[i], functions[i].documentation) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

istle_status istle_terminal_init(istle_context *context) {
    if (istle_library_declare(context, "terminal", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, NAME_COUNT, names, define_names);
}
