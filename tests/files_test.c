#define _DEFAULT_SOURCE /* mkdtemp and mkfifo */
#define _DARWIN_C_SOURCE

#include "istle.h"
#include "test.h"
#include "use.h"

#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* Covers libraries/files/, and reading and writing whole files with the prelude. */

istle_init istle_event_loop_init;
istle_init istle_files_init;
istle_init istle_prelude_init;

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual;
    size_t length;
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = istle_fault_message(context);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "got: %s\n", actual);
    }
    return same;
}

static istle_context *create_context(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK);
    CHECK(load_and_use(context, istle_files_init, "files") == ISTLE_OK);
    CHECK(istle_library_load(context, istle_prelude_init) == ISTLE_OK);
    return context;
}

/* The tests run inside an empty directory of their own. */

static void test_modes(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(write-all (files/open \"data\" :write) (buffer \"one\"))", "nil"));
    CHECK(gives(context, "(write-all (files/open \"data\" :append) (buffer \" two\"))", "nil"));
    CHECK(gives(context, "(read-all (files/open \"data\"))", "(buffer \"one two\")"));
    CHECK(gives(context, "(write-all (files/open \"data\" :write) (buffer \"3\"))", "nil"));
    CHECK(gives(context, "(read-all (files/open \"data\" :read))", "(buffer \"3\")"));
    CHECK(gives(context, "(files/open \"data\" :append)", "<file>"));
    CHECK(gives(context, "(write-all (files/open \"new\" :append) (buffer 255 0))", "nil"));
    CHECK(gives(context, "(read-all (files/open \"new\"))", "(buffer 255 0)"));
    CHECK(gives(context, "(files/open \"empty\" :write)", "<file>"));
    CHECK(gives(context, "(let (file (files/open \"empty\")) [(read file) (read-all file)])",
                "[nil (buffer)]"));
    CHECK(gives(context,
                "[(files/delete \"data\") (files/delete \"new\") (files/delete \"empty\")]",
                "[nil nil nil]"));
    istle_context_destroy(context);
}

static void test_existence(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(files/exists? \"data\")", "false"));
    CHECK(gives(context, "(do (close (files/open \"data\" :write)) (files/exists? \"data\"))",
                "true"));
    CHECK(gives(context, "(do (files/delete \"data\") (files/exists? \"data\"))", "false"));
    CHECK(gives(context, "(files/exists? \".\")", "false"));
    istle_context_destroy(context);
}

static void test_errors(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(files/open \"none\")",
                "(error :not-found \"cannot open none: No such file or directory\" "
                "(table :path \"none\"))"));
    CHECK(gives(context, "(files/delete \"none\")",
                "(error :not-found \"cannot delete none: No such file or directory\" "
                "(table :path \"none\"))"));
    CHECK(mkdir("folder", 0777) == 0);
    const char *on_directories[] = {"(files/open \"folder\")", "(files/open \"folder\" :write)",
                                    "(files/open \"folder\" :append)", "(files/delete \"folder\")"};
    for (size_t i = 0; i < sizeof on_directories / sizeof on_directories[0]; i++) {
        char source[128];
        snprintf(source, sizeof source, "(get (error-data %s) :kind)", on_directories[i]);
        CHECK(gives(context, source, ":is-directory"));
    }
    CHECK(rmdir("folder") == 0);
    if (geteuid() != 0) { /* nothing is denied to root */
        CHECK(gives(context, "(close (files/open \"secret\" :write))", "nil"));
        CHECK(chmod("secret", 0) == 0);
        CHECK(gives(context, "(get (error-data (files/open \"secret\")) :kind)",
                    ":permission-denied"));
        CHECK(gives(context, "(files/delete \"secret\")", "nil"));
    }
    CHECK(symlink("loop", "loop") == 0);
    CHECK(gives(context, "(get (error-data (files/open \"loop\")) :kind)", ":open-failed"));
    CHECK(gives(context, "(files/delete \"loop\")", "nil"));
#ifdef __linux__
    CHECK(gives(context,
                "(get (error-data (write (files/open \"/dev/full\" :write) (buffer 1))) :kind)",
                ":write-failed"));
#endif
    istle_context_destroy(context);
}

/* A path with a null byte, which the reader has no escape for. */
static void test_invalid_path(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(define path (string (buffer 97 0 98))) (length (buffer path))", "3"));
    CHECK(gives(context, "(get (error-data (files/open path)) :kind)", ":invalid-path"));
    CHECK(gives(context, "(get (error-data (files/delete path)) :message)",
                "\"a path cannot have a null byte\""));
    CHECK(gives(context, "(files/exists? path)", "false"));
    istle_context_destroy(context);
}

static void test_faults(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(files/open)",
                "t:1:1: files/open: expected a path and, optionally, a mode"));
    CHECK(gives(context, "(files/open 1)", "t:1:1: files/open: expected a string, got an integer"));
    CHECK(gives(context, "(files/open \"a\" 1)",
                "t:1:1: files/open: expected a keyword, got an integer"));
    CHECK(gives(context, "(files/open \"a\" :both)",
                "t:1:1: files/open: expected the mode :read, :write, :append, :create or "
                ":update"));
    CHECK(gives(context, "(files/delete)", "t:1:1: files/delete: expected a path"));
    CHECK(gives(context, "(files/delete nil)", "t:1:1: files/delete: expected a string, got nil"));
    CHECK(gives(context, "(files/exists? \"a\" \"b\")", "t:1:1: files/exists?: expected a path"));
    CHECK(gives(context, "(files/exists? :a)",
                "t:1:1: files/exists?: expected a string, got a keyword"));
    CHECK(gives(context, "(read (files/open \"a\" :write))",
                "t:1:1: cannot read from the stream file"));
    CHECK(gives(context, "(write (files/open \"a\") (buffer 1))",
                "t:1:1: cannot write to the stream file"));
    CHECK(gives(context, "(let (file (files/open \"a\")) (close file) (close file) (read file))",
                "t:1:56: cannot read from a closed stream"));
    CHECK(gives(context, "(files/delete \"a\")", "nil"));
    istle_context_destroy(context);
}

