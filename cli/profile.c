#define _DEFAULT_SOURCE /* glibc hides sigaction and the clocks from -std=c11 */

#include "cli.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

#ifdef __APPLE__
#include <mach/mach.h>
#endif

/*
 * istle profile (ADR-086). A thread asks the core for a sample each millisecond in which the
 * program runs, and each sample counts for the time of the processor that the thread of the program
 * took since the one before. The samples with the same calls are added up as they come. The end of
 * the process writes them as tables, and in a file in the format of pprof.
 *
 * The report also tells what the program keeps (ADR-088). After a signal, the thread that writes it
 * cannot look at the values, which the program may be changing, so it has the counts of the last
 * sample and nothing about cells.
 */

enum {
    NANOSECONDS_BETWEEN_SAMPLES = 1000000,
    BUCKET_COUNT = 16384,
    ROWS = 20 /* of each table */
};

/* What was measured in some place, or below it. */
struct measure {
    int64_t samples; /* of time */
    int64_t time;    /* in nanoseconds */
    int64_t bytes;   /* allocated */
};

struct function {
    char *name;
    char *source; /* "" when it has none */
    uint32_t start;
    struct measure own;
    int64_t total_time; /* with that of the functions that it called */
    size_t last_stack;  /* the last one that was added to the total, from 1 */
};

struct line {
    const char *source; /* that of a function */
    uint32_t number;
    struct measure own; /* with that of the calls in C and in code without places */
};

/* A line of a function that was in progress. */
struct location {
    istle_profile_call call; /* whose strings are compared by address, while the context exists */
    size_t function;
    size_t line; /* from 1, or 0 when it has none */
    size_t next; /* in the same bucket, from 1 */
};

/* The calls of some samples, which all had the same ones. */
struct stack {
    size_t *locations; /* from the innermost one outwards */
    size_t count;
    uint64_t hash;
    struct measure measure;
    size_t next; /* in the same bucket, from 1 */
};

/* There is one profile at most in a process, which a signal or exit can end. */
static struct {
    pthread_mutex_t mutex; /* for what the samples add up, which the thread reads after a signal */
    pthread_t thread;
    istle_context *context;
    bool started;
    bool stopped;
    atomic_bool stopping;
    atomic_int signal; /* the one that ends the program, or 0 */

    const char *program;
    const char *output_name;
    int output; /* a descriptor, or -1 */
    struct timespec start;
    int64_t started_at; /* nanoseconds of the time of day */
    int64_t duration;   /* nanoseconds, once it stopped */
    int64_t last_time;  /* nanoseconds of the processor at the last sample of time */

    istle_memory_statistics memory; /* at the last sample, or at the end */
    istle_cell_place *places; /* those that made the cells that are left; NULL after a signal */
    size_t place_count;

    struct measure all;
    struct function *functions;
    size_t function_count;
    size_t function_capacity;
    struct line *lines;
    size_t line_count;
    size_t line_capacity;
    struct location *locations;
    size_t location_count;
    size_t location_capacity;
    struct stack *stacks;
    size_t stack_count;
    size_t stack_capacity;
} profile = {.mutex = PTHREAD_MUTEX_INITIALIZER, .output = -1};

/* Apart, so that they take no room in the executable. */
static size_t location_buckets[BUCKET_COUNT];
static size_t stack_buckets[BUCKET_COUNT];

static int64_t nanoseconds_of(struct timespec time) {
    return (int64_t)time.tv_sec * 1000000000 + time.tv_nsec;
}

static int64_t read_clock(clockid_t clock) {
    struct timespec time;
    clock_gettime(clock, &time);
    return nanoseconds_of(time);
}

/* --- Adding up the samples --- */

static void add(struct measure *measure, const struct measure *more) {
    measure->samples += more->samples;
    measure->time += more->time;
    measure->bytes += more->bytes;
}

/* Makes room for one more item in an array, which it may move. */
static void *make_room(void *items, size_t count, size_t *capacity, size_t item_size) {
    if (count < *capacity) {
        return items;
    }
    *capacity = *capacity == 0 ? 64 : *capacity * 2;
    return istle_reallocate(items, *capacity * item_size);
}

