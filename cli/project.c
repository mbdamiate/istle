#define _DEFAULT_SOURCE /* glibc hides realpath from -std=c11 */

#include "cli.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/*
 * Projects and their packages (ADR-090). The project of a file is that of the nearest project.ist,
 * in its directory or above. It is a form that is read and never evaluated:
 *
 *   (table :name "blog"
 *          :modules ["posts"]
 *          :packages (table "web-framework" (table :directory "../web-framework")))
 *
 * A directory is a path from the current one, without a slash at its end, and is empty for the
 * current one.
 */

static const char project_file[] = "project.ist";

struct package {
    char *name;
    char *directory;
};

struct project {
    char *directory;
    char *real_directory; /* the same whatever path led to it */
    char *name;
    char **modules; /* those that it offers besides the main one */
    size_t module_count;
    struct package *packages;
    size_t package_count;
};

/* The projects that the code of a context reached. */
struct projects {
    struct project **items;
    size_t count;
};

/* --- Paths --- */

/* A path inside a directory, or from it, in new memory. */
static char *inside(const char *directory, const char *path) {
    size_t length = path[0] == '/' ? 0 : strlen(directory);
    size_t size = length + strlen(path) + 2;
    char *result = istle_allocate(size);
    snprintf(result, size, "%.*s%s%s", (int)length, directory, length == 0 ? "" : "/", path);
    istle_path_normalize(result);
    return result;
}

static const char *or_here(const char *directory) { return directory[0] == '\0' ? "." : directory; }

/* The directory of a file, in new memory. */
static char *directory_of(const char *path) {
    char *directory = cli_join(path, "");
    istle_path_normalize(directory);
    char *slash = strrchr(directory, '/');
    if (slash == NULL) {
        directory[0] = '\0';
    } else {
        slash[slash == directory ? 1 : 0] = '\0';
    }
    return directory;
}

/* The path of a directory without links, or itself when it cannot be found, in new memory. */
static char *real_path(const char *directory) {
    char *found = realpath(or_here(directory), NULL);
    char *result = cli_join(found == NULL ? directory : found, "");
    free(found);
    return result;
}

/* Takes the directory and gives the one above it, or NULL when there is none. */
static char *above(char *directory) {
    char *real = real_path(directory);
    bool is_root = strcmp(real, "/") == 0;
    istle_free(real);
    char *result = is_root ? NULL : inside(directory, "..");
    istle_free(directory);
    return result;
}

static bool is_file(const char *path) {
    struct stat status;
    return stat(path, &status) == 0 && S_ISREG(status.st_mode);
}

bool cli_has_project_file(const char *directory) {
    char *path = inside(directory, project_file);
    bool found = is_file(path);
    istle_free(path);
    return found;
}

bool cli_is_project_file(const char *path) {
    const char *slash = strrchr(path, '/');
    return strcmp(slash == NULL ? path : slash + 1, project_file) == 0;
}

/* Takes the directory, and gives it or the nearest one above it with a project, or NULL. */
static char *find_project(char *directory) {
    while (directory != NULL && !cli_has_project_file(directory)) {
        directory = above(directory);
    }
    return directory;
}

char *cli_current_project(void) { return find_project(cli_join("", "")); }

/* --- Reading a project --- */

/* What a project file is read with. */
struct reading {
    istle_context *context;
    istle_check_report *report; /* gets each problem; if NULL, the first one is a fault */
    void *data;
    struct project *project;
};

/* Faults with parts of a message, up to a NULL. */
static istle_status fault_with(istle_context *context, const char *const *parts) {
    char *message = cli_join("", "");
    for (; *parts != NULL; parts++) {
        char *longer = cli_join(message, *parts);
        istle_free(message);
        message = longer;
    }
    istle_status status = istle_fault(context, message);
    istle_free(message);
    return status;
}

