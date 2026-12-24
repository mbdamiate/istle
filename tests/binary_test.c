#include "../libraries/binary/checksum.h"
#include "istle.h"
#include "test.h"
#include "use.h"

#include <stdlib.h>
#include <string.h>

/*
 * Covers libraries/binary/: the bytes of every type, what is written reading back as itself, the
 * errors of bytes from outside, the faults of formats and tables, checksums, and bytes as text.
 */

istle_init istle_binary_init;

/* Evaluates the source and compares the last value, as text, or the message of the fault. */
static bool gives(istle_context *context, const char *source, const char *expected) {
    istle_value result;
    const char *actual = "";
    size_t length;
    istle_scope scope = istle_scope_open(context);
    if (istle_evaluate(context, "t", source, strlen(source), &result) == ISTLE_OK) {
        istle_get_string(context, istle_to_text(context, result), &actual, &length);
    } else {
        actual = istle_fault_message(context);
    }
    bool same = strcmp(actual, expected) == 0;
    if (!same) {
        fprintf(stderr, "%s\n  got: %.500s\n", source, actual);
    }
    istle_scope_close(context, scope);
    return same;
}

/* The library needs no other. */
static istle_context *create_context(void) {
    istle_context *context = istle_context_create(NULL);
    CHECK(load_and_use(context, istle_binary_init, "binary") == ISTLE_OK);
    return context;
}

/* Whether the value of this type is written as these bytes, and is what they read as. */
static bool stands_for(istle_context *context, const char *type, const char *value,
                       const char *bytes) {
    char source[600];
    snprintf(source, sizeof source,
             "(let (format [:a %s] value (table :a %s) bytes (buffer %s))"
             "  (list (= (binary/of format value) bytes) (= (binary/parse format bytes) value)"
             "    (= (binary/size format value) (length bytes))))",
             type, value, bytes);
    return gives(context, source, "(true true true)");
}

static void test_integers(void) {
    istle_context *context = create_context();
    CHECK(stands_for(context, ":integer-8", "-128", "128"));
    CHECK(stands_for(context, ":integer-8", "127", "127"));
    CHECK(stands_for(context, ":integer-8", "-1", "255"));
    CHECK(stands_for(context, ":unsigned-8", "255", "255"));
    CHECK(stands_for(context, ":integer-16", "-2", "255 254"));
    CHECK(stands_for(context, ":integer-16-little", "-2", "254 255"));
    CHECK(stands_for(context, ":integer-16", "-32768", "128 0"));
    CHECK(stands_for(context, ":unsigned-16", "258", "1 2"));
    CHECK(stands_for(context, ":unsigned-16-little", "258", "2 1"));
    CHECK(stands_for(context, ":integer-32", "-2147483648", "128 0 0 0"));
    CHECK(stands_for(context, ":integer-32-little", "16909060", "4 3 2 1"));
    CHECK(stands_for(context, ":unsigned-32", "4294967295", "255 255 255 255"));
    CHECK(stands_for(context, ":unsigned-32-little", "16909060", "4 3 2 1"));
    CHECK(stands_for(context, ":integer-64", "-9223372036854775808", "128 0 0 0 0 0 0 0"));
    CHECK(stands_for(context, ":integer-64", "72623859790382856", "1 2 3 4 5 6 7 8"));
    CHECK(stands_for(context, ":integer-64-little", "72623859790382856", "8 7 6 5 4 3 2 1"));
    CHECK(stands_for(context, ":integer-64", "-1", "255 255 255 255 255 255 255 255"));
    CHECK(stands_for(context, ":unsigned-64", "9223372036854775807",
                     "127 255 255 255 255 255 255 255"));
    CHECK(stands_for(context, ":unsigned-64-little", "1", "1 0 0 0 0 0 0 0"));
    istle_context_destroy(context);
}

