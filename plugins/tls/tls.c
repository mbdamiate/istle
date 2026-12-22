#define OPENSSL_API_COMPAT 30000 /* only what OpenSSL 3.0 does not deprecate (ADR-029) */
#define OPENSSL_NO_DEPRECATED

#include "istle.h"

#include <limits.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if OPENSSL_VERSION_NUMBER < 0x30000000L
#error "the tls plugin needs OpenSSL 3.0 or later"
#endif

/*
 * The tls plugin: TLS streams over other streams, with OpenSSL (ADR-029).
 *
 * OpenSSL never touches the stream below. It reads from a buffer in memory, which this plugin fills
 * with what the stream below gives, and writes to another, which this plugin empties into the
 * stream below. So every wait is a wait of the stream below, with its limits of time and its
 * errors.
 */

enum {
    INPUT_SIZE = 16384 + 2048, /* a whole record of TLS, with what TLS adds to its bytes */
    WRITE_SIZE = 65536         /* the most plain bytes that one write takes */
};

struct tls {
    SSL *ssl;
    istle_value below; /* pinned: the stream that this one owns */
    char *host;        /* of the server, for a client; NULL for a server */
    bool ended;        /* the stream below has nothing more to read */
    bool handshaken;
    bool failed; /* OpenSSL had a fatal failure, after which it must not close the session */
    /* What OpenSSL produced and the stream below has not taken yet, from start to end. */
    char *outgoing;
    size_t outgoing_start;
    size_t outgoing_end;
    size_t outgoing_capacity;
    /*
     * The plain bytes of a write whose records still wait to go below. The write that tries again
     * finds them here, and they are not encrypted twice.
     */
    char *pending;
    size_t pending_length;
};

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

/* OpenSSL refuses this once it has allocated, as when whoever embeds Istle uses it too. */
static void use_core_allocator(void) {
    CRYPTO_set_mem_functions(allocate, reallocate, release_memory);
}

static pthread_once_t allocator_once = PTHREAD_ONCE_INIT;

/* --- Errors --- */

/* A new string, as printf writes it. The caller frees it. */
static char *format(const char *template, ...) {
    va_list arguments;
    va_start(arguments, template);
    int size = vsnprintf(NULL, 0, template, arguments);
    va_end(arguments);
    char *text = istle_allocate((size_t)size + 1);
    va_start(arguments, template);
    vsnprintf(text, (size_t)size + 1, template, arguments);
    va_end(arguments);
    return text;
}

/* Adds the name of the function to the latest fault. */
static istle_status fault_in(istle_context *context, const char *function) {
    char *message = format("%s: %s", function, istle_fault_message(context));
    istle_status status = istle_fault(context, message);
    istle_free(message);
    return status;
}

/*
 * Why OpenSSL failed, in its words, or the reason given. The first failure it recorded is the
 * cause, and the others say what it was doing.
 */
static const char *reason_of(char *text, size_t size, const char *otherwise) {
    unsigned long code = ERR_peek_error();
    if (code == 0) {
        return otherwise;
    }
    if (ERR_SYSTEM_ERROR(code)) {
        return strerror(ERR_GET_REASON(code));
    }
    const char *reason = ERR_reason_error_string(code);
    if (reason == NULL) {
        ERR_error_string_n(code, text, size);
        reason = text;
    }
    return reason;
}

/* An error with a message and a table of a key and a string, when the key is not NULL. */
static istle_status create_error(istle_context *context, const char *kind, const char *message,
                                 size_t pair_count, const char *const *keys,
                                 const char *const *values, istle_value *result) {
    istle_value pairs[4];
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < pair_count && status == ISTLE_OK; i++) {
        status = istle_keyword(context, keys[i], &pairs[2 * i]);
        if (status == ISTLE_OK) {
            status = istle_string(context, values[i], strlen(values[i]), &pairs[2 * i + 1]);
        }
    }
    if (status == ISTLE_OK) {
        istle_value details = pair_count == 0 ? NULL : istle_table(context, pair_count, pairs);
        status = istle_error(context, kind, message, details, result);
    }
    return status;
}

