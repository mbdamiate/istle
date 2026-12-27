#include "internal.h"
#include "test.h"

#include <string.h>

/* Covers core/statistics.c (ADR-088). What programs see of it is in tests/lang/memory.ist. */

static bool runs(istle_context *context, const char *source) {
    bool succeeded = istle_evaluate(context, "t", source, strlen(source), NULL) == ISTLE_OK;
    if (!succeeded) {
        fprintf(stderr, "%s\n", istle_fault_message(context));
    }
    return succeeded;
}

static uint64_t living(const istle_context *context, const char *name) {
    istle_memory_statistics statistics;
    istle_memory_read(context, &statistics);
    for (size_t i = 0; i < ISTLE_LIVING_COUNT; i++) {
        if (strcmp(istle_living_name(i), name) == 0) {
            return statistics.living[i];
        }
    }
    CHECK(false);
    return 0;
}

/* What the cells of a line keep, themselves included. */
static istle_cell_place measure(istle_context *context, uint32_t line) {
    istle_cell_place *places;
    size_t count;
    istle_cell_place found = {0};
    CHECK(istle_cells_measure(context, false, &places, &count) == ISTLE_OK);
    for (size_t i = 0; i < count; i++) {
        CHECK(i == 0 || places[i - 1].bytes >= places[i].bytes);
        if (places[i].source != NULL && strcmp(places[i].source, "t") == 0 &&
            places[i].line == line) {
            CHECK(found.count == 0); /* a line is there once */
            found = places[i];
        }
    }
    istle_free(places);
    return found;
}

/* Every way in which an object is made or freed has to count it: destroying a context checks it. */
static void test_living(void) {
    static const char *const names[] = {"vector", "table",   "list",  "function",
                                        "cell",   "channel", "string"};
    istle_context *context = istle_context_create(NULL);
    CHECK(runs(context, "(define kept nil)"));
    uint64_t before[sizeof names / sizeof names[0]];
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        before[i] = living(context, names[i]);
    }
    CHECK(runs(context, "(define kept (loop (i 0 made []) (if (= i 100) made (again (+ i 1)"
                        "  (append made [(table i i) (list i) (function () made) (cell i)"
                        "    (channel) (string \"a\" \"b\")])))))"));
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        CHECK(living(context, names[i]) >= before[i] + 100);
    }
    CHECK(living(context, "cell") == before[4] + 100);
    CHECK(living(context, "resource") == 0);
    CHECK(runs(context, "(define kept nil)"));
    CHECK(living(context, "cell") == before[4]);
    CHECK(living(context, "table") == before[1]);
    CHECK(living(context, "vector") == before[0]);
    uint64_t fibers = living(context, "fiber");
    CHECK(runs(context, "(define started (start (function () 1)))"));
    CHECK(living(context, "fiber") == fibers + 1);
    CHECK(runs(context, "(wait started) (define started nil)"));
    CHECK(living(context, "fiber") == fibers);
    istle_context_destroy(context);
}

/* Taking keys out moves pairs up from nodes that go away, which also have to be counted. */
static void test_tables(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(runs(context,
               "(define fill (function (t i) (if (= i 3000) t (fill (put t i i) (+ i 1)))))"
               "(define empty (function (t i) (if (= i 3000) t (empty (remove t i)"
               "  (+ i 1)))))"
               "(define left (empty (fill (table) 0) 0))"));
    CHECK(context->living[OBJECT_TABLE_NODE] <= 1);
    istle_context_destroy(context);
}

static void test_pools(void) {
    istle_context *context = istle_context_create(NULL);
    istle_memory_statistics before;
    istle_memory_statistics after;
    CHECK(runs(context, "(define kept (loop (i 0 made []) (if (= i 5000) made"
                        "  (again (+ i 1) (append made [i])))))"));
    istle_memory_read(context, &before);
    CHECK(runs(context, "(define kept nil)"));
    istle_memory_read(context, &after);
    CHECK(after.in_use < before.in_use);
    CHECK(after.pool_objects >= before.pool_objects + 10000);
    CHECK(after.pool_bytes >= after.pool_objects * CORE_POOL_STEP);
    istle_context_destroy(context);
}

