#include "pattern.h"

#include <string.h>

/*
 * The search keeps a list of threads, each at an instruction that accepts a character, in the order
 * in which it prefers them, and moves all of them past one character at a time. An instruction is
 * in the list at most once, for the first thread that came to it, which is what keeps the time
 * proportional to the text. The first thread that accepts ends those after it.
 */

/* How much work takes a step of the limits (ADR-055), and how much is done between two checks. */
#define WORK_FOR_STEP 64
#define WORK_FOR_CHECK 4096

/* The positions of a thread: its start, then the slots of the names. */
struct threads {
    size_t count;
    uint32_t *instructions;
    size_t *positions; /* one row for each thread */
};

/* What is left to do while a thread is added: go to an instruction, or put a position back. */
struct task {
    bool restores;
    uint32_t target; /* the instruction or the position in the row */
    size_t value;
};

struct search {
    const struct pattern *pattern;
    const char *text;
    size_t length;
    size_t width; /* of a row */
    struct threads now;
    struct threads next;
    size_t *visits; /* for each instruction, the last turn that came to it */
    size_t turn;
    struct task *tasks;
    size_t *row;   /* of the thread being added */
    size_t *found; /* of the best one that accepted */
    size_t work;
    bool filters;     /* whether a match starts with a byte that starts says */
    bool starts[256]; /* the bytes that a match can start with */
};

static struct threads create_threads(size_t count, size_t width) {
    return (struct threads){.instructions = istle_allocate(count * sizeof(uint32_t)),
                            .positions = istle_allocate(count * width * sizeof(size_t))};
}

static void free_threads(struct threads *threads) {
    istle_free(threads->instructions);
    istle_free(threads->positions);
}

static bool set_accepts(const struct pattern *pattern, size_t index, uint32_t character) {
    const struct pattern_set *set = &pattern->sets[index];
    if (character < 128) {
        return set->ascii[character];
    }
    for (size_t i = set->start; i < set->end; i++) {
        if (character >= pattern->ranges[i].low && character <= pattern->ranges[i].high) {
            return !set->negated;
        }
    }
    return set->negated;
}

static bool accepts(const struct pattern *pattern, const struct pattern_instruction *instruction,
                    uint32_t character) {
    switch (instruction->operation) {
    case PATTERN_CHARACTER:
        return character == instruction->first;
    case PATTERN_ANY:
        return character != PATTERN_NO_CHARACTER;
    case PATTERN_SET:
        return character != PATTERN_NO_CHARACTER &&
               set_accepts(pattern, instruction->first, character);
    default:
        return false;
    }
}

/*
 * Adds the thread whose positions are in the row at every instruction that it reaches without a
 * character, in the order of preference. The row comes back as it was.
 */
static void add_thread(struct search *search, struct threads *threads, size_t instruction,
                       size_t position) {
    size_t count = 0;
    search->tasks[count++] = (struct task){.target = (uint32_t)instruction};
    while (count > 0) {
        struct task task = search->tasks[--count];
        if (task.restores) {
            search->row[task.target] = task.value;
            continue;
        }
        if (search->visits[task.target] == search->turn) {
            continue;
        }
        search->visits[task.target] = search->turn;
        search->work++;
        const struct pattern_instruction *current = &search->pattern->instructions[task.target];
        switch (current->operation) {
        case PATTERN_SPLIT:
            search->tasks[count++] = (struct task){.target = current->second};
            search->tasks[count++] = (struct task){.target = current->first};
            break;
        case PATTERN_JUMP:
            search->tasks[count++] = (struct task){.target = current->first};
            break;
        case PATTERN_SAVE: {
            uint32_t slot = current->first + 1; /* after the start */
            search->tasks[count++] =
                (struct task){.restores = true, .target = slot, .value = search->row[slot]};
            search->tasks[count++] = (struct task){.target = task.target + 1};
            search->row[slot] = position;
            break;
        }
        case PATTERN_AT_START:
        case PATTERN_AT_END:
            if (position == (current->operation == PATTERN_AT_START ? 0 : search->length)) {
                search->tasks[count++] = (struct task){.target = task.target + 1};
            }
            break;
        default:
            threads->instructions[threads->count] = task.target;
            memcpy(threads->positions + threads->count * search->width, search->row,
                   search->width * sizeof(size_t));
            threads->count++;
            search->work += search->width / 8;
        }
    }
}

static void start_row(struct search *search, size_t position) {
    search->row[0] = position;
    for (size_t i = 1; i < search->width; i++) {
        search->row[i] = PATTERN_NO_POSITION;
    }
}

/*
 * Finds the bytes that a match can start with, from the instructions that come before any
 * character. A pattern that can accept nothing, or that looks at the ends of the text, has none.
 */
