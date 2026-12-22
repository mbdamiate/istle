#ifndef CLI_H
#define CLI_H

#include "istle.h"

/* What the files of the istle executable share. */

enum { EXIT_USAGE = 2 };

/* Returns the whole file, or NULL with errno set. The caller frees it with free. */
char *cli_read_file(const char *path, size_t *length);

/*
 * Creates a context with the bundled plugins, then one more. If a plugin faults, *status says so
 * and the context holds the message. Returns NULL when the system gives no random bytes, after
 * saying so.
 */
istle_context *cli_create_context(istle_init *last_plugin, istle_status *status);

/* The names that the executable adds to a program, but for program-arguments. */
istle_status cli_command_line_init(istle_context *context);

/* Defines program-arguments, a vector of the values. */
istle_status cli_arguments_define(istle_context *context, size_t count, const istle_value *values);

/* The names that a file of tests has besides those of a program (ADR-042). */
istle_status cli_tests_init(istle_context *context);

/* Whether a file has the names of tests when it is checked: *-test.ist and test-*.ist (ADR-063). */
bool cli_has_test_names(const char *path);

/* A file for istle test to run, or what is wrong with a directory where it looked for them. */
struct cli_test_file {
    char *path;
    char *problem; /* or NULL */
};

struct cli_test_files {
    struct cli_test_file *items;
    size_t count;
};

/* The files among these paths, and those that end in -test.ist in the directories among them. */
struct cli_test_files cli_find_tests(size_t count, char **paths);

void cli_free_tests(struct cli_test_files *files);

/* The two texts together, in new memory of istle_allocate. */
char *cli_join(const char *before, const char *after);

/* The options of istle test (ADR-063). */
struct cli_test_options {
    const char **names; /* a test runs if its name contains one of these, or if there are none */
    size_t name_count;
    int64_t time; /* the limit of each test in milliseconds, or 0 for the usual one */
};

/*
 * istle test: runs the tests of these files and directories (ADR-042), and returns the exit status.
 */
int cli_run_tests(const struct cli_test_options *options, size_t count, char **paths);

/* Registers check-source, lint-source and names-in-source, which look at a source from Istle. */
istle_status cli_check_source_init(istle_context *context);

/* istle check: checks these files without running them (ADR-047), and returns the exit status. */
int cli_run_check(size_t count, char **paths);

/* istle lint: warns about code in these files that does nothing (ADR-054), and returns the exit
 * status. */
int cli_run_lint(size_t count, char **paths);

/* Registers format-source, which gives a source in the layout of istle format (ADR-053). */
istle_status cli_format_source_init(istle_context *context);

/*
 * istle format: writes these files in the layout, or only says which ones are not in it yet
 * (ADR-053), and returns the exit status.
 */
int cli_run_format(bool only_check, size_t count, char **paths);

#endif
