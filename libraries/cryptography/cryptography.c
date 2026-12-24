#define _DEFAULT_SOURCE /* glibc hides getentropy from -std=c11 */
#include "istle.h"

#include "../openssl/openssl.h"
#include "password.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <unistd.h>

/*
 * The cryptography library: digests, authentication codes, keys made from others, authenticated
 * encryption and hashes of passwords, with OpenSSL (ADR-057). What comes from outside the program,
 * such as an encrypted message, gives an error, and a key of the wrong size is a fault.
 */

enum {
    KEY_SIZE = 32, /* of AES-256-GCM, in bytes, as the two below */
    NONCE_SIZE = 12,
    TAG_SIZE = 16,
    LARGEST_PURPOSE = 1024,     /* that OpenSSL 3.0 takes */
    LARGEST_DERIVED = 255 * 32, /* the most that HKDF gives with SHA-256 */
    LARGEST_PART = 1 << 30      /* the lengths of OpenSSL are of the type int */
};

/* The most bytes that AES-GCM encrypts under one nonce: 2^36 - 32. */
#define LARGEST_MESSAGE UINT64_C(68719476704)

/* --- Arguments and faults --- */

/* What every function needs to say what is wrong: its context and its name. */
struct caller {
    istle_context *context;
    const char *name;
};

struct bytes {
    const char *start;
    size_t length;
};

static istle_status fault(const struct caller *caller, const char *problem) {
    char message[300];
    snprintf(message, sizeof message, "%s: %s", caller->name, problem);
    return istle_fault(caller->context, message);
}

/* No use of OpenSSL here can fail for what a program gives, so this is something of the machine. */
static istle_status openssl_fault(const struct caller *caller) {
    char problem[200] = "OpenSSL failed";
    const char *reason = ERR_reason_error_string(ERR_peek_error());
    if (reason != NULL) {
        snprintf(problem, sizeof problem, "OpenSSL failed: %s", reason);
    }
    ERR_clear_error(); /* or the tls library would find it */
    return fault(caller, problem);
}

/* Whether the value is a string or a buffer, whose bytes this gives. */
static bool get_data(istle_context *context, istle_value value, struct bytes *data) {
    switch (istle_type_of(value)) {
    case ISTLE_STRING:
        return istle_get_string(context, value, &data->start, &data->length) == ISTLE_OK;
    case ISTLE_BUFFER:
        return istle_get_buffer(context, value, &data->start, &data->length) == ISTLE_OK;
    default:
        return false;
    }
}

static bool get_buffer(istle_context *context, istle_value value, struct bytes *data) {
    return istle_type_of(value) == ISTLE_BUFFER && get_data(context, value, data);
}

/* Going through bytes takes one step for each block of them, since it is fast. */
static istle_status spend(istle_context *context, size_t read, size_t written) {
    return istle_limit_spend(context, read / 64 + 1, written);
}

static const unsigned char *unsigned_bytes(struct bytes data) {
    return (const unsigned char *)data.start;
}

/* --- Digests and authentication codes --- */

