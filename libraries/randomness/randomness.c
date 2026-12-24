#define _DEFAULT_SOURCE /* glibc hides getentropy from -std=c11 */

#include "istle.h"

#include <sys/random.h>
#include <unistd.h>

/*
 * The randomness library: integers, floats and bytes that nobody can predict, which come straight
 * from the operating system and are good enough for passwords and keys (ADR-021). Each function
 * also takes a generator as its last argument, whose values repeat from a seed (ADR-036).
 */

enum { LARGEST_REQUEST = 256 }; /* that getentropy accepts */

/* Without random bytes there is nothing that a program could do, so it is a fault (ADR-021). */
static istle_status fill_random(istle_context *context, void *bytes, size_t length) {
    for (size_t done = 0; done < length;) {
        size_t part = length - done < LARGEST_REQUEST ? length - done : LARGEST_REQUEST;
        if (getentropy((char *)bytes + done, part) != 0) {
            return istle_fault(context, "the operating system gave no random bytes");
        }
        done += part;
    }
    return ISTLE_OK;
}

/* --- Generators --- */

/* xoshiro256**, whose state SplitMix64 fills from the seed. The sequence must never change. */
struct generator {
    uint64_t state[4];
};

static const istle_resource_type generator_type = {.name = "random-generator",
                                                   .release = istle_free};

static uint64_t split_mix(uint64_t *state) {
    uint64_t number = (*state += 0x9e3779b97f4a7c15u);
    number = (number ^ (number >> 30)) * 0xbf58476d1ce4e5b9u;
    number = (number ^ (number >> 27)) * 0x94d049bb133111ebu;
    return number ^ (number >> 31);
}

static uint64_t rotate_left(uint64_t number, int count) {
    return (number << count) | (number >> (64 - count));
}

static uint64_t next_number(struct generator *generator) {
    uint64_t *state = generator->state;
    uint64_t result = rotate_left(state[1] * 5, 7) * 9;
    uint64_t shifted = state[1] << 17;
    state[2] ^= state[0];
    state[3] ^= state[1];
    state[1] ^= state[2];
    state[0] ^= state[3];
    state[2] ^= shifted;
    state[3] = rotate_left(state[3], 45);
    return result;
}

