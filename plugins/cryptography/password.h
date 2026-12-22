#ifndef ISTLE_CRYPTOGRAPHY_PASSWORD_H
#define ISTLE_CRYPTOGRAPHY_PASSWORD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Hashes of passwords with scrypt, which are slow on purpose, each in a thread of its own, and the
 * text that keeps one (ADR-057).
 */

enum {
    PASSWORD_SALT_SIZE = 16, /* of a new hash, in bytes */
    PASSWORD_HASH_SIZE = 32,
    PASSWORD_LARGEST = 64,   /* salt or hash that a text can have */
    PASSWORD_TEXT_SIZE = 256 /* room for any text that password_write gives */
};

/* What a text keeps: how the hash was made, and the hash. */
struct password_hash {
    unsigned cost; /* the logarithm of N, in base 2 */
    unsigned block_size;
    unsigned parallelism;
    unsigned char salt[PASSWORD_LARGEST];
    size_t salt_length;
    unsigned char hash[PASSWORD_LARGEST];
    size_t hash_length;
};

/* Sets how new hashes are made. The salt is still to be filled in. */
void password_choose_cost(struct password_hash *hash);

/* How many bytes scrypt needs, and how many times it mixes a block. */
uint64_t password_memory(const struct password_hash *hash);
uint64_t password_work(const struct password_hash *hash);

/* Writes the text, with a null byte at the end. */
void password_write(const struct password_hash *hash, char text[PASSWORD_TEXT_SIZE]);

/* Whether the text is one that password_write could give, and does not ask for too much work. */
bool password_read(const char *text, size_t length, struct password_hash *hash);

struct password_job;

/*
 * Starts to compute the hash of a password, with the parameters, the salt and the length of the one
 * given, all of which are copied. Without a thread to spare, it does all the work before it
 * returns.
 */
struct password_job *password_start(const char *password, size_t length,
                                    const struct password_hash *parameters);

bool password_has_ended(const struct password_job *job);

/* Becomes readable when the job ends. Only for one that has not ended yet. */
int password_descriptor(const struct password_job *job);

/* The hash with the result, once the job has ended, or NULL if OpenSSL failed. */
const struct password_hash *password_result(const struct password_job *job);

/* Forgets the job, which may still be going on. */
void password_release(struct password_job *job);

#endif