/* Finds the name that OpenSSL gives to an algorithm. */
static istle_status get_algorithm(const struct caller *caller, istle_value value,
                                  const char **algorithm) {
    const char *name = "";
    if (istle_type_of(value) == ISTLE_KEYWORD &&
        istle_get_keyword(caller->context, value, &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (strcmp(name, "sha-256") == 0) {
        *algorithm = "SHA256";
    } else if (strcmp(name, "sha-512") == 0) {
        *algorithm = "SHA512";
    } else {
        return fault(caller, "expected the algorithm :sha-256 or :sha-512");
    }
    return ISTLE_OK;
}

static istle_status digest(istle_context *context, size_t count, const istle_value *arguments,
                           istle_value *result) {
    (void)count;
    const struct caller caller = {context, "cryptography/digest"};
    const char *algorithm = "";
    struct bytes data = {"", 0};
    unsigned char output[EVP_MAX_MD_SIZE];
    size_t length;
    if (!get_data(context, arguments[1], &data)) {
        return fault(&caller, "expected an algorithm and a string or a buffer");
    }
    if (get_algorithm(&caller, arguments[0], &algorithm) != ISTLE_OK ||
        spend(context, data.length, 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (openssl_require(context, caller.name, OPENSSL_CRYPTO) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (EVP_Q_digest(NULL, algorithm, NULL, data.start, data.length, output, &length) != 1) {
        return openssl_fault(&caller);
    }
    *result = istle_buffer(context, (const char *)output, length);
    return ISTLE_OK;
}

static istle_status authentication_code(istle_context *context, size_t count,
                                        const istle_value *arguments, istle_value *result) {
    (void)count;
    const struct caller caller = {context, "cryptography/authentication-code"};
    const char *algorithm = "";
    struct bytes key = {"", 0};
    struct bytes data = {"", 0};
    unsigned char output[EVP_MAX_MD_SIZE];
    size_t length;
    if (!get_data(context, arguments[1], &key) || !get_data(context, arguments[2], &data)) {
        return fault(&caller, "expected an algorithm, a key and the data, strings or buffers");
    }
    if (get_algorithm(&caller, arguments[0], &algorithm) != ISTLE_OK ||
        spend(context, data.length, 0) != ISTLE_OK || spend(context, key.length, 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (key.length == 0) {
        return fault(&caller, "the key is empty");
    }
    if (openssl_require(context, caller.name, OPENSSL_CRYPTO) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (EVP_Q_mac(NULL, "HMAC", NULL, algorithm, NULL, key.start, key.length, unsigned_bytes(data),
                  data.length, output, sizeof output, &length) == NULL) {
        return openssl_fault(&caller);
    }
    *result = istle_buffer(context, (const char *)output, length);
    return ISTLE_OK;
}

static istle_status same_bytes(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    (void)count;
    const struct caller caller = {context, "cryptography/same-bytes?"};
    struct bytes a = {"", 0};
    struct bytes b = {"", 0};
    if (!get_data(context, arguments[0], &a) || !get_data(context, arguments[1], &b)) {
        return fault(&caller, "expected two strings or buffers");
    }
    if (spend(context, a.length, 0) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (openssl_require(context, caller.name, OPENSSL_CRYPTO) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = istle_boolean(context,
                            a.length == b.length && CRYPTO_memcmp(a.start, b.start, a.length) == 0);
    return ISTLE_OK;
}

/* --- Keys --- */

/* HKDF of RFC 5869, with SHA-256. */
static bool derive(struct bytes key, struct bytes purpose, struct bytes salt, unsigned char *output,
                   size_t length) {
    char algorithm[] = "SHA256";
    OSSL_PARAM parameters[5];
    size_t used = 0;
    parameters[used++] =
        OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, algorithm, sizeof algorithm - 1);
    parameters[used++] =
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, (void *)key.start, key.length);
    parameters[used++] = OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_INFO,
                                                           (void *)purpose.start, purpose.length);
    if (salt.length > 0) { /* an empty one is the same as none */
        parameters[used++] =
            OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, (void *)salt.start, salt.length);
    }
    parameters[used] = OSSL_PARAM_construct_end();
    EVP_KDF *function = EVP_KDF_fetch(NULL, "HKDF", NULL);
    EVP_KDF_CTX *state = function == NULL ? NULL : EVP_KDF_CTX_new(function);
    bool derived = state != NULL && EVP_KDF_derive(state, output, length, parameters) == 1;
    EVP_KDF_CTX_free(state);
    EVP_KDF_free(function);
    return derived;
}

static istle_status derive_key(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    const struct caller caller = {context, "cryptography/derive-key"};
    struct bytes key = {"", 0};
    struct bytes purpose = {"", 0};
    struct bytes salt = {"", 0};
    int64_t length;
    if (!get_buffer(context, arguments[0], &key) || istle_type_of(arguments[1]) != ISTLE_INTEGER ||
        !get_data(context, arguments[2], &purpose) ||
        (count == 4 && !get_data(context, arguments[3], &salt))) {
        return fault(&caller, "expected a key, which is a buffer, the number of bytes, the purpose "
                              "and maybe a salt");
    }
    if (istle_get_integer(context, arguments[1], &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (key.length == 0) {
        return fault(&caller, "the key is empty");
    }
    if (length < 1 || length > LARGEST_DERIVED) {
        return fault(&caller, "the number of bytes goes from 1 to 8160");
    }
    if (purpose.length > LARGEST_PURPOSE) {
        return fault(&caller, "the purpose has more than 1024 bytes");
    }
    if (spend(context, key.length, 0) != ISTLE_OK || spend(context, salt.length, 0) != ISTLE_OK ||
        spend(context, (size_t)length, (size_t)length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (openssl_require(context, caller.name, OPENSSL_CRYPTO) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    unsigned char output[LARGEST_DERIVED];
    if (!derive(key, purpose, salt, output, (size_t)length)) {
        return openssl_fault(&caller);
    }
    *result = istle_buffer(context, (const char *)output, (size_t)length);
    OPENSSL_cleanse(output, sizeof output);
    return ISTLE_OK;
}

/* --- Encryption --- */

/* Passes the bytes through the cipher, in parts. Without an output, they are only authenticated. */
static bool update(EVP_CIPHER_CTX *cipher, struct bytes input, unsigned char *output) {
    int written;
    for (size_t done = 0; done < input.length;) {
        size_t part = input.length - done < LARGEST_PART ? input.length - done : LARGEST_PART;
        if (EVP_CipherUpdate(cipher, output == NULL ? NULL : output + done, &written,
                             unsigned_bytes(input) + done, (int)part) != 1) {
            return false;
        }
        done += part;
    }
    return true;
}

static EVP_CIPHER_CTX *start_cipher(struct bytes key, const unsigned char *nonce, bool encrypting) {
    EVP_CIPHER_CTX *cipher = EVP_CIPHER_CTX_new();
    /* The nonce of AES-GCM has 12 bytes unless told otherwise. */
    if (cipher != NULL && EVP_CipherInit_ex2(cipher, EVP_aes_256_gcm(), unsigned_bytes(key), nonce,
                                             encrypting ? 1 : 0, NULL) != 1) {
        EVP_CIPHER_CTX_free(cipher);
        cipher = NULL;
    }
    return cipher;
}

/* The arguments that encrypt and decrypt share. What is associated with the message is optional. */
static istle_status get_message(const struct caller *caller, size_t count,
                                const istle_value *arguments, struct bytes *key,
                                struct bytes *associated) {
    istle_context *context = caller->context;
    *associated = (struct bytes){"", 0};
    if (count == 3 && !get_data(context, arguments[2], associated)) {
        return fault(caller, "what is associated with the data is a string or a buffer");
    }
    if (!get_buffer(context, arguments[0], key) || key->length != KEY_SIZE) {
        return fault(caller, "the key is a buffer of 32 bytes, such as (randomness/buffer 32)");
    }
    return spend(context, associated->length, 0);
}

static istle_status encrypt_data(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    const struct caller caller = {context, "cryptography/encrypt"};
    struct bytes key = {"", 0};
    struct bytes data = {"", 0};
    struct bytes associated = {"", 0};
    if (!get_data(context, arguments[1], &data)) {
        return fault(&caller, "expected a key, a string or a buffer, and maybe what is associated "
                              "with it");
    }
    if (get_message(&caller, count, arguments, &key, &associated) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (data.length > LARGEST_MESSAGE) {
        return fault(&caller, "the data has more than 68719476704 bytes");
    }
    if (openssl_require(context, caller.name, OPENSSL_CRYPTO) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    size_t length = NONCE_SIZE + data.length + TAG_SIZE;
    if (spend(context, data.length, length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    unsigned char *output = istle_allocate(length);
    if (getentropy(output, NONCE_SIZE) != 0) { /* a fault, as in the randomness library (ADR-021) */
        istle_free(output);
        return fault(&caller, "the operating system gave no random bytes");
    }
    int written;
    EVP_CIPHER_CTX *cipher = start_cipher(key, output, true);
    bool encrypted = cipher != NULL && update(cipher, associated, NULL) &&
                     update(cipher, data, output + NONCE_SIZE) &&
                     EVP_CipherFinal_ex(cipher, output + NONCE_SIZE + data.length, &written) == 1 &&
                     EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_AEAD_GET_TAG, TAG_SIZE,
                                         output + NONCE_SIZE + data.length) == 1;
    EVP_CIPHER_CTX_free(cipher);
    if (encrypted) {
        *result = istle_buffer(context, (const char *)output, length);
    }
    istle_free(output);
    return encrypted ? ISTLE_OK : openssl_fault(&caller);
}

static istle_status decrypt_data(istle_context *context, size_t count, const istle_value *arguments,
                                 istle_value *result) {
    const struct caller caller = {context, "cryptography/decrypt"};
    struct bytes key = {"", 0};
    struct bytes message = {"", 0};
    struct bytes associated = {"", 0};
    if (!get_buffer(context, arguments[1], &message)) {
        return fault(&caller, "expected a key, a buffer that encrypt gave, and maybe what is "
                              "associated with it");
    }
    if (get_message(&caller, count, arguments, &key, &associated) != ISTLE_OK ||
        spend(context, message.length, message.length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (openssl_require(context, caller.name, OPENSSL_CRYPTO) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    bool genuine = false;
    if (message.length >= NONCE_SIZE + TAG_SIZE &&
        message.length - NONCE_SIZE - TAG_SIZE <= LARGEST_MESSAGE) {
        struct bytes data = {message.start + NONCE_SIZE, message.length - NONCE_SIZE - TAG_SIZE};
        unsigned char tag[TAG_SIZE];
        memcpy(tag, data.start + data.length, TAG_SIZE);
        unsigned char *output = istle_allocate(data.length + 1); /* never of size zero */
        int written;
        EVP_CIPHER_CTX *cipher = start_cipher(key, unsigned_bytes(message), false);
        bool ready = cipher != NULL && update(cipher, associated, NULL) &&
                     update(cipher, data, output) &&
                     EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_AEAD_SET_TAG, TAG_SIZE, tag) == 1;
        genuine = ready && EVP_CipherFinal_ex(cipher, output + data.length, &written) == 1;
        EVP_CIPHER_CTX_free(cipher);
        if (genuine) {
            *result = istle_buffer(context, (const char *)output, data.length);
        }
        OPENSSL_cleanse(output, data.length);
        istle_free(output);
        if (!ready) {
            return openssl_fault(&caller);
        }
    }
    if (genuine) {
        return ISTLE_OK;
    }
    ERR_clear_error();
    return istle_error(context, "cannot-decrypt",
                       "the key, the bytes or what is associated with them is not the right one",
                       NULL, result);
}

/* --- Passwords --- */

/* A hash in progress. Programs never see it. */
struct request {
    struct password_job *job;
    bool checking; /* whether the password is compared with the hash below */
    struct password_hash expected;
};

static void release_request(void *data) {
    struct request *request = data;
    password_release(request->job);
    istle_free(request);
}

static const istle_resource_type request_type = {.name = "password-request",
                                                 .release = release_request};

/* Goes on with a request, the only argument, once its thread has ended. */
static istle_status finish_password(istle_context *context, size_t count,
                                    const istle_value *arguments, istle_value *result) {
    void *data;
    if (istle_get_resource(context, arguments[0], &request_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    const struct request *request = data;
    if (!password_has_ended(request->job)) {
        const istle_wait wait = {.descriptor = password_descriptor(request->job)};
        return istle_pause(context, &wait, finish_password, count, arguments);
    }
    const struct password_hash *hash = password_result(request->job);
    if (hash == NULL) {
        const struct caller caller = {context, request->checking ? "cryptography/password-matches?"
                                                                 : "cryptography/hash-password"};
        return openssl_fault(&caller);
    }
    if (request->checking) {
        const struct password_hash *expected = &request->expected;
        *result = istle_boolean(
            context, CRYPTO_memcmp(hash->hash, expected->hash, expected->hash_length) == 0);
        return ISTLE_OK;
    }
    char text[PASSWORD_TEXT_SIZE];
    password_write(hash, text);
    return istle_string(context, text, strlen(text), result);
}

/* Pays for the hash, which is as much work for any password, and starts it. */
static istle_status start_password(istle_context *context, struct bytes password,
                                   const struct password_hash *hash, bool checking,
                                   istle_value *result) {
    if (istle_limit_spend(context, password_work(hash) / 8, (size_t)password_memory(hash)) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct request *request = istle_allocate(sizeof *request);
    *request = (struct request){.job = password_start(password.start, password.length, hash),
                                .checking = checking,
                                .expected = *hash};
    istle_value handle = istle_resource(context, &request_type, request);
    return finish_password(context, 1, &handle, result);
}

static istle_status hash_password(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    (void)count;
    const struct caller caller = {context, "cryptography/hash-password"};
    struct bytes password = {"", 0};
    struct password_hash hash;
    if (!get_data(context, arguments[0], &password)) {
        return fault(&caller, "expected a password, a string or a buffer");
    }
    if (openssl_require(context, caller.name, OPENSSL_CRYPTO) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    password_choose_cost(&hash);
    if (getentropy(hash.salt, hash.salt_length) != 0) {
        return fault(&caller, "the operating system gave no random bytes");
    }
    return start_password(context, password, &hash, false, result);
}

static istle_status password_matches(istle_context *context, size_t count,
                                     const istle_value *arguments, istle_value *result) {
    (void)count;
    const struct caller caller = {context, "cryptography/password-matches?"};
    struct bytes password = {"", 0};
    struct bytes text = {"", 0};
    struct password_hash hash;
    if (!get_data(context, arguments[0], &password) ||
        istle_type_of(arguments[1]) != ISTLE_STRING || !get_data(context, arguments[1], &text)) {
        return fault(&caller,
                     "expected a password and a string that cryptography/hash-password gave");
    }
    if (openssl_require(context, caller.name, OPENSSL_CRYPTO) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!password_read(text.start, text.length, &hash)) {
        ERR_clear_error();
        return istle_error(context, "invalid-password-hash",
                           "the text is not the hash of a password", NULL, result);
    }
    return start_password(context, password, &hash, true, result);
}

istle_init istle_cryptography_init;

istle_status istle_cryptography_init(istle_context *context) {
    static const istle_definition functions[] = {
        {"digest",
         digest,
         {2, 2, "cryptography/digest: expected an algorithm and a string or a buffer"},
         "`(cryptography/digest algorithm data)`: a buffer with the SHA-2 digest of a string or a "
         "buffer. The "
         "algorithm is `:sha-256` or `:sha-512`. For passwords, use `cryptography/hash-password`."},
        {"authentication-code",
         authentication_code,
         {3, 3,
          "cryptography/authentication-code: expected an algorithm, a key and the data, strings or "
          "buffers"},
         "`(cryptography/authentication-code algorithm key data)`: a buffer with the HMAC of the "
         "data, which "
         "only who has the key can make. The algorithm is `:sha-256` or `:sha-512`."},
        {"derive-key",
         derive_key,
         {3, 4,
          "cryptography/derive-key: expected a key, which is a buffer, the number of bytes, the "
          "purpose and maybe a salt"},
         "`(cryptography/derive-key key count purpose salt)`: a new key of as many bytes as the "
         "count, made "
         "from another one for a purpose, with HKDF. The salt is optional."},
        {"encrypt",
         encrypt_data,
         {2, 3,
          "cryptography/encrypt: expected a key, a string or a buffer, and maybe what is "
          "associated with it"},
         "`(cryptography/encrypt key data associated)`: a buffer with the data encrypted, which "
         "`cryptography/decrypt` "
         "reads with the same key, a buffer of 32 bytes. What is associated with the data, "
         "optional, is protected from changes, but not included."},
        {"decrypt",
         decrypt_data,
         {2, 3,
          "cryptography/decrypt: expected a key, a buffer that encrypt gave, and maybe what is "
          "associated with it"},
         "`(cryptography/decrypt key bytes associated)`: a buffer with the data that "
         "`cryptography/encrypt` received, or "
         "an error if anything is not the same."},
        {"hash-password",
         hash_password,
         {1, 1, "cryptography/hash-password: expected a password, a string or a buffer"},
         "`(cryptography/hash-password password)`: a string to keep in place of a password, which "
         "`cryptography/password-matches?` reads. It is slow on purpose, and pauses the fiber."},
        {"password-matches?",
         password_matches,
         {2, 2,
          "cryptography/password-matches?: expected a password and a string that "
          "cryptography/hash-password gave"},
         "`(cryptography/password-matches? password hash)`: whether the password is the one that "
         "`cryptography/hash-password` received. It pauses the fiber."},
        {"same-bytes?",
         same_bytes,
         {2, 2, "cryptography/same-bytes?: expected two strings or buffers"},
         "`(cryptography/same-bytes? a b)`: whether two strings or buffers have the same bytes, in "
         "a time that "
         "does not tell where they differ."},
    };
    if (istle_library_declare(context, "cryptography") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_functions_register(context, sizeof functions / sizeof functions[0], functions);
}
