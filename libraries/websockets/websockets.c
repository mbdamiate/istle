#include "connection.h"

#include "../openssl/openssl.h"

#include <string.h>

/*
 * The websockets library: evaluates websockets.ist, which has the handshake, over the functions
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

/* --- Keys of the handshake --- */

/* (new-key): random bytes in base64, which the server has to answer. */
static istle_status new_key(istle_context *context, size_t count, const istle_value *arguments,
                            istle_value *result) {
    (void)count;
    unsigned char bytes[KEY_SIZE];
    unsigned char text[KEY_LENGTH + 1];
    (void)arguments;
    if (openssl_require(context, "websockets", OPENSSL_CRYPTO) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (websockets_fill_random(context, bytes, sizeof bytes) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    EVP_EncodeBlock(text, bytes, sizeof bytes);
    return istle_string(context, (const char *)text, KEY_LENGTH, result);
}

/* Whether a key of 24 bytes is 16 bytes in base64. */
static bool is_key(const char *key) {
    unsigned char decoded[KEY_LENGTH];
    if (key[KEY_LENGTH - 3] == '=' || strcmp(key + KEY_LENGTH - 2, "==") != 0) {
        return false;
    }
    /* The bytes that stand for the padding count, so there are always 18. */
    return EVP_DecodeBlock(decoded, (const unsigned char *)key, KEY_LENGTH) == KEY_SIZE + 2;
}

/* (answer-key key): what a server answers to the key, or nil when it is not a key. */
static istle_status answer_key(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    (void)count;
    static const char suffix[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"; /* of RFC 6455 */
    char joined[KEY_LENGTH + sizeof suffix];
    unsigned char digest[DIGEST_SIZE];
    unsigned char text[ANSWER_LENGTH + 1];
    const char *key;
    size_t length;
    if (istle_get_string(context, arguments[0], &key, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (length != KEY_LENGTH) { /* most often none, which needs no OpenSSL */
        return ISTLE_OK;
    }
    if (openssl_require(context, "websockets", OPENSSL_CRYPTO) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!is_key(key)) {
        ERR_clear_error();
        return ISTLE_OK;
    }
    memcpy(joined, key, KEY_LENGTH);
    memcpy(joined + KEY_LENGTH, suffix, sizeof suffix);
    if (EVP_Digest(joined, sizeof joined - 1, digest, NULL, EVP_sha1(), NULL) != 1) {
        ERR_clear_error(); /* or the tls library would find it */
        return istle_fault(context, "OpenSSL cannot compute the answer of a WebSocket");
    }
    EVP_EncodeBlock(text, digest, sizeof digest);
    return istle_string(context, (const char *)text, ANSWER_LENGTH, result);
}

/* --- The library --- */

static const unsigned char source[] = {
#include "websockets_source.inc"
};

istle_init istle_websockets_init;

/* Defined when one of them is first used (ADR-062). */
static const char *const names[] = {"open",  "accept",  "send-message", "receive-message",
                                    "close", "protocol"};

enum {
    NAME_COUNT = sizeof names / sizeof names[0],
    SOURCE_COUNT = 2 /* the first names, whose values the source gives */
};

/*
 * The source receives three functions under names that then get their own values. It has no name,
 * so that faults point to the program that uses the library.
 */
static istle_status define_names(istle_context *context) {
    static const istle_definition parts[] = {
        {"open", websockets_create, {4, 4, "create-websocket: expected 4 arguments"}, NULL},
        {"accept", answer_key, {1, 1, "answer-key: expected 1 argument"}, NULL},
        {"send-message", new_key, {0, 0, "new-key: expected no arguments"}, NULL},
    };
    static const istle_definition functions[] = {
        {"send-message",
         websockets_send,
         {2, 2, "websockets/send-message: expected a websocket and a message"},
         "`(websockets/send-message websocket message)`: sends a string as text or a buffer as "
         "bytes, and "
         "gives `nil` once it left."},
        {"receive-message",
         websockets_receive,
         {1, 1, "websockets/receive-message: expected a websocket"},
         "`(websockets/receive-message websocket)`: waits for the next message, a string or a "
         "buffer, and "
         "gives `nil` once the other side closed the websocket."},
        {"close",
         websockets_close,
         {1, 3, "websockets/close: expected a websocket and, optionally, a code and a reason"},
         "`(websockets/close websocket code reason)`: tells the other side that the conversation "
         "ends, waits for its answer and closes the connection. The code, 1000 when left out, and "
         "the reason are optional."},
        {"protocol",
         websockets_protocol,
         {1, 1, "websockets/protocol: expected a websocket"},
         "`(websockets/protocol websocket)`: the protocol that both sides agreed on, or `nil`."},
    };
    static const char *const texts[SOURCE_COUNT] = {
        "`(websockets/open url options)`: connects to a server at a URL of `ws://` or `wss://`, "
        "and gives a websocket. The options are optional.",
        "`(websockets/accept request action options)`: the response with which a handler of "
        "`http/serve` accepts a websocket, which the action then receives. The options are "
        "optional."};
    istle_value result;
    size_t count;
    istle_value *given = NULL;
    if (istle_functions_register(context, sizeof parts / sizeof parts[0], parts) != ISTLE_OK ||
        istle_evaluate(context, NULL, (const char *)source, sizeof source, &result) != ISTLE_OK ||
        istle_get_elements(context, result, &count, &given) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < SOURCE_COUNT && i < count && status == ISTLE_OK; i++) {
        status = istle_global_define(context, names[i], given[i]);
        if (status == ISTLE_OK) {
            status = istle_documentation_set(context, names[i], texts[i]);
        }
    }
    istle_free(given);
    return status == ISTLE_OK ? istle_functions_register(
                                    context, sizeof functions / sizeof functions[0], functions)
                              : ISTLE_FAULT;
}

istle_status istle_websockets_init(istle_context *context) {
    if (istle_library_declare(context, "websockets") != ISTLE_OK ||
        istle_library_require(context, "prelude") != ISTLE_OK ||
        istle_library_require(context, "text") != ISTLE_OK ||
        istle_library_require(context, "http") != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_names_define_later(context, NAME_COUNT, names, define_names);
}