/* The lowest descriptor that is free, which tells whether another one is still open. */
static int next_descriptor(void) {
    int descriptor = open("/dev/null", O_RDONLY);
    close(descriptor);
    return descriptor;
}

static void test_release(void) {
    istle_context *context = create_context();
    int before = next_descriptor();
    CHECK(gives(context, "(do (files/open \"data\" :write) nil)", "nil"));
    CHECK(next_descriptor() == before);
    CHECK(gives(context, "(define file (files/open \"data\"))", "<file>"));
    CHECK(next_descriptor() != before);
    CHECK(gives(context, "(close file)", "nil"));
    CHECK(next_descriptor() == before);
    CHECK(gives(context, "(define file (files/open \"data\"))", "<file>"));
    CHECK(gives(context, "(files/delete \"data\")", "nil"));
    istle_context_destroy(context);
    CHECK(next_descriptor() <= before); /* the event loop is gone too */
}

/* Many pieces of different sizes, joined in the right order. */
static void test_large_file(void) {
    istle_context *context = create_context();
    enum { COUNT = 100000 };
    FILE *file = fopen("large", "wb");
    for (int i = 0; i < COUNT; i++) {
        fprintf(file, "%d\n", i);
    }
    fclose(file);
    CHECK(gives(context, "(define bytes (read-all (files/open \"large\"))) (length bytes)",
                "588890"));
    CHECK(gives(context, "(write-all (files/open \"copy\" :write) bytes)", "nil"));
    file = fopen("copy", "rb");
    bool same = file != NULL;
    char line[16];
    char expected[16];
    for (int i = 0; i < COUNT && same; i++) {
        snprintf(expected, sizeof expected, "%d\n", i);
        same = fgets(line, sizeof line, file) != NULL && strcmp(line, expected) == 0;
    }
    CHECK(same && fgetc(file) == EOF);
    if (file != NULL) {
        fclose(file);
    }
    CHECK(gives(context, "[(files/delete \"large\") (files/delete \"copy\")]", "[nil nil]"));
    istle_context_destroy(context);
}

/* A named pipe is not always ready, so a fiber that reads from one waits. */
static void test_named_pipe(void) {
    istle_context *context = create_context();
    CHECK(mkfifo("pipe", 0666) == 0);
    int both_ends = open("pipe", O_RDWR | O_NONBLOCK); /* so that it never ends */
    CHECK(both_ends >= 0);
    CHECK(
        gives(context,
              "(let (reader (start read (files/open \"pipe\")))"
              " (pause) (write-all (files/open \"pipe\" :append) (buffer \"late\")) (wait reader))",
              "(buffer \"late\")"));
    close(both_ends);
    CHECK(gives(context, "(files/delete \"pipe\")", "nil"));
    istle_context_destroy(context);
}

/* A full pipe makes the writer wait for the reader, many times. */
static void test_full_pipe(void) {
    istle_context *context = create_context();
    CHECK(mkfifo("pipe", 0666) == 0);
    CHECK(gives(context,
                "(define double (function (bytes n) (if (= n 0) bytes (double (buffer bytes bytes) "
                "(- n 1)))))"
                "(define in (files/open \"pipe\"))"
                "(define sent (double (buffer \"0123456789abcdef\") 16))"
                "(define writer (start (function () (let (out (files/open \"pipe\" :write))"
                "  (try (write-all out sent)) (close out)))))"
                "(pause)"
                "[(= (read-all in) sent) (wait writer)]",
                "[true nil]"));
    CHECK(gives(context, "(files/delete \"pipe\")", "nil"));
    istle_context_destroy(context);
}

static const char kind_of_write[] =
    "(let (result (write-all out (buffer \"0123456789\")))"
    "  (if (error? result) (get (error-data result) :kind) result))";

/* The process must ignore SIGPIPE, or the write ends it. */
static void test_broken_pipe(void) {
    istle_context *context = create_context();
    CHECK(mkfifo("pipe", 0666) == 0);
    CHECK(gives(context, "(define in (files/open \"pipe\"))", "<file>"));
    CHECK(gives(context, "(define out (files/open \"pipe\" :write))", "<file>"));
    CHECK(gives(context, kind_of_write, "nil"));
    CHECK(gives(context, "(close in)", "nil"));
    CHECK(gives(context, kind_of_write, ":write-failed"));
    CHECK(gives(context, "(close out)", "nil"));
    /* Without a reader, a pipe does not even open for writing. */
    CHECK(gives(context, "(get (error-data (files/open \"pipe\" :write)) :kind)", ":open-failed"));
    CHECK(gives(context, "(files/delete \"pipe\")", "nil"));
    istle_context_destroy(context);
}