static void test_floats(void) {
    istle_context *context = create_context();
    CHECK(stands_for(context, ":float-32", "1.5", "63 192 0 0"));
    CHECK(stands_for(context, ":float-32-little", "-2.0", "0 0 0 192"));
    CHECK(stands_for(context, ":float-64", "0.1", "63 185 153 153 153 153 153 154"));
    CHECK(stands_for(context, ":float-64-little", "0.1", "154 153 153 153 153 153 185 63"));
    CHECK(
        gives(context, "(binary/of [:a :float-64] (table :a -0.0))", "(buffer 128 0 0 0 0 0 0 0)"));
    CHECK(gives(context, "(binary/parse [:a :float-32] (binary/of [:a :float-32] (table :a 0.1)))",
                "(table :a 0.10000000149011612)"));
    /* The largest of 32 bits, the smallest, and the first that does not fit. */
    CHECK(stands_for(context, ":float-32", "3.4028234663852886e38", "127 127 255 255"));
    CHECK(gives(context, "(binary/of [:a :float-32] (table :a 3.5e38))",
                "t:1:1: binary/of: the field :a: the float does not fit in its type"));
    CHECK(gives(context, "(binary/of [:a :float-32] (table :a -1e300))",
                "t:1:1: binary/of: the field :a: the float does not fit in its type"));
    istle_context_destroy(context);
}

static void test_compound(void) {
    istle_context *context = create_context();
    CHECK(stands_for(context, "[:buffer 3]", "(buffer 0 255 1)", "0 255 1"));
    CHECK(stands_for(context, "[:buffer 0]", "(buffer)", ""));
    CHECK(stands_for(context, "[:string 2]", "\"é\"", "195 169"));
    CHECK(stands_for(context, "[:repeat 2 :unsigned-16]", "[1 2]", "0 1 0 2"));
    CHECK(stands_for(context, "[:repeat 0 :unsigned-16]", "[]", ""));
    CHECK(stands_for(context, "[:repeat 2 [:repeat 2 [:buffer 1]]]",
                     "[[(buffer 1) (buffer 2)] [(buffer 3) (buffer 4)]]", "1 2 3 4"));
    CHECK(stands_for(context, "[:record [:x :integer-8 :y :integer-8]]", "(table :x 1 :y -1)",
                     "1 255"));
    CHECK(gives(context, "(binary/of [] (table))", "(buffer)"));
    CHECK(gives(context, "(binary/parse [] (buffer 1))", "(table)"));
    /* A list is a sequence too, both as a format and as a value. */
    CHECK(gives(context, "(binary/of (quote (:a (:repeat 2 :unsigned-8))) (table :a (list 1 200)))",
                "(buffer 1 200)"));
    /* What the format does not name is left out. */
    CHECK(
        gives(context, "(binary/of [:a :unsigned-8] (table :a 200 :b 2 \"c\" 3))", "(buffer 200)"));
    istle_context_destroy(context);
}

static void test_sizes(void) {
    istle_context *context = create_context();
    CHECK(gives(context,
                "(define format [:n :unsigned-16-little :body [:buffer :n] :end :unsigned-8])"
                "(binary/of format (table :body (buffer 7 200) :end 9))",
                "(buffer 2 0 7 200 9)"));
    CHECK(gives(context,
                "(let (value (binary/parse format (buffer 2 0 7 200 9 1 1)))"
                "  (list (get value :n) (get value :body) (get value :end)"
                "    (binary/of format value) (binary/size format value)))",
                "(2 (buffer 7 200) 9 (buffer 2 0 7 200 9) 5)"));
    CHECK(gives(context, "(binary/of format (table :n 3 :body (buffer 7) :end 9))",
                "t:1:1: binary/of: the field :body: its size is 1 instead of 3"));
    CHECK(gives(context, "(binary/size format (table :n 3 :body (buffer 7) :end 9))",
                "t:1:1: binary/size: the field :body: its size is 1 instead of 3"));
    /* Two fields that share a size must agree. */
    CHECK(gives(context,
                "(define pair [:n :unsigned-8 :a [:string :n] :b [:repeat :n :unsigned-8]])"
                "(binary/of pair (table :a \"xy\" :b [1 200]))",
                "(buffer 2 120 121 1 200)"));
    CHECK(gives(context, "(binary/of pair (table :a \"xy\" :b [1]))",
                "t:1:1: binary/of: the field :b: its size is 1 instead of 2"));
    /* Records repeated as many times as an earlier field says, each with a size of its own. */
    CHECK(gives(context,
                "(define names [:count :unsigned-8 :names [:repeat :count"
                "  [:record [:n :unsigned-8 :name [:string :n]]]]])"
                "(define two (table :names [(table :name \"a\") (table :name \"\")]))"
                "(list (= (binary/of names two) (buffer 2 1 97 0)) (binary/size names two)"
                "  (get (get (get (binary/parse names (binary/of names two)) :names) 0) :name))",
                "(true 4 \"a\")"));
    CHECK(gives(context, "(binary/size [:a :integer-8 :b [:repeat 3 [:record [:c :float-64]]]])",
                "25"));
    CHECK(gives(context,
                "(binary/size [:a [:repeat 0 [:record [:n :unsigned-8 :b [:buffer :n]]]]])", "0"));
    CHECK(gives(context, "(binary/size format)",
                "t:1:1: binary/size: the size depends on the value, so it needs the table"));
    CHECK(gives(context, "(binary/size [:a [:repeat 4611686018427387904 :integer-64]])",
                "t:1:1: binary/size: the size does not fit in 64 bits"));
    /* A size that its own field cannot hold. */
    istle_scope scope = istle_scope_open(context);
    char bytes[256] = {0};
    CHECK(istle_global_define(context, "long", istle_buffer(context, bytes, 256)) == ISTLE_OK);
    istle_scope_close(context, scope);
    CHECK(gives(context, "(binary/of [:n :unsigned-8 :a [:buffer :n]] (table :a long))",
                "t:1:1: binary/of: the field :a: its size, 256, does not fit in :n"));
    istle_context_destroy(context);
}