/* A failure of TLS, such as "cannot speak TLS with example.com: wrong version number". */
static istle_status tls_failure(istle_context *context, const struct tls *tls, const char *reason,
                                istle_value *result) {
    static const char *const keys[] = {"host"};
    char *message = tls->host == NULL ? format("cannot speak TLS with a client: %s", reason)
                                      : format("cannot speak TLS with %s: %s", tls->host, reason);
    const char *const values[] = {tls->host};
    istle_status status = create_error(context, "tls-failure", message, tls->host == NULL ? 0 : 1,
                                       keys, values, result);
    istle_free(message);
    return status;
}

/* The latest failure of OpenSSL, after which the session is over. */
static istle_status answer_failure(istle_context *context, struct tls *tls,
                                   istle_stream_answer *answer) {
    char text[256];
    tls->failed = true;
    answer->state = ISTLE_STREAM_ERROR;
    return tls_failure(context, tls,
                       reason_of(text, sizeof text, "the other side broke the rules of TLS"),
                       &answer->error);
}

/* --- The stream below --- */

static void reset(istle_stream_answer *answer) {
    *answer = (istle_stream_answer){.state = ISTLE_STREAM_READY, .wait.descriptor = -1};
}

/* Moves what OpenSSL produced to the outgoing bytes. */
static void collect(struct tls *tls) {
    BIO *produced = SSL_get_wbio(tls->ssl);
    size_t available;
    while ((available = BIO_ctrl_pending(produced)) > 0) {
        if (tls->outgoing_start > 0) {
            memmove(tls->outgoing, tls->outgoing + tls->outgoing_start,
                    tls->outgoing_end - tls->outgoing_start);
            tls->outgoing_end -= tls->outgoing_start;
            tls->outgoing_start = 0;
        }
        if (available > INT_MAX) {
            available = INT_MAX;
        }
        if (tls->outgoing_end + available > tls->outgoing_capacity) {
            tls->outgoing_capacity = tls->outgoing_end + available;
            tls->outgoing = istle_reallocate(tls->outgoing, tls->outgoing_capacity);
        }
        int count = BIO_read(produced, tls->outgoing + tls->outgoing_end, (int)available);
        if (count <= 0) {
            return;
        }
        tls->outgoing_end += (size_t)count;
    }
}

