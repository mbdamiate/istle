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
 *          :istle "0.1.0"
 *          :modules ["posts"]
 *          :packages (table "web-framework" (table :directory "../web-framework")
 *                           "dates" (table :repository "https://..." :version "1.4.2")))
 *
 * The packages of a program that come from repositories (ADR-092) are in .packages/, in the project
 * of the program, where istle packages puts them. Its project-lock.ist says which ones they are,
 * and the copy of it in .packages/ says which ones are there.
 *
 * A directory is a path from the current one, without a slash at its end, and is empty for the
 * current one.
 */

static const char project_file[] = "project.ist";
static const char lock_file[] = "project-lock.ist";
static const char packages_directory[] = ".packages";

/* A package that a project asks for: from a directory, or from a repository with a version. */
struct package {
    char *name;
    char *directory;
    char *repository;
    char *version;
};

/* A package of a lock file. */
struct locked {
    char *name;
    char *repository;
    char *version;
    char *commit;
    char *digest;
};

struct lock {
    struct locked *items;
    size_t count;
};

struct project {
    char *directory;
    char *real_directory; /* the same whatever path led to it */
    char *name;
    char **modules; /* those that it offers besides the main one */
    size_t module_count;
    struct package *packages;
    size_t package_count;
    struct project *root; /* that of the program that uses it as a package, or NULL */
    bool is_package;
    struct lock *lock; /* of the root of a program, once a package from a repository is used */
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

static const char *last_segment(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash == NULL ? path : slash + 1;
}

static bool is_lock_file(const char *path) { return strcmp(last_segment(path), lock_file) == 0; }

bool cli_is_project_file(const char *path) {
    return strcmp(last_segment(path), project_file) == 0 || is_lock_file(path);
}

/*
 * The project whose .packages/ has this directory, in new memory, or NULL when it is in none: that
 * of blog/.packages/dates is blog.
 */
static char *project_that_fetched(const char *directory) {
    char *real = real_path(directory);
    char *packages = directory_of(real);
    bool is_fetched = strcmp(last_segment(packages), packages_directory) == 0;
    istle_free(packages);
    istle_free(real);
    return is_fetched ? inside(directory, "../..") : NULL;
}

/* Whether a path is that of a directory or of something in it, as text. */
static bool is_inside(const char *directory, const char *path) {
    size_t length = strlen(directory);
    if (strncmp(path, directory, length) != 0) {
        return false;
    }
    const char *left = path + length;
    if (length > 0 && directory[length - 1] != '/') {
        if (left[0] != '/') {
            return left[0] == '\0';
        }
        left++;
    } else if (length == 0 && left[0] == '/') {
        return false;
    }
    return strncmp(left, "..", 2) != 0 || (left[2] != '/' && left[2] != '\0');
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

/*
 * Reads a version, three numbers without zeros before them, as 1.4.2. Each has up to nine digits.
 */
static bool read_version(const char *text, long numbers[3]) {
    for (int i = 0; text != NULL && i < 3; i++) {
        size_t size = strspn(text, "0123456789");
        if (size == 0 || size > 9 || (size > 1 && text[0] == '0') ||
            text[size] != (i < 2 ? '.' : '\0')) {
            return false;
        }
        numbers[i] = strtol(text, NULL, 10);
        text += size + 1;
    }
    return text != NULL;
}

/*
 * Whether a version can take the place of the one that was asked for: it is not lower, and has the
 * same first number, or the same first two when the first one is 0.
 */
static bool version_serves(const char *version, const char *asked) {
    long a[3];
    long b[3];
    if (!read_version(version, a) || !read_version(asked, b) || a[0] != b[0] ||
        (a[0] == 0 && a[1] != b[1])) {
        return false;
    }
    return a[1] != b[1] ? a[1] > b[1] : a[2] >= b[2];
}

/*
 * Whether this Istle is of a version, or of a higher one (ADR-093). One in development counts as
 * the version that it leads to.
 */
static bool is_istle_enough(const long asked[3]) {
    long own[3] = {0};
    char *numbers = cli_join(cli_version, "");
    numbers[strcspn(numbers, "-")] = '\0';
    read_version(numbers, own);
    istle_free(numbers);
    for (int i = 0; i < 3; i++) {
        if (own[i] != asked[i]) {
            return own[i] > asked[i];
        }
    }
    return true;
}

/*
 * Whether this is the address of a repository: https://host/path, without a user, ssh://host/path,
 * file:///path or user@host:path. Git takes others, some of which run commands.
 */
static bool is_repository(const char *text) {
    if (text == NULL || text[0] == '-') {
        return false;
    }
    for (const char *byte = text; *byte != '\0'; byte++) {
        if ((unsigned char)*byte <= ' ' || *byte == 127 || *byte == '"' || *byte == '\\') {
            return false;
        }
    }
    if (strncmp(text, "file://", 7) == 0) {
        return text[7] == '/' && text[8] != '\0';
    }
    bool is_https = strncmp(text, "https://", 8) == 0;
    if (is_https || strncmp(text, "ssh://", 6) == 0) {
        const char *host = text + (is_https ? 8 : 6);
        size_t size = strcspn(host, "/");
        return size > 0 && host[0] != '-' && host[size] == '/' && host[size + 1] != '\0' &&
               !(is_https && memchr(host, '@', size) != NULL);
    }
    size_t user = strcspn(text, "@:/");
    size_t host = text[user] == '@' ? strcspn(text + user + 1, "@:/") : 0;
    const char *path = text + user + 1 + host;
    return user > 0 && host > 0 && text[user + 1] != '-' && path[0] == ':' && path[1] != '\0' &&
           path[1] != '-' && path[1] != ':';
}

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

static istle_status find_directory(istle_context *context, struct project *root,
                                   const struct project *user, const struct package *package,
                                   char **directory);

/* Finds what a package of the file being checked has wrong, as a fault. */
static istle_status try_package(istle_context *context, struct project *user,
                                const struct package *package) {
    struct project *root = NULL; /* when it is not the user, which was itself fetched for it */
    struct project *project = NULL;
    char *directory = NULL;
    istle_status status = ISTLE_OK;
    char *root_directory = project_that_fetched(user->directory);
    if (root_directory != NULL) {
        status = read_project(context, root_directory, &root);
        istle_free(root_directory);
    }
    if (status == ISTLE_OK) {
        status = find_directory(context, root == NULL ? user : root, user, package, &directory);
    }
    if (status == ISTLE_OK) {
        status = read_project(context, directory, &project);
    }
    if (status == ISTLE_OK && strcmp(project->name, package->name) != 0) {
        const char *parts[] = {"the project in this directory has another name: ", project->name,
                               NULL};
        status = fault_with(context, parts);
    }
    istle_free(directory);
    free_project(project);
    free_project(root);
    return status;
}

static void check_package(const struct reading *reading, istle_value form, size_t index,
                          const struct package *package) {
    if (try_package(reading->context, reading->project, package) != ISTLE_OK) {
        char *reason = cli_join(istle_fault_message(reading->context), "");
        problem(reading, form, index, reason, "");
        istle_free(reason);
    }
}

static void free_package(struct package *package) {
    istle_free(package->name);
    istle_free(package->directory);
    istle_free(package->repository);
    istle_free(package->version);
}

/*
 * Reads the values of a table that has only keys among these, all of them strings, each in new
 * memory or NULL. Returns false, with none, for anything else.
 */
static bool read_texts(istle_context *context, const istle_value *elements, size_t count,
                       size_t key_count, const char *const *keys, char **texts) {
    memset(texts, 0, key_count * sizeof *texts);
    bool is_right = true;
    for (size_t i = 1; i < count && is_right; i += 2) {
        size_t key = 0;
        while (key < key_count && !is_written(context, elements[i], keys[key])) {
            key++;
        }
        is_right = key < key_count && texts[key] == NULL &&
                   (texts[key] = text_of(context, elements[i + 1])) != NULL;
    }
    for (size_t i = 0; i < key_count && !is_right; i++) {
        istle_free(texts[i]);
        texts[i] = NULL;
    }
    return is_right;
}

/* Reads the table that says where a package comes from. Returns false without one. */
static bool read_origin(const struct reading *reading, istle_value form, size_t index,
                        istle_value value, struct package *package, bool *goes_on) {
    static const char *const keys[] = {":directory", ":repository", ":version"};
    size_t count;
    istle_value *elements = table_elements(reading, form, index, value, &count, goes_on);
    if (elements == NULL) {
        return false;
    }
    char *texts[3];
    const char *wrong = NULL;
    long numbers[3];
    read_texts(reading->context, elements, count, 3, keys, texts);
    istle_free(elements);
    if (texts[0] != NULL && texts[0][0] != '\0' && texts[1] == NULL && texts[2] == NULL) {
        package->directory = inside(reading->project->directory, texts[0]);
    } else if (texts[0] != NULL || texts[1] == NULL || texts[2] == NULL) {
        wrong = "expected (table :directory \"path\") or (table :repository \"address\" "
                ":version \"1.4.2\"), with where the package comes from";
    } else if (!is_repository(texts[1])) {
        wrong = "expected the address of a repository: https://host/path, ssh://host/path, "
                "user@host:path or file:///path";
    } else if (!read_version(texts[2], numbers)) {
        wrong = "expected a version, three numbers as in 1.4.2";
    } else {
        package->repository = cli_join(texts[1], "");
        package->version = cli_join(texts[2], "");
    }
    for (size_t i = 0; i < 3; i++) {
        istle_free(texts[i]);
    }
    if (wrong != NULL) {
        *goes_on = problem(reading, form, index, wrong, "");
    }
    return wrong == NULL;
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
    size_t *indexes = istle_allocate((count / 2 + 1) * sizeof *indexes); /* of their values */
    for (size_t i = 1; i < count && goes_on; i += 2) {
        struct package package = {.name = text_of(reading->context, elements[i])};
        bool is_right = false;
        if (!is_project_name(package.name)) {
            goes_on = problem(reading, value, i, name_rule, "");
        } else if (is_repeated(reading->context, elements, i)) {
            goes_on = problem(reading, value, i, "this package is here twice: ", package.name);
        } else {
            is_right = read_origin(reading, value, i + 1, elements[i + 1], &package, &goes_on);
        }
        if (!is_right) {
            free_package(&package);
            continue;
        }
        indexes[project->package_count] = i + 1;
        project->packages[project->package_count++] = package;
    }
    /* Once all of them are known, as a directory can take the place of a repository. */
    for (size_t i = 0; reading->report != NULL && i < project->package_count; i++) {
        check_package(reading, value, indexes[i], &project->packages[i]);
    }
    istle_free(indexes);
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
    if (is_written(context, key, ":istle")) {
        return true; /* read_needed_version read it */
    }
    return problem(reading, form, index, "a project has only :name, :istle, :modules and :packages",
                   "");
}

/*
 * Reads the version of Istle that the project needs, before anything else: a newer Istle may know
 * keys that this one does not. Returns false, after saying what is wrong, if this one does not
 * serve, and then the rest is not read.
 */
static bool read_needed_version(const struct reading *reading, istle_value form,
                                const istle_value *elements, size_t count) {
    for (size_t i = 1; i < count; i += 2) {
        if (!is_written(reading->context, elements[i], ":istle")) {
            continue;
        }
        long numbers[3];
        char *version = text_of(reading->context, elements[i + 1]);
        bool is_enough = false;
        if (!read_version(version, numbers)) {
            problem(reading, form, i + 1, "expected a version of Istle, three numbers as in 0.1.0",
                    "");
        } else if (!is_istle_enough(numbers)) {
            char *start = cli_join("this project needs Istle ", version);
            char *message = cli_join(start, " or later, and this is ");
            problem(reading, form, i + 1, message, cli_version);
            istle_free(start);
            istle_free(message);
        } else {
            is_enough = true;
        }
        istle_free(version);
        return is_enough;
    }
    return true;
}

/*
 * The elements of the only form of a source, a (table key value ...), to free, or NULL after saying
 * what is wrong. The form is the first of the forms.
 */
static istle_value *read_form(const struct reading *reading, const char *path, const char *source,
                              size_t length, istle_value *forms, istle_value *form, size_t *count,
                              bool *goes_on) {
    istle_context *context = reading->context;
    istle_value *items;
    size_t form_count;
    *goes_on = false;
    if (istle_read(context, path, source, length, forms) != ISTLE_OK) {
        if (reading->report != NULL) {
            reading->report(context, ISTLE_PROBLEM, istle_fault_message(context), reading->data);
        }
        return NULL;
    }
    if (istle_get_elements(context, *forms, &form_count, &items) != ISTLE_OK) {
        return NULL;
    }
    if (form_count != 1) {
        istle_free(items);
        char *start = cli_join(path, ": ");
        *goes_on = form_count > 1 ? problem(reading, *forms, 1, "expected a single (table ...)", "")
                                  : problem(reading, *forms, 0, start, "expected a (table ...)");
        istle_free(start);
        return NULL;
    }
    *form = items[0];
    istle_free(items);
    return table_elements(reading, *forms, 0, *form, count, goes_on);
}

/* Reads the text of a project file into the project. Returns false after a fault. */
static bool read_text(const struct reading *reading, const char *path, const char *source,
                      size_t length) {
    istle_value forms;
    istle_value form;
    size_t count;
    bool goes_on;
    istle_value *elements =
        read_form(reading, path, source, length, &forms, &form, &count, &goes_on);
    if (elements == NULL) {
        return goes_on;
    }
    if (!read_needed_version(reading, form, elements, count)) {
        istle_free(elements);
        return reading->report != NULL;
    }
    bool named = false;
    for (size_t i = 1; i < count && goes_on; i += 2) {
        named = named || is_written(reading->context, elements[i], ":name");
        goes_on = read_key(reading, form, elements, i);
    }
    istle_free(elements);
    return goes_on && (named || problem(reading, forms, 0, "a project needs a :name", ""));
}

/* --- Reading a lock file --- */

static void free_lock(struct lock *lock) {
    for (size_t i = 0; lock != NULL && i < lock->count; i++) {
        istle_free(lock->items[i].name);
        istle_free(lock->items[i].repository);
        istle_free(lock->items[i].version);
        istle_free(lock->items[i].commit);
        istle_free(lock->items[i].digest);
    }
    if (lock != NULL) {
        istle_free(lock->items);
    }
    istle_free(lock);
}

/* Whether a text is one of these lengths in hexadecimal digits, in lowercase. */
static bool is_hexadecimal(const char *text, size_t length, size_t other_length) {
    size_t size = strlen(text);
    return (size == length || size == other_length) && strspn(text, "0123456789abcdef") == size;
}

/* Reads a package of a lock file. Returns false when something in it is not as written there. */
static bool read_locked(const struct reading *reading, istle_value name, istle_value value,
                        struct locked *locked) {
    static const char *const keys[] = {":repository", ":version", ":commit", ":digest"};
    static const char digest_start[] = "sha-256:";
    istle_context *context = reading->context;
    istle_value *elements = NULL;
    size_t count;
    char *texts[4] = {NULL};
    long numbers[3];
    char *name_text = text_of(context, name);
    bool is_right = is_project_name(name_text) && istle_type_of(value) == ISTLE_LIST &&
                    istle_get_elements(context, value, &count, &elements) == ISTLE_OK &&
                    count == 9 && is_written(context, elements[0], "table") &&
                    read_texts(context, elements, count, 4, keys, texts) &&
                    is_repository(texts[0]) && read_version(texts[1], numbers) &&
                    is_hexadecimal(texts[2], 40, 64) &&
                    strncmp(texts[3], digest_start, sizeof digest_start - 1) == 0 &&
                    is_hexadecimal(texts[3] + sizeof digest_start - 1, 64, 64);
    istle_free(elements);
    *locked = (struct locked){name_text, texts[0], texts[1], texts[2], texts[3]};
    return is_right;
}

/* Reads the text of a lock file into the lock. Returns false after a fault. */
static bool read_lock_text(const struct reading *reading, const char *path, const char *source,
                           size_t length, struct lock *lock) {
    istle_value forms;
    istle_value form;
    size_t count;
    bool goes_on;
    istle_value *elements =
        read_form(reading, path, source, length, &forms, &form, &count, &goes_on);
    if (elements == NULL) {
        return goes_on;
    }
    lock->items = istle_allocate((count / 2 + 1) * sizeof *lock->items);
    for (size_t i = 1; i < count && goes_on; i += 2) {
        bool is_right =
            read_locked(reading, elements[i], elements[i + 1], &lock->items[lock->count++]);
        if (!is_right || is_repeated(reading->context, elements, i)) {
            goes_on = problem(reading, form, i,
                              "this package is not as istle packages writes it: delete the file "
                              "and run istle packages fetch, or take it from before the change",
                              "");
        }
    }
    istle_free(elements);
    return goes_on;
}

static struct project *new_project(const char *directory) {
    struct project *project = istle_allocate(sizeof *project);
    *project = (struct project){.directory = cli_join(directory, ""),
                                .real_directory = real_path(directory)};
    return project;
}

static void free_project(struct project *project) {
    if (project == NULL) {
        return;
    }
    for (size_t i = 0; i < project->module_count; i++) {
        istle_free(project->modules[i]);
    }
    for (size_t i = 0; i < project->package_count; i++) {
        free_package(&project->packages[i]);
    }
    istle_free(project->modules);
    istle_free(project->packages);
    istle_free(project->name);
    istle_free(project->directory);
    istle_free(project->real_directory);
    free_lock(project->lock);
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
    if (is_lock_file(name)) {
        project->lock = istle_allocate(sizeof *project->lock);
        *project->lock = (struct lock){0};
        read_lock_text(&reading, name, source, length, project->lock);
    } else {
        read_text(&reading, name, source, length);
    }
    free_project(project);
    istle_free(directory);
    return ISTLE_OK;
}

/* --- Packages from repositories (ADR-092) --- */

/*
 * Reads the lock file of the project of a program, unless it was read, and faults if the packages
 * in .packages/ are not those that it has.
 */
static istle_status read_lock(istle_context *context, struct project *root) {
    if (root->lock != NULL) {
        return ISTLE_OK;
    }
    char *path = inside(root->directory, lock_file);
    char *directory = inside(root->directory, packages_directory);
    char *copy_path = inside(directory, lock_file);
    size_t length = 0;
    size_t copy_length = 0;
    char *source = cli_read_file(path, &length);
    char *copy = cli_read_file(copy_path, &copy_length);
    istle_status status = ISTLE_OK;
    if (source == NULL || copy == NULL || length != copy_length ||
        memcmp(source, copy, length) != 0) {
        const char *parts[] = {source == NULL ? "there is no " : "the packages in ",
                               source == NULL ? path : directory,
                               source == NULL ? "" : " are not those of ",
                               source == NULL ? "" : path,
                               ": run istle packages fetch",
                               NULL};
        status = fault_with(context, parts);
    } else {
        struct lock *lock = istle_allocate(sizeof *lock);
        *lock = (struct lock){0};
        struct reading reading = {.context = context, .project = root};
        if (read_lock_text(&reading, path, source, length, lock)) {
            root->lock = lock;
        } else {
            free_lock(lock);
            status = ISTLE_FAULT;
        }
    }
    free(source);
    free(copy);
    istle_free(copy_path);
    istle_free(directory);
    istle_free(path);
    return status;
}

static const struct package *package_named(const struct project *project, const char *name) {
    for (size_t i = 0; i < project->package_count; i++) {
        if (strcmp(project->packages[i].name, name) == 0) {
            return &project->packages[i];
        }
    }
    return NULL;
}

/*
 * The directory of a package that a project uses, in new memory. A directory that the project of
 * the program gives takes the place of what comes from a repository, for every package of the
 * program. The root is needed only by a package from a repository.
 */
static istle_status find_directory(istle_context *context, struct project *root,
                                   const struct project *user, const struct package *package,
                                   char **directory) {
    if (package->directory != NULL) {
        char *fetcher = project_that_fetched(user->directory);
        if (fetcher != NULL) {
            const char *parts[] = {"the package ",
                                   user->name == NULL ? "" : user->name,
                                   " came from a repository, so it cannot use ",
                                   package->name,
                                   " from a directory",
                                   NULL};
            istle_free(fetcher);
            fault_with(context, parts);
            return ISTLE_FAULT;
        }
        *directory = cli_join(package->directory, "");
        return ISTLE_OK;
    }
    const struct package *own = package_named(root, package->name);
    if (own != NULL && own->directory != NULL) {
        *directory = cli_join(own->directory, "");
        return ISTLE_OK;
    }
    if (read_lock(context, root) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < root->lock->count; i++) {
        const struct locked *locked = &root->lock->items[i];
        if (strcmp(locked->name, package->name) == 0 &&
            strcmp(locked->repository, package->repository) == 0 &&
            version_serves(locked->version, package->version)) {
            char *packages = inside(root->directory, packages_directory);
            *directory = inside(packages, package->name);
            istle_free(packages);
            return ISTLE_OK;
        }
    }
    char *path = inside(root->directory, lock_file);
    const char *parts[] = {path,
                           " does not have ",
                           package->name,
                           " ",
                           package->version,
                           " from ",
                           package->repository,
                           ": run istle packages fetch",
                           NULL};
    fault_with(context, parts);
    istle_free(path);
    return ISTLE_FAULT;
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
    istle_set_path_checker(context, cli_check_path, projects);
    return projects;
}

/*
 * The project of a directory, read the first time. One that another path led to is the same, so
 * that its modules are too. Two with the same name are a fault, as they would be two copies of a
 * package.
 */
static istle_status reach_project(istle_context *context, struct projects *projects,
                                  const char *directory, struct project **result) {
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

/* The project whose lock file holds for this one: that of the program. */
static istle_status reach_root(istle_context *context, struct projects *projects,
                               struct project *user, struct project **root) {
    if (user->root == NULL && !user->is_package) {
        char *directory = project_that_fetched(user->directory);
        if (directory != NULL) { /* a file of a package that is not run through its program */
            istle_status status = reach_project(context, projects, directory, &user->root);
            istle_free(directory);
            if (status != ISTLE_OK) {
                return ISTLE_FAULT;
            }
        }
    }
    *root = user->root == NULL ? user : user->root;
    return ISTLE_OK;
}

/* Reaches the project of a package that another project uses. */
static istle_status reach_package(istle_context *context, struct projects *projects,
                                  struct project *user, const struct package *package,
                                  struct project **result) {
    struct project *root;
    char *directory;
    if (reach_root(context, projects, user, &root) != ISTLE_OK ||
        find_directory(context, root, user, package, &directory) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = reach_project(context, projects, directory, result);
    istle_free(directory);
    if (status == ISTLE_OK && *result != root) {
        (*result)->is_package = true;
        if ((*result)->root == NULL) {
            (*result)->root = root;
        }
    }
    return status;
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
    struct project *user;
    istle_status status = reach_project(context, projects, directory, &user);
    istle_free(directory);
    if (status != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct package *found = package_named(user, package);
    if (found == NULL) {
        char *file = inside(user->directory, project_file);
        const char *parts[] = {"use: ", file, " does not have the package ", package, NULL};
        fault_with(context, parts);
        istle_free(file);
        return ISTLE_FAULT;
    }
    struct project *project;
    if (reach_package(context, projects, user, found, &project) != ISTLE_OK) {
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

/* Whether the project in a directory is a package of the program. */
static bool is_package(const struct projects *projects, const char *directory) {
    char *fetcher = project_that_fetched(directory);
    bool found = fetcher != NULL;
    istle_free(fetcher);
    char *real = real_path(directory);
    for (size_t i = 0; projects != NULL && i < projects->count && !found; i++) {
        found =
            projects->items[i]->is_package && strcmp(projects->items[i]->real_directory, real) == 0;
    }
    istle_free(real);
    return found;
}

istle_status cli_check_path(istle_context *context, const char *source, const char *path,
                            void *data) {
    char *directory = directory_of(source);
    bool is_allowed =
        is_inside(directory, path); /* almost every path, without a look at the disk */
    if (!is_allowed) {
        directory = find_project(directory);
        is_allowed =
            directory == NULL || is_inside(directory, path) || !is_package(data, directory);
    }
    istle_status status = ISTLE_OK;
    if (!is_allowed) {
        const char *parts[] = {path, " is outside the package in ", or_here(directory), NULL};
        status = fault_with(context, parts);
    }
    istle_free(directory);
    return status;
}

/* --- Reading for istle packages --- */

/* Reads in a context of its own, whose faults become the message of an error. */
struct own_reading {
    istle_context *context;
    char *path;
    const char *source;
    size_t length;
};

/* Takes the path and the source, a string or a buffer, that a function received. */
static istle_status start_reading(istle_context *context, size_t count,
                                  const istle_value *arguments, struct own_reading *own) {
    static const unsigned char seed[ISTLE_SEED_SIZE]; /* what is read has no tables */
    own->path = count == 2 ? text_of(context, arguments[0]) : NULL;
    if (own->path == NULL) {
        istle_fault(context, "expected a path and a source");
        return ISTLE_FAULT;
    }
    istle_status status = istle_type_of(arguments[1]) == ISTLE_BUFFER
                              ? istle_get_buffer(context, arguments[1], &own->source, &own->length)
                              : istle_get_string(context, arguments[1], &own->source, &own->length);
    if (status != ISTLE_OK) {
        istle_free(own->path);
        return ISTLE_FAULT;
    }
    own->context = istle_context_create(seed);
    return ISTLE_OK;
}

/* Ends the reading, and gives its fault as an error if it did not succeed. */
static istle_status end_reading(istle_context *context, struct own_reading *own, bool succeeded,
                                istle_value *result) {
    istle_status status = succeeded ? ISTLE_OK
                                    : istle_error(context, "invalid-project",
                                                  istle_fault_message(own->context), NULL, result);
    istle_context_destroy(own->context);
    istle_free(own->path);
    return status;
}

/* A table with those of these texts that are not NULL, by keywords. */
static istle_status texts_table(istle_context *context, size_t count, const char *const *keys,
                                char *const *texts, istle_value *result) {
    istle_value pairs[10];
    size_t pair_count = 0;
    for (size_t i = 0; i < count; i++) {
        if (texts[i] == NULL) {
            continue;
        }
        if (istle_keyword(context, keys[i], &pairs[2 * pair_count]) != ISTLE_OK ||
            istle_string(context, texts[i], strlen(texts[i]), &pairs[2 * pair_count + 1]) !=
                ISTLE_OK) {
            return ISTLE_FAULT;
        }
        pair_count++;
    }
    *result = istle_table(context, pair_count, pairs);
    return ISTLE_OK;
}

/*
 * (read-project path source): a table with the :name of a project and its :packages, a vector of
 * tables with a :name and a :directory, or a :repository and a :version, or an error.
 */
static istle_status read_project_function(istle_context *context, size_t count,
                                          const istle_value *arguments, istle_value *result) {
    static const char *const keys[] = {"name", "directory", "repository", "version"};
    struct own_reading own;
    if (start_reading(context, count, arguments, &own) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    char *directory = directory_of(own.path);
    struct project *project = new_project(directory);
    istle_free(directory);
    struct reading reading = {.context = own.context, .project = project};
    bool succeeded = read_text(&reading, own.path, own.source, own.length);
    istle_status status = end_reading(context, &own, succeeded, result);
    if (succeeded) {
        istle_value *packages = istle_allocate((project->package_count + 1) * sizeof *packages);
        for (size_t i = 0; i < project->package_count && status == ISTLE_OK; i++) {
            const struct package *package = &project->packages[i];
            char *const texts[] = {package->name, package->directory, package->repository,
                                   package->version};
            status = texts_table(context, 4, keys, texts, &packages[i]);
        }
        istle_value pairs[4];
        /* read_text found a :name, which the analyzer cannot see. */
        if (status == ISTLE_OK && project->name != NULL &&
            istle_keyword(context, "name", &pairs[0]) == ISTLE_OK &&
            istle_string(context, project->name, strlen(project->name), &pairs[1]) == ISTLE_OK &&
            istle_keyword(context, "packages", &pairs[2]) == ISTLE_OK) {
            pairs[3] = istle_vector(context, project->package_count, packages);
            *result = istle_table(context, 2, pairs);
        }
        istle_free(packages);
    }
    free_project(project);
    return status;
}

/*
 * (read-lock path source): the packages of a lock file, a vector of tables with the :name, the
 * :repository, the :version, the :commit and the :digest of each, or an error.
 */
static istle_status read_lock_function(istle_context *context, size_t count,
                                       const istle_value *arguments, istle_value *result) {
    static const char *const keys[] = {"name", "repository", "version", "commit", "digest"};
    struct own_reading own;
    if (start_reading(context, count, arguments, &own) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct lock *lock = istle_allocate(sizeof *lock);
    *lock = (struct lock){0};
    struct reading reading = {.context = own.context};
    bool succeeded = read_lock_text(&reading, own.path, own.source, own.length, lock);
    istle_status status = end_reading(context, &own, succeeded, result);
    if (succeeded) {
        istle_value *packages = istle_allocate((lock->count + 1) * sizeof *packages);
        for (size_t i = 0; i < lock->count && status == ISTLE_OK; i++) {
            const struct locked *locked = &lock->items[i];
            char *const texts[] = {locked->name, locked->repository, locked->version,
                                   locked->commit, locked->digest};
            status = texts_table(context, 5, keys, texts, &packages[i]);
        }
        if (status == ISTLE_OK) {
            *result = istle_vector(context, lock->count, packages);
        }
        istle_free(packages);
    }
    free_lock(lock);
    return status;
}

/* (repository? text): whether a string is an address that a project can have. */
static istle_status repository_function(istle_context *context, size_t count,
                                        const istle_value *arguments, istle_value *result) {
    char *text = count == 1 ? text_of(context, arguments[0]) : NULL;
    *result = istle_boolean(context, is_repository(text));
    istle_free(text);
    return ISTLE_OK;
}

/* (current-project): the directory of the project of the current one, empty for itself, or nil. */
static istle_status current_project_function(istle_context *context, size_t count,
                                             const istle_value *arguments, istle_value *result) {
    (void)count;
    (void)arguments;
    char *directory = cli_current_project();
    istle_status status =
        directory == NULL ? ISTLE_OK : istle_string(context, directory, strlen(directory), result);
    istle_free(directory);
    return status;
}

istle_status cli_packages_init(istle_context *context) {
    if (cli_command_line_init(context) != ISTLE_OK ||
        istle_function_register(context, "read-project", read_project_function) != ISTLE_OK ||
        istle_function_register(context, "read-lock", read_lock_function) != ISTLE_OK ||
        istle_function_register(context, "repository?", repository_function) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_function_register(context, "current-project", current_project_function);
}
