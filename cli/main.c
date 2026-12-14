#include "istle.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The istle executable: the core plus the bundled plugins. */

istle_init istle_stdout_init;
istle_init istle_repl_init;

enum { EXIT_USAGE = 2 };

static void report(const char *message) {
    fflush(stdout); /* keeps the program's output ahead of the message */
    fprintf(stderr, "%s\n", message);
}

/* Returns the whole file, or NULL with errno set. */
static char *read_file(const char *path, size_t *length) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    size_t capacity = 4096;
    char *bytes = malloc(capacity);
    *length = 0;
    while (bytes != NULL) {
        *length += fread(bytes + *length, 1, capacity - *length, file);
        if (*length < capacity) {
            break;
        }
        capacity *= 2;
        char *larger = realloc(bytes, capacity);
        if (larger == NULL) {
            free(bytes);
        }
        bytes = larger;
    }
    int error = errno; /* free and fclose may change it */
    if (bytes != NULL && ferror(file)) {
        free(bytes);
        bytes = NULL;
    }
    fclose(file);
    errno = error;
    return bytes;
}

static int run(const char *name, const char *source, size_t length) {
    istle_context *context = istle_context_create();
    int exit_status = EXIT_SUCCESS;
    if (istle_plugin_load(context, istle_stdout_init) != ISTLE_OK ||
        istle_plugin_load(context, istle_repl_init) != ISTLE_OK ||
        istle_evaluate(context, name, source, length, NULL) != ISTLE_OK) {
        report(istle_error_message(context));
        exit_status = EXIT_FAILURE;
    }
    istle_context_destroy(context);
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "istle: cannot write to standard output\n");
        exit_status = EXIT_FAILURE;
    }
    return exit_status;
}

static int run_file(const char *path) {
    size_t length;
    char *source = read_file(path, &length);
    if (source == NULL) {
        fprintf(stderr, "istle: cannot read %s: %s\n", path, strerror(errno));
        return EXIT_FAILURE;
    }
    int exit_status = run(path, source, length);
    free(source);
    return exit_status;
}

int main(int argc, char **argv) {
    static const char start_repl[] = "(repl)";
    switch (argc) {
    case 1:
        return run("istle", start_repl, strlen(start_repl));
    case 2:
        return run_file(argv[1]);
    default:
        fprintf(stderr, "usage: istle [file.ist]\n");
        return EXIT_USAGE;
    }
}
