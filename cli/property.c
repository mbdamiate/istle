#include "property.h"

#include "cli.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/*
 * The generators of properties, and the search for a smaller input (ADR-071). The generators that
 * need only numbers are in C, and those that call other generators in Istle, over them.
 */

enum {
    USUAL_SIZE = 7,       /* of a vector or a string without an end, on average */
    MAX_CHOICES = 1000000 /* in a run, for generators that would never end */
};

struct input {
    char *name;
    istle_value value; /* pinned */
};

/* The run in progress. As a function of a library receives no data of its own, it is global. */
static struct {
    const struct cli_choices *given; /* or NULL when they are random */
    uint64_t random;
    struct cli_choices taken;
    size_t capacity;
    struct input *inputs;
    size_t input_count;
    bool is_choosing; /* whether the generators of the property are running */
} run;

/* --- Choices --- */

/* SplitMix64, as the seed of randomness/generator (ADR-036). */
static uint64_t next_random(void) {
    uint64_t number = (run.random += 0x9e3779b97f4a7c15u);
    number = (number ^ (number >> 30)) * 0xbf58476d1ce4e5b9u;
    number = (number ^ (number >> 27)) * 0x94d049bb133111ebu;
    return number ^ (number >> 31);
}

static istle_status fault_in(istle_context *context, const char *name, const char *problem) {
    char *start = cli_join(name, ": ");
    char *message = cli_join(start, problem);
    istle_status status = istle_fault(context, message);
    istle_free(message);
    istle_free(start);
    return status;
}

/*
 * Takes the next choice, a number up to the last one: the one given, or else the random one
 * proposed, which the caller spreads as it wants.
 */
static istle_status take_choice(istle_context *context, uint64_t last, uint64_t proposed,
                                uint64_t *choice) {
    size_t position = run.taken.count;
    if (position == MAX_CHOICES) {
        return istle_fault(context, "property: the generators took a million choices without an "
                                    "end");
    }
    if (run.given != NULL) {
        proposed = position < run.given->count ? run.given->items[position] : 0;
    }
    *choice = proposed < last ? proposed : last;
    if (position == run.capacity) {
        run.capacity = run.capacity == 0 ? 64 : run.capacity * 2;
        run.taken.items = istle_reallocate(run.taken.items, run.capacity * sizeof *run.taken.items);
    }
    run.taken.items[run.taken.count++] = *choice;
    return ISTLE_OK;
}

/* A random number up to the last one. That some are slightly more likely does not matter here. */
static uint64_t random_up_to(uint64_t last) {
    uint64_t number = next_random();
    return last == UINT64_MAX ? number : number % (last + 1);
}

/* The same, but mostly small when the last one is large, and now and then one of the largest. */
static uint64_t random_mostly_small(uint64_t last) {
    static const unsigned widths[] = {4, 4, 8, 16, 32, 64}; /* in bits */
    uint64_t kind = next_random() % 32;
    if (kind == 0) {
        return last - random_up_to(last < 2 ? last : 2);
    }
    if (last < 256) {
        return random_up_to(last);
    }
    unsigned width = widths[next_random() % (sizeof widths / sizeof *widths)];
    uint64_t number = next_random() >> (64 - width);
    return number <= last ? number : random_up_to(last);
}

/*
 * An integer from the start up to as many more as the last. The choice 0 stands for the integer
 * nearest to zero, and the next ones go away from it, on both sides while there are two.
 */
