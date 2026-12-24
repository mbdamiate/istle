#ifndef TEXT_PATTERNS_PATTERN_H
#define TEXT_PATTERNS_PATTERN_H

#include "istle.h"

/*
 * A text pattern prepared for searching (ADR-059): a program of instructions that accept one
 * character each or choose where to go on. The search follows every choice at once, so the time of
 * one is at most that of each character through each instruction.
 */

/* How many instructions, pieces and members of sets a pattern can have, with its repetitions. */
#define PATTERN_MAXIMUM_SIZE 10000

/* How many different names a pattern can have. */
#define PATTERN_MAXIMUM_NAMES 64

/* What get_character gives after the end. */
#define PATTERN_NO_CHARACTER UINT32_MAX

typedef enum {
    PATTERN_CHARACTER, /* accepts the character first */
    PATTERN_ANY,       /* accepts any character */
    PATTERN_SET,       /* accepts a character of the set first */
    PATTERN_SPLIT,     /* goes on at first and at second, and prefers first */
    PATTERN_JUMP,      /* goes on at first */
    PATTERN_SAVE,      /* keeps the position in the slot first */
    PATTERN_AT_START,  /* goes on only at the start of the text */
    PATTERN_AT_END,    /* goes on only at its end */
    PATTERN_ACCEPT     /* the pattern has accepted the text */
} pattern_operation;

struct pattern_instruction {
    pattern_operation operation;
    uint32_t first;
    uint32_t second;
};

struct pattern_range {
    uint32_t low;
    uint32_t high; /* included */
};

struct pattern_set {
    size_t start; /* of its ranges, among those of the pattern */
    size_t end;
    bool negated;
    bool ascii[128]; /* whether it accepts each of these */
};

struct pattern_name {
    istle_value key;
    const char *name;
    bool open; /* while the piece with this name is being prepared */
};

/* The name with index i keeps its start in the slot 2 * i, and its end in the one after. */
struct pattern {
    istle_context *context;
    const char *caller; /* the function, for the messages of faults */
    bool bytes;         /* whether the text is a buffer, whose characters are bytes */
    bool may_be_empty;  /* whether it can accept a text without characters */
    size_t size;
    size_t instruction_count;
    size_t instruction_capacity;
    struct pattern_instruction *instructions;
    size_t set_count;
    size_t set_capacity;
    struct pattern_set *sets;
    size_t range_count;
    size_t range_capacity;
    struct pattern_range *ranges;
    size_t name_count;
    struct pattern_name names[PATTERN_MAXIMUM_NAMES];
};

/*
 * Prepares the pattern that a value describes, or faults. Either way, pattern_free frees what it
 * leaves. The handles of the names are those of the description.
 */
istle_status pattern_prepare(istle_context *context, const char *caller, istle_value description,
                             bool bytes, struct pattern *pattern);
void pattern_free(struct pattern *pattern);

/* Records a fault with the name of the caller. */
istle_status pattern_fault(const struct pattern *pattern, const char *problem);

/*
 * The character at a position, and in *next the position after it. The text is valid UTF-8 unless
 * the pattern is of bytes.
 */
uint32_t pattern_character(const struct pattern *pattern, const char *text, size_t length,
                           size_t position, size_t *next);

/* --- Searching --- */

#define PATTERN_NO_POSITION SIZE_MAX

/* What searches of one pattern share. */
struct search;

/* About how many bytes a search takes, to ask for before it is created. */
size_t search_memory(const struct pattern *pattern);

struct search *search_create(const struct pattern *pattern, const char *text, size_t length);
void search_free(struct search *search);

/*
 * Looks for the pattern from a position on or, when whole, only for one that starts there and goes
 * to the end of the text. When *found, *start and *end say where it is, and *slots, which belongs
 * to the search, where the names are, or PATTERN_NO_POSITION. Faults only at a limit.
 */
istle_status search_run(struct search *search, size_t from, bool whole, bool *found, size_t *start,
                        size_t *end, const size_t **slots);

#endif
