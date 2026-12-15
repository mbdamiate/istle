#define _DEFAULT_SOURCE /* mkdtemp and mkfifo */
#define _DARWIN_C_SOURCE

#include "istle.h"
#include "test.h"

#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

/* Covers plugins/files/, and reading and writing whole files with the prelude. */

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
    CHECK(istle_plugin_load(context, istle_event_loop_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_files_init) == ISTLE_OK);
    CHECK(istle_plugin_load(context, istle_prelude_init) == ISTLE_OK);
    return context;
}

/* The tests run inside an empty directory of their own. */

static void test_modes(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(write-all (open-file \"data\" :write) (buffer \"one\"))", "nil"));
    CHECK(gives(context, "(write-all (open-file \"data\" :append) (buffer \" two\"))", "nil"));
    CHECK(gives(context, "(read-all (open-file \"data\"))", "(buffer \"one two\")"));
    CHECK(gives(context, "(write-all (open-file \"data\" :write) (buffer \"3\"))", "nil"));
    CHECK(gives(context, "(read-all (open-file \"data\" :read))", "(buffer \"3\")"));
    CHECK(gives(context, "(open-file \"data\" :append)", "<file>"));
    CHECK(gives(context, "(write-all (open-file \"new\" :append) (buffer 255 0))", "nil"));
    CHECK(gives(context, "(read-all (open-file \"new\"))", "(buffer 255 0)"));
    CHECK(gives(context, "(open-file \"empty\" :write)", "<file>"));
    CHECK(gives(context, "(let (file (open-file \"empty\")) [(read file) (read-all file)])",
                "[nil (buffer)]"));
    CHECK(gives(context, "[(delete-file \"data\") (delete-file \"new\") (delete-file \"empty\")]",
                "[nil nil nil]"));
    istle_context_destroy(context);
}

static void test_existence(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(file-exists? \"data\")", "false"));
    CHECK(
        gives(context, "(do (close (open-file \"data\" :write)) (file-exists? \"data\"))", "true"));
    CHECK(gives(context, "(do (delete-file \"data\") (file-exists? \"data\"))", "false"));
    CHECK(gives(context, "(file-exists? \".\")", "false"));
    istle_context_destroy(context);
}

static void test_errors(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(open-file \"none\")",
                "(error :not-found \"cannot open none: No such file or directory\" "
                "(table :path \"none\"))"));
    CHECK(gives(context, "(delete-file \"none\")",
                "(error :not-found \"cannot delete none: No such file or directory\" "
                "(table :path \"none\"))"));
    CHECK(mkdir("folder", 0777) == 0);
    const char *on_directories[] = {"(open-file \"folder\")", "(open-file \"folder\" :write)",
                                    "(open-file \"folder\" :append)", "(delete-file \"folder\")"};
    for (size_t i = 0; i < sizeof on_directories / sizeof on_directories[0]; i++) {
        char source[128];
        snprintf(source, sizeof source, "(get (error-data %s) :kind)", on_directories[i]);
        CHECK(gives(context, source, ":is-directory"));
    }
    CHECK(rmdir("folder") == 0);
    if (geteuid() != 0) { /* nothing is denied to root */
        CHECK(gives(context, "(close (open-file \"secret\" :write))", "nil"));
        CHECK(chmod("secret", 0) == 0);
        CHECK(gives(context, "(get (error-data (open-file \"secret\")) :kind)",
                    ":permission-denied"));
        CHECK(gives(context, "(delete-file \"secret\")", "nil"));
    }
    CHECK(symlink("loop", "loop") == 0);
    CHECK(gives(context, "(get (error-data (open-file \"loop\")) :kind)", ":open-failed"));
    CHECK(gives(context, "(delete-file \"loop\")", "nil"));
#ifdef __linux__
    CHECK(gives(context,
                "(get (error-data (write (open-file \"/dev/full\" :write) (buffer 1))) :kind)",
                ":write-failed"));
#endif
    istle_context_destroy(context);
}

