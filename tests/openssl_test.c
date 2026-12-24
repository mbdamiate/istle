#define ISTLE_OPENSSL_IMPLEMENTATION /* reads the table and calls nothing by its name */

#include "../libraries/openssl/openssl.h"
#include "istle.h"
#include "test.h"
#include "use.h"

#include "openssl_libraries.inc"

#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * Covers libraries/openssl/: nothing loads before it is needed, the first use can come from anywhere,
 * and what a program sees when a library is missing or is not the right one. A process loads
 * OpenSSL only once, so each test runs in one of its own.
 */

istle_init istle_event_loop_init;
istle_init istle_text_init;
istle_init istle_prelude_init;
istle_init istle_networking_init;
istle_init istle_http_init;
istle_init istle_tls_init;
istle_init istle_cryptography_init;
istle_init istle_websockets_init;

#define MISSING "/nowhere/libmissing.so"

static istle_context *start(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_plugin_load(context, istle_event_loop_init) == ISTLE_OK &&
          load_and_use(context, istle_networking_init, "networking") == ISTLE_OK &&
          load_and_use(context, istle_text_init, "text") == ISTLE_OK &&
          istle_plugin_load(context, istle_prelude_init) == ISTLE_OK &&
          load_and_use(context, istle_http_init, "http") == ISTLE_OK &&
          load_and_use(context, istle_tls_init, "tls") == ISTLE_OK &&
          load_and_use(context, istle_cryptography_init, "cryptography") == ISTLE_OK &&
          load_and_use(context, istle_websockets_init, "websockets") == ISTLE_OK);
    return context;
}

/* Whether the last value, as text, or the first line of the fault has all of these parts. */
static bool gives(istle_context *context, const char *source, const char *start_of_it,
                  const char *inside) {
    istle_value result;
    const char *actual = "";
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = fault_line(istle_fault_message(context));
    }
    bool same =
        strncmp(actual, start_of_it, strlen(start_of_it)) == 0 && strstr(actual, inside) != NULL;
    if (!same) {
        fprintf(stderr, "%s\n  got: %.500s\n", source, actual);
    }
    istle_scope_close(context, scope);
    return same;
}

static const char digest_works[] = "(length (cryptography/digest :sha-256 \"a\"))";

/* --- Loading --- */

/* Neither starting nor a wrong argument needs OpenSSL, and libssl waits for TLS. */
static void test_loads_when_needed(void) {
    istle_context *context = start();
    CHECK(gives(context, "(cryptography/digest :md5 \"a\")",
                "t:1:1: cryptography/digest: expected the algorithm", ""));
    CHECK(gives(context, "(tls/client nil \"\")", "t:1:1: tls/client: expected the name", ""));
    CHECK(openssl.OpenSSL_version_num == NULL);
    CHECK(gives(context, digest_works, "32", ""));
    CHECK(openssl.OpenSSL_version_num != NULL && openssl.SSL_new == NULL);
    CHECK(gives(context, "(tls/client nil \"localhost\")", "t:1:1: ", "stream"));
    CHECK(openssl.SSL_new != NULL);
    istle_context_destroy(context);
}

static void test_first_use_in_fibers(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define listener (networking/listen \"127.0.0.1\" 0))"
                "(define connection"
                "  (networking/connect \"127.0.0.1\" (networking/listening-port listener)))"
                "(define a (start cryptography/hash-password \"a\"))"
                "(define b (start cryptography/digest :sha-256 \"b\"))"
                "(define c (start tls/server connection (table :certificate \"/no\" :key \"/no\")))"
                "(define d (start cryptography/hash-password \"d\"))"
                "[(cryptography/password-matches? \"a\" (wait a)) (length (wait b)) (get "
                "(error-data (wait c)) :kind)"
                " (cryptography/password-matches? \"d\" (wait d))]",
                "[true 32 :tls-failure true]", ""));
    istle_context_destroy(context);
}

/* Contexts in threads of their own, as a program that embeds Istle can have. */
static void *use_in_thread(void *data) {
    istle_context *context = istle_context_create(NULL);
    istle_value result;
    int64_t length = 0;
    static const char source[] = "(use cryptography) (length (cryptography/digest :sha-256 \"a\"))";
    istle_scope scope = istle_scope_open(context);
    *(bool *)data = istle_plugin_load(context, istle_cryptography_init) == ISTLE_OK &&
                    istle_evaluate(context, "t", source, sizeof source - 1, &result) == ISTLE_OK &&
                    istle_get_integer(context, result, &length) == ISTLE_OK && length == 32;
    istle_scope_close(context, scope);
    istle_context_destroy(context);
    return NULL;
}

static void test_first_use_in_threads(void) {
    enum { COUNT = 8 };
    pthread_t threads[COUNT];
    bool worked[COUNT] = {false};
    for (size_t i = 0; i < COUNT; i++) {
        CHECK(pthread_create(&threads[i], NULL, use_in_thread, &worked[i]) == 0);
    }
    for (size_t i = 0; i < COUNT; i++) {
        pthread_join(threads[i], NULL);
        CHECK(worked[i]);
    }
}

/* The process ends while a thread still hashes, with OpenSSL loaded after the program started. */
static void test_ends_during_a_hash(void) {
    istle_context *context = start();
    CHECK(gives(context, "(start cryptography/hash-password \"x\") (pause) :left", ":left", ""));
    istle_context_destroy(context);
}