static uint64_t mix(uint64_t hash, uint64_t number) {
    hash = (hash ^ number) * UINT64_C(0x9E3779B97F4A7C15);
    return hash ^ (hash >> 32);
}

/* Without the number that the name of a module or of a template has after a dot. */
static char *copy_name(const char *name) {
    size_t length = strcspn(name, ".");
    char *copy = istle_allocate(length + 1);
    memcpy(copy, name, length);
    copy[length] = '\0';
    return copy;
}

static size_t find_function(const istle_profile_call *call) {
    char *name = copy_name(call->name == NULL ? "(top level)" : call->name);
    const char *source = call->source == NULL ? "" : call->source;
    for (size_t i = 0; i < profile.function_count; i++) {
        const struct function *function = &profile.functions[i];
        if (function->start == call->start && strcmp(function->name, name) == 0 &&
            strcmp(function->source, source) == 0) {
            istle_free(name);
            return i;
        }
    }
    profile.functions = make_room(profile.functions, profile.function_count,
                                  &profile.function_capacity, sizeof profile.functions[0]);
    profile.functions[profile.function_count] =
        (struct function){.name = name, .source = cli_join(source, ""), .start = call->start};
    return profile.function_count++;
}

static size_t find_line(const char *source, uint32_t number) {
    if (number == 0) {
        return 0;
    }
    for (size_t i = 0; i < profile.line_count; i++) {
        if (profile.lines[i].number == number && strcmp(profile.lines[i].source, source) == 0) {
            return i + 1;
        }
    }
    profile.lines = make_room(profile.lines, profile.line_count, &profile.line_capacity,
                              sizeof profile.lines[0]);
    profile.lines[profile.line_count] = (struct line){.source = source, .number = number};
    return ++profile.line_count;
}

static size_t find_location(const istle_profile_call *call) {
    uint64_t hash = mix(mix((uintptr_t)call->name, (uintptr_t)call->source),
                        (uint64_t)call->line << 32 | call->start);
    size_t *bucket = &location_buckets[hash % BUCKET_COUNT];
    for (size_t i = *bucket; i != 0; i = profile.locations[i - 1].next) {
        const istle_profile_call *other = &profile.locations[i - 1].call;
        if (other->name == call->name && other->source == call->source &&
            other->line == call->line && other->start == call->start) {
            return i - 1;
        }
    }
    size_t function = find_function(call);
    size_t line = find_line(profile.functions[function].source, call->line);
    profile.locations = make_room(profile.locations, profile.location_count,
                                  &profile.location_capacity, sizeof profile.locations[0]);
    profile.locations[profile.location_count] =
        (struct location){.call = *call, .function = function, .line = line, .next = *bucket};
    *bucket = ++profile.location_count;
    return *bucket - 1;
}

static struct stack *find_stack(const size_t *locations, size_t count) {
    uint64_t hash = count;
    for (size_t i = 0; i < count; i++) {
        hash = mix(hash, locations[i]);
    }
    size_t *bucket = &stack_buckets[hash % BUCKET_COUNT];
    for (size_t i = *bucket; i != 0; i = profile.stacks[i - 1].next) {
        struct stack *stack = &profile.stacks[i - 1];
        if (stack->hash == hash && stack->count == count &&
            memcmp(stack->locations, locations, count * sizeof *locations) == 0) {
            return stack;
        }
    }
    size_t *copy = istle_allocate(count * sizeof *copy);
    memcpy(copy, locations, count * sizeof *copy);
    profile.stacks = make_room(profile.stacks, profile.stack_count, &profile.stack_capacity,
                               sizeof profile.stacks[0]);
    struct stack *stack = &profile.stacks[profile.stack_count];
    *stack = (struct stack){.locations = copy, .count = count, .hash = hash, .next = *bucket};
    *bucket = ++profile.stack_count;
    return stack;
}