static istle_status random_generator(istle_context *context, size_t count,
                                     const istle_value *arguments, istle_value *result) {
    (void)count;
    int64_t seed;
    if (istle_type_of(arguments[0]) != ISTLE_INTEGER) {
        return istle_fault(context, "randomness/generator: expected an integer, the seed");
    }
    if (istle_get_integer(context, arguments[0], &seed) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct generator *generator = istle_allocate(sizeof *generator);
    uint64_t state = (uint64_t)seed;
    for (size_t i = 0; i < 4; i++) {
        generator->state[i] = split_mix(&state);
    }
    *result = istle_resource(context, &generator_type, generator);
    return ISTLE_OK;
}

/*
 * Finds the generator, if the function received one after the arguments it always takes, and
 * faults with how to call it if it received anything else.
 */
static istle_status find_generator(istle_context *context, size_t count, size_t fixed,
                                   const istle_value *arguments, const char *usage,
                                   struct generator **generator) {
    void *data = NULL;
    if (count == fixed + 1 && istle_type_of(arguments[fixed]) == ISTLE_RESOURCE &&
        istle_get_resource(context, arguments[fixed], &generator_type, &data) != ISTLE_OK) {
        data = NULL;
    }
    if (count != fixed && data == NULL) {
        return istle_fault(context, usage);
    }
    *generator = data;
    return ISTLE_OK;
}

/* Bytes from the generator, or from the operating system without one. */
static istle_status fill(istle_context *context, struct generator *generator, void *bytes,
                         size_t length) {
    if (generator == NULL) {
        return fill_random(context, bytes, length);
    }
    unsigned char *target = bytes;
    for (size_t done = 0; done < length;) {
        uint64_t number = next_number(generator);
        for (size_t i = 0; i < 8 && done < length; i++, done++) {
            target[done] = (unsigned char)(number >> (8 * i)); /* little-endian, everywhere */
        }
    }
    return ISTLE_OK;
}

static istle_status random_number(istle_context *context, struct generator *generator,
                                  uint64_t *number) {
    if (generator != NULL) {
        *number = next_number(generator);
        return ISTLE_OK;
    }
    return fill_random(context, number, sizeof *number);
}

/* A number from 0 up to the choices, without them, each as likely as the others. */
static istle_status choose(istle_context *context, struct generator *generator, uint64_t choices,
                           uint64_t *result) {
    /* 2^64 modulo the choices. Leaving out as many numbers makes every choice as likely. */
    uint64_t excess = (0 - choices) % choices;
    uint64_t number;
    do {
        if (random_number(context, generator, &number) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    } while (number < excess);
    *result = number % choices;
    return ISTLE_OK;
}

/* --- Functions --- */

static istle_status random_integer(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    static const char usage[] =
        "randomness/integer: expected two integers, the start and the end, and maybe a generator";
    struct generator *generator = NULL;
    if (istle_type_of(arguments[0]) != ISTLE_INTEGER ||
        istle_type_of(arguments[1]) != ISTLE_INTEGER) {
        return istle_fault(context, usage);
    }
    if (find_generator(context, count, 2, arguments, usage, &generator) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int64_t start;
    int64_t end;
    if (istle_get_integer(context, arguments[0], &start) != ISTLE_OK ||
        istle_get_integer(context, arguments[1], &end) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (end <= start) {
        return istle_fault(context, "randomness/integer: expected an end after the start");
    }
    uint64_t chosen;
    if (choose(context, generator, (uint64_t)end - (uint64_t)start, &chosen) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = istle_integer(context, (int64_t)((uint64_t)start + chosen));
    return ISTLE_OK;
}

static istle_status random_float(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    struct generator *generator = NULL;
    uint64_t bits;
    if (find_generator(context, count, 0, arguments,
                       "randomness/float: expected no arguments, or a generator",
                       &generator) != ISTLE_OK ||
        random_number(context, generator, &bits) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_float(context, (double)(bits >> 11) * 0x1p-53, result); /* 53 bits fit exactly */
}

static istle_status random_buffer(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    static const char usage[] =
        "randomness/buffer: expected the number of bytes, zero or more, and maybe a generator";
    struct generator *generator = NULL;
    int64_t length = -1;
    if (istle_type_of(arguments[0]) != ISTLE_INTEGER) {
        return istle_fault(context, usage);
    }
    if (find_generator(context, count, 1, arguments, usage, &generator) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_get_integer(context, arguments[0], &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (length < 0) {
        return istle_fault(context, usage);
    }
    if (istle_limit_spend(context, 0, (size_t)length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    char *bytes = istle_allocate((size_t)length + 1); /* never of size zero */
    istle_status status = fill(context, generator, bytes, (size_t)length);
    if (status == ISTLE_OK) {
        *result = istle_buffer(context, bytes, (size_t)length);
    }
    istle_free(bytes);
    return status;
}

/*
 * Receives the sequence and a list with the generator, if any, and gives a vector with the
 * elements in a random order, by Fisher-Yates. randomness.ist gives a list back for a list.
 */
static istle_status shuffle_elements(istle_context *context, size_t count,
                                     const istle_value *arguments, istle_value *result) {
    (void)count;
    static const char usage[] =
        "randomness/shuffle: expected a list or a vector, and maybe a generator";
    size_t option_count = 0;
    istle_value *options = NULL;
    struct generator *generator = NULL;
    if (istle_get_elements(context, arguments[1], &option_count, &options) != ISTLE_OK) {
        return istle_fault(context, usage);
    }
    istle_status status = find_generator(context, option_count, 0, options, usage, &generator);
    istle_free(options);
    istle_type type = istle_type_of(arguments[0]);
    if (status != ISTLE_OK || (type != ISTLE_LIST && type != ISTLE_VECTOR)) {
        return istle_fault(context, usage);
    }
    size_t element_count = 0;
    istle_value *elements = NULL;
    if (istle_get_elements(context, arguments[0], &element_count, &elements) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = element_count; i > 1 && status == ISTLE_OK; i--) {
        uint64_t chosen;
        status = choose(context, generator, i, &chosen);
        if (status == ISTLE_OK) {
            istle_value element = elements[i - 1];
            elements[i - 1] = elements[chosen];
            elements[chosen] = element;
        }
    }
    if (status == ISTLE_OK) {
        *result = istle_vector(context, element_count, elements);
    }
    istle_free(elements);
    return status;
}

static const unsigned char source[] = {
#include "randomness_source.inc"
};

istle_init istle_randomness_init;

/*
 * The source receives shuffle-elements under the name shuffle, and gives the shuffle that programs
 * use, which takes its place. It has no name, so that faults point to the program.
 */
istle_status istle_randomness_init(istle_context *context) {
    static const istle_definition functions[] = {
        {"integer",
         random_integer,
         {2, 3,
          "randomness/integer: expected two integers, the start and the end, and maybe a "
          "generator"},
         "`(randomness/integer start end generator)`: a random integer from the start up to the "
         "end, without the end. The generator is optional."},
        {"float",
         random_float,
         {0, 1, "randomness/float: expected no arguments, or a generator"},
         "`(randomness/float generator)`: a random float from 0 up to 1, "
         "without 1. The generator is optional."},
        {"buffer",
         random_buffer,
         {1, 2,
          "randomness/buffer: expected the number of bytes, zero or more, and maybe a generator"},
         "`(randomness/buffer count generator)`: a buffer with as many random "
         "bytes as the count. The generator is optional."},
        {"generator",
         random_generator,
         {1, 1, "randomness/generator: expected an integer, the seed"},
         "`(randomness/generator seed)`: a generator whose values repeat for "
         "the same seed, an integer."},
        {"shuffle",
         shuffle_elements,
         {2, 2, "randomness/shuffle: expected a list or a vector, and maybe a generator"},
         NULL},
    };
    istle_value shuffle;
    if (istle_library_declare(context, "randomness") != ISTLE_OK ||
        istle_functions_register(context, sizeof functions / sizeof functions[0], functions) !=
            ISTLE_OK ||
        istle_evaluate(context, NULL, (const char *)source, sizeof source, &shuffle) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_global_define(context, "shuffle", shuffle) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_documentation_set(context, "shuffle",
                                   "The elements of a sequence in a random order. The generator, "
                                   "from `randomness/generator`, is optional.");
}