/* Sets how much of something the process can use, and gives the previous limit. */
static struct rlimit set_limit(int resource, rlim_t limit) {
    struct rlimit previous;
    CHECK(getrlimit(resource, &previous) == 0);
    struct rlimit changed = {.rlim_cur = limit, .rlim_max = previous.rlim_max};
    CHECK(setrlimit(resource, &changed) == 0);
    return previous;
}

/* A file that cannot grow stands for a full disk: part of the buffer goes in, and then nothing. */
static void test_size_limit(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(define out (files/open \"data\" :write))", "<file>"));
    struct rlimit previous = set_limit(RLIMIT_FSIZE, 15);
    CHECK(gives(context, kind_of_write, "nil"));
    CHECK(gives(context, kind_of_write, ":write-failed"));
    CHECK(setrlimit(RLIMIT_FSIZE, &previous) == 0);
    CHECK(gives(context, "(read-all (files/open \"data\"))", "(buffer \"012345678901234\")"));
    /* The stream still works once there is room. */
    CHECK(gives(context, kind_of_write, "nil"));
    CHECK(gives(context, "(length (read-all (files/open \"data\")))", "25"));
    CHECK(gives(context, "(files/delete \"data\")", "nil"));
    istle_context_destroy(context);
}

static void test_descriptor_limit(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(define file (files/open \"data\" :write))", "<file>"));
    struct rlimit previous = set_limit(RLIMIT_NOFILE, (rlim_t)next_descriptor());
    CHECK(gives(context, "(get (error-data (files/open \"data\")) :kind)", ":open-failed"));
    istle_context *other = istle_context_create(NULL);
    CHECK(istle_library_load(other, istle_event_loop_init) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(other), "event-loop: cannot create the queue of events") == 0);
    istle_context_destroy(other);
    /* Closing a file makes room for another one. */
    CHECK(gives(context, "(close file) (files/open \"data\")", "<file>"));
    CHECK(setrlimit(RLIMIT_NOFILE, &previous) == 0);
    CHECK(gives(context, "(files/delete \"data\")", "nil"));
    istle_context_destroy(context);
}

#ifdef __linux__
/* The first page of the memory of a process is never there. */
static void test_failed_read(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(get (error-data (read-all (files/open \"/proc/self/mem\"))) :kind)",
                ":read-failed"));
    istle_context_destroy(context);
}
#endif

/* Both functions pass on the errors of the stream, and write-all refuses what is not a buffer. */
static void test_whole_streams(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(read-all 5)", "t:1:1: read: expected a stream, got an integer"));
    CHECK(gives(context, "(write-all (files/open \"a\" :write) \"text\")",
                "t:1:1: write: expected a buffer, got a string"));
    CHECK(gives(context, "(files/delete \"a\")", "nil"));
    istle_context_destroy(context);
}

static void test_directories(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(files/list-directory \".\")", "[]"));
    CHECK(gives(context,
                "[(files/create-directory \"b\") (files/create-directory \"a\") "
                "(files/create-directory \"b/c\")]",
                "[nil nil nil]"));
    CHECK(gives(context, "(close (files/open \"é\" :write))", "nil"));
    CHECK(gives(context, "(files/list-directory \".\")", "[\"a\" \"b\" \"é\"]"));
    CHECK(gives(context, "(files/list-directory \"b\")", "[\"c\"]"));
    CHECK(gives(context, "(get (error-data (files/create-directory \"a\")) :kind)",
                ":already-exists"));
    CHECK(gives(context, "(get (error-data (files/create-directory \"none/d\")) :kind)",
                ":not-found"));
    CHECK(gives(context, "(files/delete-directory \"b\")",
                "(error :not-empty \"cannot delete b: Directory not empty\" (table :path \"b\"))"));
    CHECK(gives(context, "(get (error-data (files/delete-directory \"é\")) :kind)", ":not-found"));
    CHECK(gives(context, "(get (error-data (files/list-directory \"é\")) :kind)", ":not-found"));
    CHECK(gives(context, "(get (error-data (files/list-directory \"none\")) :kind)", ":not-found"));
    CHECK(gives(context,
                "[(files/delete-directory \"b/c\") (files/delete-directory \"b\") "
                "(files/delete-directory \"a\")]",
                "[nil nil nil]"));
    CHECK(gives(context, "(get (error-data (files/delete-directory \"a\")) :kind)", ":not-found"));
#ifdef __linux__ /* macOS refuses such names */
    /* A name that is not text cannot be a string. */
    CHECK(close(open("\xff", O_WRONLY | O_CREAT, 0666)) == 0);
    CHECK(gives(context, "(get (error-data (files/list-directory \".\")) :kind)", ":invalid-text"));
    CHECK(unlink("\xff") == 0);
#endif
    CHECK(gives(context, "(files/delete \"é\")", "nil"));
    CHECK(gives(context, "(get (error-data (files/list-directory (string (buffer 97 0)))) :kind)",
                ":invalid-path"));
    istle_context_destroy(context);
}

static void test_rename(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(write-all (files/open \"a\" :write) (buffer \"one\"))", "nil"));
    CHECK(gives(context, "(write-all (files/open \"b\" :write) (buffer \"two\"))", "nil"));
    CHECK(gives(context, "(files/rename \"a\" \"b\")", "nil"));
    CHECK(gives(context, "[(files/exists? \"a\") (read-all (files/open \"b\"))]",
                "[false (buffer \"one\")]"));
    CHECK(gives(context, "(files/rename \"a\" \"c\")",
                "(error :not-found \"cannot rename a: No such file or directory\" "
                "(table :path \"a\"))"));
    CHECK(gives(context, "(files/create-directory \"d\")", "nil"));
    CHECK(gives(context, "(files/rename \"d\" \"e\")", "nil"));
    CHECK(gives(context, "(files/list-directory \".\")", "[\"b\" \"e\"]"));
    CHECK(gives(context, "(get (error-data (files/rename \"b\" (string (buffer 0)))) :kind)",
                ":invalid-path"));
    CHECK(gives(context, "[(files/delete \"b\") (files/delete-directory \"e\")]", "[nil nil]"));
    istle_context_destroy(context);
}

static void test_details(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(write-all (files/open \"a\" :write) (buffer \"12345\"))", "nil"));
    CHECK(gives(context, "(files/create-directory \"d\")", "nil"));
    CHECK(gives(context,
                "(define details (files/details \"a\"))"
                "[(get details :kind) (get details :size)]",
                "[:file 5]"));
    /* The time of the last change is that of the clock, in milliseconds. */
    struct stat status;
    CHECK(stat("a", &status) == 0);
    char expected[64];
    snprintf(expected, sizeof expected, "%lld", (long long)status.st_mtime);
    CHECK(gives(context, "(quotient (get details :modified) 1000)", expected));
    CHECK(gives(context, "(get (files/details \"d\") :kind)", ":directory"));
    CHECK(gives(context, "(get (files/details \"/dev/null\") :kind)", ":other"));
    CHECK(gives(context, "(get (error-data (files/details \"none\")) :kind)", ":not-found"));
    CHECK(gives(context, "(get (error-data (files/details \"a/b\")) :kind)", ":not-found"));
    CHECK(symlink("a", "link") == 0);
    CHECK(gives(context, "(get (files/details \"link\") :size)", "5"));
    CHECK(gives(context,
                "[(files/delete \"link\") (files/delete \"a\") (files/delete-directory \"d\")]",
                "[nil nil nil]"));
    istle_context_destroy(context);
}

/* A symbolic link described as itself, also when it leads nowhere. */
static void test_symbolic_link_details(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(files/create-directory \"d\")", "nil"));
    CHECK(symlink("d", "link") == 0 && symlink("none", "broken") == 0);
    CHECK(gives(context,
                "(map (function (path) (get (files/details path :itself) :kind)) "
                "[\"d\" \"link\" \"broken\" \"/dev/null\"])",
                "[:directory :symbolic-link :symbolic-link :other]"));
    CHECK(gives(context, "(get (files/details \"link\") :kind)", ":directory"));
    CHECK(gives(context, "(get (error-data (files/details \"broken\")) :kind)", ":not-found"));
    CHECK(
        gives(context, "(get (error-data (files/details \"none\" :itself)) :kind)", ":not-found"));
    CHECK(gives(context,
                "[(files/delete \"link\") (files/delete \"broken\") "
                "(files/delete-directory \"d\")]",
                "[nil nil nil]"));
    istle_context_destroy(context);
}