/* A path with a null byte, which the reader has no escape for. */
static void test_invalid_path(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(define path (string (buffer 97 0 98))) (length (buffer path))", "3"));
    CHECK(gives(context, "(get (error-data (open-file path)) :kind)", ":invalid-path"));
    CHECK(gives(context, "(get (error-data (delete-file path)) :message)",
                "\"a path cannot have a null byte\""));
    CHECK(gives(context, "(file-exists? path)", "false"));
    istle_context_destroy(context);
}

static void test_faults(void) {
    istle_context *context = create_context();
    CHECK(
        gives(context, "(open-file)", "t:1:1: open-file: expected a path and, optionally, a mode"));
    CHECK(gives(context, "(open-file 1)", "t:1:1: open-file: expected a string, got an integer"));
    CHECK(gives(context, "(open-file \"a\" 1)",
                "t:1:1: open-file: expected a keyword, got an integer"));
    CHECK(gives(context, "(open-file \"a\" :both)",
                "t:1:1: open-file: expected the mode :read, :write or :append"));
    CHECK(gives(context, "(delete-file)", "t:1:1: delete-file: expected a path"));
    CHECK(gives(context, "(delete-file nil)", "t:1:1: delete-file: expected a string, got nil"));
    CHECK(gives(context, "(file-exists? \"a\" \"b\")", "t:1:1: file-exists?: expected a path"));
    CHECK(gives(context, "(file-exists? :a)",
                "t:1:1: file-exists?: expected a string, got a keyword"));
    CHECK(gives(context, "(read (open-file \"a\" :write))",
                "t:1:1: cannot read from the stream file"));
    CHECK(gives(context, "(write (open-file \"a\") (buffer 1))",
                "t:1:1: cannot write to the stream file"));
    CHECK(gives(context, "(let (file (open-file \"a\")) (close file) (close file) (read file))",
                "t:1:55: cannot read from a closed stream"));
    CHECK(gives(context, "(delete-file \"a\")", "nil"));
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
    CHECK(gives(context, "(do (open-file \"data\" :write) nil)", "nil"));
    CHECK(next_descriptor() == before);
    CHECK(gives(context, "(define file (open-file \"data\"))", "<file>"));
    CHECK(next_descriptor() != before);
    CHECK(gives(context, "(close file)", "nil"));
    CHECK(next_descriptor() == before);
    CHECK(gives(context, "(define file (open-file \"data\"))", "<file>"));
    CHECK(gives(context, "(delete-file \"data\")", "nil"));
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
    CHECK(
        gives(context, "(define bytes (read-all (open-file \"large\"))) (length bytes)", "588890"));
    CHECK(gives(context, "(write-all (open-file \"copy\" :write) bytes)", "nil"));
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
    CHECK(gives(context, "[(delete-file \"large\") (delete-file \"copy\")]", "[nil nil]"));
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
              "(let (reader (start read (open-file \"pipe\")))"
              " (pause) (write-all (open-file \"pipe\" :append) (buffer \"late\")) (wait reader))",
              "(buffer \"late\")"));
    close(both_ends);
    CHECK(gives(context, "(delete-file \"pipe\")", "nil"));
    istle_context_destroy(context);
}

/* A full pipe makes the writer wait for the reader, many times. */
static void test_full_pipe(void) {
    istle_context *context = create_context();
    CHECK(mkfifo("pipe", 0666) == 0);
    CHECK(gives(context,
                "(define double (fn (bytes n) (if (= n 0) bytes (double (buffer bytes bytes) "
                "(- n 1)))))"
                "(define in (open-file \"pipe\"))"
                "(define sent (double (buffer \"0123456789abcdef\") 16))"
                "(define writer (start (fn () (let (out (open-file \"pipe\" :write))"
                "  (try (write-all out sent)) (close out)))))"
                "(pause)"
                "[(= (read-all in) sent) (wait writer)]",
                "[true nil]"));
    CHECK(gives(context, "(delete-file \"pipe\")", "nil"));
    istle_context_destroy(context);
}

static const char kind_of_write[] =
    "(let (result (write-all out (buffer \"0123456789\")))"
    "  (if (error? result) (get (error-data result) :kind) result))";