/* Writes the outgoing bytes below. The answer is ready once all of them went. */
static istle_status flush(istle_context *context, struct tls *tls, istle_stream_answer *answer) {
    collect(tls);
    reset(answer);
    while (tls->outgoing_start < tls->outgoing_end) {
        if (istle_stream_write(context, tls->below, tls->outgoing + tls->outgoing_start,
                               tls->outgoing_end - tls->outgoing_start, answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer->state != ISTLE_STREAM_READY) {
            return ISTLE_OK;
        }
        tls->outgoing_start += answer->count;
    }
    reset(answer);
    return ISTLE_OK;
}

/*
 * Reads once from below for OpenSSL. The answer is ready once something arrived or the stream below
 * ended, which OpenSSL then sees.
 */
static istle_status feed(istle_context *context, struct tls *tls, istle_stream_answer *answer) {
    char bytes[INPUT_SIZE];
    if (istle_stream_read(context, tls->below, bytes, sizeof bytes, answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    BIO *received = SSL_get_rbio(tls->ssl);
    if (answer->state == ISTLE_STREAM_READY) {
        BIO_write(received, bytes, (int)answer->count);
    } else if (answer->state == ISTLE_STREAM_END) {
        tls->ended = true;
        BIO_set_mem_eof_return(received, 0);
        answer->state = ISTLE_STREAM_READY;
    }
    answer->count = 0;
    return ISTLE_OK;
}

/* --- The TLS stream --- */

static istle_status read_tls(istle_context *context, void *data, char *bytes, size_t capacity,
                             istle_stream_answer *answer) {
    struct tls *tls = data;
    istle_stream_answer below;
    /* Whatever waits to go below goes first, but reading does not wait for it. */
    if (flush(context, tls, &below) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (;;) {
        size_t count;
        ERR_clear_error();
        int done = SSL_read_ex(tls->ssl, bytes, capacity, &count);
        if (done == 1) {
            answer->count = count;
            return flush(context, tls, &below); /* in case reading produced an answer */
        }
        int failure = SSL_get_error(tls->ssl, done);
        if (failure == SSL_ERROR_ZERO_RETURN) {
            answer->state = ISTLE_STREAM_END;
            return ISTLE_OK;
        }
        if (failure != SSL_ERROR_WANT_READ || tls->ended) {
            return answer_failure(context, tls, answer);
        }
        if (feed(context, tls, &below) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (below.state != ISTLE_STREAM_READY) {
            *answer = below;
            return ISTLE_OK;
        }
    }
}

/* Answers ready with the pending bytes once they all went below. */
static istle_status finish_write(istle_context *context, struct tls *tls,
                                 istle_stream_answer *answer) {
    if (flush(context, tls, answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (answer->state == ISTLE_STREAM_READY) {
        answer->count = tls->pending_length;
    }
    if (answer->state != ISTLE_STREAM_NOT_READY) {
        tls->pending_length = 0;
    }
    return ISTLE_OK;
}

static istle_status write_tls(istle_context *context, void *data, const char *bytes, size_t length,
                              istle_stream_answer *answer) {
    struct tls *tls = data;
    if (tls->pending_length > 0) {
        if (length >= tls->pending_length &&
            memcmp(bytes, tls->pending, tls->pending_length) == 0) {
            return finish_write(context, tls, answer);
        }
        /* Another fiber is in the middle of a write, which goes first. */
        if (flush(context, tls, answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer->state == ISTLE_STREAM_READY) {
            answer->state = ISTLE_STREAM_NOT_READY;
        }
        return ISTLE_OK;
    }
    if (flush(context, tls, answer) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (answer->state != ISTLE_STREAM_READY) {
        return ISTLE_OK;
    }
    size_t chunk = length < WRITE_SIZE ? length : WRITE_SIZE;
    for (;;) {
        size_t written;
        ERR_clear_error();
        int done = SSL_write_ex(tls->ssl, bytes, chunk, &written);
        if (done == 1) {
            break;
        }
        if (SSL_get_error(tls->ssl, done) != SSL_ERROR_WANT_READ || tls->ended) {
            return answer_failure(context, tls, answer);
        }
        if (feed(context, tls, answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        if (answer->state != ISTLE_STREAM_READY) {
            return ISTLE_OK;
        }
    }
    tls->pending = istle_reallocate(tls->pending, chunk);
    memcpy(tls->pending, bytes, chunk);
    tls->pending_length = chunk;
    return finish_write(context, tls, answer);
}

/*
 * Tells the other side that the session ends, if it can do so without waiting, and closes the
 * stream below. The other side may never read, and closing must not wait for it.
 */
static istle_status close_tls(istle_context *context, void *data, istle_stream_answer *answer) {
    struct tls *tls = data;
    if (tls->handshaken && !tls->failed) {
        ERR_clear_error();
        SSL_shutdown(tls->ssl);
        if (flush(context, tls, answer) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    ERR_clear_error();
    return istle_stream_close(context, tls->below, answer);
}

static void release_tls(void *data) {
    struct tls *tls = data;
    SSL_free(tls->ssl);
    istle_unpin(tls->below);
    istle_free(tls->host);
    istle_free(tls->outgoing);
    istle_free(tls->pending);
    istle_free(tls);
}

static const istle_stream_operations tls_operations = {
    .read = read_tls, .write = write_tls, .close = close_tls};
static const istle_resource_type tls_type = {
    .name = "tls", .release = release_tls, .stream = &tls_operations};

/* --- The handshake --- */

/* Ends a handshake that failed: tells the other side why, if it can, and closes the stream below.
 */
static istle_status give_up(istle_context *context, struct tls *tls, istle_value error,
                            istle_value *result) {
    istle_stream_answer ignored;
    tls->failed = true;
    if (flush(context, tls, &ignored) != ISTLE_OK ||
        istle_stream_close(context, tls->below, &ignored) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *result = error;
    return ISTLE_OK;
}

/* Why a handshake failed, as an error. */
static istle_status handshake_failure(istle_context *context, const struct tls *tls,
                                      istle_value *result) {
    char text[256];
    long verified = SSL_get_verify_result(tls->ssl);
    if (tls->host != NULL && verified != X509_V_OK) {
        static const char *const keys[] = {"host", "reason"};
        const char *reason = X509_verify_cert_error_string(verified);
        const char *const values[] = {tls->host, reason};
        char *message = format("cannot trust the certificate of %s: %s", tls->host, reason);
        istle_status status =
            create_error(context, "untrusted-certificate", message, 2, keys, values, result);
        istle_free(message);
        return status;
    }
    const char *otherwise =
        tls->ended ? "the other side ended before the handshake" : "the handshake failed";
    return tls_failure(context, tls, reason_of(text, sizeof text, otherwise), result);
}

/* Goes on with the handshake of a TLS stream, the only argument, and gives the stream. */
static istle_status continue_handshake(istle_context *context, size_t count,
                                       const istle_value *arguments, istle_value *result) {
    void *data;
    if (istle_get_resource(context, arguments[0], &tls_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct tls *tls = data;
    const char *function = tls->host == NULL ? "tls-server" : "tls-client";
    for (;;) {
        istle_stream_answer below;
        if (flush(context, tls, &below) != ISTLE_OK) {
            return fault_in(context, function);
        }
        if (below.state == ISTLE_STREAM_NOT_READY) {
            return istle_pause(context, &below.wait, continue_handshake, count, arguments);
        }
        if (below.state == ISTLE_STREAM_ERROR) {
            return give_up(context, tls, below.error, result);
        }
        if (tls->handshaken) {
            *result = arguments[0];
            return ISTLE_OK;
        }
        ERR_clear_error();
        int done = SSL_do_handshake(tls->ssl);
        if (done == 1) {
            tls->handshaken = true;
            continue; /* the last bytes of the handshake go below first */
        }
        if (SSL_get_error(tls->ssl, done) != SSL_ERROR_WANT_READ || tls->ended) {
            istle_value error;
            if (handshake_failure(context, tls, &error) != ISTLE_OK) {
                return ISTLE_FAULT;
            }
            return give_up(context, tls, error, result) == ISTLE_OK ? ISTLE_OK
                                                                    : fault_in(context, function);
        }
        /* What the handshake produced goes below before waiting for the answer. */
        if (flush(context, tls, &below) != ISTLE_OK) {
            return fault_in(context, function);
        }
        if (below.state == ISTLE_STREAM_READY && feed(context, tls, &below) != ISTLE_OK) {
            return fault_in(context, function);
        }
        if (below.state == ISTLE_STREAM_NOT_READY) {
            return istle_pause(context, &below.wait, continue_handshake, count, arguments);
        }
        if (below.state == ISTLE_STREAM_ERROR) {
            return give_up(context, tls, below.error, result);
        }
    }
}

/* Creates the TLS stream over the one below and starts its handshake. */
static istle_status begin(istle_context *context, SSL_CTX *configuration, istle_value below,
                          const char *host, istle_value *result) {
    SSL *ssl = SSL_new(configuration);
    BIO *received = BIO_new(BIO_s_mem());
    BIO *produced = BIO_new(BIO_s_mem());
    if (ssl == NULL || received == NULL || produced == NULL) {
        SSL_free(ssl);
        BIO_free(received);
        BIO_free(produced);
        return istle_fault(context, "cannot start TLS: out of memory");
    }
    BIO_set_mem_eof_return(received, -1); /* empty, for now */
    SSL_set_bio(ssl, received, produced);
    struct tls *tls = istle_allocate(sizeof *tls);
    *tls = (struct tls){.ssl = ssl, .below = istle_pin(context, below)};
    if (host == NULL) {
        SSL_set_accept_state(ssl);
    } else {
        size_t length = strlen(host) + 1;
        tls->host = istle_allocate(length);
        memcpy(tls->host, host, length);
        SSL_set_connect_state(ssl);
        /* An address as numbers is checked as such, and names the server to nobody. */
        if (X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(ssl), host) != 1) {
            SSL_set_tlsext_host_name(ssl, host);
            SSL_set1_host(ssl, host);
        }
        ERR_clear_error();
    }
    istle_value handle = istle_resource(context, &tls_type, tls);
    return continue_handshake(context, 1, &handle, result);
}

/* --- Configurations --- */

/* What clients and servers share. NULL when out of memory. */
static SSL_CTX *create_configuration(bool server) {
    SSL_CTX *configuration = SSL_CTX_new(server ? TLS_server_method() : TLS_client_method());
    if (configuration == NULL) {
        return NULL;
    }
    SSL_CTX_set_min_proto_version(configuration, TLS1_2_VERSION);
    SSL_CTX_set_options(configuration,
                        SSL_OP_NO_RENEGOTIATION | SSL_OP_IGNORE_UNEXPECTED_EOF | SSL_OP_NO_TICKET);
    if (server) {
        SSL_CTX_set_num_tickets(configuration, 0); /* sessions are not resumed */
    } else {
        SSL_CTX_set_verify(configuration, SSL_VERIFY_PEER, NULL);
        SSL_CTX_set_default_verify_paths(configuration);
    }
    ERR_clear_error();
    return configuration;
}

/* Clients without authorities of their own share one, since reading those of the system is slow. */
static SSL_CTX *shared_client;
static pthread_once_t shared_client_once = PTHREAD_ONCE_INIT;

static void create_shared_client(void) { shared_client = create_configuration(false); }

/* Gives the string of the option, or NULL when the table does not have it. */
static istle_status get_path(istle_context *context, const char *function, istle_value options,
                             const char *name, const char **path) {
    istle_value key;
    istle_value value;
    size_t length;
    *path = NULL;
    if (istle_keyword(context, name, &key) != ISTLE_OK ||
        istle_table_get(context, options, key, &value) != ISTLE_OK) {
        return fault_in(context, function);
    }
    if (istle_type_of(value) == ISTLE_NIL) {
        return ISTLE_OK;
    }
    if (istle_type_of(value) != ISTLE_STRING ||
        istle_get_string(context, value, path, &length) != ISTLE_OK || strlen(*path) != length) {
        char *message =
            format("%s: expected the option :%s to be the path of a file", function, name);
        istle_status status = istle_fault(context, message);
        istle_free(message);
        return status;
    }
    return ISTLE_OK;
}

/* Checks that the options are a table, when there are any. */
static istle_status check_options(istle_context *context, const char *function, size_t count,
                                  size_t position, const istle_value *arguments) {
    if (count > position && istle_type_of(arguments[position]) != ISTLE_TABLE) {
        char *message = format("%s: expected the options to be a table", function);
        istle_status status = istle_fault(context, message);
        istle_free(message);
        return status;
    }
    return ISTLE_OK;
}

/* A certificate or a key that cannot be used, with the file in the context of the error. */
static istle_status file_failure(istle_context *context, istle_value below, const char *what,
                                 const char *path, const char *otherwise, istle_value *result) {
    static const char *const keys[] = {"file"};
    char text[256];
    char *message =
        format("cannot use the %s in %s: %s", what, path, reason_of(text, sizeof text, otherwise));
    const char *const values[] = {path};
    istle_status status = create_error(context, "tls-failure", message, 1, keys, values, result);
    istle_free(message);
    istle_stream_answer ignored;
    ERR_clear_error();
    if (status == ISTLE_OK) {
        status = istle_stream_close(context, below, &ignored);
    }
    return status;
}

/* --- Functions --- */

static istle_status tls_client(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    const char *host;
    const char *trust = NULL;
    size_t length;
    if (count < 2 || count > 3) {
        return istle_fault(context,
                           "tls-client: expected a stream, a host and, optionally, options");
    }
    if (istle_get_string(context, arguments[1], &host, &length) != ISTLE_OK) {
        return fault_in(context, "tls-client");
    }
    if (length == 0 || strlen(host) != length) {
        return istle_fault(context, "tls-client: expected the name or the address of a host");
    }
    if (check_options(context, "tls-client", count, 2, arguments) != ISTLE_OK ||
        (count == 3 &&
         get_path(context, "tls-client", arguments[2], "trust", &trust) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    if (trust == NULL) {
        pthread_once(&shared_client_once, create_shared_client);
        if (shared_client == NULL) {
            return istle_fault(context, "tls-client: out of memory");
        }
        return begin(context, shared_client, arguments[0], host, result);
    }
    SSL_CTX *configuration = create_configuration(false);
    if (configuration == NULL) {
        return istle_fault(context, "tls-client: out of memory");
    }
    istle_status status;
    if (SSL_CTX_load_verify_locations(configuration, trust, NULL) != 1) {
        status =
            file_failure(context, arguments[0], "authorities", trust, "no certificates", result);
    } else {
        status = begin(context, configuration, arguments[0], host, result);
    }
    SSL_CTX_free(configuration); /* each session keeps a reference of its own */
    return status;
}

static istle_status tls_server(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    const char *certificate;
    const char *key;
    if (count != 2) {
        return istle_fault(context, "tls-server: expected a stream and options");
    }
    if (check_options(context, "tls-server", count, 1, arguments) != ISTLE_OK ||
        get_path(context, "tls-server", arguments[1], "certificate", &certificate) != ISTLE_OK ||
        get_path(context, "tls-server", arguments[1], "key", &key) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (certificate == NULL || key == NULL) {
        return istle_fault(context, "tls-server: expected the options :certificate and :key");
    }
    SSL_CTX *configuration = create_configuration(true);
    if (configuration == NULL) {
        return istle_fault(context, "tls-server: out of memory");
    }
    istle_status status;
    if (SSL_CTX_use_certificate_chain_file(configuration, certificate) != 1) {
        status = file_failure(context, arguments[0], "certificate", certificate,
                              "not a certificate", result);
    } else if (SSL_CTX_use_PrivateKey_file(configuration, key, SSL_FILETYPE_PEM) != 1) {
        status = file_failure(context, arguments[0], "key", key, "not a key", result);
    } else if (SSL_CTX_check_private_key(configuration) != 1) {
        ERR_clear_error();
        status = file_failure(context, arguments[0], "key", key,
                              "it does not belong to the certificate", result);
    } else {
        status = begin(context, configuration, arguments[0], NULL, result);
    }
    SSL_CTX_free(configuration);
    return status;
}

istle_init istle_tls_init;

istle_status istle_tls_init(istle_context *context) {
    pthread_once(&allocator_once, use_core_allocator);
    static const struct {
        const char *name;
        istle_function *function;
        const char *documentation;
    } functions[] = {
        {"tls-client", tls_client,
         "`(tls-client stream host options)`: speaks TLS as a client over a stream, and gives a "
         "new stream once the certificate of the host is checked. The options are optional."},
        {"tls-server", tls_server,
         "`(tls-server stream options)`: speaks TLS as a server over a stream, with the "
         "certificate and the key that the options name, and gives a new stream."},
    };
    if (istle_plugin_declare(context, "tls", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; i++) {
        if (istle_function_register(context, functions[i].name, functions[i].function) !=
                ISTLE_OK ||
            istle_documentation_set(context, functions[i].name, functions[i].documentation) !=
                ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}