/* What is wrong with an element of a sequence. Returns whether to go on and find more. */
static bool problem(const struct reading *reading, istle_value sequence, size_t index,
                    const char *message, const char *detail) {
    char *whole = cli_join(message, detail);
    istle_fault_at(reading->context, sequence, index, whole);
    istle_free(whole);
    if (reading->report == NULL) {
        return false;
    }
    reading->report(reading->context, ISTLE_PROBLEM, istle_fault_message(reading->context),
                    reading->data);
    return true;
}

/* The text of a string without null bytes, in new memory, or NULL for any other value. */
static char *text_of(istle_context *context, istle_value value) {
    const char *bytes;
    size_t length;
    if (istle_type_of(value) != ISTLE_STRING ||
        istle_get_string(context, value, &bytes, &length) != ISTLE_OK || strlen(bytes) != length) {
        return NULL;
    }
    return cli_join(bytes, "");
}

/* Whether the value is this symbol or this keyword, as the source writes it. */
static bool is_written(istle_context *context, istle_value value, const char *text) {
    const char *bytes;
    size_t length;
    istle_type type = istle_type_of(value);
    return (type == ISTLE_SYMBOL || type == ISTLE_KEYWORD) &&
           istle_get_string(context, istle_to_text(context, value), &bytes, &length) == ISTLE_OK &&
           strcmp(bytes, text) == 0;
}

/*
 * The elements of a form (table key value ...), the first of which is the word table, to free.
 * Gives NULL, after saying what is wrong, for anything else.
 */
static istle_value *table_elements(const struct reading *reading, istle_value sequence,
                                   size_t index, istle_value form, size_t *count, bool *goes_on) {
    istle_value *elements = NULL;
    *goes_on = true;
    if (istle_type_of(form) == ISTLE_LIST &&
        istle_get_elements(reading->context, form, count, &elements) == ISTLE_OK && *count > 0 &&
        *count % 2 == 1 && is_written(reading->context, elements[0], "table")) {
        return elements;
    }
    istle_free(elements);
    *goes_on = problem(reading, sequence, index, "expected (table key value ...)", "");
    return NULL;
}

/* Whether the key at this index came before in the same table. */
static bool is_repeated(istle_context *context, const istle_value *elements, size_t index) {
    const char *key;
    const char *other;
    size_t key_length;
    size_t other_length;
    if (istle_get_string(context, istle_to_text(context, elements[index]), &key, &key_length) !=
        ISTLE_OK) {
        return false;
    }
    for (size_t i = 1; i < index; i += 2) {
        if (istle_get_string(context, istle_to_text(context, elements[i]), &other, &other_length) ==
                ISTLE_OK &&
            strcmp(key, other) == 0) {
            return true;
        }
    }
    return false;
}

/* Lowercase letters, digits and hyphens, starting with a letter. */
static bool is_project_name(const char *name) {
    return name != NULL && name[0] >= 'a' && name[0] <= 'z' &&
           strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789-") == strlen(name);
}

/* Whether a path stays inside its directory and is the only way to write it. */
static bool is_module_path(const char *path) {
    if (path == NULL) {
        return false;
    }
    for (const char *segment = path;; segment++) {
        size_t size = strcspn(segment, "/");
        if (size == 0 || (size <= 2 && strncmp(segment, "..", size) == 0)) {
            return false;
        }
        segment += size;
        if (*segment == '\0') {
            return true;
        }
    }
}

static const char name_rule[] =
    "expected a name in a string, with lowercase letters, digits and hyphens, that starts with a "
    "letter";

