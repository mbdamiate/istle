#include "cli.h"
#include "layout.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* istle format (ADR-053), which writes files in the layout of layout.c, and format-source. */

struct counts {
    size_t changed;
    size_t problems;
};

static bool write_file(const char *path, const char *bytes, size_t length) {
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        return false;
    }
    bool written = fwrite(bytes, 1, length, file) == length;
    int error = errno; /* fclose may change it */
    if (fclose(file) != 0) {
        return false;
    }
    errno = error;
    return written;
}

static void format_file(const char *path, bool only_check, struct counts *counts) {
    size_t length;
    char *source = cli_read_file(path, &length);
    if (source == NULL) {
        printf("cannot read %s: %s\n", path, strerror(errno));
        counts->problems++;
        return;
    }
    size_t result_length;
    struct layout_problem problem;
    char *result = cli_layout(source, length, &result_length, &problem);
    if (result == NULL) {
        printf("%s:%zu:%zu: %s\n", path, problem.line, problem.column, problem.message);
        counts->problems++;
    } else if (result_length != length || memcmp(result, source, length) != 0) {
        if (only_check || write_file(path, result, result_length)) {
            printf("%s\n", path);
            counts->changed++;
        } else {
            printf("cannot write %s: %s\n", path, strerror(errno));
            counts->problems++;
        }
    }
    istle_free(result);
    free(source);
}

int cli_run_format(bool only_check, size_t count, char **paths) {
    struct counts counts = {0};
    for (size_t i = 0; i < count; i++) {
        format_file(paths[i], only_check, &counts);
    }
    printf("%zu file%s, %zu %s", count, count == 1 ? "" : "s", counts.changed,
           only_check ? "to format" : "formatted");
    if (counts.problems > 0) {
        printf(", %zu problem%s", counts.problems, counts.problems == 1 ? "" : "s");
    }
    printf("\n");
    bool failed = counts.problems > 0 || (only_check && counts.changed > 0);
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

/* The error of format-source, with the place in its details. */
static istle_status source_error(istle_context *context, const struct layout_problem *problem,
                                 istle_value *result) {
    istle_value pairs[4] = {NULL, istle_integer(context, (int64_t)problem->line), NULL,
                            istle_integer(context, (int64_t)problem->column)};
    if (istle_keyword(context, "line", &pairs[0]) != ISTLE_OK ||
        istle_keyword(context, "column", &pairs[2]) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_error(context, "invalid-source", problem->message, istle_table(context, 2, pairs),
                       result);
}

/* (format-source source): the source as istle format would write it, as a string. */
static istle_status format_source(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    const char *source;
    size_t length;
    istle_type type = count == 1 ? istle_type_of(arguments[0]) : ISTLE_NIL;
    if ((type != ISTLE_STRING ||
         istle_get_string(context, arguments[0], &source, &length) != ISTLE_OK) &&
        (type != ISTLE_BUFFER ||
         istle_get_buffer(context, arguments[0], &source, &length) != ISTLE_OK)) {
        return istle_fault(context, "format-source: expected a source, a string or a buffer");
    }
    size_t result_length;
    struct layout_problem problem;
    char *formatted = cli_layout(source, length, &result_length, &problem);
    if (formatted == NULL) {
        return source_error(context, &problem, result);
    }
    istle_status status = istle_string(context, formatted, result_length, result);
    istle_free(formatted);
    return status;
}

istle_status cli_format_source_init(istle_context *context) {
    if (istle_function_register(context, "format-source", format_source) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_documentation_set(
        context, "format-source",
        "`(format-source source)`: a source as `istle format` would write it, as a string, or an "
        "error of the kind `:invalid-source` when its lists, vectors and strings do not match.");
}
