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

/* --- check-source (ADR-048) --- */

/* A finding of check-source, kept until its context is gone. */
struct kept_finding {
    istle_finding kind;
    char *message;
};

struct kept_findings {
    struct kept_finding *items;
    size_t count;
};

static void keep(istle_context *context, istle_finding finding, const char *message, void *data) {
    (void)context;
    struct kept_findings *findings = data;
    size_t length = strlen(message);
    char *copy = istle_allocate(length + 1);
    memcpy(copy, message, length + 1);
    findings->items =
        istle_reallocate(findings->items, (findings->count + 1) * sizeof *findings->items);
    findings->items[findings->count++] = (struct kept_finding){finding, copy};
}

/* Reads digits at the text, up to a limit that no place reaches. Returns NULL without any. */
static const char *read_number(const char *text, int64_t *number) {
    *number = 0;
    const char *start = text;
    while (*text >= '0' && *text <= '9' && text - start < 12) {
        *number = *number * 10 + (*text - '0');
        text++;
    }
    return text == start ? NULL : text;
}

/*
 * The place at the start of the first line of a message, written "source:line:column: ". Returns
 * false when it has none.
 */
static bool find_place(const char *message, size_t *source_length, int64_t *line, int64_t *column,
                       const char **text) {
    for (const char *colon = strchr(message, ':'); colon != NULL && colon[0] != '\n';
         colon = strpbrk(colon + 1, ":\n")) {
        if (colon[0] != ':') {
            break;
        }
        const char *after = read_number(colon + 1, line);
        if (after == NULL || after[0] != ':') {
            continue;
        }
        after = read_number(after + 1, column);
        if (after == NULL || after[0] != ':' || after[1] != ' ') {
            continue;
        }
        *source_length = (size_t)(colon - message);
        *text = after + 2;
        return true;
    }
    return false;
}

/* A string with the bytes, where each byte that is not ASCII becomes ? if they are not UTF-8. */
static istle_value text_value(istle_context *context, const char *bytes, size_t length) {
    istle_value result;
    if (istle_string(context, bytes, length, &result) == ISTLE_OK) {
        return result;
    }
    char *copy = istle_allocate(length + 1);
    for (size_t i = 0; i < length; i++) {
        copy[i] = (unsigned char)bytes[i] < 0x80 ? bytes[i] : '?';
    }
    istle_string(context, copy, length, &result);
    istle_free(copy);
    return result;
}

static istle_value keyword_value(istle_context *context, const char *name) {
    istle_value result;
    istle_keyword(context, name, &result);
    return result;
}

static istle_value finding_value(istle_context *context, const struct kept_finding *finding) {
    size_t source_length;
    int64_t line;
    int64_t column;
    const char *text;
    istle_value pairs[10] = {
        keyword_value(context, "kind"),
        keyword_value(context, finding->kind == ISTLE_NOT_CHECKED ? "not-checked" : "problem"),
        keyword_value(context, "message"),
        text_value(context, finding->message, strlen(finding->message)),
        keyword_value(context, "source"),
        istle_nil(context),
        keyword_value(context, "line"),
        istle_nil(context),
        keyword_value(context, "column"),
        istle_nil(context),
    };
    if (find_place(finding->message, &source_length, &line, &column, &text)) {
        pairs[3] = text_value(context, text, strlen(text));
        pairs[5] = text_value(context, finding->message, source_length);
        pairs[7] = istle_integer(context, line);
        pairs[9] = istle_integer(context, column);
    }
    return istle_table(context, 5, pairs);
}

/*
 * Checks a source as istle check checks a file with its name, in a context of its own, and keeps
 * what it finds. Gives false, with the message, when the context cannot be made.
 */
static bool check_in_own_context(const char *name, const char *source, size_t length,
                                 struct kept_findings *findings, char **fault_message) {
    istle_status status;
    istle_context *context =
        cli_create_context(is_test_file(name) ? cli_tests_init : program_init, &status);
    if (context == NULL) {
        *fault_message = NULL;
        return false;
    }
    if (status != ISTLE_OK) {
        const char *message = istle_fault_message(context);
        size_t size = strlen(message) + 1;
        *fault_message = istle_allocate(size);
        memcpy(*fault_message, message, size);
        istle_context_destroy(context);
        return false;
    }
    istle_check(context, name, source, length, keep, findings);
    istle_context_destroy(context);
    return true;
}

/* (check-source name source): what istle check finds in the source, as a vector of tables. */
static istle_status check_source(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    const char *name_bytes;
    size_t name_length;
    const char *source;
    size_t length;
    if (count != 2 || istle_type_of(arguments[0]) != ISTLE_STRING ||
        istle_get_string(context, arguments[0], &name_bytes, &name_length) != ISTLE_OK ||
        memchr(name_bytes, '\0', name_length) != NULL) {
        return istle_fault(context, "check-source: expected a name and a source");
    }
    istle_type type = istle_type_of(arguments[1]);
    if ((type != ISTLE_STRING ||
         istle_get_string(context, arguments[1], &source, &length) != ISTLE_OK) &&
        (type != ISTLE_BUFFER ||
         istle_get_buffer(context, arguments[1], &source, &length) != ISTLE_OK)) {
        return istle_fault(context, "check-source: the source must be a string or a buffer");
    }
    char *name = istle_allocate(name_length + 1);
    memcpy(name, name_bytes, name_length);
    name[name_length] = '\0';
    struct kept_findings findings = {NULL, 0};
    char *fault_message;
    bool checked = check_in_own_context(name, source, length, &findings, &fault_message);
    istle_free(name);
    if (!checked) {
        istle_status status =
            istle_fault(context, fault_message != NULL ? fault_message
                                                       : "check-source: cannot create a context");
        istle_free(fault_message);
        return status;
    }
    istle_value *values = istle_allocate((findings.count + 1) * sizeof *values);
    for (size_t i = 0; i < findings.count; i++) {
        values[i] = finding_value(context, &findings.items[i]);
        istle_free(findings.items[i].message);
    }
    *result = istle_vector(context, findings.count, values);
    istle_free(values);
    istle_free(findings.items);
    return ISTLE_OK;
}

istle_status cli_check_source_init(istle_context *context) {
    return istle_function_register(context, "check-source", check_source);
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