/* What bytes from outside can do wrong, with the position in the whole buffer. */
static void test_errors(void) {
    istle_context *context = create_context();
    static const char incomplete[] =
        "(error :incomplete-binary \"the bytes end before the value does\" (table :position %d))";
    char expected[200];
    snprintf(expected, sizeof expected, incomplete, 2);
    CHECK(gives(context, "(binary/parse [:a :unsigned-8 :b :unsigned-32] (buffer 9 1 2 3 4) 1)",
                expected));
    CHECK(gives(context, "(binary/parse [:n :unsigned-8 :b [:buffer :n]] (buffer 0 3 1 2) 1)",
                expected));
    CHECK(gives(context, "(binary/parse [:a :unsigned-8] (buffer 1 2) 2)", expected));
    /* Huge sizes and counts, which ask for no memory. */
    snprintf(expected, sizeof expected, incomplete, 8);
    CHECK(gives(context,
                "(define huge (buffer 127 255 255 255 255 255 255 255 1))"
                "(binary/parse [:n :unsigned-64 :b [:buffer :n]] huge)",
                expected));
    CHECK(gives(context, "(binary/parse [:n :unsigned-64 :b [:string :n]] huge)", expected));
    CHECK(gives(context, "(binary/parse [:n :integer-64 :b [:repeat :n :unsigned-8]] huge)",
                expected));
    CHECK(gives(context,
                "(binary/parse [:n :integer-64 :b [:repeat :n [:record [:c :float-64]]]] huge)",
                expected));
    snprintf(expected, sizeof expected, incomplete, 0);
    CHECK(gives(context,
                "(binary/parse [:a [:repeat 4611686018427387904 [:repeat 9 :integer-64]]] huge)",
                expected));

    CHECK(gives(context,
                "(binary/parse [:a :unsigned-8 :b :unsigned-64] (buffer 0 128 0 0 0 0 0 0 0))",
                "(error :invalid-binary \"the unsigned integer does not fit in 64 bits with sign\""
                " (table :position 1))"));
    static const char infinite[] =
        "(error :invalid-binary \"the float is infinite or not a number\""
        " (table :position 0))";
    CHECK(gives(context, "(binary/parse [:a :float-32] (buffer 127 128 0 0))", infinite));
    CHECK(gives(context, "(binary/parse [:a :float-32] (buffer 127 192 0 0))", infinite));
    CHECK(gives(context, "(binary/parse [:a :float-64] (buffer 255 240 0 0 0 0 0 0))", infinite));
    CHECK(gives(context, "(binary/parse [:a :unsigned-8 :b [:string 2]] (buffer 1 195 40))",
                "(error :invalid-binary \"the text is not valid UTF-8\" (table :position 1))"));
    CHECK(gives(context,
                "(binary/parse [:a :unsigned-8 :n :integer-8 :b [:buffer :n]] (buffer 1 255))",
                "(error :invalid-binary \"the size is negative\" (table :position 1))"));
    istle_context_destroy(context);
}

