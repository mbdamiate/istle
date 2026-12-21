#include "cli.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * istle check (ADR-047). Each file is checked in a context of its own, with the names that it would
 * have when it runs: those of a program, or those of istle test for a file that ends in -test.ist.
 */

struct counts {
    size_t problems;
    size_t not_checked;
};

static void report(istle_context *context, istle_finding finding, const char *message, void *data) {
    (void)context;
    struct counts *counts = data;
    if (finding == ISTLE_NOT_CHECKED) {
        counts->not_checked++;
    } else {
        counts->problems++;
    }
    printf("%s\n", message);
}

/* The names of a program, with no arguments, as nothing runs. */
static istle_status program_init(istle_context *context) {
    if (cli_command_line_init(context) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_global_define(context, "program-arguments", istle_vector(context, 0, NULL));
}

static bool is_test_file(const char *path) {
    static const char ending[] = "-test.ist";
    size_t length = strlen(path);
    return length >= sizeof ending - 1 && strcmp(path + length - (sizeof ending - 1), ending) == 0;
}

static void check_file(const char *path, struct counts *counts) {
    size_t length;
    char *source = cli_read_file(path, &length);
    if (source == NULL) {
        printf("cannot read %s: %s\n", path, strerror(errno));
        counts->problems++;
        return;
    }
    istle_status status;
    istle_context *context =
        cli_create_context(is_test_file(path) ? cli_tests_init : program_init, &status);
    if (context == NULL) {
        counts->problems++;
    } else if (status != ISTLE_OK) {
        printf("%s\n", istle_fault_message(context));
        counts->problems++;
    } else {
        istle_check(context, path, source, length, report, counts);
    }
    istle_context_destroy(context);
    free(source);
}

int cli_run_check(size_t count, char **paths) {
    struct counts counts = {0};
    for (size_t i = 0; i < count; i++) {
        check_file(paths[i], &counts);
    }
    printf("%zu file%s, %zu problem%s", count, count == 1 ? "" : "s", counts.problems,
           counts.problems == 1 ? "" : "s");
    if (counts.not_checked > 0) {
        printf(", %zu form%s not checked", counts.not_checked, counts.not_checked == 1 ? "" : "s");
    }
    printf("\n");
    return counts.problems == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