static bool read_modules(const struct reading *reading, istle_value form, size_t index,
                         istle_value value) {
    istle_context *context = reading->context;
    struct project *project = reading->project;
    size_t count;
    istle_value *items;
    if (istle_type_of(value) != ISTLE_VECTOR ||
        istle_get_elements(context, value, &count, &items) != ISTLE_OK) {
        return problem(reading, form, index, "expected a vector with the paths of modules", "");
    }
    project->modules = istle_allocate((count + 1) * sizeof *project->modules);
    bool goes_on = true;
    for (size_t i = 0; i < count && goes_on; i++) {
        char *path = text_of(context, items[i]);
        if (!is_module_path(path)) {
            istle_free(path);
            goes_on = problem(reading, value, i,
                              "expected the path of a module inside the project, in a string", "");
            continue;
        }
        project->modules[project->module_count++] = path;
        if (reading->report != NULL) {
            char *name = cli_join(path, ".ist");
            char *file = inside(project->directory, name);
            if (!is_file(file)) {
                problem(reading, value, i, "there is no file ", file);
            }
            istle_free(file);
            istle_free(name);
        }
    }
    istle_free(items);
    return goes_on;
}

static istle_status read_project(istle_context *context, const char *directory,
                                 struct project **result);
static void free_project(struct project *project);

/* What a package of the file being checked has wrong in its own project. */
static void check_package(const struct reading *reading, istle_value form, size_t index,
                          const struct package *package) {
    struct project *project;
    if (read_project(reading->context, package->directory, &project) != ISTLE_OK) {
        char *reason = cli_join(istle_fault_message(reading->context), "");
        problem(reading, form, index, reason, "");
        istle_free(reason);
        return;
    }
    if (strcmp(project->name, package->name) != 0) {
        problem(reading, form, index,
                "the project in this directory has another name: ", project->name);
    }
    free_project(project);
}

/* The directory in the table that describes a package, from that of the project, or NULL. */
static char *read_directory(const struct reading *reading, istle_value form, size_t index,
                            istle_value value, bool *goes_on) {
    size_t count;
    istle_value *elements = table_elements(reading, form, index, value, &count, goes_on);
    if (elements == NULL) {
        return NULL;
    }
    char *directory = NULL;
    if (count == 3 && is_written(reading->context, elements[1], ":directory")) {
        char *path = text_of(reading->context, elements[2]);
        if (path != NULL && path[0] != '\0') {
            directory = inside(reading->project->directory, path);
        }
        istle_free(path);
    }
    if (directory == NULL) {
        *goes_on = problem(reading, form, index,
                           "expected (table :directory \"path\"), with where the package is", "");
    }
    istle_free(elements);
    return directory;
}

static bool read_packages(const struct reading *reading, istle_value form, size_t index,
                          istle_value value) {
    struct project *project = reading->project;
    size_t count;
    bool goes_on;
    istle_value *elements = table_elements(reading, form, index, value, &count, &goes_on);
    if (elements == NULL) {
        return goes_on;
    }
    project->packages = istle_allocate((count / 2 + 1) * sizeof *project->packages);
    for (size_t i = 1; i < count && goes_on; i += 2) {
        char *name = text_of(reading->context, elements[i]);
        char *directory = NULL;
        if (!is_project_name(name)) {
            goes_on = problem(reading, value, i, name_rule, "");
        } else if (is_repeated(reading->context, elements, i)) {
            goes_on = problem(reading, value, i, "this package is here twice: ", name);
        } else {
            directory = read_directory(reading, value, i + 1, elements[i + 1], &goes_on);
        }
        if (directory == NULL) {
            istle_free(name);
            continue;
        }
        struct package *package = &project->packages[project->package_count++];
        *package = (struct package){name, directory};
        if (reading->report != NULL) {
            check_package(reading, value, i + 1, package);
        }
    }
    istle_free(elements);
    return goes_on;
}

/* Reads what a key of the project has. Returns whether to go on. */
static bool read_key(const struct reading *reading, istle_value form, const istle_value *elements,
                     size_t index) {
    istle_context *context = reading->context;
    istle_value key = elements[index];
    istle_value value = elements[index + 1];
    if (is_repeated(context, elements, index)) {
        return problem(reading, form, index, "this key is here twice", "");
    }
    if (is_written(context, key, ":name")) {
        char *name = text_of(context, value);
        if (!is_project_name(name)) {
            istle_free(name);
            return problem(reading, form, index + 1, name_rule, "");
        }
        reading->project->name = name;
        return true;
    }
    if (is_written(context, key, ":modules")) {
        return read_modules(reading, form, index + 1, value);
    }
    if (is_written(context, key, ":packages")) {
        return read_packages(reading, form, index + 1, value);
    }
    return problem(reading, form, index, "a project has only :name, :modules and :packages", "");
}

