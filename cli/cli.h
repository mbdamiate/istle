#ifndef CLI_H
#define CLI_H

#include "istle.h"

/* What the files of the istle executable share. */

enum { EXIT_USAGE = 2 };

/* The version of the language, three numbers and perhaps -development after them (ADR-093). */
extern const char cli_version[];

/*
 * istle doctor: says what this program uses of the system, what is missing and how to install it
 * (ADR-093), and returns the exit status.
 */
int cli_run_doctor(void);

/* Returns the whole file, or NULL with errno set. The caller frees it with free. */
char *cli_read_file(const char *path, size_t *length);

/* Reads the file of a module that use asks for (ADR-027). */
istle_module_reader cli_read_module;

/*
 * Creates a context with the bundled libraries, then one more. If a library faults, *status says so
 * and the context holds the message. Returns NULL when the system gives no random bytes, after
 * saying so.
 */
istle_context *cli_create_context(istle_init *last_library, istle_status *status);

/* Finds the modules of packages for use, through the project files (ADR-090). */
istle_package_finder cli_find_package;

/* Keeps use and source-path in a package from reaching files outside it (ADR-092). */
istle_path_checker cli_check_path;

/* The names of a program and those that istle packages needs to read projects and lock files. */
istle_status cli_packages_init(istle_context *context);

/* The program in Istle that istle packages runs, from cli/packages.ist. */
extern const char cli_packages_source[];
extern const size_t cli_packages_source_length;

/* Whether the name of a file is one of those that hold data: project.ist or project-lock.ist. */
bool cli_is_project_file(const char *path);

/* Whether there is a project file in a directory, which is empty for the current one. */
bool cli_has_project_file(const char *directory);

/* The current directory or the nearest one above it with a project file, to free, or NULL. */
char *cli_current_project(void);

/* Checks a project file, and what it says about modules and packages, as istle_check does code. */
istle_status cli_check_project(istle_context *context, const char *name, const char *source,
                               size_t length, istle_check_report *report, void *data);

/* The names that the executable adds to a program, but for program-arguments. */
istle_status cli_command_line_init(istle_context *context);

/* Defines program-arguments, a vector of the values. */
istle_status cli_arguments_define(istle_context *context, size_t count, const istle_value *values);

/* The names that a file of tests has besides those of a program (ADR-042). */
istle_status cli_tests_init(istle_context *context);

/* Whether a file has the names of tests when it is checked: *-test.ist and test-*.ist (ADR-063). */
bool cli_has_test_names(const char *path);

/* A file found, or what is wrong with a directory where files were looked for. */
struct cli_found_file {
    char *path;
    char *problem; /* or NULL */
};

struct cli_found_files {
    struct cli_found_file *items;
    size_t count;
};

/* The files among these paths, and those that end in -test.ist in the directories among them. */
struct cli_found_files cli_find_tests(size_t count, char **paths);

/*
 * The files that end in .ist in a directory and in those inside it, found in the same way, without
 * the project files, which hold no code.
 */
struct cli_found_files cli_find_sources(const char *path);

/* Which files of a project a command takes. */
enum cli_project_files { CLI_PROJECT_TESTS, CLI_PROJECT_SOURCES, CLI_PROJECT_ALL };

/*
 * The files of the project in a directory, but for those of other projects inside it. All of them
 * include the project file.
 */
struct cli_found_files cli_find_in_project(const char *directory, enum cli_project_files files);

void cli_free_files(struct cli_found_files *files);

/*
 * istle profile (ADR-086): measures the program with this name in the context until
 * cli_profile_stop. The report goes to the standard error as the process ends, even by exit or by a
 * signal, and the whole profile to the file, if its name is not NULL. Gives false, after saying
 * why, if it cannot start.
 */
bool cli_profile_start(istle_context *context, const char *name, const char *output);

/* To call before the context is destroyed. Does nothing without a profile. */
void cli_profile_stop(void);

/*
 * istle debug (ADR-089): reads commands from the terminal, from this file if it is not NULL, or
 * from the Unix socket at the path of the connection if that is not NULL (ADR-091), and then debugs
 * the program with this name in the context until cli_debug_stop. Gives false, after saying why, if
 * it cannot start. A command can end the process.
 */
bool cli_debug_start(istle_context *context, const char *name, const char *commands,
                     const char *connection);

/* To call before the context is destroyed. Does nothing without a debugger. */
void cli_debug_stop(bool succeeded);

/* The two texts together, in new memory of istle_allocate. */
char *cli_join(const char *before, const char *after);

/* The options of istle test (ADR-063). */
struct cli_test_options {
    const char **names; /* a test runs if its name contains one of these, or if there are none */
    size_t name_count;
    int64_t time; /* the limit of each test in milliseconds, or 0 for the usual one */
    int64_t runs; /* of each property (ADR-071), or 0 for the usual ones */
    int64_t seed; /* of the first run of each property, or 0 for a new one */
};

/*
 * istle test: runs the tests of these files and directories (ADR-042), and returns the exit status.
 */
int cli_run_tests(const struct cli_test_options *options, size_t count, char **paths);

/* Registers check-source, lint-source, names-in-source and source-files, for tools in Istle. */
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