/* Whoever embeds Istle may have used the same library before, with its own allocator. */
static void test_library_in_use(void) {
    void *library = dlopen(OPENSSL_LIBCRYPTO, RTLD_NOW | RTLD_LOCAL);
    void *address = library == NULL ? NULL : dlsym(library, "BIO_s_mem");
    void *create = library == NULL ? NULL : dlsym(library, "BIO_new");
    void *release = library == NULL ? NULL : dlsym(library, "BIO_free");
    CHECK(address != NULL && create != NULL && release != NULL);
    __typeof__(BIO_s_mem) *memory_method;
    __typeof__(BIO_new) *create_bio;
    __typeof__(BIO_free) *free_bio;
    memcpy(&memory_method, &address, sizeof address);
    memcpy(&create_bio, &create, sizeof create);
    memcpy(&free_bio, &release, sizeof release);
    BIO *bio = create_bio(memory_method());
    CHECK(bio != NULL);
    istle_context *context = start();
    CHECK(gives(context, digest_works, "32", ""));
    CHECK(free_bio(bio) == 1);
    istle_context_destroy(context);
}

/* --- Libraries that cannot be used --- */

/* Every function that uses OpenSSL, with arguments that are right. */
static void test_missing(void) {
    static const char *const calls[][2] = {
        {"(cryptography/digest :sha-256 \"a\")", "cryptography/digest"},
        {"(cryptography/authentication-code :sha-256 \"a\" \"b\")",
         "cryptography/authentication-code"},
        {"(cryptography/same-bytes? \"a\" \"a\")", "cryptography/same-bytes?"},
        {"(cryptography/derive-key (buffer \"a\") 1 \"b\")", "cryptography/derive-key"},
        {"(cryptography/encrypt (buffer \"0123456789abcdef0123456789abcdef\") \"a\")",
         "cryptography/encrypt"},
        {"(cryptography/decrypt (buffer \"0123456789abcdef0123456789abcdef\")"
         " (buffer))",
         "cryptography/decrypt"},
        {"(cryptography/hash-password \"a\")", "cryptography/hash-password"},
        {"(cryptography/password-matches? \"a\" \"b\")", "cryptography/password-matches?"},
        {"(tls/client nil \"localhost\")", "tls/client"},
        {"(tls/server nil (table :certificate \"a\" :key \"b\"))", "tls/server"},
    };
    openssl_choose_libraries(MISSING, MISSING);
    istle_context *context = start();
    for (size_t i = 0; i < sizeof calls / sizeof calls[0]; i++) {
        char expected[128];
        snprintf(expected, sizeof expected, "t:1:1: %s: cannot load OpenSSL: ", calls[i][1]);
        CHECK(gives(context, calls[i][0], expected, MISSING));
        CHECK(gives(context, calls[i][0], expected, MISSING)); /* and again */
    }
    CHECK(gives(context, "(+ 1 2)", "3", ""));
    /* A request that is not of a WebSocket is refused as always, and one that is needs SHA-1. */
    CHECK(gives(context,
                "(get (websockets/accept (table :headers (table)) (function (w) nil)) :status)",
                "426", ""));
    CHECK(gives(context,
                "(websockets/accept (table :headers (table \"upgrade\" \"websocket\""
                "  \"connection\" \"upgrade\" \"sec-websocket-version\" \"13\""
                "  \"sec-websocket-key\" \"dGhlIHNhbXBsZSBub25jZQ==\")) (function (w) nil))",
                "", "websockets: cannot load OpenSSL: "));
    istle_context_destroy(context);
}

static void test_missing_ssl(void) {
    openssl_choose_libraries(OPENSSL_LIBCRYPTO, MISSING);
    istle_context *context = start();
    CHECK(gives(context, "(tls/client nil \"localhost\")",
                "t:1:1: tls/client: cannot load OpenSSL: ", MISSING));
    CHECK(gives(context, digest_works, "32", ""));
    istle_context_destroy(context);
}

static void check_library(const char *name, const char *problem) {
    openssl_choose_libraries(name, OPENSSL_LIBSSL);
    istle_context *context = start();
    CHECK(
        gives(context, digest_works, "t:1:9: cryptography/digest: cannot load OpenSSL: ", problem));
    CHECK(gives(context, "(tls/client nil \"localhost\")",
                "t:1:1: tls/client: cannot load OpenSSL: ", problem));
    istle_context_destroy(context);
}

static void test_too_old(void) {
    check_library(TEST_LIBRARIES "/old.so", "old.so is of version 1.1, and Istle was built for");
}

static void test_too_new(void) {
    check_library(TEST_LIBRARIES "/new.so", "new.so is of version 15.0, and Istle was built for");
}

static void test_incomplete(void) {
    check_library(TEST_LIBRARIES "/incomplete.so", "incomplete.so does not have BIO_ctrl");
}

/* Runs a test in a new process, which ends as a program does, with what atexit registered. */
static void run_alone(void (*test)(void)) {
    fflush(NULL);
    pid_t process = fork();
    if (process == 0) {
        test_failures = 0; /* those of the tests before */
        test();
        exit(test_failures == 0 ? 0 : 1);
    }
    int status = 1;
    CHECK(process > 0 && waitpid(process, &status, 0) == process && status == 0);
    test_count++;
}

int main(void) {
    run_alone(test_loads_when_needed);
    run_alone(test_first_use_in_fibers);
    run_alone(test_first_use_in_threads);
    run_alone(test_ends_during_a_hash);
    run_alone(test_library_in_use);
    run_alone(test_missing);
    run_alone(test_missing_ssl);
    run_alone(test_too_old);
    run_alone(test_too_new);
    run_alone(test_incomplete);
    return test_report("openssl");
}