/* The process must ignore SIGPIPE, or the write ends it. */
static void test_broken_pipe(void) {
    istle_context *context = create_context();
    CHECK(mkfifo("pipe", 0666) == 0);
    CHECK(gives(context, "(define in (open-file \"pipe\"))", "<file>"));
    CHECK(gives(context, "(define out (open-file \"pipe\" :write))", "<file>"));
    CHECK(gives(context, kind_of_write, "nil"));
    CHECK(gives(context, "(close in)", "nil"));
    CHECK(gives(context, kind_of_write, ":write-failed"));
    CHECK(gives(context, "(close out)", "nil"));
    /* Without a reader, a pipe does not even open for writing. */
    CHECK(gives(context, "(get (error-data (open-file \"pipe\" :write)) :kind)", ":open-failed"));
    CHECK(gives(context, "(delete-file \"pipe\")", "nil"));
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
    CHECK(gives(context, "(define out (open-file \"data\" :write))", "<file>"));
    struct rlimit previous = set_limit(RLIMIT_FSIZE, 15);
    CHECK(gives(context, kind_of_write, "nil"));
    CHECK(gives(context, kind_of_write, ":write-failed"));
    CHECK(setrlimit(RLIMIT_FSIZE, &previous) == 0);
    CHECK(gives(context, "(read-all (open-file \"data\"))", "(buffer \"012345678901234\")"));
    /* The stream still works once there is room. */
    CHECK(gives(context, kind_of_write, "nil"));
    CHECK(gives(context, "(length (read-all (open-file \"data\")))", "25"));
    CHECK(gives(context, "(delete-file \"data\")", "nil"));
    istle_context_destroy(context);
}

static void test_descriptor_limit(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(define file (open-file \"data\" :write))", "<file>"));
    struct rlimit previous = set_limit(RLIMIT_NOFILE, (rlim_t)next_descriptor());
    CHECK(gives(context, "(get (error-data (open-file \"data\")) :kind)", ":open-failed"));
    istle_context *other = istle_context_create(NULL);
    CHECK(istle_plugin_load(other, istle_event_loop_init) == ISTLE_FAULT);
    CHECK(strcmp(istle_fault_message(other), "event-loop: cannot create the queue of events") == 0);
    istle_context_destroy(other);
    /* Closing a file makes room for another one. */
    CHECK(gives(context, "(close file) (open-file \"data\")", "<file>"));
    CHECK(setrlimit(RLIMIT_NOFILE, &previous) == 0);
    CHECK(gives(context, "(delete-file \"data\")", "nil"));
    istle_context_destroy(context);
}

