#define _DEFAULT_SOURCE /* glibc hides fchmod and O_CLOEXEC from -std=c11 */

#include "repl.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The history on disk (ADR-051): an entry on each line, with its own line breaks as carriage
 * returns, which is the format of linenoise.
 */

static void replace_bytes(char *bytes, size_t length, char from, char to) {
    for (size_t i = 0; i < length; i++) {
        if (bytes[i] == from) {
            bytes[i] = to;
        }
    }
}

static int read_all(const char *path, struct text *text) {
    /* A pipe with no writer is empty, instead of blocking. */
    int file = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
    if (file < 0) {
        return errno == ENOENT ? 0 : errno;
    }
    char bytes[4096];
    ssize_t count;
    while ((count = read(file, bytes, sizeof bytes)) > 0) {
        repl_add(text, bytes, (size_t)count);
    }
    int error = count < 0 ? errno : 0;
    close(file);
    return error;
}

int history_open(const char *path) {
    struct text text = {0};
    int error = read_all(path, &text);
    line_editor_forget_history();
    size_t entries = 0;
    if (error == 0) {
        repl_add(&text, "\n", 1); /* the last entry may have been cut */
        char *entry = text.bytes;
        char *end = text.bytes + text.length;
        while (entry < end) {
            char *line_break = memchr(entry, '\n', (size_t)(end - entry));
            *line_break = '\0';
            replace_bytes(entry, (size_t)(line_break - entry), '\r', '\n');
            if (entry[0] != '\0') {
                linenoiseHistoryAdd(entry);
                entries++;
            }
            entry = line_break + 1;
        }
    }
    istle_free(text.bytes);
    if (entries > HISTORY_LIMIT && linenoiseHistorySave(path) != 0) {
        error = errno;
    }
    return error;
}

int history_write(const char *path, const char *entry) {
    int file = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOCTTY | O_NONBLOCK,
                    S_IRUSR | S_IWUSR);
    if (file < 0) {
        return errno;
    }
    struct stat status;
    if (fstat(file, &status) == 0 && S_ISREG(status.st_mode) &&
        (status.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
        fchmod(file, S_IRUSR | S_IWUSR);
    }
    struct text line = {0};
    repl_add(&line, entry, strlen(entry));
    replace_bytes(line.bytes, line.length, '\n', '\r');
    repl_add(&line, "\n", 1);
    /* In one piece, so that the entries of two sessions do not mix. */
    ssize_t written = write(file, line.bytes, line.length);
    int error = written < 0 ? errno : (size_t)written < line.length ? ENOSPC : 0;
    istle_free(line.bytes);
    close(file);
    return error;
}