static void take_sample(void *data, const istle_profile_call *calls, size_t count, bool is_time,
                        uint64_t bytes) {
    (void)data;
    if (profile.stopped || count == 0) {
        return;
    }
    struct measure measure = {.bytes = (int64_t)bytes};
    if (is_time) {
        int64_t now = read_clock(CLOCK_THREAD_CPUTIME_ID);
        measure.samples = 1;
        measure.time = now - profile.last_time;
        profile.last_time = now;
    }
    pthread_mutex_lock(&profile.mutex);
    size_t *locations = istle_allocate(count * sizeof *locations);
    for (size_t i = 0; i < count; i++) {
        locations[i] = find_location(&calls[i]);
    }
    add(&find_stack(locations, count)->measure, &measure);
    add(&profile.all, &measure);
    istle_free(locations);
    istle_memory_read(profile.context, &profile.memory);
    pthread_mutex_unlock(&profile.mutex);
}

/* Gives each function and each line what belongs to it. */
static void add_up(void) {
    for (size_t i = 0; i < profile.stack_count; i++) {
        const struct stack *stack = &profile.stacks[i];
        size_t line = 0;
        add(&profile.functions[profile.locations[stack->locations[0]].function].own,
            &stack->measure);
        for (size_t j = 0; j < stack->count; j++) {
            const struct location *location = &profile.locations[stack->locations[j]];
            struct function *function = &profile.functions[location->function];
            line = line == 0 ? location->line : line;
            if (function->last_stack != i + 1) { /* once, even if it calls itself */
                function->last_stack = i + 1;
                function->total_time += stack->measure.time;
            }
        }
        if (line != 0) {
            add(&profile.lines[line - 1].own, &stack->measure);
        }
    }
}

/* --- The tables --- */

static int compare_measures(const struct measure *a, const struct measure *b) {
    if (a->time != b->time) {
        return a->time < b->time ? 1 : -1;
    }
    return (a->bytes < b->bytes) - (a->bytes > b->bytes);
}

static int compare_functions(const void *a, const void *b) {
    const struct function *const *first = a;
    const struct function *const *second = b;
    int order = compare_measures(&(*first)->own, &(*second)->own);
    if (order == 0) {
        order = ((*first)->total_time < (*second)->total_time) -
                ((*first)->total_time > (*second)->total_time);
    }
    return order != 0 ? order : strcmp((*first)->name, (*second)->name);
}

static int compare_lines(const void *a, const void *b) {
    const struct line *first = a;
    const struct line *second = b;
    int order = compare_measures(&first->own, &second->own);
    if (order == 0) {
        order = strcmp(first->source, second->source);
    }
    return order != 0 ? order : (first->number > second->number) - (first->number < second->number);
}

static double to_milliseconds(int64_t nanoseconds) { return (double)nanoseconds / 1e6; }

static double to_mebibytes(int64_t bytes) { return (double)bytes / (1024 * 1024); }

static double to_percent(int64_t part) {
    return profile.all.time == 0 ? 0 : 100 * (double)part / (double)profile.all.time;
}

static void write_title(const char *what, size_t count) {
    if (count > ROWS) {
        fprintf(stderr, "\nBy %s, the first %d of %zu:\n", what, ROWS, count);
    } else {
        fprintf(stderr, "\nBy %s:\n", what);
    }
}