static void test_create_directories(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "[(files/create-directories \"a/b//c/\") (files/create-directories \"a/b/c\") "
                "(files/create-directories \"a/d/../e\") (files/create-directories \"/\") "
                "(files/create-directories \".\")]",
                "[nil nil nil nil nil]"));
    CHECK(gives(context, "[(files/list-directory \"a\") (files/list-directory \"a/b\")]",
                "[[\"b\" \"d\" \"e\"] [\"c\"]]"));
    CHECK(gives(context, "(close (files/open \"file\" :write))", "nil"));
    CHECK(gives(context, "(files/create-directories \"file\")",
                "(error :not-directory \"cannot create file: Not a directory\" "
                "(table :path \"file\"))"));
    CHECK(gives(context, "(get (error-data (files/create-directories \"file/x/y\")) :context)",
                "(table :path \"file\")"));
    /* A link to a directory is one, and what leads nowhere is in the way. */
    CHECK(symlink("a", "link") == 0 && symlink("none", "broken") == 0);
    CHECK(gives(context,
                "[(files/create-directories \"link\") (files/create-directories \"link/f/g\") "
                "(get (files/details \"a/f/g\") :kind)]",
                "[nil nil :directory]"));
    CHECK(gives(context, "(get (error-data (files/create-directories \"broken/x\")) :kind)",
                ":not-directory"));
    CHECK(gives(context, "(get (error-data (files/create-directories \"\")) :kind)", ":not-found"));
    CHECK(gives(context,
                "(get (error-data (files/create-directories (string (buffer 97 0)))) :kind)",
                ":invalid-path"));
    /* What was created before a failure stays. */
    static char source[600];
    int length = snprintf(source, sizeof source,
                          "[(get (error-data (files/create-directories \"kept/%0300d/x\")) :kind) "
                          "(files/list-directory \"kept\")]",
                          0);
    CHECK(length > 0 && (size_t)length < sizeof source);
    CHECK(gives(context, source, "[:create-failed []]"));
    if (geteuid() != 0) { /* the system refuses nothing to root */
        CHECK(chmod("kept", 0555) == 0);
        CHECK(gives(context, "(get (error-data (files/create-directories \"kept/x/y\")) :kind)",
                    ":permission-denied"));
        CHECK(chmod("kept", 0777) == 0);
    }
    CHECK(gives(context,
                "[(files/delete \"link\") (files/delete \"broken\") (files/delete \"file\") "
                "(files/delete-tree \"kept\") (files/delete-tree \"a\")]",
                "[nil nil nil nil nil]"));
    istle_context_destroy(context);
}