/* Reads the text of a project file into the project. Returns false after a fault. */
static bool read_text(const struct reading *reading, const char *path, const char *source,
                      size_t length) {
    istle_context *context = reading->context;
    istle_value forms;
    istle_value *items;
    size_t count;
    if (istle_read(context, path, source, length, &forms) != ISTLE_OK) {
        if (reading->report != NULL) {
            reading->report(context, ISTLE_PROBLEM, istle_fault_message(context), reading->data);
        }
        return false;
    }
    if (istle_get_elements(context, forms, &count, &items) != ISTLE_OK) {
        return false;
    }
    if (count != 1) {
        istle_free(items);
        char *start = cli_join(path, ": ");
        bool goes_on = count > 1
                           ? problem(reading, forms, 1, "a project is a single (table ...)", "")
                           : problem(reading, forms, 0, start, "a project is a (table ...)");
        istle_free(start);
        return goes_on;
    }
    bool goes_on;
    size_t element_count;
    istle_value form = items[0];
    istle_value *elements = table_elements(reading, forms, 0, form, &element_count, &goes_on);
    istle_free(items);
    if (elements == NULL) {
        return goes_on;
    }
    bool named = false;
    for (size_t i = 1; i < element_count && goes_on; i += 2) {
        named = named || is_written(context, elements[i], ":name");
        goes_on = read_key(reading, form, elements, i);
    }
    istle_free(elements);
    return goes_on && (named || problem(reading, forms, 0, "a project needs a :name", ""));
}

static struct project *new_project(const char *directory) {
    struct project *project = istle_allocate(sizeof *project);
    *project = (struct project){.directory = cli_join(directory, ""),
                                .real_directory = real_path(directory)};
    return project;
}

static void free_project(struct project *project) {
    for (size_t i = 0; i < project->module_count; i++) {
        istle_free(project->modules[i]);
    }
    for (size_t i = 0; i < project->package_count; i++) {
        istle_free(project->packages[i].name);
        istle_free(project->packages[i].directory);
    }
    istle_free(project->modules);
    istle_free(project->packages);
    istle_free(project->name);
    istle_free(project->directory);
    istle_free(project->real_directory);
    istle_free(project);
}

/* Reads the project of a directory, which the caller frees, or faults. */
static istle_status read_project(istle_context *context, const char *directory,
                                 struct project **result) {
    char *path = inside(directory, project_file);
    size_t length;
    char *source = cli_read_file(path, &length);
    if (source == NULL) {
        const char *parts[] = {"cannot read ", path, ": ", strerror(errno), NULL};
        fault_with(context, parts);
        istle_free(path);
        return ISTLE_FAULT;
    }
    struct project *project = new_project(directory);
    struct reading reading = {.context = context, .project = project};
    bool succeeded = read_text(&reading, path, source, length);
    free(source);
    istle_free(path);
    if (!succeeded) {
        free_project(project);
        return ISTLE_FAULT;
    }
    *result = project;
    return ISTLE_OK;
}

istle_status cli_check_project(istle_context *context, const char *name, const char *source,
                               size_t length, istle_check_report *report, void *data) {
    char *directory = directory_of(name);
    struct project *project = new_project(directory);
    struct reading reading = {context, report, data, project};
    read_text(&reading, name, source, length);
    free_project(project);
    istle_free(directory);
    return ISTLE_OK;
}

/* --- Packages of a program --- */

static void release_projects(void *data) {
    struct projects *projects = data;
    for (size_t i = 0; i < projects->count; i++) {
        free_project(projects->items[i]);
    }
    istle_free(projects->items);
    istle_free(projects);
}