static void write_times(void) {
    fprintf(stderr,
            "\nProfile of %s: %.1f ms, %.1f ms of them in the processor, in %" PRId64
            " samples, and %.1f MiB allocated\n",
            profile.program, to_milliseconds(profile.duration), to_milliseconds(profile.all.time),
            profile.all.samples, to_mebibytes(profile.all.bytes));
    if (profile.stack_count == 0) {
        return;
    }
    write_title("function", profile.function_count);
    fprintf(stderr, "%19s  %19s  %14s\n", "own time", "with its calls", "allocated");
    const struct function **functions =
        istle_allocate(profile.function_count * sizeof(struct function *));
    for (size_t i = 0; i < profile.function_count; i++) {
        functions[i] = &profile.functions[i];
    }
    qsort((void *)functions, profile.function_count, sizeof(struct function *), compare_functions);
    for (size_t i = 0; i < profile.function_count && i < ROWS; i++) {
        const struct function *function = functions[i];
        fprintf(stderr, "%9.1f ms %5.1f%%  %9.1f ms %5.1f%%  %10.1f MiB  %s",
                to_milliseconds(function->own.time), to_percent(function->own.time),
                to_milliseconds(function->total_time), to_percent(function->total_time),
                to_mebibytes(function->own.bytes), function->name);
        if (function->start != 0 && function->source[0] != '\0') {
            fprintf(stderr, " (%s:%" PRIu32 ")", function->source, function->start);
        } else if (function->source[0] != '\0') {
            fprintf(stderr, " (%s)", function->source);
        }
        fputc('\n', stderr);
    }
    istle_free((void *)functions);
    if (profile.line_count == 0) {
        return;
    }
    write_title("line", profile.line_count);
    fprintf(stderr, "%19s  %14s\n", "time", "allocated");
    /* A copy, as the places in the file refer to the order in which they were found. */
    struct line *lines = istle_allocate(profile.line_count * sizeof *lines);
    memcpy(lines, profile.lines, profile.line_count * sizeof *lines);
    qsort(lines, profile.line_count, sizeof *lines, compare_lines);
    for (size_t i = 0; i < profile.line_count && i < ROWS; i++) {
        fprintf(stderr, "%9.1f ms %5.1f%%  %10.1f MiB  %s:%" PRIu32 "\n",
                to_milliseconds(lines[i].own.time), to_percent(lines[i].own.time),
                to_mebibytes(lines[i].own.bytes), lines[i].source, lines[i].number);
    }
    istle_free(lines);
}

static double to_kibibytes(uint64_t bytes) { return (double)bytes / 1024; }

static void write_memory(void) {
    const istle_memory_statistics *memory = &profile.memory;
    if (memory->in_use == 0) {
        return; /* a signal came before the first sample */
    }
    fprintf(stderr,
            "\nMemory at the %s: %.1f KiB in use, and %.1f KiB in the pools, of %" PRIu64
            " freed objects\n",
            profile.stopped ? "end" : "last sample", to_kibibytes(memory->in_use),
            to_kibibytes(memory->pool_bytes), memory->pool_objects);
    fprintf(stderr, "\nBy type:\n%12s\n", "living");
    for (size_t i = 0; i < ISTLE_LIVING_COUNT; i++) {
        if (memory->living[i] > 0) {
            fprintf(stderr, "%12" PRIu64 "  %s\n", memory->living[i], istle_living_name(i));
        }
    }
    if (profile.place_count == 0) {
        return;
    }
    write_title("line that made cells", profile.place_count);
    fprintf(stderr, "%12s  %14s\n", "cells", "kept");
    for (size_t i = 0; i < profile.place_count && i < ROWS; i++) {
        const istle_cell_place *place = &profile.places[i];
        fprintf(stderr, "%12" PRIu64 "  %10.1f KiB  ", place->count, to_kibibytes(place->bytes));
        if (place->source != NULL) {
            fprintf(stderr, "%s:%" PRIu32 "\n", place->source, place->line);
        } else {
            fputs("(no line)\n", stderr);
        }
    }
}

/*
 * --- The file ---
 *
 * The format of pprof is a message of Protocol Buffers, compressed with gzip, which
 * https://github.com/google/pprof/blob/main/proto/profile.proto describes.
 */

struct message {
    unsigned char *bytes;
    size_t length;
    size_t capacity;
};

/* The numbers of the fields, in the order of the format. */
enum { PROFILE_TYPE = 1, PROFILE_SAMPLE, PROFILE_MAPPING, PROFILE_LOCATION, PROFILE_FUNCTION };
enum { PROFILE_STRING = 6, PROFILE_START = 9, PROFILE_DURATION, PROFILE_PERIOD_TYPE };
enum { PROFILE_PERIOD = 12, PROFILE_DEFAULT_TYPE = 14 };
enum { TYPE_NAME = 1, TYPE_UNIT };
enum { SAMPLE_LOCATIONS = 1, SAMPLE_VALUES };
enum { MAPPING_ID = 1, MAPPING_FILE = 5, MAPPING_HAS_FUNCTIONS = 7 };
enum { MAPPING_HAS_FILES = 8, MAPPING_HAS_LINES };
enum { LOCATION_ID = 1, LOCATION_MAPPING, LOCATION_LINE = 4 };
enum { LINE_FUNCTION = 1, LINE_NUMBER };
enum { FUNCTION_ID = 1, FUNCTION_NAME, FUNCTION_FULL_NAME, FUNCTION_FILE, FUNCTION_START };