static void find_starts(struct search *search) {
    const struct pattern *pattern = search->pattern;
    search->filters = !pattern->may_be_empty;
    if (!search->filters) {
        return;
    }
    start_row(search, 0);
    search->turn++;
    add_thread(search, &search->now, 0, 0);
    /* Those behind :start and :end, which this position may not pass, are not known. */
    for (size_t i = 0; i < pattern->instruction_count; i++) {
        pattern_operation operation = pattern->instructions[i].operation;
        if (search->visits[i] == search->turn &&
            (operation == PATTERN_AT_START || operation == PATTERN_AT_END)) {
            search->filters = false;
        }
    }
    for (size_t i = 0; i < search->now.count; i++) {
        const struct pattern_instruction *instruction =
            &pattern->instructions[search->now.instructions[i]];
        for (uint32_t byte = 0; byte < 128; byte++) {
            search->starts[byte] = search->starts[byte] || accepts(pattern, instruction, byte);
        }
        /* In a string, any character beyond ASCII may start one. */
        for (uint32_t byte = 128; byte < 256; byte++) {
            search->starts[byte] =
                search->starts[byte] ||
                (pattern->bytes ? accepts(pattern, instruction, byte) : byte >= 0xC0);
        }
    }
    search->now.count = 0;
}

size_t search_memory(const struct pattern *pattern) {
    size_t width = 1 + 2 * pattern->name_count;
    return 2 * pattern->instruction_count * width * sizeof(size_t);
}

struct search *search_create(const struct pattern *pattern, const char *text, size_t length) {
    size_t count = pattern->instruction_count;
    struct search *search = istle_allocate(sizeof *search);
    *search = (struct search){.pattern = pattern, .text = text, .length = length};
    search->width = 1 + 2 * pattern->name_count;
    search->now = create_threads(count, search->width);
    search->next = create_threads(count, search->width);
    search->visits = istle_allocate(count * sizeof *search->visits);
    memset(search->visits, 0, count * sizeof *search->visits);
    /* Each instruction is visited once and leaves at most two tasks. */
    search->tasks = istle_allocate((2 * count + 1) * sizeof *search->tasks);
    search->row = istle_allocate(search->width * sizeof *search->row);
    search->found = istle_allocate(search->width * sizeof *search->found);
    find_starts(search);
    return search;
}

void search_free(struct search *search) {
    free_threads(&search->now);
    free_threads(&search->next);
    istle_free(search->visits);
    istle_free(search->tasks);
    istle_free(search->row);
    istle_free(search->found);
    istle_free(search);
}

/* Spends the work done since the last time, when it is enough or at the end. */
static istle_status spend(struct search *search, bool ends) {
    if (search->work < WORK_FOR_CHECK && !ends) {
        return ISTLE_OK;
    }
    size_t steps = search->work / WORK_FOR_STEP + (ends ? 1 : 0);
    search->work = 0;
    return istle_limit_spend(search->pattern->context, steps, 0);
}

/* The next position where a match can start. */
static size_t skip(struct search *search, size_t position) {
    size_t start = position;
    while (position < search->length && !search->starts[(unsigned char)search->text[position]]) {
        position++;
    }
    search->work += (position - start) / 8;
    return position;
}

/* Moves the threads past a character, and keeps in *end where the first that accepts did. */
static void advance(struct search *search, bool whole, uint32_t character, size_t position,
                    size_t next, size_t *end) {
    const struct pattern *pattern = search->pattern;
    search->turn++;
    search->next.count = 0;
    for (size_t i = 0; i < search->now.count; i++) {
        size_t index = search->now.instructions[i];
        const struct pattern_instruction *instruction = &pattern->instructions[index];
        const size_t *row = search->now.positions + i * search->width;
        search->work++;
        if (instruction->operation == PATTERN_ACCEPT) {
            if (whole && position != search->length) {
                continue;
            }
            memcpy(search->found, row, search->width * sizeof *row);
            *end = position;
            break;
        }
        if (accepts(pattern, instruction, character)) {
            memcpy(search->row, row, search->width * sizeof *row);
            add_thread(search, &search->next, index + 1, next);
        }
    }
    struct threads swapped = search->now;
    search->now = search->next;
    search->next = swapped;
}

istle_status search_run(struct search *search, size_t from, bool whole, bool *found, size_t *start,
                        size_t *end, const size_t **slots) {
    size_t position = from;
    *found = false;
    *end = PATTERN_NO_POSITION;
    search->now.count = 0;
    search->turn++;
    for (;;) {
        /* A new thread comes after those that started earlier, in the turn that added them. */
        if (*end == PATTERN_NO_POSITION && (!whole || position == from)) {
            if (search->now.count == 0 && search->filters && !whole) {
                size_t skipped = skip(search, position);
                search->turn += skipped != position ? 1 : 0;
                position = skipped;
            }
            start_row(search, position);
            add_thread(search, &search->now, 0, position);
        }
        if (search->now.count == 0 && (whole || *end != PATTERN_NO_POSITION)) {
            break;
        }
        size_t next;
        uint32_t character =
            pattern_character(search->pattern, search->text, search->length, position, &next);
        advance(search, whole, character, position, next, end);
        if (spend(search, false) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (character == PATTERN_NO_CHARACTER) {
            break;
        }
        position = next;
    }
    if (*end != PATTERN_NO_POSITION) {
        *found = true;
        *start = search->found[0];
        *slots = search->found + 1;
    }
    return spend(search, true);
}
