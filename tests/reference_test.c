#include "internal.h"
#include "istle.h"
#include "test.h"

#include <stdlib.h>
#include <string.h>

/* Covers docs/reference.md: every global name of the core and of the bundled libraries is there. */

istle_init istle_event_loop_init;
istle_init istle_standard_streams_init;
istle_init istle_files_init;
istle_init istle_system_init;
istle_init istle_clock_init;
istle_init istle_randomness_init;
istle_init istle_networking_init;
istle_init istle_tls_init;
istle_init istle_text_init;
istle_init istle_json_init;
istle_init istle_binary_init;
istle_init istle_text_patterns_init;
istle_init istle_cryptography_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_http_init;
istle_init istle_websockets_init;
istle_init istle_dates_init;
istle_init istle_command_line_init;
istle_init istle_isolation_init;
istle_init istle_sqlite_init;
istle_init istle_compression_init;
istle_init istle_terminal_init;
istle_init istle_repl_init;

/* The whole file, ended by a null byte, or NULL if it cannot be read. */
static char *read_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    size_t capacity = 1 << 16;
    size_t length = 0;
    char *text = malloc(capacity);
    size_t count;
    while (text != NULL && (count = fread(text + length, 1, capacity - length - 1, file)) > 0) {
        length += count;
        if (capacity - length - 1 == 0) {
            capacity *= 2;
            char *larger = realloc(text, capacity);
            if (larger == NULL) {
                free(text);
            }
            text = larger;
        }
    }
    fclose(file);
    if (text != NULL) {
        text[length] = '\0';
    }
    return text;
}

/* Whether the document writes the name as code: `name`. */
static bool mentions(const char *document, const char *name) {
    char quoted[256];
    snprintf(quoted, sizeof quoted, "`%s`", name);
    return strstr(document, quoted) != NULL;
}

static void test_every_global_is_in_the_reference(void) {
    char *document = read_file("docs/reference.md");
    CHECK(document != NULL);
    if (document == NULL) {
        return;
    }
    istle_context *context = istle_context_create(NULL);
    istle_init *libraries[] = {
        istle_event_loop_init,    istle_standard_streams_init,
        istle_files_init,         istle_system_init,
        istle_clock_init,         istle_randomness_init,
        istle_networking_init,    istle_tls_init,
        istle_text_init,          istle_json_init,
        istle_binary_init,        istle_cryptography_init,
        istle_text_patterns_init, istle_prelude_init,
        istle_sequences_init,     istle_http_init,
        istle_dates_init,         istle_command_line_init,
        istle_isolation_init,     istle_sqlite_init,
        istle_websockets_init,    istle_compression_init,
        istle_terminal_init,      istle_repl_init,
    };
    for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
        CHECK(istle_library_load(context, libraries[i]) == ISTLE_OK);
    }
    CHECK(core_define_all_pending(context) == ISTLE_OK);
    size_t count = 0;
    for (size_t i = 0; i < context->bucket_count; i++) {
        for (const struct symbol *symbol = context->buckets[i]; symbol != NULL;
             symbol = symbol->next) {
            /* No program can write a name with a dot, such as those of patterns (ADR-044). */
            if (!symbol->defined || !symbol->shared || symbol->module != NULL ||
                strchr(symbol->name, '.') != NULL) {
                continue;
            }
            count++;
            if (!mentions(document, symbol->name)) {
                test_failures++;
                fprintf(stderr, "docs/reference.md does not mention `%s`\n", symbol->name);
            }
        }
    }
    CHECK(count > 100);
    /* The istle executable defines these itself. */
    CHECK(mentions(document, "program-arguments"));
    CHECK(mentions(document, "exit"));
    istle_context_destroy(context);
    free(document);
}

int main(void) {
    RUN(test_every_global_is_in_the_reference);
    return test_report("reference");
}
