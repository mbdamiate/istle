#include "istle.h"
#include "test.h"
#include "use.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * Covers libraries/cryptography/ with the examples that the standards publish, messages with every
 * byte changed, hashes of passwords in fibers that go on, are cancelled or are left behind, and
 * the faults.
 */

istle_init istle_event_loop_init;
istle_init istle_clock_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_text_init;
istle_init istle_binary_init;
istle_init istle_cryptography_init;

/* What the tests share: hex reads hexadecimal, and scrypt-text writes the text of a hash. */
static const char definitions[] =
    "(define hex binary/parse-hexadecimal)"
    "(define unpadded (function (data) (text/replace (binary/base64-of data) \"=\" \"\")))"
    "(define scrypt-text (function (parameters salt hash)"
    "  (string \"$scrypt$\" parameters \"$\" (unpadded salt) \"$\" (unpadded hash))))"
    /* As cheap as they come, for tests that are not about the cost. */
    "(define cheap (scrypt-text \"ln=1,r=1,p=1\" \"salt\" (hex "
    "\"00112233445566778899aabbccddeeff\")"
    "))";

static istle_context *start(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(istle_library_load(context, istle_event_loop_init) == ISTLE_OK &&
          load_and_use(context, istle_clock_init, "clock") == ISTLE_OK &&
          istle_library_load(context, istle_prelude_init) == ISTLE_OK &&
          load_and_use(context, istle_sequences_init, "sequences") == ISTLE_OK &&
          load_and_use(context, istle_text_init, "text") == ISTLE_OK &&
          load_and_use(context, istle_binary_init, "binary") == ISTLE_OK &&
          load_and_use(context, istle_cryptography_init, "cryptography") == ISTLE_OK);
    CHECK(istle_evaluate(context, "definitions", definitions, sizeof definitions - 1, NULL) ==
          ISTLE_OK);
    return context;
}

/* Evaluates the source and compares the last value, as text, or the first line of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual = "";
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = fault_line(istle_fault_message(context));
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "%s\n  got: %.500s\n", source, actual);
    }
    istle_scope_close(context, scope);
    return same;
}

/* FIPS 180-4, in the examples of NIST. */
static void test_digests(void) {
    istle_context *context = start();
    CHECK(gives(context, "(binary/hexadecimal-of (cryptography/digest :sha-256 \"abc\"))",
                "\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\""));
    CHECK(gives(context, "(binary/hexadecimal-of (cryptography/digest :sha-256 (buffer)))",
                "\"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\""));
    CHECK(gives(context,
                "(binary/hexadecimal-of (cryptography/digest :sha-256 "
                "\"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq\"))",
                "\"248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1\""));
    CHECK(gives(context, "(binary/hexadecimal-of (cryptography/digest :sha-512 \"abc\"))",
                "\"ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f\""));
    CHECK(gives(context,
                "(define million (loop (text \"a\" i 0)"
                "  (if (= i 20) (text/slice text 0 1000000) (again (string text text) (+ i 1)))))"
                "(binary/hexadecimal-of (cryptography/digest :sha-256 million))",
                "\"cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0\""));
    istle_context_destroy(context);
}

/* RFC 4231, cases 1, 2 and 6, whose key is longer than a block. */
static void test_authentication_codes(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(binary/hexadecimal-of (cryptography/authentication-code :sha-256 "
                "(hex \"0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b\") \"Hi There\"))",
                "\"b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7\""));
    CHECK(gives(context,
                "(binary/hexadecimal-of (cryptography/authentication-code :sha-256 \"Jefe\" "
                "\"what do ya want for nothing?\"))",
                "\"5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843\""));
    CHECK(gives(context,
                "(binary/hexadecimal-of (cryptography/authentication-code :sha-512 \"Jefe\" "
                "\"what do ya want for nothing?\"))",
                "\"164b7a7bfcf819e2e395fbe73b56e0a387bd64222e831fd610270cd7ea250554"
                "9758bf75c05a994a6d034f65f8f0e6fdcaeab1a34d4a6b4b636e070a38bce737\""));
    CHECK(gives(context,
                "(define long (hex (text/slice (binary/hexadecimal-of (loop (b (buffer 170) i 0)"
                "  (if (= i 8) b (again (buffer b b) (+ i 1))))) 0 262)))"
                "(binary/hexadecimal-of (cryptography/authentication-code :sha-256 long "
                "\"Test Using Larger Than Block-Size Key - Hash Key First\"))",
                "\"60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54\""));
    CHECK(gives(context, "(length (cryptography/authentication-code :sha-256 \"k\" \"\"))", "32"));
    CHECK(gives(
        context,
        "(list (cryptography/same-bytes? \"abc\" (buffer \"abc\")) (cryptography/same-bytes? "
        "\"abc\" \"abd\")"
        "  (cryptography/same-bytes? \"abc\" \"ab\") (cryptography/same-bytes? \"\" (buffer)))",
        "(true false false true)"));
    istle_context_destroy(context);
}