static void test_cells(void) {
    istle_context *context = istle_context_create(NULL);
    istle_cell_place *places = NULL;
    size_t count = 1;
    CHECK(istle_cells_measure(context, true, &places, &count) == ISTLE_OK && count == 0);
    istle_free(places);
    CHECK(runs(context, "(define make (function (value)\n"
                        "  (cell value)))\n"
                        "(define first-one (make 1)) (define second-one (make 2))\n"
                        "(define text \"a text that is shared by several cells\")\n"
                        "(define once (cell text))\n"
                        "(define twice (cell (append (append [] text) text)))\n"
                        "(define alone (cell (append [] nil)))\n"
                        "(define circle (cell nil))\n"
                        "(set-cell circle once)"));
    istle_cell_place made = measure(context, 2);
    CHECK(made.count == 2 && made.bytes == 2 * sizeof(struct cell)); /* the place of the call */
    uint64_t text = measure(context, 5).bytes - sizeof(struct cell);
    CHECK(text > strlen("a text that is shared by several cells"));
    /* Room for up to four elements is the same, so only the text, counted once, is the difference.
     */
    CHECK(measure(context, 6).bytes == measure(context, 7).bytes + text);
    /* Another cell is not of the one that holds it, nor is a cell of itself. */
    CHECK(measure(context, 8).bytes == sizeof(struct cell));
    CHECK(runs(context, "(set-cell circle circle)"));
    CHECK(measure(context, 8).bytes == sizeof(struct cell));
    istle_context_destroy(context);
}

/* What a function keeps is of the cell, but not its code, nor the functions of the program. */
static void test_functions(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(runs(context, "(define fill (function (n) (loop (i 0 made []) (if (= i n) made"
                        "  (again (+ i 1) (append made i))))))\n"
                        "(define small (cell (let (kept (fill 1)) (function () kept))))\n"
                        "(define large (cell (let (kept (fill 1000)) (function () kept))))"));
    uint64_t small = measure(context, 2).bytes;
    uint64_t large = measure(context, 3).bytes;
    CHECK(small < 1024);
    CHECK(large > small + 1000 * sizeof(struct value));
    istle_context_destroy(context);
}

/* Buffers that share a storage share its cost too. */
static void test_buffers(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(runs(context, "(define none (cell (buffer)))\n(define some (cell (buffer \"abc\")))"));
    CHECK(measure(context, 1).count == 1 && measure(context, 2).bytes >= measure(context, 1).bytes);
    istle_context_destroy(context);
}

static void test_limits(void) {
    istle_context *context = istle_context_create(NULL);
    istle_cell_place *places;
    size_t count;
    istle_limit limit;
    CHECK(runs(context, "(define kept (cell (loop (i 0 made nil) (if (= i 200000) made"
                        "  (again (+ i 1) [made])))))"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 1000) == ISTLE_OK);
    CHECK(istle_cells_measure(context, true, &places, &count) == ISTLE_FAULT);
    CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_STEPS);
    /* A report after the fault goes on, and leaves the message. */
    CHECK(istle_cells_measure(context, false, &places, &count) == ISTLE_OK);
    CHECK(count == 1 && places[0].bytes > 200000 * sizeof(struct vector));
    istle_free(places);
    CHECK(strstr(istle_fault_message(context), "the limit of steps was reached") != NULL);
    istle_context_destroy(context);
}

/* A cell that code without a name makes, as that of a library, has no line. */
static void test_no_line(void) {
    istle_context *context = istle_context_create(NULL);
    static const char source[] = "(define kept (cell 1))";
    istle_cell_place *places;
    size_t count;
    CHECK(istle_evaluate(context, NULL, source, sizeof source - 1, NULL) == ISTLE_OK);
    CHECK(istle_cells_measure(context, true, &places, &count) == ISTLE_OK);
    CHECK(count == 1 && places[0].source == NULL && places[0].count == 1);
    istle_free(places);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_living);
    RUN(test_tables);
    RUN(test_pools);
    RUN(test_cells);
    RUN(test_functions);
    RUN(test_buffers);
    RUN(test_limits);
    RUN(test_no_line);
    return test_report("statistics");
}
