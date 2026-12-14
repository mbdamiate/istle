#define _DEFAULT_SOURCE /* dup and dup2 */
#define _DARWIN_C_SOURCE

#include "istle.h"
#include "test.h"

#include <fcntl.h>
#include <string.h>
#include <unistd.h>

istle_init istle_stdout_init;

/* Standard output becomes a file open only for reading, so every write to it fails. */
static void test_write_failure(void) {
    istle_context *context = istle_context_create();
    CHECK(istle_plugin_load(context, istle_stdout_init) == ISTLE_OK);
    setvbuf(stdout, NULL, _IONBF, 0);
    int original = dup(STDOUT_FILENO);
    int unwritable = open("/dev/null", O_RDONLY);
    CHECK(original >= 0 && unwritable >= 0 && dup2(unwritable, STDOUT_FILENO) >= 0);

    static const char source[] = "(get (error-data (print 1)) :kind)";
    istle_value kind;
    istle_status status = istle_evaluate(context, "t", source, strlen(source), &kind);

    dup2(original, STDOUT_FILENO);
    close(original);
    close(unwritable);
    clearerr(stdout);
    const char *name = "";
    CHECK(status == ISTLE_OK && istle_get_keyword(context, kind, &name) == ISTLE_OK);
    CHECK(strcmp(name, "write-failed") == 0);
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_write_failure);
    return test_report("stdout");
}
