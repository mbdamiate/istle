#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and so does macOS */
#define OPENSSL_API_COMPAT 30000
#define OPENSSL_NO_DEPRECATED

#include "password.h"

#include "istle.h"

#include <fcntl.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* --- Costs --- */

/* The most that a text can ask for: 128 MiB, and five times the work of a new hash. */
enum { LARGEST_BLOCKS = 1 << 20, LARGEST_WORK = 1 << 22 };

void password_choose_cost(struct password_hash *hash) {
    *hash = (struct password_hash){.cost = 15,
                                   .block_size = 8,
                                   .parallelism = 3,
                                   .salt_length = PASSWORD_SALT_SIZE,
                                   .hash_length = PASSWORD_HASH_SIZE};
}

uint64_t password_memory(const struct password_hash *hash) {
    return ((uint64_t)128 * hash->block_size) << hash->cost;
}

uint64_t password_work(const struct password_hash *hash) {
    return ((uint64_t)hash->block_size * hash->parallelism) << hash->cost;
}

/* --- Text --- */

/*
 * The text is $scrypt$ln=15,r=8,p=3$salt$hash, as other libraries write it, with the salt and the
 * hash in base64 without the = at the end.
 */
static size_t write_base64(const unsigned char *bytes, size_t length, char *text) {
    int written = EVP_EncodeBlock((unsigned char *)text, bytes, (int)length);
    while (written > 0 && text[written - 1] == '=') {
        written--;
    }
    text[written] = '\0';
    return (size_t)written;
}

void password_write(const struct password_hash *hash, char text[PASSWORD_TEXT_SIZE]) {
    int length = snprintf(text, PASSWORD_TEXT_SIZE, "$scrypt$ln=%u,r=%u,p=%u$", hash->cost,
                          hash->block_size, hash->parallelism);
    size_t end = (size_t)length;
    end += write_base64(hash->salt, hash->salt_length, text + end);
    text[end++] = '$';
    write_base64(hash->hash, hash->hash_length, text + end);
}

/* Goes past the expected text, if it comes next. */
static bool skip(const char **text, const char *expected) {
    size_t length = strlen(expected);
    if (strncmp(*text, expected, length) != 0) {
        return false;
    }
    *text += length;
    return true;
}

/* A number from 1 to 9999. */
static bool read_number(const char **text, unsigned *number) {
    *number = 0;
    size_t digits = 0;
    while (digits < 4 && **text >= '0' && **text <= '9') {
        *number = *number * 10 + (unsigned)(**text - '0');
        (*text)++;
        digits++;
    }
    return *number > 0;
}

static bool read_base64(const char **text, unsigned char bytes[PASSWORD_LARGEST], size_t *length) {
    enum { LONGEST = (PASSWORD_LARGEST + 2) / 3 * 4 };
    char padded[LONGEST + 1];
    unsigned char decoded[LONGEST];
    size_t digits = strcspn(*text, "$");
    size_t size = (digits + 3) / 4 * 4;
    if (digits == 0 || size > LONGEST || digits % 4 == 1) {
        return false;
    }
    memset(padded, '=', size);
    memcpy(padded, *text, digits);
    int count = EVP_DecodeBlock(decoded, (const unsigned char *)padded, (int)size);
    if (count < 0 || (size_t)count - (size - digits) > PASSWORD_LARGEST) {
        return false;
    }
    *length = (size_t)count - (size - digits);
    memcpy(bytes, decoded, *length);
    *text += digits;
    return true;
}

bool password_read(const char *text, size_t length, struct password_hash *hash) {
    char again[PASSWORD_TEXT_SIZE];
    const char *next = text;
    *hash = (struct password_hash){0};
    if (length >= PASSWORD_TEXT_SIZE || !skip(&next, "$scrypt$ln=") ||
        !read_number(&next, &hash->cost) || !skip(&next, ",r=") ||
        !read_number(&next, &hash->block_size) || !skip(&next, ",p=") ||
        !read_number(&next, &hash->parallelism) || !skip(&next, "$") ||
        !read_base64(&next, hash->salt, &hash->salt_length) || !skip(&next, "$") ||
        !read_base64(&next, hash->hash, &hash->hash_length)) {
        return false;
    }
    if (hash->cost > 20 || password_memory(hash) / 128 > LARGEST_BLOCKS ||
        password_work(hash) > LARGEST_WORK || hash->hash_length < 16) {
        return false;
    }
    /* Only one text stands for each hash, so whatever else was accepted above shows here. */
    password_write(hash, again);
    return strlen(again) == length && memcmp(again, text, length) == 0;
}