static void test_format_faults(void) {
    istle_context *context = create_context();
    static const struct {
        const char *format;
        const char *problem;
    } cases[] = {
        {"1", "a format is a vector of names, each followed by its type"},
        {"[:a]", "the last name of the format has no type"},
        {"[\"a\" :integer-8]", "the name of a field must be a keyword"},
        {"[:a :integer-8 :a :integer-8]", "the field :a: its name appears twice"},
        {"[:a :integer-7]", "the field :a: there is no type :integer-7"},
        {"[:a :integer-8-little]", "the field :a: there is no type :integer-8-little"},
        {"[:a 8]", "the field :a: a type is a keyword or a vector"},
        {"[:a [:buffer -1]]", "the field :a: a size cannot be negative"},
        {"[:a [:buffer 1.5]]",
         "the field :a: a size is an integer or the name of an earlier field"},
        {"[:a [:buffer :n] :n :integer-8]",
         "the field :a: its size is in :n, which is no earlier field"},
        {"[:a [:buffer :a]]", "the field :a: its size is in :a, which is no earlier field"},
        {"[:n :integer-8 :r [:record [:a [:buffer :n]]]]",
         "the field :a: its size is in :n, which is no earlier field"},
        {"[:n :float-32 :a [:buffer :n]]",
         "the field :a: its size is in a field that has no integer"},
        {"[:n :integer-8 :a [:repeat 2 [:buffer :n]]]",
         "the field :a: cannot repeat a type that can take no bytes"},
        {"[:a [:repeat 2 [:record []]]]",
         "the field :a: cannot repeat a type that can take no bytes"},
        {"[:a []]", "the field :a: expected [:buffer size], [:string size], [:repeat count type] "
                    "or [:record format]"},
        {"[:a [:buffer]]", "the field :a: expected [:buffer size], [:string size], "
                           "[:repeat count type] or [:record format]"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char source[300];
        char expected[300];
        snprintf(source, sizeof source, "(binary/parse %s (buffer))", cases[i].format);
        snprintf(expected, sizeof expected, "t:1:1: binary/parse: %s", cases[i].problem);
        CHECK(gives(context, source, expected));
    }
    /* Types nest up to a limit, in records and in repeats. */
    CHECK(
        gives(context,
              "(define nest (function (type n) (if (= n 0) type (nest [:repeat 1 type] (- n 1)))))"
              "(binary/size [:a (nest :integer-16 511)])",
              "2"));
    CHECK(gives(context, "(binary/size [:a (nest :integer-16 512)])",
                "t:1:1: binary/size: the types of the format nest deeper than 512 levels"));
    istle_context_destroy(context);
}

static void test_value_faults(void) {
    istle_context *context = create_context();
    static const struct {
        const char *type;
        const char *value;
        const char *problem;
    } cases[] = {
        {":integer-8", "nil", "the table does not have it"},
        {":integer-8", "1.0", "expected an integer"},
        {":integer-8", "128", "the integer does not fit in its type"},
        {":integer-8", "-129", "the integer does not fit in its type"},
        {":unsigned-8", "256", "the integer does not fit in its type"},
        {":unsigned-8", "-1", "the integer does not fit in its type"},
        {":unsigned-32", "4294967296", "the integer does not fit in its type"},
        {":unsigned-64", "-1", "the integer does not fit in its type"},
        {":integer-32", "2147483648", "the integer does not fit in its type"},
        {":float-64", "1", "expected a float"},
        {"[:buffer 1]", "\"a\"", "expected a buffer"},
        {"[:buffer 1]", "(buffer 1 2)", "its size is 2 instead of 1"},
        {"[:string 1]", "(buffer 1)", "expected a string"},
        {"[:repeat 1 :integer-8]", "1", "expected a vector or a list"},
        {"[:repeat 1 :integer-8]", "[1 2]", "its size is 2 instead of 1"},
        {"[:repeat 1 [:string 2]]", "[\"a\"]", "an element has another size"},
        {"[:repeat 1 [:repeat 2 :integer-8]]", "[[1]]", "an element has another size"},
        {"[:record [:b :integer-8]]", "1", "expected a table"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char source[300];
        char expected[300];
        snprintf(source, sizeof source, "(binary/of [:a %s] (table :a %s))", cases[i].type,
                 cases[i].value);
        snprintf(expected, sizeof expected, "t:1:1: binary/of: the field :a: %s", cases[i].problem);
        CHECK(gives(context, source, expected));
    }
    CHECK(gives(context, "(binary/of [:a [:record [:b :integer-8]]] (table :a (table)))",
                "t:1:1: binary/of: the field :b: the table does not have it"));
    CHECK(gives(context, "(binary/of [:n :integer-8 :a [:buffer :n]] (table :n -1 :a (buffer)))",
                "t:1:1: binary/of: the field :n: a size cannot be negative"));
    CHECK(gives(context, "(binary/of [:a :integer-8])",
                "t:1:1: binary/of: expected a format and a table"));
    CHECK(gives(context, "(binary/size [:a :integer-8] 1)",
                "t:1:1: binary/size: expected a format and maybe a table"));
    static const char usage[] =
        "t:1:1: binary/parse: expected a format, a buffer and maybe the position to start at";
    CHECK(gives(context, "(binary/parse [:a :integer-8])", usage));
    CHECK(gives(context, "(binary/parse [:a :integer-8] \"a\")", usage));
    CHECK(gives(context, "(binary/parse [:a :integer-8] (buffer 1) :a)", usage));
    CHECK(gives(context, "(binary/parse [:a :integer-8] (buffer 1) 2)",
                "t:1:1: binary/parse: the position is outside the buffer"));
    CHECK(gives(context, "(binary/parse [:a :integer-8] (buffer 1) -1)",
                "t:1:1: binary/parse: the position is outside the buffer"));
    istle_context_destroy(context);
}

/* The definition of CRC-32C, one bit at a time, which checks every entry of the table. */
static uint32_t slow_checksum(const unsigned char *bytes, size_t length) {
    uint32_t remainder = UINT32_MAX;
    for (size_t i = 0; i < length; i++) {
        remainder ^= bytes[i];
        for (int bit = 0; bit < 8; bit++) {
            remainder = remainder >> 1 ^ ((remainder & 1) != 0 ? 0x82F63B78u : 0);
        }
    }
    return ~remainder;
}

static void test_checksums(void) {
    istle_context *context = create_context();
    /* The values that RFC 3720, appendix B.4, publishes, each one for 32 bytes. */
    char bytes[32];
    memset(bytes, 0, sizeof bytes);
    CHECK(binary_checksum(bytes, sizeof bytes, 0) == 0x8A9136AA);
    memset(bytes, 0xFF, sizeof bytes);
    CHECK(binary_checksum(bytes, sizeof bytes, 0) == 0x62A8AB43);
    for (size_t i = 0; i < sizeof bytes; i++) {
        bytes[i] = (char)i;
    }
    CHECK(binary_checksum(bytes, sizeof bytes, 0) == 0x46DD794E);
    for (size_t i = 0; i < sizeof bytes; i++) {
        bytes[i] = (char)(sizeof bytes - 1 - i);
    }
    CHECK(binary_checksum(bytes, sizeof bytes, 0) == 0x113FDB5C);
    for (int i = 0; i < 256; i++) {
        unsigned char byte = (unsigned char)i;
        CHECK(binary_checksum((const char *)&byte, 1, 0) == slow_checksum(&byte, 1));
    }

    CHECK(gives(context, "(binary/checksum (buffer \"123456789\"))", "3808858755"));
    CHECK(gives(context, "(binary/checksum (buffer \"6789\") (binary/checksum (buffer \"12345\")))",
                "3808858755"));
    CHECK(gives(context, "(binary/checksum (buffer))", "0"));
    CHECK(gives(context, "(binary/checksum (buffer) 4294967295)", "4294967295"));
    static const char usage[] =
        "t:1:1: binary/checksum: expected a buffer and maybe the checksum of what comes before it";
    CHECK(gives(context, "(binary/checksum \"a\")", usage));
    CHECK(gives(context, "(binary/checksum)", usage));
    CHECK(gives(context, "(binary/checksum (buffer) 1.0)", usage));
    static const char range[] =
        "t:1:1: binary/checksum: a checksum is an integer from 0 to 4294967295";
    CHECK(gives(context, "(binary/checksum (buffer) -1)", range));
    CHECK(gives(context, "(binary/checksum (buffer) 4294967296)", range));
    istle_context_destroy(context);
}

/* The examples of RFC 4648, and bytes that need the two characters that differ. */
static void test_text(void) {
    static const struct {
        const char *bytes;
        const char *hexadecimal;
        const char *base64;
        const char *url;
    } examples[] = {
        {"\"\"", "", "", ""},
        {"\"f\"", "66", "Zg==", "Zg"},
        {"\"fo\"", "666f", "Zm8=", "Zm8"},
        {"\"foo\"", "666f6f", "Zm9v", "Zm9v"},
        {"\"foob\"", "666f6f62", "Zm9vYg==", "Zm9vYg"},
        {"\"fooba\"", "666f6f6261", "Zm9vYmE=", "Zm9vYmE"},
        {"\"foobar\"", "666f6f626172", "Zm9vYmFy", "Zm9vYmFy"},
        {"251 255 191 0", "fbffbf00", "+/+/AA==", "-_-_AA"},
    };
    istle_context *context = create_context();
    for (size_t i = 0; i < sizeof examples / sizeof examples[0]; i++) {
        char source[600];
        snprintf(source, sizeof source,
                 "(let (b (buffer %s) h \"%s\" s \"%s\" u \"%s\")"
                 "  (list (= (binary/hexadecimal-of b) h) (= (binary/base64-of b) s) (= "
                 "(binary/base64-url-of b) u)"
                 "    (= (binary/parse-hexadecimal h) b) (= (binary/parse-base64 s) b)"
                 "    (= (binary/parse-base64-url (buffer u)) b)))",
                 examples[i].bytes, examples[i].hexadecimal, examples[i].base64, examples[i].url);
        CHECK(gives(context, source, "(true true true true true true)"));
    }
    CHECK(gives(context, "(binary/hexadecimal-of \"\xC3\xA9\")", "\"c3a9\""));
    CHECK(gives(context, "(binary/parse-hexadecimal \"FfAa\")", "(buffer 255 170)"));
    istle_context_destroy(context);
}

/* Whether the text gives an error of the kind, with the message and the position. */
static bool refuses(istle_context *context, const char *function, const char *text,
                    const char *kind, const char *problem, int position) {
    char source[200];
    char expected[300];
    snprintf(source, sizeof source, "(%s \"%s\")", function, text);
    snprintf(expected, sizeof expected, "(error :%s \"%s\" (table :position %d))", kind, problem,
             position);
    return gives(context, source, expected);
}

static void test_invalid_text(void) {
    static const char hexadecimal[] = "invalid-hexadecimal";
    static const char base64[] = "invalid-base64";
    static const char middle[] = "the text ends in the middle of a byte";
    static const char digit[] = "expected a digit of base64";
    static const char bits[] = "the last digit has bits that belong to no byte";
    static const char equals[] = "the text does not end with the = that complete it";
    istle_context *context = create_context();
    CHECK(refuses(context, "binary/parse-hexadecimal", "abc", hexadecimal, middle, 3));
    CHECK(refuses(context, "binary/parse-hexadecimal", "ab cd", hexadecimal,
                  "expected a hexadecimal digit", 2));
    CHECK(refuses(context, "binary/parse-hexadecimal", "0x", hexadecimal,
                  "expected a hexadecimal digit", 1));
    CHECK(refuses(context, "binary/parse-base64", "A", base64, middle, 1));
    CHECK(refuses(context, "binary/parse-base64", "Zg", base64, equals, 2));
    CHECK(refuses(context, "binary/parse-base64", "Zg=", base64, digit, 2));
    CHECK(refuses(context, "binary/parse-base64", "Zm9v=", base64, digit, 4));
    CHECK(refuses(context, "binary/parse-base64", "Z===", base64, digit, 1));
    CHECK(refuses(context, "binary/parse-base64", "====", base64, digit, 0));
    CHECK(refuses(context, "binary/parse-base64", "Zg==Zg==", base64, digit, 2));
    CHECK(refuses(context, "binary/parse-base64", "Zh==", base64, bits, 1));
    CHECK(refuses(context, "binary/parse-base64", "Zm9=", base64, bits, 2));
    CHECK(refuses(context, "binary/parse-base64", "-_-_", base64, digit, 0));
    CHECK(refuses(context, "binary/parse-base64", "Zm9v\\n", base64, digit, 4));
    CHECK(refuses(context, "binary/parse-base64-url", "Zg==", base64, digit, 2));
    CHECK(refuses(context, "binary/parse-base64-url", "+/+/", base64, digit, 0));
    CHECK(refuses(context, "binary/parse-base64-url", "Zm9vY", base64, middle, 5));
    CHECK(refuses(context, "binary/parse-base64-url", "Zh", base64, bits, 1));
    CHECK(gives(context, "(binary/base64-of 1)",
                "t:1:1: binary/base64-of: expected a string or a buffer"));
    CHECK(gives(context, "(binary/parse-base64-url)",
                "t:1:1: binary/parse-base64-url: expected a string or a buffer"));
    istle_context_destroy(context);
}

int main(void) {
    RUN(test_integers);
    RUN(test_floats);
    RUN(test_compound);
    RUN(test_sizes);
    RUN(test_errors);
    RUN(test_format_faults);
    RUN(test_value_faults);
    RUN(test_checksums);
    RUN(test_text);
    RUN(test_invalid_text);
    return test_report("binary");
}