/* RFC 5869, cases 1 to 3. */
static void test_derived_keys(void) {
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define key (hex \"0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b\"))"
        "(binary/hexadecimal-of (cryptography/derive-key key 42 (hex \"f0f1f2f3f4f5f6f7f8f9\")"
        "  (hex \"000102030405060708090a0b0c\")))",
        "\"3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf"
        "34007208d5b887185865\""));
    CHECK(gives(
        context,
        "(define count-up (function (start end)"
        "  (loop (bytes (buffer) i start)"
        "    (if (= i end) bytes (again (buffer bytes i) (+ i 1))))))"
        "(binary/hexadecimal-of (cryptography/derive-key (count-up 0 80) 82 (count-up 176 256) "
        "(count-up 96 176)))",
        "\"b11e398dc80327a1c8e7f78c596a49344f012eda2d4efad8a050cc4c19afa97c"
        "59045a99cac7827271cb41c65e590e09da3275600c2f09b8367793a9aca3db71"
        "cc30c58179ec3e87c14c01d5c1f3434f1d87\""));
    static const char no_salt[] =
        "\"8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a96c8\"";
    CHECK(gives(context, "(binary/hexadecimal-of (cryptography/derive-key key 42 \"\"))", no_salt));
    CHECK(gives(context, "(binary/hexadecimal-of (cryptography/derive-key key 42 \"\" \"\"))",
                no_salt));
    CHECK(gives(context, "(length (cryptography/derive-key key 8160 \"files\"))", "8160"));
    CHECK(gives(context,
                "(= (cryptography/derive-key key 32 \"a\") (cryptography/derive-key key 32 \"b\"))",
                "false"));
    istle_context_destroy(context);
}

/* Cases 14 and 16 of the specification of GCM, by McGrew and Viega, whose messages this reads. */
static void test_known_messages(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(binary/hexadecimal-of (cryptography/decrypt"
                "  (hex \"0000000000000000000000000000000000000000000000000000000000000000\")"
                "  (hex (string \"000000000000000000000000\" \"cea7403d4d606b6e074ec5d3baf39d18\""
                "    \"d0d1c8a799996bf0265b98b5d48ab919\"))))",
                "\"00000000000000000000000000000000\""));
    CHECK(gives(context,
                "(binary/hexadecimal-of (cryptography/decrypt"
                "  (hex \"feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308\")"
                "  (hex (string \"cafebabefacedbaddecaf888\""
                "    \"522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa\""
                "    \"8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662\""
                "    \"76fc6ece0f4e1768cddf8853bb2d551b\"))"
                "  (hex \"feedfacedeadbeeffeedfacedeadbeefabaddad2\")))",
                "\"d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39\""));
    istle_context_destroy(context);
}

static void test_changed_messages(void) {
    istle_context *context = start();
    CHECK(gives(
        context,
        "(define key (cryptography/digest :sha-256 \"a key for this test\"))"
        "(define message (cryptography/encrypt key \"attack at dawn\" \"orders\"))"
        "(list (length message) (string (cryptography/decrypt key message (buffer \"orders\"))))",
        "(42 \"attack at dawn\")"));
    /* Two messages never share a nonce, so they are never the same. */
    CHECK(gives(context, "(= message (cryptography/encrypt key \"attack at dawn\" \"orders\"))",
                "false"));
    CHECK(
        gives(context, "(length (cryptography/decrypt key (cryptography/encrypt key \"\")))", "0"));
    /* How many of the messages with one byte changed, cut short or made longer can be read. */
    CHECK(gives(
        context,
        "(define opens? (function (key message associated)"
        "  (let (data (cryptography/decrypt key message associated))"
        "    (if (error? data)"
        "      (do (assert (= (get (error-data data) :kind) :cannot-decrypt)) false)"
        "      true))))"
        "(define change (function (bytes i)"
        "  (buffer (text/slice bytes 0 i) (remainder (+ (get bytes i) 1) 256)"
        "    (text/slice bytes (+ i 1)))))"
        "(list (length (filter (function (i) (opens? key (change message i) \"orders\"))"
        "        (sequences/range 0 42)))"
        "  (length (filter (function (i) (opens? key (text/slice message 0 i) \"orders\"))"
        "        (sequences/range 0 42)))"
        "  (length (filter (function (i)"
        "          (opens? key message (change (buffer \"orders\") i))) (sequences/range 0 6)))"
        "  (length (filter (function (i) (opens? (change key i) message \"orders\"))"
        "        (sequences/range 0 32)))"
        "  (opens? key (buffer message 0) \"orders\") (opens? key message \"\")"
        "  (opens? key message \"orders\"))",
        "(0 0 0 0 false false true)"));
    istle_context_destroy(context);
}