static void test_delete_tree(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(files/create-directories \"t/a/b\")", "nil"));
    CHECK(gives(context, "(close (files/open \"t/a/x\" :write))", "nil"));
    CHECK(gives(context, "(close (files/open \"kept\" :write))", "nil"));
    CHECK(symlink("../../kept", "t/a/link") == 0 && symlink("t", "link") == 0);
    CHECK(gives(context, "(files/delete-tree \"link/\")",
                "(error :not-directory \"cannot delete link: Not a directory\" "
                "(table :path \"link\"))"));
    CHECK(
        gives(context, "(get (error-data (files/delete-tree \"kept\")) :kind)", ":not-directory"));
    CHECK(gives(context, "(files/delete-tree \"t/\")", "nil"));
    CHECK(gives(context, "(files/list-directory \".\")", "[\"kept\" \"link\"]"));
    CHECK(gives(context, "[(files/delete \"kept\") (files/delete \"link\")]", "[nil nil]"));
    CHECK(gives(context,
                "(map (function (path) (get (error-data (files/delete-tree path)) :kind)) "
                "[\"t\" \"none/t\" \"\" \"/\" \".\" \"t/..\" (string (buffer 97 0))])",
                "[:not-found :not-found :invalid-path :invalid-path :invalid-path :invalid-path "
                ":invalid-path]"));
    if (geteuid() != 0) {
        CHECK(gives(context, "(files/create-directories \"t/é/b\")", "nil"));
        CHECK(chmod("t/é", 0555) == 0);
        CHECK(gives(context, "(files/delete-tree \"t\")",
                    "(error :permission-denied \"cannot delete t/é/b: Permission denied\" "
                    "(table :path \"t/é/b\"))"));
        CHECK(chmod("t/é", 0777) == 0);
        CHECK(gives(context, "(files/delete-tree \"t\")", "nil"));
    }
#ifdef __linux__ /* macOS refuses such names */
    CHECK(mkdir("t", 0777) == 0 && mkdir("t/a", 0777) == 0 && mkdir("t/a/\xff", 0777) == 0);
    CHECK(mkdir("t/a/\xff/b", 0777) == 0);
    if (geteuid() != 0) { /* the error has the closest path that is text */
        CHECK(chmod("t/a/\xff", 0555) == 0);
        CHECK(gives(context, "(files/delete-tree \"t\")",
                    "(error :permission-denied \"cannot delete t/a: Permission denied\" "
                    "(table :path \"t/a\"))"));
        CHECK(chmod("t/a/\xff", 0777) == 0);
    }
    CHECK(gives(context, "(files/delete-tree \"t\")", "nil"));
#endif
    istle_context_destroy(context);
}

static void test_new_faults(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(files/list-directory)", "t:1:1: files/list-directory: expected a path"));
    CHECK(gives(context, "(files/details 1)",
                "t:1:1: files/details: expected a string, got an integer"));
    CHECK(gives(context, "(files/rename \"a\")", "t:1:1: files/rename: expected two paths"));
    CHECK(gives(context, "(files/details)",
                "t:1:1: files/details: expected a path and, optionally, :itself"));
    CHECK(gives(context, "(files/details \"a\" :other)",
                "t:1:1: files/details: expected the option :itself"));
    CHECK(gives(context, "(files/details \"a\" 1)",
                "t:1:1: files/details: expected a keyword, got an integer"));
    CHECK(gives(context, "(files/create-directories)",
                "t:1:1: files/create-directories: expected a path"));
    CHECK(gives(context, "(files/delete-tree \"a\" \"b\")",
                "t:1:1: files/delete-tree: expected a path"));
    CHECK(gives(context, "(files/delete-tree 1)",
                "t:1:1: files/delete-tree: expected a string, got an integer"));
    istle_context_destroy(context);
}