/* The first strings of the table. Those of the functions come after them, two for each. */
enum { EMPTY, SAMPLES, COUNT, PROCESSOR, NANOSECONDS, ALLOCATED, BYTES, PROGRAM, FIRST_NAME };

static void put_bytes(struct message *message, const void *bytes, size_t length) {
    if (length == 0) {
        return;
    }
    while (message->capacity - message->length < length) {
        message->capacity = message->capacity == 0 ? 256 : message->capacity * 2;
        message->bytes = istle_reallocate(message->bytes, message->capacity);
    }
    memcpy(message->bytes + message->length, bytes, length);
    message->length += length;
}

static void put_number(struct message *message, uint64_t number) {
    unsigned char bytes[10];
    size_t length = 0;
    for (; number >= 0x80; number >>= 7) {
        bytes[length++] = (unsigned char)(number | 0x80);
    }
    bytes[length++] = (unsigned char)number;
    put_bytes(message, bytes, length);
}

static void put_field(struct message *message, uint32_t field, uint64_t number) {
    put_number(message, field << 3);
    put_number(message, number);
}

static void put_block(struct message *message, uint32_t field, const void *bytes, size_t length) {
    put_number(message, field << 3 | 2);
    put_number(message, length);
    put_bytes(message, bytes, length);
}

static void put_text(struct message *message, const char *text) {
    put_block(message, PROFILE_STRING, text, strlen(text));
}

/* Puts a message inside another one, and leaves it empty to be used again. */
static void put_message(struct message *message, uint32_t field, struct message *part) {
    put_block(message, field, part->bytes, part->length);
    part->length = 0;
}

static void put_type(struct message *message, uint32_t field, uint64_t name, uint64_t unit) {
    struct message type = {0};
    put_field(&type, TYPE_NAME, name);
    put_field(&type, TYPE_UNIT, unit);
    put_message(message, field, &type);
    istle_free(type.bytes);
}

static void put_stacks(struct message *message) {
    struct message sample = {0};
    struct message numbers = {0};
    for (size_t i = 0; i < profile.stack_count; i++) {
        const struct stack *stack = &profile.stacks[i];
        for (size_t j = 0; j < stack->count; j++) {
            put_number(&numbers, stack->locations[j] + 1);
        }
        put_message(&sample, SAMPLE_LOCATIONS, &numbers);
        put_number(&numbers, (uint64_t)stack->measure.samples);
        put_number(&numbers, (uint64_t)stack->measure.time);
        put_number(&numbers, (uint64_t)stack->measure.bytes);
        put_message(&sample, SAMPLE_VALUES, &numbers);
        put_message(message, PROFILE_SAMPLE, &sample);
    }
    istle_free(sample.bytes);
    istle_free(numbers.bytes);
}

static void put_places(struct message *message) {
    struct message part = {0};
    struct message line = {0};
    for (size_t i = 0; i < profile.location_count; i++) {
        const struct location *location = &profile.locations[i];
        put_field(&part, LOCATION_ID, i + 1);
        put_field(&part, LOCATION_MAPPING, 1);
        put_field(&line, LINE_FUNCTION, location->function + 1);
        put_field(&line, LINE_NUMBER, location->call.line);
        put_message(&part, LOCATION_LINE, &line);
        put_message(message, PROFILE_LOCATION, &part);
    }
    for (size_t i = 0; i < profile.function_count; i++) {
        put_field(&part, FUNCTION_ID, i + 1);
        put_field(&part, FUNCTION_NAME, FIRST_NAME + 2 * i);
        put_field(&part, FUNCTION_FULL_NAME, FIRST_NAME + 2 * i);
        put_field(&part, FUNCTION_FILE, FIRST_NAME + 2 * i + 1);
        put_field(&part, FUNCTION_START, profile.functions[i].start);
        put_message(message, PROFILE_FUNCTION, &part);
    }
    istle_free(part.bytes);
    istle_free(line.bytes);
}

