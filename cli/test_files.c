#define _DEFAULT_SOURCE /* glibc hides parts of POSIX from -std=c11 */

#include "cli.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/*
 * The files that istle test runs: those it was given, and those of tests in directories (ADR-063).
 * source-files finds all the files of Istle in the same way (ADR-067).
 */

static bool ends_with(const char *text, const char *ending) {
    size_t length = strlen(text);
    size_t ending_length = strlen(ending);
    return length >= ending_length && strcmp(text + length - ending_length, ending) == 0;
}

static bool is_test_file(const char *path) { return ends_with(path, "-test.ist"); }

static bool is_istle_file(const char *path) { return ends_with(path, ".ist"); }

static bool is_source_file(const char *path) {
    return is_istle_file(path) && !cli_is_project_file(path);
}

bool cli_has_test_names(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *name = slash == NULL ? path : slash + 1;
    return is_test_file(path) || (strncmp(name, "test-", 5) == 0 && ends_with(name, ".ist"));
}

char *cli_join(const char *before, const char *after) {
    size_t size = strlen(before) + strlen(after) + 1;
    char *text = istle_allocate(size);
    snprintf(text, size, "%s%s", before, after);
    return text;
}

/* Takes both strings. */
static void add(struct cli_found_files *files, char *path, char *problem) {
    files->items = istle_reallocate(files->items, (files->count + 1) * sizeof *files->items);
    files->items[files->count++] = (struct cli_found_file){path, problem};
}

static int compare_names(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* Reads the names in a directory, without the hidden ones. Returns false with errno set. */
static bool read_names(const char *path, char ***names, size_t *count) {
    *names = NULL;
    *count = 0;
    DIR *directory = opendir(path);
    if (directory == NULL) {
        return false;
    }
    struct dirent *entry;
    while (errno = 0, (entry = readdir(directory)) != NULL) {
        if (entry->d_name[0] != '.') {
            *names = istle_reallocate(*names, (*count + 1) * sizeof **names);
            (*names)[(*count)++] = cli_join(entry->d_name, "");
        }
    }
    int error = errno; /* closedir may change it */
    closedir(directory);
    errno = error;
    return error == 0;
}

/*
 * Adds the files that the function chooses in a directory and in those inside it, in the order of
 * their names. Of a single project, it leaves out the directories inside that have their own.
 */
static void add_directory(struct cli_found_files *files, const char *path, bool single_project,
                          bool is_chosen(const char *path)) {
    char **names;
    size_t count;
    if (!read_names(path[0] == '\0' ? "." : path, &names, &count)) {
        add(files, cli_join(path, ""), cli_join("cannot read the directory: ", strerror(errno)));
    }
    if (count > 0) {
        qsort(names, count, sizeof *names, compare_names);
    }
    char *start = cli_join(path, path[0] == '\0' || ends_with(path, "/") ? "" : "/");
    for (size_t i = 0; i < count; i++) {
        char *inside = cli_join(start, names[i]);
        istle_free(names[i]);
        struct stat status;
        /* A link to a directory is not followed, as it could lead back to this one. */
        if (lstat(inside, &status) == 0 && S_ISDIR(status.st_mode)) {
            if (!single_project || !cli_has_project_file(inside)) {
                add_directory(files, inside, single_project, is_chosen);
            }
        } else if (is_chosen(inside) && (stat(inside, &status) != 0 || S_ISREG(status.st_mode))) {
            add(files, inside, NULL); /* whoever reads one finds out whether it can */
            continue;
        }
        istle_free(inside);
    }
    istle_free(start);
    istle_free(names);
}

struct cli_found_files cli_find_tests(size_t count, char **paths) {
    struct cli_found_files files = {NULL, 0};
    for (size_t i = 0; i < count; i++) {
        struct stat status;
        if (stat(paths[i], &status) != 0 || !S_ISDIR(status.st_mode)) {
            add(&files, cli_join(paths[i], ""), NULL);
            continue;
        }
        size_t before = files.count;
        add_directory(&files, paths[i], false, is_test_file);
        if (files.count == before) {
            add(&files, cli_join(paths[i], ""),
                cli_join("the directory has no files that end in -test.ist", ""));
        }
    }
    return files;
}

struct cli_found_files cli_find_sources(const char *path) {
    struct cli_found_files files = {NULL, 0};
    add_directory(&files, path, false, is_source_file);
    return files;
}

struct cli_found_files cli_find_in_project(const char *directory, enum cli_project_files chosen) {
    struct cli_found_files files = {NULL, 0};
    add_directory(&files, directory, true,
                  chosen == CLI_PROJECT_TESTS     ? is_test_file
                  : chosen == CLI_PROJECT_SOURCES ? is_source_file
                                                  : is_istle_file);
    return files;
}

void cli_free_files(struct cli_found_files *files) {
    for (size_t i = 0; i < files->count; i++) {
        istle_free(files->items[i].path);
        istle_free(files->items[i].problem);
    }
    istle_free(files->items);
}