static void test_create_and_update(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(get (error-data (files/open \"a\" :update)) :kind)", ":not-found"));
    CHECK(gives(context, "(write-all (files/open \"a\" :create) (buffer \"hello\"))", "nil"));
    CHECK(gives(context, "(get (error-data (files/open \"a\" :create)) :kind)", ":already-exists"));
    CHECK(gives(context, "(get (error-data (files/open \".\" :update)) :kind)", ":is-directory"));
    /* Reading and writing go on from the same place, and nothing is removed. */
    CHECK(gives(context,
                "(let (file (files/open \"a\" :update))"
                "  [(write file (buffer \"J\")) (read file) (write file (buffer \"!\"))])",
                "[(buffer) (buffer \"ello\") (buffer)]"));
    CHECK(gives(context, "(read-all (files/open \"a\"))", "(buffer \"Jello!\")"));
    CHECK(gives(context, "(files/delete \"a\")", "nil"));
    istle_context_destroy(context);
}

static void test_positions(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(write-all (files/open \"a\" :create) (buffer \"0123456789\"))", "nil"));
    CHECK(gives(context, "(define file (files/open \"a\" :update))", "<file>"));
    CHECK(gives(context,
                "[(files/read-at file 2 3) (files/read-at file 8 5) (files/read-at file 10 1)]",
                "[(buffer \"234\") (buffer \"89\") nil]"));
    CHECK(gives(context,
                "[(files/read-at file 0 0) (files/read-at file 99 0) (files/read-at file 99 1)]",
                "[(buffer) (buffer) nil]"));
    /* A count far beyond the file takes no memory for it. */
    CHECK(gives(context, "(files/read-at file 7 9223372036854775807)", "(buffer \"789\")"));
    CHECK(gives(context,
                "[(files/write-at file 4 (buffer \"xy\")) (files/write-at file 0 (buffer))]",
                "[nil nil]"));
    /* The position of the stream stays where it was. */
    CHECK(gives(context, "(read file)", "(buffer \"0123xy6789\")"));
    CHECK(gives(context, "(files/write-at file 12 (buffer \"z\"))", "nil"));
    CHECK(gives(context, "(= (files/read-at file 9 9) (buffer 57 0 0 122))", "true"));
    CHECK(gives(context,
                "(get (error-data (files/write-at file 9223372036854775807 (buffer 1))) :kind)",
                ":write-failed"));
    istle_context_destroy(context);
    CHECK(unlink("a") == 0);
}

/* More than the first capacity of files/read-at, so it grows. */
static void test_large_read_at(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define double (function (bytes n) (if (= n 0) bytes (double (buffer bytes bytes) "
                "(- n 1)))))"
                "(define sent (double (buffer \"0123456789abcdef\") 14))"
                "(define file (files/open \"a\" :write))"
                "(files/write-at file 5 sent)",
                "nil"));
    CHECK(gives(
        context,
        "(define file (files/open \"a\"))"
        "[(= (files/read-at file 5 (length sent)) sent) (= (files/read-at file 5 999999999) sent)"
        " (length (files/read-at file 0 200000))]",
        "[true true 200000]"));
    istle_context_destroy(context);
    CHECK(unlink("a") == 0);
}

/* A log whose last record was cut short loses it, and goes on at the new end. */
static void test_resize(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(define log (files/open \"log\" :append))", "<file>"));
    CHECK(gives(context, "(write-all log (buffer \"one\\ntwo\\nthr\"))", "nil"));
    CHECK(gives(context, "[(files/resize log 8) (write-all log (buffer \"3\\n\"))]", "[nil nil]"));
    CHECK(gives(context, "(read-all (files/open \"log\"))", "(buffer \"one\\ntwo\\n3\\n\")"));
    CHECK(gives(context, "(files/resize log 12)", "nil"));
    CHECK(gives(context, "(= (files/read-at (files/open \"log\") 10 9) (buffer 0 0))", "true"));
    struct rlimit previous = set_limit(RLIMIT_FSIZE, 15);
    CHECK(gives(context, "(get (error-data (files/resize log 16)) :kind)", ":resize-failed"));
    CHECK(setrlimit(RLIMIT_FSIZE, &previous) == 0);
    istle_context_destroy(context);
    CHECK(unlink("log") == 0);
}

static void test_faults_of_open_files(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(define out (files/open \"a\" :append)) (define in (files/open \"a\"))",
                "<file>"));
    CHECK(gives(context, "(define gone (files/open \"a\")) (close gone)", "nil"));
    static const char *const cases[][2] = {
        {"(files/read-at in 0)", "files/read-at: expected a file, a position and a count of bytes"},
        {"(files/read-at 1 0 0)",
         "files/read-at: expected a resource of the type file, got an integer"},
        {"(files/read-at in :a 0)", "files/read-at: expected an integer, got a keyword"},
        {"(files/read-at in -1 0)", "files/read-at: the position cannot be negative"},
        {"(files/read-at in 0 -1)", "files/read-at: the count cannot be negative"},
        {"(files/read-at out 0 1)", "files/read-at: the file is not open for reading"},
        {"(files/read-at gone 0 1)", "files/read-at: the file is closed"},
        {"(files/write-at in 0)", "files/write-at: expected a file, a position and a buffer"},
        {"(files/write-at in 0 (buffer))", "files/write-at: the file is not open for writing"},
        {"(files/write-at out 0 (buffer))",
         "files/write-at: a file open with :append only grows at its end"},
        {"(files/write-at out 0 \"a\")", "files/write-at: expected a buffer, got a string"},
        {"(files/resize out)", "files/resize: expected a file and a size"},
        {"(files/resize out -1)", "files/resize: the size cannot be negative"},
        {"(files/resize in 0)", "files/resize: the file is not open for writing"},
        {"(files/lock)", "files/lock: expected a file"},
        {"(files/lock gone)", "files/lock: the file is closed"},
        {"(files/persist)", "files/persist: expected a file"},
        {"(files/persist \"a\")",
         "files/persist: expected a resource of the type file, got a string"},
        {"(files/persist gone)", "files/persist: the file is closed"},
        {"(files/persist-directory)", "files/persist-directory: expected a path"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char expected[128];
        snprintf(expected, sizeof expected, "t:1:1: %s", cases[i][1]);
        CHECK(gives(context, cases[i][0], expected));
    }
    istle_context_destroy(context);
    CHECK(unlink("a") == 0);
}

/* A thread may still hold its copy of a descriptor for a moment. */
static bool descriptors_return_to(int expected) {
    for (int i = 0; i < 3000 && next_descriptor() > expected; i++) {
        usleep(10000);
    }
    return next_descriptor() <= expected;
}

static void make_large_tree(void) {
    CHECK(mkdir("large", 0777) == 0);
    for (int i = 0; i < 8000; i++) {
        char path[32];
        snprintf(path, sizeof path, "large/%d", i);
        CHECK(close(open(path, O_WRONLY | O_CREAT, 0666)) == 0);
    }
}

/* Other fibers run meanwhile, and one that is cancelled or out of steps deletes nothing more. */
static void test_large_tree(void) {
    make_large_tree();
    istle_context *context = create_context();
    int before = next_descriptor();
    CHECK(gives(context,
                "(define left (function () (length (files/list-directory \"large\"))))"
                "(define fiber (start files/delete-tree \"large\")) (pause)"
                "(define first-left (left)) (pause) (define next-left (left))"
                "(cancel fiber) (pause) (pause)"
                "[(> 8000 first-left) (> first-left next-left) (> next-left 0) "
                "(= (left) next-left)]",
                "[true true true true]"));
    CHECK(gives(context, "(define fiber nil)", "nil"));
    CHECK(descriptors_return_to(before));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 100) == ISTLE_OK);
    CHECK(gives(context, "(files/delete-tree \"large\")", "t:1:1: the limit of steps was reached"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 0) == ISTLE_OK);
    CHECK(gives(context, "(> (left) 0)", "true"));
    CHECK(descriptors_return_to(before));
    CHECK(gives(context, "(files/delete-tree \"large\")", "nil"));
    istle_context_destroy(context);
}

static void test_persist(void) {
    istle_context *context = create_context();
    int before = next_descriptor();
    CHECK(gives(context, "(define file (files/open \"a\" :create))", "<file>"));
    CHECK(gives(context, "(write-all file (buffer \"text\"))", "nil"));
    CHECK(gives(context, "[(files/persist file) (files/persist file)]", "[nil nil]"));
    CHECK(gives(context, "(files/persist (files/open \"a\"))", "nil"));
    CHECK(gives(context, "(files/persist-directory \".\")", "nil"));
    CHECK(gives(context, "(get (error-data (files/persist-directory \"none\")) :kind)",
                ":not-found"));
    CHECK(gives(context, "(get (error-data (files/persist-directory \"a\")) :kind)", ":not-found"));
    CHECK(gives(context, "(get (error-data (files/persist-directory (string (buffer 0)))) :kind)",
                ":invalid-path"));
    CHECK(gives(context, "(close file)", "nil"));
    CHECK(descriptors_return_to(before));
    istle_context_destroy(context);
    CHECK(unlink("a") == 0);
}

/*
 * A fiber counts its turns while others wait for the disk. Those that share a trip end in the same
 * turn or the one after it, while a hundred trips, one at a time, would end in as many turns.
 */
static void test_shared_trips(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define file (files/open \"a\" :create))"
                "(define turns (cell 0))"
                "(define done (cell false))"
                "(define counter (start (function () (loop ()"
                "  (if (cell-value done) nil"
                "    (do (set-cell turns (+ 1 (cell-value turns))) (pause) (again)))))))"
                "(define save (function () (do (try (write-all file (buffer \"line\\n\")))"
                "  (try (files/persist file)) (cell-value turns))))"
                "(define start-many (function (n) (if (= n 0) [] (append (start-many (- n 1)) "
                "(start save)))))"
                "(define savers (start-many 100))"
                "(define ends (loop (i 0 all []) (if (= i 100) all"
                "  (again (+ i 1) (append all (wait (get savers i)))))))"
                "(set-cell done true)"
                "(wait counter)",
                "nil"));
    CHECK(gives(context, "(> (get ends 0) 0)", "true"));
    CHECK(gives(context,
                "(< (loop (i 1 different 1) (if (= i 100) different"
                "  (again (+ i 1) (if (= (get ends i) (get ends (- i 1))) different"
                "    (+ different 1))))) 50)",
                "true"));
    CHECK(gives(context, "(get (files/details \"a\") :size)", "500"));
    istle_context_destroy(context);
    CHECK(unlink("a") == 0);
}