static void put_profile(struct message *message) {
    put_type(message, PROFILE_TYPE, SAMPLES, COUNT);
    put_type(message, PROFILE_TYPE, PROCESSOR, NANOSECONDS);
    put_type(message, PROFILE_TYPE, ALLOCATED, BYTES);
    put_stacks(message);
    struct message mapping = {0};
    put_field(&mapping, MAPPING_ID, 1);
    put_field(&mapping, MAPPING_FILE, PROGRAM);
    put_field(&mapping, MAPPING_HAS_FUNCTIONS, 1);
    put_field(&mapping, MAPPING_HAS_FILES, 1);
    put_field(&mapping, MAPPING_HAS_LINES, 1);
    put_message(message, PROFILE_MAPPING, &mapping);
    istle_free(mapping.bytes);
    put_places(message);
    static const char *const texts[] = {
        "", "samples", "count", "cpu", "nanoseconds", "alloc_space", "bytes"};
    for (size_t i = 0; i < sizeof texts / sizeof texts[0]; i++) {
        put_text(message, texts[i]);
    }
    put_text(message, profile.program);
    for (size_t i = 0; i < profile.function_count; i++) {
        put_text(message, profile.functions[i].name);
        put_text(message, profile.functions[i].source);
    }
    put_field(message, PROFILE_START, (uint64_t)profile.started_at);
    put_field(message, PROFILE_DURATION, (uint64_t)profile.duration);
    put_type(message, PROFILE_PERIOD_TYPE, PROCESSOR, NANOSECONDS);
    put_field(message, PROFILE_PERIOD, NANOSECONDS_BETWEEN_SAMPLES);
    put_field(message, PROFILE_DEFAULT_TYPE, PROCESSOR);
}

static bool write_compressed(const struct message *message) {
    gzFile file = gzdopen(profile.output, "wb");
    if (file == NULL) {
        return false;
    }
    bool is_written = true;
    for (size_t done = 0; is_written && done < message->length;) {
        size_t left = message->length - done;
        unsigned int part = left < 1 << 20 ? (unsigned int)left : 1 << 20;
        is_written = gzwrite(file, message->bytes + done, part) == (int)part;
        done += part;
    }
    return gzclose(file) == Z_OK && is_written;
}

static void write_file(void) {
    struct message message = {0};
    put_profile(&message);
    errno = 0;
    if (!write_compressed(&message)) {
        fprintf(stderr, "istle: cannot write %s: %s\n", profile.output_name,
                errno == 0 ? "it could not be compressed" : strerror(errno));
    }
    istle_free(message.bytes);
}

static void write_report(void) {
    add_up();
    write_times();
    write_memory();
    if (profile.output >= 0) {
        write_file();
    }
}

/* --- From the start to the end --- */

static void set_duration(void) {
    profile.duration = read_clock(CLOCK_MONOTONIC) - nanoseconds_of(profile.start);
}

static void note_signal(int number) { atomic_store(&profile.signal, number); }

/*
 * Writes the report while the program is wherever the signal found it, perhaps waiting, and then
 * lets the signal end the process. The mutex stays taken, so nothing adds a sample meanwhile.
 */
static void end_by_signal(int number) {
    pthread_mutex_lock(&profile.mutex);
    set_duration();
    write_report();
    fflush(NULL);
    signal(number, SIG_DFL);
    kill(getpid(), number);
    for (;;) {
        pause();
    }
}

/*
 * Whether the thread of the program is running, instead of waiting. A sample that was asked for
 * during a wait would give whatever comes after it the time of all that came before, which in a
 * server is that of most requests. When the system does not say, it counts as running.
 */
#ifdef __APPLE__

static mach_port_t observed; /* the thread of the program */

static void observe_this_thread(void) { observed = pthread_mach_thread_np(pthread_self()); }

static bool is_running(void) {
    thread_basic_info_data_t information;
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    return thread_info(observed, THREAD_BASIC_INFO, (thread_info_t)&information, &count) !=
               KERN_SUCCESS ||
           information.run_state == TH_STATE_RUNNING;
}

#else

static int observed = -1; /* what the system says of the thread of the program */