/* RFC 7914, and a hash that passlib documents. */
static void test_known_passwords(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define first-hash (scrypt-text \"ln=10,r=8,p=16\" \"NaCl\" (hex (string"
                "  \"fdbabe1c9d3472007856e7190d01e9fe7c6ad7cbc8237830e77376634b373162\""
                "  \"2eaf30d92e22a3886ff109279d9830dac727afb94a83ee6d8360cbdfa2cc0640\"))))"
                "(list (cryptography/password-matches? \"password\" first-hash)"
                "  (cryptography/password-matches? \"Password\" first-hash)"
                "  (cryptography/password-matches? \"\" first-hash))",
                "(true false false)"));
    CHECK(gives(context,
                "(cryptography/password-matches? (buffer \"pleaseletmein\")"
                "  (scrypt-text \"ln=14,r=8,p=1\" \"SodiumChloride\" (hex (string"
                "  \"7023bdcb3afd7348461c06cd81fd38ebfda8fbba904f8e3ea9b543f6545da1f2\""
                "  \"d5432955613f0fcf62d49705242a9af9e61e85dc0d651e40dfcf017b45575887\"))))",
                "true"));
    CHECK(gives(context,
                "(cryptography/password-matches? \"password\" (string \"$scrypt$ln=16,r=8,p=1$\""
                "  \"aM15713r3Xsvxbi31lqr1Q$nFNh2CVHVjNldFVKDHDlm4CbdRSCdEBsjjJxD+iCs5E\"))",
                "true"));
    istle_context_destroy(context);
}

static void test_passwords(void) {
    istle_context *context = start();
    CHECK(gives(context,
                "(define hash (cryptography/hash-password \"correct horse\"))"
                "(list (text/slice hash 0 22) (length hash) (cryptography/password-matches? "
                "\"correct horse\" hash)"
                "  (cryptography/password-matches? \"correct hors\" hash))",
                "(\"$scrypt$ln=15,r=8,p=3$\" 88 true false)"));
    CHECK(gives(context, "(= hash (cryptography/hash-password \"correct horse\"))",
                "false")); /* the salt */
    istle_context_destroy(context);
}

static void test_texts_of_hashes(void) {
    istle_context *context = start();
    CHECK(gives(context, "(cryptography/password-matches? \"x\" cheap)", "false"));
    static const char *const invalid[] = {
        "\"\"",
        "\"password\"",
        "(string cheap \"$\")",
        "(string cheap \" \")",
        "(text/replace cheap \"scrypt\" \"argon2id\")",
        "(text/replace cheap \"ln=1,\" \"ln=01,\")",
        "(text/replace cheap \"ln=1,\" \"ln=0,\")",
        "(text/replace cheap \"ln=1,\" \"ln=-1,\")",
        "(text/replace cheap \"ln=1,\" \"ln=99999999999,\")",
        "(text/replace cheap \"ln=1,\" \"ln=64,\")",
        /* More memory, or more work, than is accepted. */
        "(text/replace cheap \"ln=1,r=1\" \"ln=20,r=2\")",
        "(text/replace cheap \"p=1\" \"p=9999999\")",
        "(text/replace cheap \"ln=1,r=1,p=1\" \"ln=17,r=8,p=5\")",
        /* What base64 cannot have, an empty salt, and hashes that are too short or too long. */
        "(text/replace cheap \"$c2FsdA$\" \"$c2FsdB$\")",
        "(text/replace cheap \"$c2FsdA$\" \"$c2F sd$\")",
        "(text/replace cheap \"$c2FsdA$\" \"$$\")",
        "(text/replace cheap \"$c2FsdA$\" \"$c2FsdA==$\")",
        "(text/replace cheap \"$c2FsdA$\" \"$c$\")",
        "(scrypt-text \"ln=1,r=1,p=1\" \"salt\" \"fifteen letters\")",
        "(scrypt-text \"ln=1,r=1,p=1\" \"salt\" (buffer (cryptography/digest :sha-512 \"\") 1))",
        ("(scrypt-text \"ln=1,r=1,p=1\" (buffer (cryptography/digest :sha-512 \"\") 1) "
         "(cryptography/digest :sha-512 \"\"))"),
    };
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
        char source[400];
        snprintf(source, sizeof source,
                 "(get (error-data (cryptography/password-matches? \"x\" %s)) :kind)", invalid[i]);
        CHECK(gives(context, source, ":invalid-password-hash"));
    }
    istle_context_destroy(context);
}