/* A device never reaches a disk. The descriptor then stands for a file that would. */
static void test_failed_persist(void) {
    istle_context *context = create_context();
    int descriptor = next_descriptor();
    CHECK(gives(context, "(define file (files/open \"/dev/null\"))", "<file>"));
    CHECK(gives(context,
                "(define kind (function () (get (error-data (files/persist file)) :kind)))"
                "(kind)",
                ":persist-failed"));
    int other = open("a", O_RDWR | O_CREAT, 0666);
    CHECK(other >= 0 && dup2(other, descriptor) == descriptor);
    CHECK(close(other) == 0);
    CHECK(gives(context, "(kind)", ":persist-failed"));
    CHECK(gives(context, "(get (error-data (files/persist file)) :context)",
                "(table :path \"/dev/null\")"));
    CHECK(gives(context, "(files/persist (files/open \"a\"))", "nil"));
    istle_context_destroy(context);
    CHECK(unlink("a") == 0);
}

/* Without descriptors no trip starts, which says nothing about the file. */
static void test_persist_without_descriptors(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(define file (files/open \"a\" :create))", "<file>"));
    int free_descriptor = next_descriptor();
    for (int room = 0; room < 3; room++) {
        struct rlimit previous = set_limit(RLIMIT_NOFILE, (rlim_t)(free_descriptor + room));
        CHECK(gives(context, "(get (error-data (files/persist file)) :kind)", ":persist-failed"));
        CHECK(setrlimit(RLIMIT_NOFILE, &previous) == 0);
        CHECK(next_descriptor() == free_descriptor);
    }
    CHECK(gives(context, "(files/persist file)", "nil"));
    istle_context_destroy(context);
    CHECK(unlink("a") == 0);
}

/*
 * Cancelling, closing and ending the program while fibers wait for the disk. On a fast disk, some
 * trips end first, and then the fiber ended well before it was cancelled or the file closed.
 */