/* The first thread of a process, which runs the program, has the number of the process. */
static void observe_this_thread(void) {
    char path[64];
    snprintf(path, sizeof path, "/proc/self/task/%ld/stat", (long)getpid());
    observed = open(path, O_RDONLY | O_CLOEXEC);
}

static bool is_running(void) {
    char text[256];
    ssize_t length = observed < 0 ? -1 : pread(observed, text, sizeof text - 1, 0);
    if (length <= 0) {
        return true;
    }
    text[length] = '\0';
    const char *name_end = strrchr(text, ')'); /* the state comes after the name */
    return name_end == NULL || strncmp(name_end, ") R", 3) == 0;
}

#endif

static void *ask_for_samples(void *data) {
    (void)data;
    uint32_t random = 1;
    while (!atomic_load(&profile.stopping)) {
        /*
         * From half to one and a half times the interval, by the sequence of a linear generator:
         * always the same one could go in step with the timers of the program.
         */
        random = random * 1664525 + 1013904223;
        const struct timespec interval = {.tv_nsec = NANOSECONDS_BETWEEN_SAMPLES / 2 +
                                                     (long)(random % NANOSECONDS_BETWEEN_SAMPLES)};
        nanosleep(&interval, NULL);
        int number = atomic_load(&profile.signal);
        if (number != 0) {
            end_by_signal(number);
        }
        if (is_running()) {
            istle_profile_ask(profile.context);
        }
    }
    return NULL;
}

/*
 * A signal that whoever started the process ignores, as nohup does, stays ignored. The handler runs
 * once, so that a second signal ends a report that takes long. The library of the terminal has to
 * know that the first one ends the process, to give the terminal back before the report.
 */
static void handle(int number) {
    struct sigaction before;
    struct sigaction action = {.sa_handler = note_signal, .sa_flags = SA_RESTART | SA_RESETHAND};
    sigemptyset(&action.sa_mask);
    if (sigaction(number, NULL, &before) == 0 && before.sa_handler == SIG_DFL) {
        sigaction(number, &action, NULL);
        istle_terminal_ends_with(number);
    }
}

static void end_profile(void) {
    cli_profile_stop();
    write_report();
}

bool cli_profile_start(istle_context *context, const char *name, const char *output) {
    profile.program = name;
    if (output != NULL) {
        profile.output_name = output;
        profile.output = open(output, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
        if (profile.output < 0) {
            fprintf(stderr, "istle: cannot write %s: %s\n", output, strerror(errno));
            return false;
        }
    }
    profile.context = context;
    observe_this_thread();
    istle_profile_start(context, take_sample, NULL);
    clock_gettime(CLOCK_MONOTONIC, &profile.start);
    profile.started_at = read_clock(CLOCK_REALTIME);
    profile.last_time = read_clock(CLOCK_THREAD_CPUTIME_ID);
    handle(SIGINT);
    handle(SIGTERM);
    /* Signals go to the program, which may have handlers of its own for them. */
    sigset_t all;
    sigset_t before;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &before);
    int outcome = pthread_create(&profile.thread, NULL, ask_for_samples, NULL);
    pthread_sigmask(SIG_SETMASK, &before, NULL);
    if (outcome != 0 || atexit(end_profile) != 0) {
        fprintf(stderr, "istle: cannot start the profile: %s\n", strerror(outcome));
        exit(EXIT_FAILURE);
    }
    profile.started = true;
    return true;
}

void cli_profile_stop(void) {
    if (!profile.started || profile.stopped) {
        return;
    }
    atomic_store(&profile.stopping, true);
    pthread_join(profile.thread, NULL);
    set_duration();
    profile.stopped = true;
    /* Whatever came after the last sample of memory belongs to no function. */
    profile.all.bytes = (int64_t)istle_profile_allocated(profile.context);
    istle_memory_read(profile.context, &profile.memory);
    istle_cells_measure(profile.context, false, &profile.places, &profile.place_count);
    /* The report comes after the context is gone, and the names of the sources with it. */
    for (size_t i = 0; i < profile.place_count; i++) {
        if (profile.places[i].source != NULL) {
            profile.places[i].source = cli_join(profile.places[i].source, "");
        }
    }
}