/* --- Threads --- */

struct password_job {
    char *password;
    size_t length;
    struct password_hash hash;
    int reader; /* of a pipe that the thread closes when it ends, or -1 without a thread */
    int writer;
    atomic_int owners; /* the caller and the thread, and the last one frees it */
    atomic_bool ended; /* the hash belongs to the thread until then */
    bool failed;
};

/*
 * The process ends without waiting for threads, but OpenSSL then frees what they use, so before
 * that this waits for those still at work.
 */
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t none_left = PTHREAD_COND_INITIALIZER;
static size_t running;
static pthread_once_t exit_once = PTHREAD_ONCE_INIT;

static void wait_for_threads(void) {
    pthread_mutex_lock(&mutex);
    while (running > 0) {
        pthread_cond_wait(&none_left, &mutex);
    }
    pthread_mutex_unlock(&mutex);
}

/*
 * What is registered last runs first, so OpenSSL has to have started. It does nothing when no
 * option is given, and then its end would come before the wait.
 */
static void register_wait(void) {
    OPENSSL_init_crypto(OPENSSL_INIT_LOAD_CRYPTO_STRINGS, NULL);
    atexit(wait_for_threads);
}

static void count_thread(void) {
    pthread_mutex_lock(&mutex);
    running++;
    pthread_mutex_unlock(&mutex);
}

static void discount_thread(void) {
    pthread_mutex_lock(&mutex);
    if (--running == 0) {
        pthread_cond_broadcast(&none_left);
    }
    pthread_mutex_unlock(&mutex);
}

static void disown(struct password_job *job) {
    if (atomic_fetch_sub(&job->owners, 1) > 1) {
        return;
    }
    OPENSSL_cleanse(job->password, job->length);
    istle_free(job->password);
    istle_free(job);
}

static void compute(struct password_job *job) {
    struct password_hash *hash = &job->hash;
    /* OpenSSL counts a little more than the memory of the blocks. */
    uint64_t limit = password_memory(hash) * 2 + (1 << 20);
    job->failed = EVP_PBE_scrypt(job->password, job->length, hash->salt, hash->salt_length,
                                 (uint64_t)1 << hash->cost, hash->block_size, hash->parallelism,
                                 limit, hash->hash, hash->hash_length) != 1;
    atomic_store(&job->ended, true);
}

static void *run_thread(void *data) {
    struct password_job *job = data;
    compute(job);
    close(job->writer);
    disown(job);
    OPENSSL_thread_stop();
    discount_thread();
    return NULL;
}

/* Signals stay with the threads of the program. */
static bool start_thread(struct password_job *job) {
    int ends[2];
    if (pipe(ends) != 0) {
        return false;
    }
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    job->reader = ends[0];
    job->writer = ends[1];
    atomic_store(&job->owners, 2);
    count_thread();
    pthread_t thread;
    sigset_t all;
    sigset_t previous;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &previous);
    int failure = pthread_create(&thread, NULL, run_thread, job);
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    if (failure != 0) {
        discount_thread();
        atomic_store(&job->owners, 1);
        close(job->writer);
        return false;
    }
    pthread_detach(thread);
    return true;
}

struct password_job *password_start(const char *password, size_t length,
                                    const struct password_hash *parameters) {
    pthread_once(&exit_once, register_wait);
    struct password_job *job = istle_allocate(sizeof *job);
    *job = (struct password_job){.password = istle_allocate(length + 1), /* never of size zero */
                                 .length = length,
                                 .hash = *parameters,
                                 .reader = -1,
                                 .writer = -1};
    memcpy(job->password, password, length);
    atomic_init(&job->owners, 1);
    atomic_init(&job->ended, false);
    if (!start_thread(job)) {
        compute(job);
    }
    return job;
}

bool password_has_ended(const struct password_job *job) { return atomic_load(&job->ended); }

int password_descriptor(const struct password_job *job) { return job->reader; }

const struct password_hash *password_result(const struct password_job *job) {
    return job->failed ? NULL : &job->hash;
}

void password_release(struct password_job *job) {
    if (job->reader >= 0) {
        close(job->reader);
    }
    disown(job);
}
