#define ISTLE_OPENSSL_IMPLEMENTATION

#include "openssl.h"
#include "look.h"

#include "openssl_libraries.inc"

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct openssl_functions openssl;

static const char *crypto_name = OPENSSL_LIBCRYPTO;
static const char *ssl_name = OPENSSL_LIBSSL;

/* Why each library cannot be used, or an empty string. */
static char crypto_problem[512];
static char ssl_problem[512];

static pthread_once_t crypto_once = PTHREAD_ONCE_INIT;
static pthread_once_t ssl_once = PTHREAD_ONCE_INIT;

void openssl_choose_libraries(const char *crypto, const char *ssl) {
    crypto_name = crypto;
    ssl_name = ssl;
}

/* --- Memory --- */

static void *allocate(size_t size, const char *file, int line) {
    (void)file;
    (void)line;
    return istle_allocate(size);
}

static void *reallocate(void *memory, size_t size, const char *file, int line) {
    (void)file;
    (void)line;
    return istle_reallocate(memory, size);
}

static void release_memory(void *memory, const char *file, int line) {
    (void)file;
    (void)line;
    istle_free(memory);
}

/* --- Loading --- */

/*
 * Neither library is ever closed: OpenSSL keeps what it has to free at the end of the process, and
 * of each thread that used it.
 */
static void *open_library(const char *name, char *problem, size_t size) {
    void *library = dlopen(name, RTLD_NOW | RTLD_LOCAL);
    if (library == NULL) {
        const char *reason = dlerror();
        snprintf(problem, size, "%s", reason == NULL ? name : reason);
    }
    return library;
}

/* Puts the address of a function in a pointer to it, of any type. */
static bool find(void *library, const char *library_name, const char *name, void *pointer,
                 char *problem, size_t size) {
    void *address = dlsym(library, name);
    if (address == NULL) {
        snprintf(problem, size, "%s does not have %s", library_name, name);
        return false;
    }
    memcpy(pointer, &address, sizeof address); /* C has no conversion between the two */
    return true;
}

#define FIND_CRYPTO(name)                                                                          \
    if (!find(library, crypto_name, #name, &openssl.name, crypto_problem,                          \
              sizeof crypto_problem)) {                                                            \
        return;                                                                                    \
    }
#define FIND_SSL(name)                                                                             \
    if (!find(library, ssl_name, #name, &openssl.name, ssl_problem, sizeof ssl_problem)) {         \
        return;                                                                                    \
    }

static void load_crypto(void) {
    void *library = open_library(crypto_name, crypto_problem, sizeof crypto_problem);
    if (library == NULL) {
        return;
    }
    /* Before the others, which an old version may not have. */
    FIND_CRYPTO(OpenSSL_version_num)
    unsigned long version = openssl.OpenSSL_version_num();
    if (version >> 28 != OPENSSL_VERSION_MAJOR) {
        snprintf(crypto_problem, sizeof crypto_problem,
                 "%s is of version %lu.%lu, and Istle was built for version %d", crypto_name,
                 version >> 28, version >> 20 & 0xff, OPENSSL_VERSION_MAJOR);
        return;
    }
    OPENSSL_CRYPTO_FUNCTIONS(FIND_CRYPTO)
    /* OpenSSL refuses this once it has allocated, as when something else in the process uses it. */
    openssl.CRYPTO_set_mem_functions(allocate, reallocate, release_memory);
}

static void load_ssl(void) {
    void *library = open_library(ssl_name, ssl_problem, sizeof ssl_problem);
    if (library == NULL) {
        return;
    }
    OPENSSL_SSL_FUNCTIONS(FIND_SSL)
}

istle_status openssl_require(istle_context *context, const char *caller,
                             enum openssl_library library) {
    const char *problem = crypto_problem;
    pthread_once(&crypto_once, load_crypto);
    if (problem[0] == '\0' && library == OPENSSL_SSL) {
        problem = ssl_problem;
        pthread_once(&ssl_once, load_ssl);
    }
    if (problem[0] == '\0') {
        return ISTLE_OK;
    }
    char message[640];
    snprintf(message, sizeof message, "%s: cannot load OpenSSL: %s", caller, problem);
    return istle_fault(context, message);
}

/* --- For istle doctor --- */

/*
 * The major version of another libcrypto in the directories of the system, or 0. Only on Linux,
 * where the name ends in the version, as libcrypto.so.3 does; on macOS it is a path to one version.
 */
static int find_other_version(void) {
    const char *end = strrchr(crypto_name, '.');
    if (end == NULL || strtol(end + 1, NULL, 10) != OPENSSL_VERSION_MAJOR) {
        return 0;
    }
    for (int major = 3; major < 10; major++) {
        char name[64];
        snprintf(name, sizeof name, "%.*s.%d", (int)(end - crypto_name), crypto_name, major);
        void *library =
            major == OPENSSL_VERSION_MAJOR ? NULL : dlopen(name, RTLD_LAZY | RTLD_LOCAL);
        if (library != NULL) {
            dlclose(library);
            return major;
        }
    }
    return 0;
}

struct openssl_look openssl_look(void) {
    struct openssl_look look = {.needed = OPENSSL_VERSION_MAJOR, .problem = crypto_problem};
    pthread_once(&crypto_once, load_crypto);
    if (crypto_problem[0] == '\0') {
        look.problem = ssl_problem;
        pthread_once(&ssl_once, load_ssl);
    }
    if (look.problem[0] != '\0') {
        look.other = find_other_version();
        return look;
    }
    unsigned long version = openssl.OpenSSL_version_num();
    snprintf(look.version, sizeof look.version, "%lu.%lu.%lu", version >> 28, version >> 20 & 0xff,
             version >> 4 & 0xff);
    return look;
}