/* The lowest descriptor that is free, which grows when some are left open. */
static int free_descriptor(void) {
    int descriptor = dup(0);
    close(descriptor);
    return descriptor;
}

static void test_fibers(void) {
    int before = free_descriptor();
    istle_context *context = start();
    /* A fiber goes on while another waits for a hash, which takes many turns. */
    CHECK(
        gives(context,
              "(define turns (cell 0))"
              "(define count-turns (function ()"
              "  (loop () (do (set-cell turns (+ (cell-value turns) 1)) (clock/sleep 1) (again)))))"
              "(define counter (start count-turns))"
              "(define hash (cryptography/hash-password \"x\"))"
              "(cancel counter)"
              "(> (cell-value turns) 3)",
              "true"));
    CHECK(gives(
        context,
        "(define fibers (map (function (i) (start cryptography/password-matches? \"x\" hash)) "
        "(sequences/range 0 4)))"
        "(map wait fibers)",
        "[true true true true]"));
    /* Cancelled in the middle. */
    CHECK(gives(context,
                "(define waiting (start cryptography/hash-password \"x\"))"
                "(pause)"
                "(cancel waiting)"
                "(cryptography/password-matches? \"x\" cheap)",
                "false"));
    /* And left behind by its context. */
    CHECK(gives(context, "(start cryptography/hash-password \"y\") (pause) :left", ":left"));
    istle_context_destroy(context);
    CHECK(free_descriptor() <= before + 1); /* the thread left behind still has its end */
}

/* A context without an event loop tries again until the hash is there. */
static void test_without_event_loop(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(load_and_use(context, istle_cryptography_init, "cryptography") == ISTLE_OK);
    CHECK(gives(context,
                "(cryptography/password-matches? \"x\" (cryptography/hash-password \"x\"))",
                "true"));
    istle_context_destroy(context);
}

static void test_limits(void) {
    istle_context *context = start();
    istle_limit limit;
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 16 << 20) == ISTLE_OK);
    CHECK(gives(context, "(cryptography/hash-password \"x\")",
                "t:1:1: the limit of memory was reached"));
    CHECK(istle_limit_reached(context, &limit) && limit == ISTLE_LIMIT_MEMORY);
    CHECK(gives(context, "(cryptography/password-matches? \"x\" cheap)", "false"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_MEMORY, 0) == ISTLE_OK);
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 50000) == ISTLE_OK);
    CHECK(gives(context, "(cryptography/hash-password \"x\")",
                "t:1:1: the limit of steps was reached"));
    CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 0) == ISTLE_OK);
    CHECK(gives(context,
                "(define data (hex (text/slice (binary/hexadecimal-of (loop (b (buffer 1) i 0)"
                "  (if (= i 20) b (again (buffer b b) (+ i 1))))) 0))) (length data)",
                "1048576"));
    static const char *const long_calls[] = {
        "(cryptography/digest :sha-256 data)",
        "(cryptography/authentication-code :sha-256 \"k\" data)",
        "(cryptography/authentication-code :sha-256 data \"d\")",
        "(cryptography/derive-key data 32 \"\")",
        "(cryptography/same-bytes? data data)",
        "(cryptography/encrypt (cryptography/digest :sha-256 \"\") data)",
        "(cryptography/encrypt (cryptography/digest :sha-256 \"\") \"\" data)",
        "(cryptography/decrypt (cryptography/digest :sha-256 \"\") data)",
        "(binary/base64-of data)",
        "(binary/parse-base64 data)",
    };
    for (size_t i = 0; i < sizeof long_calls / sizeof long_calls[0]; i++) {
        CHECK(istle_limit_set(context, ISTLE_LIMIT_STEPS, 1000) == ISTLE_OK);
        CHECK(gives(context, long_calls[i], "t:1:1: the limit of steps was reached"));
    }
    istle_context_destroy(context);
}

