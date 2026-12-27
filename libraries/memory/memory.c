#include "istle.h"

#include <string.h>

/* The memory library: what a program keeps in memory (ADR-088). */

/* A table of these keys, whose values are in the same order. */
static istle_status make_table(istle_context *context, size_t count, const char *const *keys,
                               const istle_value *values, istle_value *result) {
    istle_value pairs[2 * ISTLE_LIVING_COUNT];
    for (size_t i = 0; i < count; i++) {
        if (istle_keyword(context, keys[i], &pairs[2 * i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        pairs[2 * i + 1] = values[i];
    }
    *result = istle_table(context, count, pairs);
    return ISTLE_OK;
}

static istle_value number(istle_context *context, uint64_t value) {
    return istle_integer(context, (int64_t)value);
}

static istle_status statistics(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    (void)count;
    (void)arguments;
    static const char *const keys[] = {"in-use", "living", "pools"};
    static const char *const pool_keys[] = {"objects", "bytes"};
    istle_memory_statistics read;
    istle_memory_read(context, &read); /* before making the answer, which it would count */
    const char *names[ISTLE_LIVING_COUNT];
    istle_value living[ISTLE_LIVING_COUNT];
    for (size_t i = 0; i < ISTLE_LIVING_COUNT; i++) {
        names[i] = istle_living_name(i);
        living[i] = number(context, read.living[i]);
    }
    const istle_value pools[] = {number(context, read.pool_objects),
                                 number(context, read.pool_bytes)};
    istle_value values[3] = {number(context, read.in_use)};
    if (make_table(context, ISTLE_LIVING_COUNT, names, living, &values[1]) != ISTLE_OK ||
        make_table(context, 2, pool_keys, pools, &values[2]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return make_table(context, 3, keys, values, result);
}

static istle_status describe(istle_context *context, const istle_cell_place *place,
                             istle_value *result) {
    static const char *const keys[] = {"source", "line", "count", "bytes"};
    istle_value values[] = {istle_nil(context), istle_nil(context), number(context, place->count),
                            number(context, place->bytes)};
    if (place->source != NULL) {
        values[1] = istle_integer(context, place->line);
        if (istle_string(context, place->source, strlen(place->source), &values[0]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return make_table(context, 4, keys, values, result);
}

static istle_status cells(istle_context *context, size_t count, const istle_value *arguments,
                          istle_value *result) {
    (void)count;
    (void)arguments;
    istle_cell_place *places;
    size_t place_count;
    if (istle_cells_measure(context, true, &places, &place_count) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_value *tables = istle_allocate(place_count * sizeof *tables);
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < place_count && status == ISTLE_OK; i++) {
        status = describe(context, &places[i], &tables[i]);
    }
    if (status == ISTLE_OK) {
        *result = istle_vector(context, place_count, tables);
    }
    istle_free(tables);
    istle_free(places);
    return status;
}

istle_init istle_memory_init;

istle_status istle_memory_init(istle_context *context) {
    static const istle_definition functions[] = {
        {"statistics",
         statistics,
         {0, 0, "memory/statistics: expected no arguments"},
         "`(memory/statistics)`: a table with the bytes `:in-use`, how many objects of each type "
         "are `:living`, and the `:objects` and `:bytes` that the `:pools` keep for later."},
        {"cells",
         cells,
         {0, 0, "memory/cells: expected no arguments"},
         "`(memory/cells)`: a vector with a table for each line that made cells which still exist, "
         "those that keep the most first: its `:source` and `:line`, the `:count` of cells, and "
         "the `:bytes` of them and of what they keep."},
    };
    if (istle_library_declare(context, "memory") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_functions_register(context, sizeof functions / sizeof functions[0], functions);
}