static void test_abandoned_persist(void) {
    istle_context *context = create_context();
    int before = next_descriptor();
    for (int i = 0; i < 50; i++) {
        CHECK(
            gives(context,
                  "(define file (files/open \"a\" :write))"
                  "(define waiting (start files/persist file))"
                  "(define directory (start files/persist-directory \".\"))"
                  "(pause) (cancel waiting) (cancel directory)"
                  "(define left-well? (function (fiber) (let (outcome (wait fiber))"
                  "  (if (error? outcome) (= (get (error-data outcome) :kind) :cancelled)"
                  "    (= outcome nil)))))"
                  "[(left-well? waiting) (left-well? directory) (files/persist file) (close file)]",
                  "[true true nil nil]"));
    }
    CHECK(descriptors_return_to(before));
    /* The second fiber needs a trip of its own, which cannot start once the file is closed. */
    static const char closing[] = "(define file (files/open \"a\" :write))"
                                  "(define first-fiber (start files/persist file))"
                                  "(define second-fiber (start files/persist file))"
                                  "(pause) (close file) (wait second-fiber)";
    istle_value outcome;
    if (istle_evaluate(context, "t", closing, strlen(closing), &outcome) == ISTLE_OK) {
        CHECK(istle_type_of(outcome) == ISTLE_NIL);
    } else {
        CHECK(strstr(istle_fault_message(context), "files/persist: the file is closed") != NULL);
    }
    istle_context_destroy(context);
    for (int i = 0; i < 50; i++) {
        context = create_context();
        CHECK(gives(context,
                    "(define file (files/open \"a\" :write)) (start files/persist file)"
                    "(start files/persist-directory \".\") (pause)",
                    "nil"));
        istle_context_destroy(context);
    }
    CHECK(descriptors_return_to(before));
    CHECK(unlink("a") == 0);
}

/* Whether another process can take the lock. Between two opens of one process it is the same. */
static bool can_lock(const char *path) {
    pid_t child = fork();
    if (child == 0) {
        int descriptor = open(path, O_RDONLY);
        _exit(descriptor >= 0 && flock(descriptor, LOCK_EX | LOCK_NB) == 0 ? 0 : 1);
    }
    int status = 0;
    CHECK(child > 0 && waitpid(child, &status, 0) == child);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static void test_lock(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(define file (files/open \"a\" :create))", "<file>"));
    CHECK(can_lock("a"));
    CHECK(gives(context, "[(files/lock file) (files/lock file)]", "[nil nil]"));
    CHECK(!can_lock("a"));
    CHECK(gives(context, "(define other (files/open \"a\")) (files/lock other)",
                "(error :already-locked \"cannot lock a: it is locked already\" "
                "(table :path \"a\"))"));
    /* A trip to the disk that goes on does not keep the lock. */
    CHECK(gives(context,
                "(define waiting (start files/persist file)) (pause) (cancel waiting)"
                "(close file)",
                "nil"));
    CHECK(can_lock("a"));
    CHECK(gives(context, "(files/lock other)", "nil"));
    CHECK(!can_lock("a"));
    CHECK(gives(context, "(define other nil)", "nil"));
    CHECK(can_lock("a"));

    /* A process that holds the lock and is killed. */
    int ends[2];
    CHECK(pipe(ends) == 0);
    pid_t child = fork();
    if (child == 0) {
        int descriptor = open("a", O_RDONLY);
        char byte = flock(descriptor, LOCK_EX | LOCK_NB) == 0 ? 'y' : 'n';
        if (write(ends[1], &byte, 1) == 1) {
            pause();
        }
        _exit(1);
    }
    char byte = 'n';
    CHECK(child > 0 && read(ends[0], &byte, 1) == 1 && byte == 'y');
    CHECK(gives(context,
                "(define file (files/open \"a\")) (get (error-data (files/lock file)) :kind)",
                ":already-locked"));
    CHECK(kill(child, SIGKILL) == 0 && waitpid(child, NULL, 0) == child);
    CHECK(gives(context, "(files/lock file)", "nil"));
    close(ends[0]);
    close(ends[1]);
    istle_context_destroy(context);
    CHECK(unlink("a") == 0);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGXFSZ, SIG_IGN);
    char directory[] = "/tmp/istle-files-XXXXXX";
    if (mkdtemp(directory) == NULL || chdir(directory) != 0) {
        perror("files: cannot use a temporary directory");
        return 1;
    }
    RUN(test_modes);
    RUN(test_existence);
    RUN(test_errors);
    RUN(test_invalid_path);
    RUN(test_faults);
    RUN(test_release);
    RUN(test_large_file);
    RUN(test_named_pipe);
    RUN(test_full_pipe);
    RUN(test_broken_pipe);
    RUN(test_size_limit);
    RUN(test_descriptor_limit);
#ifdef __linux__
    RUN(test_failed_read);
#endif
    RUN(test_whole_streams);
    RUN(test_directories);
    RUN(test_rename);
    RUN(test_details);
    RUN(test_new_faults);
    RUN(test_symbolic_link_details);
    RUN(test_create_directories);
    RUN(test_delete_tree);
    RUN(test_large_tree);
    RUN(test_create_and_update);
    RUN(test_positions);
    RUN(test_large_read_at);
    RUN(test_resize);
    RUN(test_faults_of_open_files);
    RUN(test_persist);
    RUN(test_shared_trips);
    RUN(test_failed_persist);
    RUN(test_persist_without_descriptors);
    RUN(test_abandoned_persist);
    RUN(test_lock);
    CHECK(rmdir(directory) == 0); /* each test leaves it empty */
    return test_report("files");
}