static void test_faults(void) {
    istle_context *context = start();
    static const char algorithm[] =
        "t:1:1: cryptography/digest: expected the algorithm :sha-256 or :sha-512";
    CHECK(gives(context, "(cryptography/digest :md5 \"x\")", algorithm));
    CHECK(gives(context, "(cryptography/digest \"sha-256\" \"x\")", algorithm));
    static const char digest[] =
        "t:1:1: cryptography/digest: expected an algorithm and a string or a buffer";
    CHECK(gives(context, "(cryptography/digest :sha-256)", digest));
    CHECK(gives(context, "(cryptography/digest :sha-256 1)", digest));
    static const char code[] = "t:1:1: cryptography/authentication-code: expected an algorithm, a "
                               "key and the data, strings or buffers";
    CHECK(gives(context, "(cryptography/authentication-code :sha-256 \"k\")", code));
    CHECK(gives(context, "(cryptography/authentication-code :sha-256 nil \"x\")", code));
    CHECK(gives(
        context, "(cryptography/authentication-code :sha-1 \"k\" \"x\")",
        "t:1:1: cryptography/authentication-code: expected the algorithm :sha-256 or :sha-512"));
    CHECK(gives(context, "(cryptography/authentication-code :sha-256 \"\" \"x\")",
                "t:1:1: cryptography/authentication-code: the key is empty"));
    static const char derive[] =
        "t:1:1: cryptography/derive-key: expected a key, which is a buffer, the number "
        "of bytes, the purpose and maybe a salt";
    CHECK(gives(context, "(cryptography/derive-key \"password\" 32 \"x\")", derive));
    CHECK(gives(context, "(cryptography/derive-key (buffer 1) 32)", derive));
    CHECK(gives(context, "(cryptography/derive-key (buffer 1) 32 \"x\" 1)", derive));
    CHECK(gives(context, "(cryptography/derive-key (buffer) 32 \"x\")",
                "t:1:1: cryptography/derive-key: the key is empty"));
    static const char size[] =
        "t:1:1: cryptography/derive-key: the number of bytes goes from 1 to 8160";
    CHECK(gives(context, "(cryptography/derive-key (buffer 1) 0 \"x\")", size));
    CHECK(gives(context, "(cryptography/derive-key (buffer 1) 8161 \"x\")", size));
    CHECK(gives(context,
                "(cryptography/derive-key (buffer 1) 32 (text/join (map (function (i) \"x\") "
                "(sequences/range 0 1025)) \"\"))",
                "t:1:1: cryptography/derive-key: the purpose has more than 1024 bytes"));
    static const char key[] = ": the key is a buffer of 32 bytes, such as (randomness/buffer 32)";
    char message[200];
    snprintf(message, sizeof message, "t:1:1: cryptography/encrypt%s", key);
    CHECK(gives(context, "(cryptography/encrypt \"0123456789abcdef0123456789abcdef\" \"x\")",
                message));
    CHECK(gives(context, "(cryptography/encrypt (buffer 1) \"x\")", message));
    snprintf(message, sizeof message, "t:1:1: cryptography/decrypt%s", key);
    CHECK(gives(context, "(cryptography/decrypt (cryptography/digest :sha-512 \"x\") (buffer 1))",
                message));
    CHECK(gives(
        context, "(cryptography/encrypt (cryptography/digest :sha-256 \"x\") nil)",
        "t:1:1: cryptography/encrypt: expected a key, a string or a buffer, and maybe what is "
        "associated with it"));
    CHECK(gives(
        context, "(cryptography/encrypt (cryptography/digest :sha-256 \"x\") \"x\" nil)",
        "t:1:1: cryptography/encrypt: what is associated with the data is a string or a buffer"));
    CHECK(gives(context, "(cryptography/decrypt (cryptography/digest :sha-256 \"x\") \"x\")",
                "t:1:1: cryptography/decrypt: expected a key, a buffer that encrypt gave, and "
                "maybe what is "
                "associated with it"));
    CHECK(gives(context, "(cryptography/hash-password 1)",
                "t:1:1: cryptography/hash-password: expected a password, a string or a buffer"));
    static const char matches[] = "t:1:1: cryptography/password-matches?: expected a password and "
                                  "a string that cryptography/hash-password gave";
    CHECK(gives(context, "(cryptography/password-matches? \"x\")", matches));
    CHECK(gives(context, "(cryptography/password-matches? \"x\" nil)", matches));
    CHECK(gives(context, "(cryptography/same-bytes? \"x\" nil)",
                "t:1:1: cryptography/same-bytes?: expected two strings or buffers"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_digests);
    RUN(test_authentication_codes);
    RUN(test_derived_keys);
    RUN(test_known_messages);
    RUN(test_changed_messages);
    RUN(test_known_passwords);
    RUN(test_passwords);
    RUN(test_texts_of_hashes);
    RUN(test_fibers);
    RUN(test_without_event_loop);
    RUN(test_limits);
    RUN(test_faults);
    return test_report("cryptography");
}
