#define OPENSSL_API_COMPAT 30000 /* only what OpenSSL 3.0 does not deprecate (ADR-029) */
#define OPENSSL_NO_DEPRECATED

#include "connection.h"

#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <pthread.h>
#include <string.h>

#if OPENSSL_VERSION_NUMBER < 0x30000000L
#error "the websockets plugin needs OpenSSL 3.0 or later"
#endif

/*
 * The websockets plugin: evaluates websockets.ist, which has the handshake, over the functions
 * below and those of connection.c (ADR-065).
 *
 * The handshake asks for SHA-1, which nothing should use to protect anything, and which only shows
 * here that the server speaks WebSocket. So programs cannot reach it (ADR-057).
 */

enum {
    KEY_SIZE = 16,      /* in bytes */
    KEY_LENGTH = 24,    /* in base64 */
    DIGEST_SIZE = 20,   /* of SHA-1 */
    ANSWER_LENGTH = 28, /* a digest in base64 */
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

/* OpenSSL refuses this once it has allocated. The tls plugin gives it the same allocator. */
static void use_core_allocator(void) {
    CRYPTO_set_mem_functions(allocate, reallocate, release_memory);
}

static pthread_once_t allocator_once = PTHREAD_ONCE_INIT;

/* --- Keys of the handshake --- */

/* (new-key): random bytes in base64, which the server has to answer. */
static istle_status new_key(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    unsigned char bytes[KEY_SIZE];
    unsigned char text[KEY_LENGTH + 1];
    (void)arguments;
    if (count != 0) {
        return istle_fault(context, "new-key: expected no arguments");
    }
    if (websockets_fill_random(context, bytes, sizeof bytes) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    EVP_EncodeBlock(text, bytes, sizeof bytes);
    return istle_string(context, (const char *)text, KEY_LENGTH, result);
}

/* Whether a key is 16 bytes in base64. */
static bool is_key(const char *key, size_t length) {
    unsigned char decoded[KEY_LENGTH];
    if (length != KEY_LENGTH || key[KEY_LENGTH - 3] == '=' ||
        strcmp(key + KEY_LENGTH - 2, "==") != 0) {
        return false;
    }
    /* The bytes that stand for the padding count, so there are always 18. */
    return EVP_DecodeBlock(decoded, (const unsigned char *)key, KEY_LENGTH) == KEY_SIZE + 2;
}

/* (answer-key key): what a server answers to the key, or nil when it is not a key. */
static istle_status answer_key(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    static const char suffix[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"; /* of RFC 6455 */
    char joined[KEY_LENGTH + sizeof suffix];
    unsigned char digest[DIGEST_SIZE];
    unsigned char text[ANSWER_LENGTH + 1];
    const char *key;
    size_t length;
    if (count != 1) {
        return istle_fault(context, "answer-key: expected 1 argument");
    }
    if (istle_get_string(context, arguments[0], &key, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!is_key(key, length)) {
        ERR_clear_error();
        return ISTLE_OK;
    }
    memcpy(joined, key, KEY_LENGTH);
    memcpy(joined + KEY_LENGTH, suffix, sizeof suffix);
    if (EVP_Digest(joined, sizeof joined - 1, digest, NULL, EVP_sha1(), NULL) != 1) {
        ERR_clear_error(); /* or the tls plugin would find it */
        return istle_fault(context, "OpenSSL cannot compute the answer of a WebSocket");
    }
    EVP_EncodeBlock(text, digest, sizeof digest);
    return istle_string(context, (const char *)text, ANSWER_LENGTH, result);
}

/* --- The plugin --- */

static const unsigned char source[] = {
#include "websockets_source.inc"
};

istle_init istle_websockets_init;

/* Defined when one of them is first used (ADR-062), in the order of the texts below. */
static const char *const names[] = {"open-websocket",  "accept-websocket", "send-message",
                                    "receive-message", "close-websocket",  "websocket-protocol"};

enum {
    NAME_COUNT = sizeof names / sizeof names[0],
    SOURCE_COUNT = 2 /* the first names, whose values the source gives */
};

/*
 * The source receives three functions under names that then get their own values. It has no name,
 * so that faults point to the program that uses the plugin.
 */
static istle_status define_names(istle_context *context) {
    static istle_function *const functions[] = {
        NULL, NULL, websockets_send, websockets_receive, websockets_close, websockets_protocol};
    static const char *const texts[] = {
        "`(open-websocket url options)`: connects to a server at a URL of `ws://` or `wss://`, "
        "and gives a websocket. The options are optional.",
        "`(accept-websocket request action options)`: the response with which a handler of "
        "`serve-http` accepts a websocket, which the action then receives. The options are "
        "optional.",
        "`(send-message websocket message)`: sends a string as text or a buffer as bytes, and "
        "gives `nil` once it left.",
        "`(receive-message websocket)`: waits for the next message, a string or a buffer, and "
        "gives `nil` once the other side closed the websocket.",
        "`(close-websocket websocket code reason)`: tells the other side that the conversation "
        "ends, waits for its answer and closes the connection. The code, 1000 when left out, and "
        "the reason are optional.",
        "`(websocket-protocol websocket)`: the protocol that both sides agreed on, or `nil`.",
    };
    istle_value result;
    size_t count;
    istle_value *given = NULL;
    if (istle_function_register(context, "open-websocket", websockets_create) != ISTLE_OK ||
        istle_function_register(context, "accept-websocket", answer_key) != ISTLE_OK ||
        istle_function_register(context, "send-message", new_key) != ISTLE_OK ||
        istle_evaluate(context, NULL, (const char *)source, sizeof source, &result) != ISTLE_OK ||
        istle_get_elements(context, result, &count, &given) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < NAME_COUNT && status == ISTLE_OK; i++) {
        status = i < SOURCE_COUNT && i < count
                     ? istle_global_define(context, names[i], given[i])
                     : istle_function_register(context, names[i], functions[i]);
        if (status == ISTLE_OK) {
            status = istle_documentation_set(context, names[i], texts[i]);
        }
    }
    istle_free(given);
    return status;
}

istle_status istle_websockets_init(istle_context *context) {
    pthread_once(&allocator_once, use_core_allocator);
    if (istle_plugin_declare(context, "websockets", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_plugin_require(context, "prelude") != ISTLE_OK ||
        istle_plugin_require(context, "text") != ISTLE_OK ||
        istle_plugin_require(context, "http") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, NAME_COUNT, names, define_names);
}