static istle_status take_integer(istle_context *context, int64_t start, uint64_t last,
                                 int64_t *result) {
    uint64_t choice = 0;
    if (take_choice(context, last, random_mostly_small(last), &choice) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int64_t end = (int64_t)((uint64_t)start + last);
    int64_t origin = start > 0 ? start : end < 0 ? end : 0;
    uint64_t below = (uint64_t)origin - (uint64_t)start;
    uint64_t above = last - below;
    uint64_t both = below < above ? below : above;
    bool is_above;
    uint64_t distance;
    if (choice <= 2 * both) {
        is_above = choice % 2 == 1;
        distance = choice / 2 + choice % 2;
    } else {
        is_above = above > below;
        distance = choice - both;
    }
    *result = (int64_t)(is_above ? (uint64_t)origin + distance : (uint64_t)origin - distance);
    return ISTLE_OK;
}

/* --- Limits of generators --- */

/* Faults if the generator was called outside the names of a property. */
static istle_status check_place(istle_context *context, const char *name) {
    if (!run.is_choosing) {
        return fault_in(context, name,
                        "only what gives the inputs of a property can call a generator");
    }
    return ISTLE_OK;
}

struct limits {
    int64_t start;
    int64_t end; /* which is left out */
    bool is_given;
};

/* Reads the two integers that limit a generator, if it received them. */
static istle_status read_limits(istle_context *context, const char *name, size_t count,
                                const istle_value *arguments, struct limits *limits) {
    limits->is_given = count > 0;
    if (count == 0) {
        return ISTLE_OK;
    }
    if (count != 2 || istle_type_of(arguments[0]) != ISTLE_INTEGER ||
        istle_type_of(arguments[1]) != ISTLE_INTEGER) {
        return fault_in(context, name,
                        "expected no limits, or two integers, the start and the end");
    }
    if (istle_get_integer(context, arguments[0], &limits->start) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &limits->end) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (limits->end <= limits->start) {
        return fault_in(context, name, "expected an end after the start");
    }
    return ISTLE_OK;
}

/* The same, for how many elements there are. */
static istle_status read_size_limits(istle_context *context, const char *name, size_t count,
                                     const istle_value *arguments, struct limits *limits) {
    if (read_limits(context, name, count, arguments, limits) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (limits->is_given && limits->start < 0) {
        return fault_in(context, name, "a size cannot be negative");
    }
    return ISTLE_OK;
}

/*
 * Whether one more element comes after these. Each has a choice of its own before it, so that
 * leaving out the choices of an element leaves out the element.
 */
static istle_status take_more(istle_context *context, const struct limits *limits, int64_t count,
                              bool *more) {
    uint64_t average = USUAL_SIZE;
    if (limits->is_given) {
        if (count < limits->start || count >= limits->end - 1) {
            *more = count < limits->start;
            return ISTLE_OK;
        }
        average = (uint64_t)(limits->end - limits->start) / 2;
    }
    uint64_t choice = 0;
    if (take_choice(context, 1, random_up_to(average) != 0, &choice) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *more = choice == 1;
    return ISTLE_OK;
}

/* --- Generators in C --- */

static istle_status any_boolean(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    (void)arguments;
    uint64_t choice = 0;
    if (count != 0) {
        return istle_fault(context, "any-boolean: expected no arguments");
    }
    if (check_place(context, "any-boolean") != ISTLE_OK ||
        take_choice(context, 1, random_up_to(1), &choice) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = istle_boolean(context, choice == 1);
    return ISTLE_OK;
}

static istle_status any_integer(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    static const char name[] = "any-integer";
    struct limits limits = {0, 0, false};
    int64_t integer;
    if (check_place(context, name) != ISTLE_OK ||
        read_limits(context, name, count, arguments, &limits) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int64_t start = limits.is_given ? limits.start : INT64_MIN;
    uint64_t last =
        limits.is_given ? (uint64_t)limits.end - (uint64_t)limits.start - 1 : UINT64_MAX;
    if (take_integer(context, start, last, &integer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = istle_integer(context, integer);
    return ISTLE_OK;
}

static bool read_number(istle_context *context, istle_value value, double *number) {
    int64_t integer;
    if (istle_type_of(value) == ISTLE_INTEGER &&
        istle_get_integer(context, value, &integer) == ISTLE_OK) {
        *number = (double)integer;
        return true;
    }
    return istle_type_of(value) == ISTLE_FLOAT &&
           istle_get_float(context, value, number) == ISTLE_OK;
}

static const double EXACT = 0x1p53; /* every integer up to it is a float */

/* A float from the start up to the end, without it: an integer, if there is one, or any other. */
static istle_status take_float_between(istle_context *context, double start, double end,
                                       double *number) {
    double first = ceil(start);
    double last = ceil(end) - 1;
    uint64_t kind = 1;
    if (first <= last && first >= -EXACT && last <= EXACT &&
        take_choice(context, 1, random_up_to(1), &kind) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (kind == 0) {
        int64_t integer;
        if (take_integer(context, (int64_t)first, (uint64_t)(last - first), &integer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        *number = (double)integer;
        return ISTLE_OK;
    }
    uint64_t choice = 0;
    uint64_t largest = (UINT64_C(1) << 53) - 1;
    if (take_choice(context, largest, random_up_to(largest), &choice) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    double part = (double)choice / EXACT;
    *number = start * (1 - part) + end * part;
    if (*number < start || *number >= end) { /* rounded */
        *number = start;
    }
    return ISTLE_OK;
}

/* Any float: an integer, one with a few binary places, or any of those that exist. */
static istle_status take_float(istle_context *context, double *number) {
    uint64_t kind;
    if (take_choice(context, 2, random_up_to(2), &kind) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (kind == 2) {
        uint64_t choice = 0;
        if (take_choice(context, UINT64_MAX, next_random(), &choice) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        uint64_t bits = choice >> 1 | choice << 63; /* the sign is the least that a choice says */
        memcpy(number, &bits, sizeof *number);
        if (!isfinite(*number)) {
            bits &= ~(UINT64_C(1) << 62);
            memcpy(number, &bits, sizeof *number);
        }
        return ISTLE_OK;
    }
    int64_t limit = INT64_C(1) << 53;
    int64_t integer;
    uint64_t places = 0;
    if (take_integer(context, -limit, 2 * (uint64_t)limit, &integer) != ISTLE_OK ||
        (kind == 1 && take_choice(context, 9, random_up_to(9), &places) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    *number = kind == 1 ? ldexp((double)integer, -(int)places - 1) : (double)integer;
    return ISTLE_OK;
}

static istle_status any_float(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    static const char name[] = "any-float";
    double start;
    double end;
    double number;
    if (check_place(context, name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (count == 0) {
        return take_float(context, &number) == ISTLE_OK ? istle_float(context, number, result)
                                                        : ISTLE_FAULT;
    }
    if (count != 2 || !read_number(context, arguments[0], &start) ||
        !read_number(context, arguments[1], &end)) {
        return fault_in(context, name, "expected no limits, or two numbers, the start and the end");
    }
    if (end <= start) {
        return fault_in(context, name, "expected an end after the start");
    }
    return take_float_between(context, start, end, &number) == ISTLE_OK
               ? istle_float(context, number, result)
               : ISTLE_FAULT;
}

/* Bytes that grow. */
struct bytes {
    char *items;
    size_t count;
    size_t capacity;
};

static void add_byte(struct bytes *bytes, unsigned byte) {
    if (bytes->count == bytes->capacity) {
        bytes->capacity = bytes->capacity == 0 ? 64 : bytes->capacity * 2;
        bytes->items = istle_reallocate(bytes->items, bytes->capacity);
    }
    bytes->items[bytes->count++] = (char)byte;
}

/* Adds something to the bytes of a string, a keyword or a buffer. */
typedef istle_status add_element(istle_context *context, struct bytes *bytes);

/* Adds as many elements as the limits and the choices say, to those that are there already. */
static istle_status add_elements(istle_context *context, const struct limits *limits,
                                 struct bytes *bytes, add_element *add) {
    for (int64_t count = 0;; count++) {
        bool more;
        if (take_more(context, limits, count, &more) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (!more) {
            return ISTLE_OK;
        }
        if (add(context, bytes) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
}

/* The characters of ASCII that can be seen, the simplest ones first. */
static const char characters[] = "abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ "
                                 "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";

enum {
    VISIBLE = sizeof characters - 1,
    SURROGATES = 0xD800, /* the first of the code points that text cannot have */
    SURROGATE_COUNT = 0x800,
    LAST_CHARACTER = 0x10FFFF - SURROGATE_COUNT
};

/* Adds any character in UTF-8: one that can be seen, a control character or one beyond ASCII. */
static istle_status add_character(istle_context *context, struct bytes *bytes) {
    uint64_t kind = next_random() % 16;
    uint64_t proposed = kind < 12   ? random_up_to(VISIBLE - 1)
                        : kind < 13 ? VISIBLE + random_up_to(127 - VISIBLE)
                                    : 128 + random_mostly_small(LAST_CHARACTER - 128);
    uint64_t choice = 0;
    if (take_choice(context, LAST_CHARACTER, proposed, &choice) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    unsigned character = (unsigned)choice;
    if (character < VISIBLE) {
        add_byte(bytes, (unsigned char)characters[character]);
    } else if (character < 128) {
        add_byte(bytes, character == 127 ? 127 : character - VISIBLE);
    } else {
        character += character >= SURROGATES ? SURROGATE_COUNT : 0;
        if (character < 0x800) {
            add_byte(bytes, 0xC0 | character >> 6);
        } else {
            if (character < 0x10000) {
                add_byte(bytes, 0xE0 | character >> 12);
            } else {
                add_byte(bytes, 0xF0 | character >> 18);
                add_byte(bytes, 0x80 | (character >> 12 & 0x3F));
            }
            add_byte(bytes, 0x80 | (character >> 6 & 0x3F));
        }
        add_byte(bytes, 0x80 | (character & 0x3F));
    }
    return ISTLE_OK;
}

static istle_status any_string(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    static const char name[] = "any-string";
    struct limits limits = {0, 0, false};
    struct bytes bytes = {NULL, 0, 0};
    if (check_place(context, name) != ISTLE_OK ||
        read_size_limits(context, name, count, arguments, &limits) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = add_elements(context, &limits, &bytes, add_character);
    if (status == ISTLE_OK) {
        add_byte(&bytes, '\0'); /* so that there are always bytes */
        status = istle_string(context, bytes.items, bytes.count - 1, result);
    }
    istle_free(bytes.items);
    return status;
}

static istle_status add_buffer_byte(istle_context *context, struct bytes *bytes) {
    uint64_t choice = 0;
    if (take_choice(context, UINT8_MAX, random_up_to(UINT8_MAX), &choice) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    add_byte(bytes, (unsigned)choice);
    return ISTLE_OK;
}

static istle_status any_buffer(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    static const char name[] = "any-buffer";
    struct limits limits = {0, 0, false};
    struct bytes bytes = {NULL, 0, 0};
    if (check_place(context, name) != ISTLE_OK ||
        read_size_limits(context, name, count, arguments, &limits) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = add_elements(context, &limits, &bytes, add_buffer_byte);
    if (status == ISTLE_OK) {
        add_byte(&bytes, '\0');
        *result = istle_buffer(context, bytes.items, bytes.count - 1);
    }
    istle_free(bytes.items);
    return status;
}

/* Adds a letter, and a digit or a hyphen too when it is not the first. */
static istle_status add_name_character(istle_context *context, struct bytes *bytes) {
    static const char allowed[] = "abcdefghijklmnopqrstuvwxyz0123456789-";
    uint64_t last = bytes->count == 0 ? 25 : sizeof allowed - 2;
    uint64_t choice = 0;
    if (take_choice(context, last, random_up_to(last), &choice) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    add_byte(bytes, (unsigned char)allowed[choice]);
    return ISTLE_OK;
}

static istle_status any_keyword(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    (void)arguments;
    if (count != 0) {
        return istle_fault(context, "any-keyword: expected no arguments");
    }
    if (check_place(context, "any-keyword") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    static const struct limits limits = {0, 0, false};
    struct bytes bytes = {NULL, 0, 0};
    istle_status status = add_name_character(context, &bytes);
    if (status == ISTLE_OK) {
        status = add_elements(context, &limits, &bytes, add_name_character);
    }
    if (status == ISTLE_OK) {
        add_byte(&bytes, '\0');
        status = istle_keyword(context, bytes.items, result);
    }
    istle_free(bytes.items);
    return status;
}

static istle_status any_element(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    static const char name[] = "any-element";
    size_t element_count = 0;
    istle_value *elements = NULL;
    if (check_place(context, name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (count != 1 ||
        istle_get_elements(context, arguments[0], &element_count, &elements) != ISTLE_OK ||
        element_count == 0) {
        return fault_in(context, name, "expected a list or a vector with something in it");
    }
    uint64_t choice = 0;
    istle_status status =
        take_choice(context, element_count - 1, random_up_to(element_count - 1), &choice);
    if (status == ISTLE_OK) {
        *result = elements[choice];
    }
    istle_free(elements);
    return status;
}

/* --- What the part in Istle calls --- */

/* (more? name count limits): whether any-vector or any-table goes on, after so many elements. */
static istle_status has_more(istle_context *context, size_t count, const istle_value *arguments,
                             istle_value *result) {
    const char *name;
    size_t length;
    int64_t element_count;
    size_t limit_count;
    istle_value *values;
    if (count != 3 || istle_get_string(context, arguments[0], &name, &length) != ISTLE_OK ||
        check_place(context, name) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &element_count) != ISTLE_OK ||
        istle_get_elements(context, arguments[2], &limit_count, &values) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct limits limits = {0, 0, false};
    bool more = false;
    istle_status status = read_size_limits(context, name, limit_count, values, &limits);
    istle_free(values);
    if (status == ISTLE_OK) {
        status = take_more(context, &limits, element_count, &more);
    }
    *result = istle_boolean(context, more);
    return status;
}

/* (note-input name value): keeps an input, to show it if the property fails, and gives it. */
static istle_status note_input(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    const char *name;
    size_t length;
    if (count != 2 || istle_get_string(context, arguments[0], &name, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_type type = istle_type_of(arguments[1]);
    if (type == ISTLE_FUNCTION || type == ISTLE_ERROR) {
        const char *text = "is a function: call it, as in (any-integer)";
        if (type == ISTLE_ERROR && istle_get_string(context, istle_to_text(context, arguments[1]),
                                                    &text, &length) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        char *start = cli_join("what gives ", name);
        char *middle = cli_join(start, type == ISTLE_ERROR ? " gave " : " ");
        char *problem = cli_join(middle, text);
        istle_free(middle);
        istle_status status = fault_in(context, "property", problem);
        istle_free(problem);
        istle_free(start);
        return status;
    }
    run.inputs = istle_reallocate(run.inputs, (run.input_count + 1) * sizeof *run.inputs);
    run.inputs[run.input_count++] =
        (struct input){cli_join(name, ""), istle_pin(context, arguments[1])};
    *result = arguments[1];
    return ISTLE_OK;
}

/* (start-body): from now on, no generator can be called. */
static istle_status start_body(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    (void)context;
    (void)count;
    (void)arguments;
    (void)result;
    run.is_choosing = false;
    return ISTLE_OK;
}

/*
 * The functions above come under the names that the values of this vector get right after, in the
 * same order, so that none of them stays.
 */
static const char source[] =
    "(use text)"
    "(let (register property-code more? any-vector note-input any-table start-body any-of)"
    "  (let (note-all (function (inputs)"
    "                   (loop (left inputs noted [])"
    "                     (if (empty? left)"
    "                       noted"
    "                       (again (rest (rest left))"
    "                              (append (append noted (first left))"
    "                                      (template"
    "                                        ((unquote note-input)"
    "                                         (unquote (text/of (first left)))"
    "                                         (unquote (first (rest left)))))))))))"
    "    [(function (name parts)"
    "       (let (inputs (first parts) body (if (empty? parts) parts (rest parts)))"
    "         (if (or (empty? body) (not (= (type-of inputs) :list)) (empty? inputs)"
    "                 (= (remainder (length inputs) 2) 1))"
    "           (error :invalid-form"
    "                  \"property: expected a name, a list of names and generators, and a body\")"
    "           (template"
    "             ((unquote register) (unquote name) nil"
    "              (function ()"
    "                (let ((unquote-splicing (note-all inputs)))"
    "                  ((unquote start-body))"
    "                  (unquote-splicing body))))))))"
    "     (function (generator (rest limits))"
    "       (loop (elements [])"
    "         (if (more? \"any-vector\" (length elements) limits)"
    "           (again (append elements (generator)))"
    "           elements)))"
    "     (function (key-generator value-generator)"
    "       (loop (result (table) count 0)"
    "         (if (more? \"any-table\" count [])"
    "           (again (put result (key-generator) (value-generator)) (+ count 1))"
    "           result)))"
    "     (function ((rest generators)) ((any-element generators)))]))";

/* A macro cannot keep the functions above by itself, so it calls one that does. */
static const char property_macro[] =
    "(define property"
    "  \"A test that runs the body with many random inputs, `(name generator ...)`, and shows a"
    " small one that fails.\""
    "  (macro (name (rest parts)) (property-code name parts)))";

struct definition {
    const char *name;
    istle_function *function;
    const char *documentation;
};

/* property, which the code in Istle defines last, is not here. */
static const struct definition definitions[] = {
    {"property-code", cli_register_property, "What `property` calls. Programs have no use for it."},
    {"any-vector", has_more,
     "`(any-vector generator start end)`: a vector whose elements the generator, a function, "
     "gives. Its length goes from the start up to the end, without it. Both are optional."},
    {"any-table", note_input,
     "`(any-table key-generator value-generator)`: a table whose keys and values the two "
     "functions give."},
    {"any-of", start_body,
     "`(any-of generator ...)`: what one of the generators, which are functions, gives."},
    {"any-element", any_element,
     "`(any-element sequence)`: one of the elements of a list or a vector."},
    {"any-boolean", any_boolean, "`(any-boolean)`: `true` or `false`."},
    {"any-integer", any_integer,
     "`(any-integer start end)`: an integer from the start up to the end, without the end. "
     "Without both, any integer."},
    {"any-float", any_float,
     "`(any-float start end)`: a float from the start up to the end, without the end. Without "
     "both, any float."},
    {"any-string", any_string,
     "`(any-string start end)`: a string of any characters, as many as from the start up to "
     "the end, without the end. Both are optional."},
    {"any-buffer", any_buffer,
     "`(any-buffer start end)`: a buffer of any bytes, as many as from the start up to the "
     "end, without the end. Both are optional."},
    {"any-keyword", any_keyword,
     "`(any-keyword)`: a keyword of lowercase letters, digits and hyphens."},
};

enum { DEFINITION_COUNT = sizeof definitions / sizeof *definitions };

static istle_status define_names(istle_context *context) {
    for (size_t i = 0; i < DEFINITION_COUNT; i++) {
        if (istle_function_register(context, definitions[i].name, definitions[i].function) !=
            ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    istle_value defined;
    size_t defined_count = 0;
    istle_value *values = NULL;
    if (istle_evaluate(context, NULL, source, sizeof source - 1, &defined) != ISTLE_OK ||
        istle_get_elements(context, defined, &defined_count, &values) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < DEFINITION_COUNT && status == ISTLE_OK; i++) {
        if (i < defined_count) {
            status = istle_global_define(context, definitions[i].name, values[i]);
        }
        if (status == ISTLE_OK) {
            status =
                istle_documentation_set(context, definitions[i].name, definitions[i].documentation);
        }
    }
    istle_free(values);
    if (status != ISTLE_OK) {
        return status;
    }
    return istle_evaluate(context, NULL, property_macro, sizeof property_macro - 1, NULL);
}

istle_status cli_property_names_init(istle_context *context) {
    const char *names[DEFINITION_COUNT + 1] = {"property"};
    for (size_t i = 0; i < DEFINITION_COUNT; i++) {
        names[i + 1] = definitions[i].name;
    }
    return istle_names_define_later(context, DEFINITION_COUNT + 1, names, define_names);
}

/* --- Runs --- */

void cli_property_start(const struct cli_choices *choices, uint64_t seed) {
    run.given = choices;
    run.random = seed;
    run.taken.count = 0;
    run.is_choosing = true;
}

bool cli_property_has_inputs(void) { return !run.is_choosing; }

static struct cli_choices copy_choices(const struct cli_choices *choices) {
    struct cli_choices copy = {istle_allocate((choices->count + 1) * sizeof *copy.items),
                               choices->count};
    if (choices->count > 0) {
        memcpy(copy.items, choices->items, choices->count * sizeof *copy.items);
    }
    return copy;
}

struct cli_choices cli_property_copy_choices(void) { return copy_choices(&run.taken); }

/*
 * The text of a value for a line of the terminal: without most of it if it is too long to read, and
 * with \x00 in place of a control character, as source code has no way to write one.
 */
static char *show_text(const char *text, size_t length) {
    enum { LONGEST = 2000 };
    bool is_long = length > LONGEST;
    if (is_long) {
        length = LONGEST;
        while ((text[length] & 0xC0) == 0x80) { /* not in the middle of a character */
            length--;
        }
    }
    struct bytes shown = {NULL, 0, 0};
    for (size_t i = 0; i < length; i++) {
        unsigned char byte = (unsigned char)text[i];
        if (byte >= 32 && byte != 127) {
            add_byte(&shown, byte);
            continue;
        }
        char code[8];
        snprintf(code, sizeof code, "\\x%02x", (unsigned)byte);
        for (size_t j = 0; code[j] != '\0'; j++) {
            add_byte(&shown, (unsigned char)code[j]);
        }
    }
    for (size_t i = 0; is_long && i < 3; i++) {
        add_byte(&shown, '.');
    }
    add_byte(&shown, '\0');
    return shown.items;
}

char *cli_property_show_inputs(istle_context *context) {
    char *lines = cli_join("", "");
    for (size_t i = 0; i < run.input_count; i++) {
        const char *bytes = "";
        size_t length = 0;
        if (istle_get_string(context, istle_to_text(context, run.inputs[i].value), &bytes,
                             &length) != ISTLE_OK) {
            continue;
        }
        char *text = show_text(bytes, length);
        size_t size = strlen(lines) + strlen(run.inputs[i].name) + strlen(text) + 4;
        char *longer = istle_allocate(size);
        snprintf(longer, size, "%s%s: %s\n", lines, run.inputs[i].name, text);
        istle_free(text);
        istle_free(lines);
        lines = longer;
    }
    return lines;
}

void cli_property_end(void) {
    for (size_t i = 0; i < run.input_count; i++) {
        istle_free(run.inputs[i].name);
        istle_unpin(run.inputs[i].value);
    }
    istle_free(run.inputs);
    run.inputs = NULL;
    run.input_count = 0;
    istle_free(run.taken.items);
    run.taken = (struct cli_choices){NULL, 0};
    run.capacity = 0;
    run.given = NULL;
    run.is_choosing = false;
}

/* --- Smaller inputs --- */

enum {
    MAX_ATTEMPTS = 5000,
    SEEN_SIZE = 16384, /* a power of 2, over twice the attempts */
    MAX_PIECE = 8      /* choices left out at once at every position */
};

struct search {
    struct cli_choices *best;
    cli_attempt_function *attempt;
    void *data;
    uint64_t *seen; /* the hashes of the choices tried, or 0 */
    size_t attempts;
    bool is_over;
};

/* Whether the first choices are simpler: fewer, or as many and smaller at the first difference. */
static bool is_simpler(const struct cli_choices *a, const struct cli_choices *b) {
    if (a->count != b->count) {
        return a->count < b->count;
    }
    for (size_t i = 0; i < a->count; i++) {
        if (a->items[i] != b->items[i]) {
            return a->items[i] < b->items[i];
        }
    }
    return false;
}

/* Adds the choices to those seen. Gives false if they were there. */
static bool add_seen(struct search *search, const struct cli_choices *choices) {
    uint64_t hash = 0xcbf29ce484222325u ^ choices->count;
    for (size_t i = 0; i < choices->count; i++) {
        hash = (hash ^ choices->items[i]) * 0x9e3779b97f4a7c15u;
        hash ^= hash >> 32;
    }
    hash = hash == 0 ? 1 : hash;
    size_t position = hash % SEEN_SIZE;
    while (search->seen[position] != 0) {
        if (search->seen[position] == hash) {
            return false;
        }
        position = (position + 1) % SEEN_SIZE;
    }
    search->seen[position] = hash;
    return true;
}

/* Tries choices, which it takes. Gives whether they are the best now. */
static bool try_choices(struct search *search, struct cli_choices choices) {
    bool is_best = false;
    if (!search->is_over && add_seen(search, &choices)) {
        enum cli_attempt result = search->attempt(&choices, search->data);
        is_best = result == CLI_ATTEMPT_FAILS && is_simpler(&choices, search->best);
        search->is_over = result == CLI_ATTEMPT_LAST || ++search->attempts == MAX_ATTEMPTS;
    }
    if (is_best) {
        struct cli_choices before = *search->best;
        *search->best = choices;
        choices = before;
    }
    istle_free(choices.items);
    return is_best;
}

/* Tries without a piece of the choices. */
static void leave_out(struct search *search, size_t start, size_t size) {
    if (start + size > search->best->count) {
        return;
    }
    struct cli_choices choices = copy_choices(search->best);
    choices.count -= size;
    memmove(choices.items + start, choices.items + start + size,
            (choices.count - start) * sizeof *choices.items);
    try_choices(search, choices);
}

/* Tries with fewer choices: large pieces first, then small ones at each position. */
static void leave_out_pieces(struct search *search) {
    for (size_t size = search->best->count / 2; size > MAX_PIECE; size /= 2) {
        for (size_t start = search->best->count; start >= size && !search->is_over; start -= size) {
            leave_out(search, start - size, size);
        }
    }
    for (size_t size = MAX_PIECE; size > 0; size--) {
        for (size_t start = search->best->count; start > 0 && !search->is_over; start--) {
            leave_out(search, start - 1, size);
        }
    }
}

/* Tries with another number at a position, and at all the others that have the same if asked. */
static bool replace(struct search *search, size_t position, uint64_t number, bool all) {
    struct cli_choices choices = copy_choices(search->best);
    uint64_t before = choices.items[position];
    for (size_t i = all ? 0 : position; i < (all ? choices.count : position + 1); i++) {
        if (choices.items[i] == before) {
            choices.items[i] = number;
        }
    }
    return try_choices(search, choices);
}

/*
 * Looks for the smallest number at a position, by halves. The numbers next to each other can be
 * integers of opposite signs, so it tries two at each step.
 */
static void lower(struct search *search, size_t position, bool all) {
    if (search->best->items[position] == 0 || replace(search, position, 0, all)) {
        return;
    }
    uint64_t low = 0; /* does not fail */
    while (!search->is_over && position < search->best->count &&
           search->best->items[position] > low + 1) {
        uint64_t middle = low + (search->best->items[position] - low) / 2;
        if (!replace(search, position, middle, all) &&
            !(middle > low + 1 && replace(search, position, middle - 1, all))) {
            low = middle;
        }
    }
}

static bool is_repeated(const struct cli_choices *choices, size_t position) {
    for (size_t i = position + 1; i < choices->count; i++) {
        if (choices->items[i] == choices->items[position]) {
            return true;
        }
    }
    return false;
}

void cli_choices_shrink(struct cli_choices *choices, cli_attempt_function *attempt, void *data) {
    struct search search = {choices, attempt, data, istle_allocate(SEEN_SIZE * sizeof(uint64_t)),
                            0,       false};
    memset(search.seen, 0, SEEN_SIZE * sizeof *search.seen);
    add_seen(&search, choices);
    struct cli_choices before;
    bool is_better;
    do {
        before = copy_choices(choices);
        leave_out_pieces(&search);
        for (size_t i = 0; i < choices->count && !search.is_over; i++) {
            lower(&search, i, false);
        }
        for (size_t i = 0; i < choices->count && !search.is_over; i++) {
            if (is_repeated(choices, i)) {
                lower(&search, i, true);
            }
        }
        is_better = is_simpler(choices, &before);
        istle_free(before.items);
    } while (is_better && !search.is_over);
    istle_free(search.seen);
}