#ifdef __linux__
/* The first page of the memory of a process is never there. */
static void test_failed_read(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(get (error-data (read-all (open-file \"/proc/self/mem\"))) :kind)",
                ":read-failed"));
    istle_context_destroy(context);
}
#endif

/* Both functions pass on the errors of the stream, and write-all refuses what is not a buffer. */
static void test_whole_streams(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(read-all 5)", "t:1:1: read: expected a stream, got an integer"));
    CHECK(gives(context, "(write-all (open-file \"a\" :write) \"text\")",
                "t:1:1: write: expected a buffer, got a string"));
    CHECK(gives(context, "(delete-file \"a\")", "nil"));
    istle_context_destroy(context);
}

static void test_directories(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(list-directory \".\")", "[]"));
    CHECK(gives(context,
                "[(create-directory \"b\") (create-directory \"a\") (create-directory \"b/c\")]",
                "[nil nil nil]"));
    CHECK(gives(context, "(close (open-file \"é\" :write))", "nil"));
    CHECK(gives(context, "(list-directory \".\")", "[\"a\" \"b\" \"é\"]"));
    CHECK(gives(context, "(list-directory \"b\")", "[\"c\"]"));
    CHECK(gives(context, "(get (error-data (create-directory \"a\")) :kind)", ":already-exists"));
    CHECK(gives(context, "(get (error-data (create-directory \"none/d\")) :kind)", ":not-found"));
    CHECK(gives(context, "(delete-directory \"b\")",
                "(error :not-empty \"cannot delete b: Directory not empty\" (table :path \"b\"))"));
    CHECK(gives(context, "(get (error-data (delete-directory \"é\")) :kind)", ":not-found"));
    CHECK(gives(context, "(get (error-data (list-directory \"é\")) :kind)", ":not-found"));
    CHECK(gives(context, "(get (error-data (list-directory \"none\")) :kind)", ":not-found"));
    CHECK(gives(context,
                "[(delete-directory \"b/c\") (delete-directory \"b\") (delete-directory \"a\")]",
                "[nil nil nil]"));
    CHECK(gives(context, "(get (error-data (delete-directory \"a\")) :kind)", ":not-found"));
#ifdef __linux__ /* macOS refuses such names */
    /* A name that is not text cannot be a string. */
    CHECK(close(open("\xff", O_WRONLY | O_CREAT, 0666)) == 0);
    CHECK(gives(context, "(get (error-data (list-directory \".\")) :kind)", ":invalid-text"));
    CHECK(unlink("\xff") == 0);
#endif
    CHECK(gives(context, "(delete-file \"é\")", "nil"));
    CHECK(gives(context, "(get (error-data (list-directory (string (buffer 97 0)))) :kind)",
                ":invalid-path"));
    istle_context_destroy(context);
}

static void test_rename(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(write-all (open-file \"a\" :write) (buffer \"one\"))", "nil"));
    CHECK(gives(context, "(write-all (open-file \"b\" :write) (buffer \"two\"))", "nil"));
    CHECK(gives(context, "(rename-file \"a\" \"b\")", "nil"));
    CHECK(gives(context, "[(file-exists? \"a\") (read-all (open-file \"b\"))]",
                "[false (buffer \"one\")]"));
    CHECK(gives(context, "(rename-file \"a\" \"c\")",
                "(error :not-found \"cannot rename a: No such file or directory\" "
                "(table :path \"a\"))"));
    CHECK(gives(context, "(create-directory \"d\")", "nil"));
    CHECK(gives(context, "(rename-file \"d\" \"e\")", "nil"));
    CHECK(gives(context, "(list-directory \".\")", "[\"b\" \"e\"]"));
    CHECK(gives(context, "(get (error-data (rename-file \"b\" (string (buffer 0)))) :kind)",
                ":invalid-path"));
    CHECK(gives(context, "[(delete-file \"b\") (delete-directory \"e\")]", "[nil nil]"));
    istle_context_destroy(context);
}

static void test_details(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(write-all (open-file \"a\" :write) (buffer \"12345\"))", "nil"));
    CHECK(gives(context, "(create-directory \"d\")", "nil"));
    CHECK(gives(context,
                "(define details (file-details \"a\"))"
                "[(get details :kind) (get details :size)]",
                "[:file 5]"));
    /* The time of the last change is that of the clock, in milliseconds. */
    struct stat status;
    CHECK(stat("a", &status) == 0);
    char expected[64];
    snprintf(expected, sizeof expected, "%lld", (long long)status.st_mtime);
    CHECK(gives(context, "(quotient (get details :modified) 1000)", expected));
    CHECK(gives(context, "(get (file-details \"d\") :kind)", ":directory"));
    CHECK(gives(context, "(get (file-details \"/dev/null\") :kind)", ":other"));
    CHECK(gives(context, "(get (error-data (file-details \"none\")) :kind)", ":not-found"));
    CHECK(gives(context, "(get (error-data (file-details \"a/b\")) :kind)", ":not-found"));
    CHECK(symlink("a", "link") == 0);
    CHECK(gives(context, "(get (file-details \"link\") :size)", "5"));
    CHECK(gives(context, "[(delete-file \"link\") (delete-file \"a\") (delete-directory \"d\")]",
                "[nil nil nil]"));
    istle_context_destroy(context);
}

static void test_new_faults(void) {
    istle_context *context = create_context();
    CHECK(gives(context, "(list-directory)", "t:1:1: list-directory: expected a path"));
    CHECK(gives(context, "(file-details 1)",
                "t:1:1: file-details: expected a string, got an integer"));
    CHECK(gives(context, "(rename-file \"a\")", "t:1:1: rename-file: expected two paths"));
    istle_context_destroy(context);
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
    CHECK(rmdir(directory) == 0); /* each test leaves it empty */
    return test_report("files");
}