/* The projects of a context, which live as long as it does. */
static struct projects *projects_of(istle_context *context, void *data) {
    static const istle_resource_type type = {.name = "projects", .release = release_projects};
    if (data != NULL) {
        return data;
    }
    struct projects *projects = istle_allocate(sizeof *projects);
    *projects = (struct projects){0};
    istle_pin(context, istle_resource(context, &type, projects));
    istle_set_package_finder(context, cli_find_package, projects);
    return projects;
}

/*
 * The project of a directory, read the first time. One that another path led to is the same, so
 * that its modules are too. Two with the same name are a fault, as they would be two copies of a
 * package.
 */
static istle_status reach_project(istle_context *context, struct projects *projects,
                                  const char *directory, const struct project **result) {
    char *real = real_path(directory);
    *result = NULL;
    for (size_t i = 0; i < projects->count && *result == NULL; i++) {
        if (strcmp(projects->items[i]->real_directory, real) == 0) {
            *result = projects->items[i];
        }
    }
    istle_free(real);
    if (*result != NULL) {
        return ISTLE_OK;
    }
    struct project *project;
    if (read_project(context, directory, &project) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < projects->count; i++) {
        const struct project *other = projects->items[i];
        if (strcmp(other->name, project->name) == 0) {
            const char *parts[] = {"use: the package ",
                                   project->name,
                                   " comes from two directories: ",
                                   or_here(other->directory),
                                   " and ",
                                   or_here(project->directory),
                                   NULL};
            fault_with(context, parts);
            free_project(project);
            return ISTLE_FAULT;
        }
    }
    projects->items =
        istle_reallocate(projects->items, (projects->count + 1) * sizeof *projects->items);
    projects->items[projects->count++] = project;
    *result = project;
    return ISTLE_OK;
}

/* Whether other projects can use a module of this one. */
static bool offers(const struct project *project, const char *module) {
    for (size_t i = 0; i < project->module_count; i++) {
        if (strcmp(project->modules[i], module) == 0) {
            return true;
        }
    }
    return strcmp(project->name, module) == 0;
}

static istle_status give_module(istle_context *context, const struct project *project,
                                const char *module, istle_value *path) {
    if (!offers(project, module)) {
        const char *parts[] = {"use: the package ", project->name, " does not offer the module ",
                               module, NULL};
        return fault_with(context, parts);
    }
    char *file = cli_join(module, ".ist");
    char *found = inside(project->directory, file);
    istle_status status = istle_string(context, found, strlen(found), path);
    istle_free(found);
    istle_free(file);
    return status == ISTLE_OK ? ISTLE_OK
                              : istle_fault(context, "use: the path of a package is not UTF-8");
}

istle_status cli_find_package(istle_context *context, const char *source, const char *package,
                              const char *module, void *data, istle_value *path) {
    struct projects *projects = projects_of(context, data);
    char *directory = find_project(directory_of(source));
    if (directory == NULL) {
        const char *parts[] = {"use: the package ", package,
                               " needs a project.ist, in the directory of the source or above",
                               NULL};
        return fault_with(context, parts);
    }
    const struct project *user;
    istle_status status = reach_project(context, projects, directory, &user);
    istle_free(directory);
    if (status != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct package *found = NULL;
    for (size_t i = 0; i < user->package_count && found == NULL; i++) {
        if (strcmp(user->packages[i].name, package) == 0) {
            found = &user->packages[i];
        }
    }
    if (found == NULL) {
        char *file = inside(user->directory, project_file);
        const char *parts[] = {"use: ", file, " does not have the package ", package, NULL};
        fault_with(context, parts);
        istle_free(file);
        return ISTLE_FAULT;
    }
    const struct project *project;
    if (reach_project(context, projects, found->directory, &project) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (strcmp(project->name, package) != 0) {
        const char *parts[] = {"use: the project in ",
                               or_here(project->directory),
                               " is named ",
                               project->name,
                               ", not ",
                               package,
                               NULL};
        return fault_with(context, parts);
    }
    return give_module(context, project, module == NULL ? package : module, path);
}
