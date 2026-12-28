#include "cli.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * istle check (ADR-047) and istle lint (ADR-054). Each file is checked in a context of its own,
 * with the names that it would have when it runs: those of a program, or those of istle test for a
 * file that ends in -test.ist or starts with test- (ADR-063).
 */

/* istle_check or istle_lint. */
typedef istle_status check_function(istle_context *context, const char *name, const char *source,
                                    size_t length, istle_check_report *report, void *data);

struct counts {
    size_t problems;
    size_t not_checked;
    size_t warnings;
};

static void report(istle_context *context, istle_finding finding, const char *message, void *data) {
    (void)context;
    struct counts *counts = data;
    if (finding == ISTLE_NOT_CHECKED) {
        counts->not_checked++;
    } else if (finding == ISTLE_WARNING) {
        counts->warnings++;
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
    return cli_arguments_define(context, 0, NULL);
}

/* A project file has no code, so any check of it is of what it says (ADR-090). */
static check_function *check_for(const char *path, check_function *check) {
    return cli_is_project_file(path) ? cli_check_project : check;
}

static void check_file(const char *path, check_function *check, struct counts *counts) {
    size_t length;
    char *source = cli_read_file(path, &length);
    if (source == NULL) {
        printf("cannot read %s: %s\n", path, strerror(errno));
        counts->problems++;
        return;
    }
    istle_status status;
    istle_context *context =
        cli_create_context(cli_has_test_names(path) ? cli_tests_init : program_init, &status);
    if (context == NULL) {
        counts->problems++;
    } else if (status != ISTLE_OK) {
        printf("%s\n", istle_fault_message(context));
        counts->problems++;
    } else {
        check_for(path, check)(context, path, source, length, report, counts);
    }
    istle_context_destroy(context);
    free(source);
}

/* --- check-source (ADR-048) and lint-source (ADR-054) --- */

/* A finding of either, kept until its context is gone. */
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

static const char *finding_name(istle_finding kind) {
    switch (kind) {
    case ISTLE_NOT_CHECKED:
        return "not-checked";
    case ISTLE_WARNING:
        return "warning";
    case ISTLE_PROBLEM:
        break;
    }
    return "problem";
}

static istle_value finding_value(istle_context *context, const struct kept_finding *finding) {
    size_t source_length;
    int64_t line;
    int64_t column;
    const char *text;
    istle_value pairs[10] = {
        keyword_value(context, "kind"),
        keyword_value(context, finding_name(finding->kind)),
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
 * Checks a source as a command checks a file with its name, in a context of its own, and keeps what
 * it finds. Gives false, with the message, when the context cannot be made.
 */
static bool check_in_own_context(check_function *check, const char *name, const char *source,
                                 size_t length, struct kept_findings *findings,
                                 char **fault_message) {
    istle_status status;
    istle_context *context =
        cli_create_context(cli_has_test_names(name) ? cli_tests_init : program_init, &status);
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
    check_for(name, check)(context, name, source, length, keep, findings);
    istle_context_destroy(context);
    return true;
}

/* Faults with a message that starts with the name of the function in Istle. */
static istle_status fault_in(istle_context *context, const char *function, const char *problem) {
    char message[128];
    snprintf(message, sizeof message, "%s: %s", function, problem);
    return istle_fault(context, message);
}

/* What a check finds in a source, as a vector of tables, for the function with this name. */
static istle_status find_in_source(istle_context *context, const char *function,
                                   check_function *check, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    const char *name_bytes;
    size_t name_length;
    const char *source;
    size_t length;
    if (count != 2 || istle_type_of(arguments[0]) != ISTLE_STRING ||
        istle_get_string(context, arguments[0], &name_bytes, &name_length) != ISTLE_OK ||
        memchr(name_bytes, '\0', name_length) != NULL) {
        return fault_in(context, function, "expected a name and a source");
    }
    istle_type type = istle_type_of(arguments[1]);
    if ((type != ISTLE_STRING ||
         istle_get_string(context, arguments[1], &source, &length) != ISTLE_OK) &&
        (type != ISTLE_BUFFER ||
         istle_get_buffer(context, arguments[1], &source, &length) != ISTLE_OK)) {
        return fault_in(context, function, "the source must be a string or a buffer");
    }
    char *name = istle_allocate(name_length + 1);
    memcpy(name, name_bytes, name_length);
    name[name_length] = '\0';
    struct kept_findings findings = {NULL, 0};
    char *fault_message;
    bool checked = check_in_own_context(check, name, source, length, &findings, &fault_message);
    istle_free(name);
    if (!checked) {
        istle_status status = fault_message != NULL
                                  ? istle_fault(context, fault_message)
                                  : fault_in(context, function, "cannot create a context");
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

/* (check-source name source): what istle check finds in the source. */
static istle_status check_source(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    return find_in_source(context, "check-source", istle_check, count, arguments, result);
}

/* (lint-source name source): what istle lint finds in the source. */
static istle_status lint_source(istle_context *context, size_t count, const istle_value *arguments,
                                istle_value *result) {
    return find_in_source(context, "lint-source", istle_lint, count, arguments, result);
}

/* --- names-in-source (ADR-049) --- */

/* A name of names-in-source, kept until its context is gone. */
struct kept_name {
    istle_name name; /* whose strings are copies */
};

struct kept_names {
    struct kept_name *items;
    size_t count;
    size_t capacity;
};

static char *copy_or_null(const char *text) {
    if (text == NULL) {
        return NULL;
    }
    size_t size = strlen(text) + 1;
    char *copy = istle_allocate(size);
    memcpy(copy, text, size);
    return copy;
}

static void keep_name(istle_context *context, const istle_name *name, void *data) {
    (void)context;
    struct kept_names *names = data;
    if (names->count == names->capacity) {
        names->capacity = names->capacity == 0 ? 64 : names->capacity * 2;
        names->items = istle_reallocate(names->items, names->capacity * sizeof *names->items);
    }
    istle_name copy = *name;
    copy.name = copy_or_null(name->name);
    copy.source = copy_or_null(name->source);
    copy.parameters = copy_or_null(name->parameters);
    copy.documentation = copy_or_null(name->documentation);
    names->items[names->count++] = (struct kept_name){copy};
}

static void free_names(struct kept_names *names) {
    for (size_t i = 0; i < names->count; i++) {
        istle_free((char *)names->items[i].name.name);
        istle_free((char *)names->items[i].name.source);
        istle_free((char *)names->items[i].name.parameters);
        istle_free((char *)names->items[i].name.documentation);
    }
    istle_free(names->items);
}

static istle_value text_or_nil(istle_context *context, const char *text) {
    return text == NULL ? istle_nil(context) : text_value(context, text, strlen(text));
}

static istle_value place_or_nil(istle_context *context, uint32_t number) {
    return number == 0 ? istle_nil(context) : istle_integer(context, number);
}

static const char *kind_name(istle_name_kind kind) {
    switch (kind) {
    case ISTLE_NAME_BUILT_IN:
        return "built-in";
    case ISTLE_NAME_FUNCTION:
        return "function";
    case ISTLE_NAME_MACRO:
        return "macro";
    case ISTLE_NAME_VALUE:
        return "value";
    case ISTLE_NAME_PARAMETER:
        return "parameter";
    case ISTLE_NAME_LOCAL:
        return "local";
    case ISTLE_NAME_USE:
        break;
    }
    return "use";
}

static istle_value definition_value(istle_context *context, const istle_name *name) {
    istle_value pairs[20] = {
        keyword_value(context, "name"),          text_or_nil(context, name->name),
        keyword_value(context, "kind"),          keyword_value(context, kind_name(name->kind)),
        keyword_value(context, "source"),        text_or_nil(context, name->source),
        keyword_value(context, "line"),          place_or_nil(context, name->line),
        keyword_value(context, "column"),        place_or_nil(context, name->column),
        keyword_value(context, "end-line"),      place_or_nil(context, name->end_line),
        keyword_value(context, "end-column"),    place_or_nil(context, name->end_column),
        keyword_value(context, "parameters"),    text_or_nil(context, name->parameters),
        keyword_value(context, "exported"),      istle_boolean(context, name->exported),
        keyword_value(context, "documentation"), text_or_nil(context, name->documentation),
    };
    return istle_table(context, 10, pairs);
}

static istle_value use_value(istle_context *context, const istle_name *name) {
    istle_value pairs[10] = {
        keyword_value(context, "name"),
        text_or_nil(context, name->name),
        keyword_value(context, "source"),
        text_or_nil(context, name->source),
        keyword_value(context, "line"),
        place_or_nil(context, name->line),
        keyword_value(context, "column"),
        place_or_nil(context, name->column),
        keyword_value(context, "definition"),
        name->definition == 0 ? istle_nil(context)
                              : istle_integer(context, (int64_t)name->definition - 1),
    };
    return istle_table(context, 5, pairs);
}

/* The definitions or the uses among the names, as a vector of tables. */
static istle_value names_vector(istle_context *context, const struct kept_names *names, bool uses) {
    istle_value *values = istle_allocate((names->count + 1) * sizeof *values);
    size_t count = 0;
    for (size_t i = 0; i < names->count; i++) {
        const istle_name *name = &names->items[i].name;
        if ((name->kind == ISTLE_NAME_USE) == uses) {
            values[count++] = uses ? use_value(context, name) : definition_value(context, name);
        }
    }
    istle_value result = istle_vector(context, count, values);
    istle_free(values);
    return result;
}

/* The texts that take the place of files, in a table by their paths, of the context that asks. */
struct texts {
    istle_context *context;
    istle_value table;
};

/* The bytes of a string or a buffer. Gives false for any other value. */
static bool get_text(istle_context *context, istle_value value, const char **bytes,
                     size_t *length) {
    istle_type type = istle_type_of(value);
    return (type == ISTLE_STRING && istle_get_string(context, value, bytes, length) == ISTLE_OK) ||
           (type == ISTLE_BUFFER && istle_get_buffer(context, value, bytes, length) == ISTLE_OK);
}

/* Reads a module from the texts, or else from its file. */
static istle_status read_from_texts(istle_context *context, const char *path, void *data,
                                    istle_value *source) {
    const struct texts *texts = data;
    istle_value key;
    istle_value text;
    const char *bytes;
    size_t length;
    if (istle_string(texts->context, path, strlen(path), &key) != ISTLE_OK ||
        istle_table_get(texts->context, texts->table, key, &text) != ISTLE_OK ||
        !get_text(texts->context, text, &bytes, &length)) {
        return cli_read_module(context, path, NULL, source);
    }
    *source = istle_buffer(context, bytes, length);
    return ISTLE_OK;
}

/* Whether a value is a table with strings as keys and texts as values. */
static bool holds_texts(istle_context *context, istle_value value) {
    size_t count;
    istle_value *pairs;
    if (istle_type_of(value) != ISTLE_TABLE ||
        istle_get_pairs(context, value, &count, &pairs) != ISTLE_OK) {
        return false;
    }
    bool valid = true;
    for (size_t i = 0; i < count && valid; i++) {
        istle_type type = istle_type_of(pairs[2 * i + 1]);
        valid = istle_type_of(pairs[2 * i]) == ISTLE_STRING &&
                (type == ISTLE_STRING || type == ISTLE_BUFFER);
    }
    istle_free(pairs);
    return valid;
}

/*
 * Gives the names of a source as istle check would check a file with its name, in a context of its
 * own. The texts may be NULL. Gives false, with the message, when the context cannot be made.
 */
static bool names_in_own_context(const char *name, const char *source, size_t length,
                                 struct texts *texts, struct kept_names *names,
                                 char **fault_message) {
    istle_status status;
    istle_context *context =
        cli_create_context(cli_has_test_names(name) ? cli_tests_init : program_init, &status);
    if (context == NULL) {
        *fault_message = NULL;
        return false;
    }
    if (status != ISTLE_OK) {
        *fault_message = copy_or_null(istle_fault_message(context));
        istle_context_destroy(context);
        return false;
    }
    if (texts != NULL) {
        istle_set_module_reader(context, read_from_texts, texts);
    }
    if (!cli_is_project_file(name)) {
        istle_check_names(context, name, source, length, NULL, keep_name, names);
    }
    istle_context_destroy(context);
    return true;
}

/*
 * (names-in-source name source texts): the definitions and the uses of names that the check of the
 * source finds, as a table, and whether the source can be read. The texts, which may be left out,
 * take the place of the files of the modules at their paths (ADR-067).
 */
static istle_status names_in_source(istle_context *context, size_t count,
                                    const istle_value *arguments, istle_value *result) {
    const char *name_bytes;
    size_t name_length;
    const char *source;
    size_t length;
    if (count < 2 || count > 3 || istle_type_of(arguments[0]) != ISTLE_STRING ||
        istle_get_string(context, arguments[0], &name_bytes, &name_length) != ISTLE_OK ||
        memchr(name_bytes, '\0', name_length) != NULL) {
        return istle_fault(context, "names-in-source: expected a name and a source");
    }
    if (!get_text(context, arguments[1], &source, &length)) {
        return istle_fault(context, "names-in-source: the source must be a string or a buffer");
    }
    if (count == 3 && !holds_texts(context, arguments[2])) {
        return istle_fault(context, "names-in-source: the texts must be a table with strings or "
                                    "buffers by their paths");
    }
    struct texts texts = {context, count == 3 ? arguments[2] : istle_nil(context)};
    char *name = istle_allocate(name_length + 1);
    memcpy(name, name_bytes, name_length);
    name[name_length] = '\0';
    struct kept_names names = {NULL, 0, 0};
    char *fault_message;
    bool checked = names_in_own_context(name, source, length, count == 3 ? &texts : NULL, &names,
                                        &fault_message);
    istle_free(name);
    if (!checked) {
        istle_status status = istle_fault(
            context,
            fault_message != NULL ? fault_message : "names-in-source: cannot create a context");
        istle_free(fault_message);
        return status;
    }
    istle_value pairs[6] = {
        keyword_value(context, "definitions"), names_vector(context, &names, false),
        keyword_value(context, "uses"),        names_vector(context, &names, true),
        keyword_value(context, "readable"),    istle_boolean(context, names.count > 0),
    };
    free_names(&names);
    *result = istle_table(context, 3, pairs);
    return ISTLE_OK;
}

/*
 * (source-files directory): the paths of the files that end in .ist in a directory and in those
 * inside it, as a vector, or an error when the directory cannot be read. Directories inside it that
 * cannot be read are left out, and so are paths that are not UTF-8.
 */
static istle_status source_files(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    const char *bytes;
    size_t length;
    if (count != 1 || istle_type_of(arguments[0]) != ISTLE_STRING ||
        istle_get_string(context, arguments[0], &bytes, &length) != ISTLE_OK ||
        memchr(bytes, '\0', length) != NULL) {
        return istle_fault(context, "source-files: expected the path of a directory");
    }
    struct cli_found_files files = cli_find_sources(bytes);
    istle_status status = ISTLE_OK;
    /* A directory that cannot be read has nothing in it, so its problem is the only item. */
    if (files.count == 1 && files.items[0].problem != NULL &&
        strcmp(files.items[0].path, bytes) == 0) {
        istle_value pair[2] = {keyword_value(context, "path"), arguments[0]};
        status = istle_error(context, "read-failed", files.items[0].problem,
                             istle_table(context, 1, pair), result);
    } else {
        istle_value *values = istle_allocate((files.count + 1) * sizeof *values);
        size_t kept = 0;
        for (size_t i = 0; i < files.count; i++) {
            const char *path = files.items[i].path;
            if (files.items[i].problem == NULL &&
                istle_string(context, path, strlen(path), &values[kept]) == ISTLE_OK) {
                kept++;
            }
        }
        *result = istle_vector(context, kept, values);
        istle_free(values);
    }
    cli_free_files(&files);
    return status;
}

istle_status cli_check_source_init(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function;
        const char *documentation;
    } functions[] = {
        {"names-in-source", names_in_source,
         "`(names-in-source name source texts)`: a table with the `:definitions` and the `:uses` "
         "of names in a source, without running it, and whether it is `:readable`. The texts, a "
         "table by path that may be left out, take the place of the files of modules."},
        {"source-files", source_files,
         "`(source-files directory)`: a vector with the paths of the files that end in `.ist` in a "
         "directory and in those inside it."},
        {"check-source", check_source,
         "`(check-source name source)`: what `istle check` finds in a source, as a vector of "
         "tables, without running it."},
        {"lint-source", lint_source,
         "`(lint-source name source)`: what `istle lint` finds in a source, as a vector of "
         "tables, without running it."},
    };
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; i++) {
        if (istle_function_register(context, functions[i].name, functions[i].function) !=
                ISTLE_OK ||
            istle_documentation_set(context, functions[i].name, functions[i].documentation) !=
                ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}

int cli_run_check(size_t count, char **paths) {
    struct counts counts = {0};
    for (size_t i = 0; i < count; i++) {
        check_file(paths[i], istle_check, &counts);
    }
    printf("%zu file%s, %zu problem%s", count, count == 1 ? "" : "s", counts.problems,
           counts.problems == 1 ? "" : "s");
    if (counts.not_checked > 0) {
        printf(", %zu form%s not checked", counts.not_checked, counts.not_checked == 1 ? "" : "s");
    }
    printf("\n");
    return counts.problems == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

int cli_run_lint(size_t count, char **paths) {
    struct counts counts = {0};
    for (size_t i = 0; i < count; i++) {
        check_file(paths[i], istle_lint, &counts);
    }
    printf("%zu file%s, %zu warning%s", count, count == 1 ? "" : "s", counts.warnings,
           counts.warnings == 1 ? "" : "s");
    if (counts.problems > 0) {
        printf(", %zu problem%s", counts.problems, counts.problems == 1 ? "" : "s");
    }
    printf("\n");
    return counts.warnings == 0 && counts.problems == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
