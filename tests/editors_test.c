#include "internal.h"
#include "istle.h"
#include "test.h"

#include <stdlib.h>
#include <string.h>

/*
 * Covers editors/: each grammar colors every special form and every macro of the prelude. Given
 * paths, it covers those files instead, as make packages-test does with the colors of the static
 * site generator. The colors of the editors themselves are tested by make editors-test, which needs
 * them.
 */

istle_init istle_prelude_init;

/* The whole file, ended by a null byte, or NULL if it cannot be read. */
static char *read_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    size_t capacity = 1 << 16; /* each grammar is far smaller */
    char *text = malloc(capacity);
    if (text != NULL) {
        size_t length = fread(text, 1, capacity - 1, file);
        CHECK(length < capacity - 1);
        text[length] = '\0';
    }
    fclose(file);
    return text;
}

/* Whether a byte may be next to a name in the list of a grammar, such as "if" or \|if\|. Spaces and
 * the backquotes of a comment may not, so that prose does not count. */
static bool is_edge(char byte) { return byte != '\0' && strchr("\"'|()\\", byte) != NULL; }

static bool lists(const char *grammar, const char *name) {
    size_t length = strlen(name);
    for (const char *found = strstr(grammar, name); found != NULL;
         found = strstr(found + 1, name)) {
        if (found > grammar && is_edge(found[-1]) && is_edge(found[length])) {
            return true;
        }
    }
    return false;
}

static void test_names_are_found_only_whole(void) {
    CHECK(lists("(if|do)", "if"));
    CHECK(lists("'if\\|do'", "do"));
    CHECK(lists("\"unquote-splicing\" \"unquote\"", "unquote"));
    CHECK(!lists("\"unquote-splicing\"", "unquote"));
    CHECK(!lists("; what to do (if any)", "if"));
    CHECK(!lists("; what to do (if any)", "do"));
}

static const char *const editor_paths[] = {
    "editors/vscode/syntaxes/istle.tmLanguage.json",
    "editors/vim/syntax/istle.vim",
    "editors/tree-sitter/queries/highlights.scm",
    "editors/emacs/istle-mode.el",
};
static const char *const *paths = editor_paths;
static size_t path_count = sizeof editor_paths / sizeof editor_paths[0];

static void test_every_grammar_has_the_special_forms(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    CHECK(core_define_all_pending(context) == ISTLE_OK);
    for (size_t i = 0; i < path_count; i++) {
        char *grammar = read_file(paths[i]);
        CHECK(grammar != NULL);
        if (grammar == NULL) {
            continue;
        }
        size_t specials = 0;
        size_t macros = 0;
        for (size_t j = 0; j < context->bucket_count; j++) {
            for (const struct symbol *symbol = context->buckets[j]; symbol != NULL;
                 symbol = symbol->next) {
                bool macro = symbol->defined && symbol->macro && symbol->module == NULL;
                if (symbol->special == NOT_SPECIAL && !macro) {
                    continue;
                }
                if (macro) {
                    macros++;
                } else {
                    specials++;
                }
                if (!lists(grammar, symbol->name)) {
                    test_failures++;
                    fprintf(stderr, "%s does not color `%s`\n", paths[i], symbol->name);
                }
            }
        }
        CHECK(specials == SPECIAL_SOURCE_PATH); /* the last of them */
        CHECK(macros > 0);
        free(grammar);
    }
    istle_context_destroy(context);
}

int main(int argc, char **argv) {
    if (argc > 1) {
        paths = (const char *const *)argv + 1;
        path_count = (size_t)argc - 1;
    }
    RUN(test_names_are_found_only_whole);
    RUN(test_every_grammar_has_the_special_forms);
    return test_report("editors");
}
