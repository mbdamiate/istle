#include "internal.h"
#include "test.h"

#include <stdlib.h>
#include <string.h>

static const struct hash_seed seed = {0};

/* Its memory must be all given back in the end, which destroying it checks. */
static istle_context *context;
static istle_context *other_context; /* with another seed */

static struct value string(const char *bytes) {
    struct string *string = core_string_new(context, strlen(bytes));
    memcpy(string->bytes, bytes, strlen(bytes));
    return (struct value){.type = ISTLE_STRING, .as.string = string};
}

static struct table *put(struct table *table, int64_t key, int64_t value) {
    return core_table_put(context, table, core_integer(key), core_integer(value));
}

/* The value of the key, or -1 if it is not there. */
static int64_t get(const struct table *table, int64_t key) {
    const struct value *value = core_table_get(context, table, core_integer(key));
    return value == NULL ? -1 : value->as.integer;
}

/* --- Against a simple model --- */

enum { KEYS = 3000, STEPS = 30000, SNAPSHOTS = 10 };

/* A table, along with the value that each key should have in it. */
struct snapshot {
    struct table *table;
    int64_t model[KEYS];
};

static bool matches(const struct snapshot *snapshot) {
    size_t expected = 0;
    for (int64_t key = 0; key < KEYS; key++) {
        expected += snapshot->model[key] >= 0 ? 1 : 0;
        if (get(snapshot->table, key) != snapshot->model[key]) {
            return false;
        }
    }
    size_t walked = 0;
    struct table_cursor cursor = core_table_cursor(snapshot->table);
    struct pair pair;
    while (core_table_next(&cursor, &pair)) {
        walked++;
        if (snapshot->model[pair.key->as.integer] != pair.value->as.integer) {
            return false;
        }
    }
    return walked == expected && snapshot->table->length == expected;
}

static void test_random_updates(void) {
    static struct snapshot current;
    static struct snapshot snapshots[SNAPSHOTS];
    uint32_t random = 1;
    current.table = core_table_new(context);
    for (size_t i = 0; i < KEYS; i++) {
        current.model[i] = -1;
    }
    for (int step = 0; step < STEPS; step++) {
        if (step % (STEPS / SNAPSHOTS) == 0) {
            core_retain_object(current.table);
            snapshots[step / (STEPS / SNAPSHOTS)] = current;
        }
        random = random * 1103515245u + 12345u;
        int64_t key = random >> 8 & 0xFFFF;
        key %= KEYS;
        /* Grows in the first half and shrinks in the second. */
        if ((random >> 24) % 4 < (step < STEPS / 2 ? 3u : 1u)) {
            current.table = put(current.table, key, step);
            current.model[key] = step;
        } else {
            current.table = core_table_remove(context, current.table, core_integer(key));
            current.model[key] = -1;
        }
    }
    CHECK(matches(&current));
    for (size_t i = 0; i < SNAPSHOTS; i++) { /* later updates did not change them */
        CHECK(matches(&snapshots[i]));
        core_release_object(context, snapshots[i].table);
    }
    for (int64_t key = 0; key < KEYS; key++) {
        current.table = core_table_remove(context, current.table, core_integer(key));
        current.model[key] = -1;
    }
    CHECK(matches(&current));
    core_release_object(context, current.table);
}

/* --- Keys with the same hash --- */

struct hashed_key {
    uint32_t hash;
    int64_t key;
};

static int order_by_hash(const void *a, const void *b) {
    uint32_t left = ((const struct hashed_key *)a)->hash;
    uint32_t right = ((const struct hashed_key *)b)->hash;
    return (left > right) - (left < right);
}

/*
 * Finds two integers with the same hash, which are likely to exist among this many. Checks that
 * another seed tells all those found apart.
 */
static bool find_collision(int64_t *first, int64_t *second) {
    enum { COUNT = 400000 };
    struct hashed_key *keys = istle_allocate(COUNT * sizeof *keys);
    for (int64_t i = 0; i < COUNT; i++) {
        keys[i] = (struct hashed_key){.hash = core_hash(context, core_integer(i)), .key = i};
    }
    qsort(keys, COUNT, sizeof *keys, order_by_hash);
    bool found = false;
    for (size_t i = 1; i < COUNT; i++) {
        if (keys[i - 1].hash == keys[i].hash) {
            *first = keys[i - 1].key;
            *second = keys[i].key;
            found = true;
            CHECK(core_hash(other_context, core_integer(*first)) !=
                  core_hash(other_context, core_integer(*second)));
        }
    }
    istle_free(keys);
    return found;
}

static void test_collisions(void) {
    int64_t a = 0;
    int64_t b = 0;
    CHECK(find_collision(&a, &b));
    struct table *one = put(put(put(core_table_new(context), a, 1), b, 2), -7, 3);
    struct table *other = put(put(put(core_table_new(context), -7, 3), b, 2), a, 1);
    CHECK(one->length == 3 && get(one, a) == 1 && get(one, b) == 2 && get(one, -7) == 3);
    CHECK(core_equal(context, core_table(one), core_table(other)));
    CHECK(core_hash(context, core_table(one)) == core_hash(context, core_table(other)));

    one = put(one, b, 4);
    CHECK(one->length == 3 && get(one, a) == 1 && get(one, b) == 4);
    CHECK(!core_equal(context, core_table(one), core_table(other)));
    one = core_table_remove(context, one, core_integer(a));
    CHECK(one->length == 2 && get(one, a) == -1 && get(one, b) == 4);
    one = core_table_remove(context, one, core_integer(a));
    one = core_table_remove(context, one, core_integer(b));
    CHECK(one->length == 1 && get(one, b) == -1 && get(one, -7) == 3);
    CHECK(get(other, a) == 1 && get(other, b) == 2);
    core_release_object(context, one);
    core_release_object(context, other);
}

/* --- Reuse and references --- */

static void test_reuse(void) {
    struct table *table = put(put(core_table_new(context), 1, 1), 2, 2);
    const struct table_node *root = table->root;
    struct table *updated = put(table, 1, 10);
    CHECK(updated == table && updated->root == root && get(table, 1) == 10);
    updated = core_table_remove(context, table, core_integer(1));
    CHECK(updated == table && get(table, 1) == -1);

    core_retain_object(table);
    updated = put(table, 2, 20);
    CHECK(updated != table && updated->root != table->root);
    CHECK(get(table, 2) == 2 && get(updated, 2) == 20);
    core_release_object(context, updated);

    core_retain_object(table); /* nothing to remove, nothing to copy */
    updated = core_table_remove(context, table, core_integer(9));
    CHECK(updated == table);
    core_release_object(context, updated);
    CHECK(table->object.references == 1);
    core_release_object(context, table);
}

static void test_references(void) {
    struct value key = string("key");
    struct value value = string("value");
    struct table *table = core_table_new(context);
    for (int i = 0; i < 3; i++) { /* replacing lets go of the previous key and value */
        table = core_table_put(context, table, core_retain(key), core_retain(value));
    }
    CHECK(key.as.object->references == 2 && value.as.object->references == 2);
    core_retain_object(table);
    struct table *other = put(table, 1, 1);
    CHECK(key.as.object->references == 3);
    other = core_table_remove(context, other, key);
    CHECK(key.as.object->references == 2 && value.as.object->references == 2);
    core_release_object(context, other);
    core_release_object(context, table);
    CHECK(key.as.object->references == 1 && value.as.object->references == 1);
    core_release(context, key);
    core_release(context, value);
}

/* --- Equality and hashes --- */

static void test_kinds_of_keys(void) {
    struct table *table = core_table_new(context);
    table = core_table_put(context, table, core_float(0.0), core_integer(1));
    table = core_table_put(context, table, core_float(-0.0), core_integer(2));
    table = core_table_put(context, table, core_integer(0), core_integer(3));
    table = core_table_put(context, table, core_nil(), core_integer(4));
    table = core_table_put(context, table, core_boolean(false), core_integer(5));
    table = core_table_put(context, table, core_list(NULL), core_integer(6));
    table = core_table_put(context, table, core_vector(core_vector_new(context)), core_integer(7));
    table = core_table_put(context, table, core_table(core_table_new(context)), core_integer(8));
    table = core_table_put(context, table, string(""), core_integer(9));
    CHECK(table->length == 8); /* 0.0 and -0.0 are equal, and nothing else is */
    CHECK(core_table_get(context, table, core_float(0.0))->as.integer == 2);
    core_release_object(context, table);
}

/* The expected values are those of CPython 3.15, which uses the same function for bytes. */
static void test_reference_hashes(void) {
    static const unsigned char bytes[ISTLE_SEED_SIZE] = {
        0x29, 0x23, 0xBE, 0x84, 0xE1, 0x6C, 0xD6, 0xAE, /* PYTHONHASHSEED=1 */
        0x52, 0x90, 0x49, 0xF1, 0xF1, 0xBB, 0xE9, 0xEB};
    static const struct {
        const char *text;
        uint64_t with_zeros; /* PYTHONHASHSEED=0 */
        uint64_t with_bytes;
    } expected[] = {
        {"a", 0x407448D2B89B1813, 0xD6300BC9F7CC0E73},
        {"istle", 0x7188F37FB12B731C, 0x9760A6066539553C},
        {"sequence", 0x49BB65C2EA163039, 0x94D74C14294EE79C},
        {"a longer key, of 30 bytes here", 0x32CC780E3F72C2C6, 0x3DBE0FAA6E8E99C9},
    };
    struct hash_seed from_bytes = core_hash_seed(bytes);
    for (size_t i = 0; i < sizeof expected / sizeof expected[0]; i++) {
        const char *text = expected[i].text;
        CHECK(core_hash_bytes(&seed, text, strlen(text)) == expected[i].with_zeros);
        CHECK(core_hash_bytes(&from_bytes, text, strlen(text)) == expected[i].with_bytes);
    }
}

static struct table *counted(istle_context *owner, int64_t count) {
    struct table *table = core_table_new(owner);
    for (int64_t i = 0; i < count; i++) {
        table = core_table_put(owner, table, core_integer(i), core_integer(i));
    }
    return table;
}

static void test_seeds(void) {
    struct value values[] = {
        core_integer(1),
        core_float(1.5),
        string("text"),
        core_list(core_node_new(context, core_integer(1), NULL)),
        core_vector(core_vector_append(context, core_vector_new(context), core_integer(1))),
        core_table(put(core_table_new(context), 1, 1)),
    };
    for (size_t i = 0; i < sizeof values / sizeof values[0]; i++) {
        uint32_t hash = core_hash(context, values[i]);
        if (values[i].type == ISTLE_TABLE) {
            values[i].as.table->hashed = false; /* it would keep the first hash */
        }
        if (values[i].type == ISTLE_STRING) {
            values[i].as.object->hashed = false; /* the same */
        }
        CHECK(core_hash(other_context, values[i]) != hash);
        core_release(context, values[i]);
    }

    /* The same contents in another order. */
    struct table *one = counted(context, 100);
    struct table *other = counted(other_context, 100);
    struct table_cursor left = core_table_cursor(one);
    struct table_cursor right = core_table_cursor(other);
    struct pair a;
    struct pair b;
    bool same_order = true;
    while (core_table_next(&left, &a) && core_table_next(&right, &b)) {
        same_order = same_order && a.key->as.integer == b.key->as.integer;
    }
    CHECK(!same_order);
    core_release_object(context, one);
    core_release_object(other_context, other);
}

/* A table made at once is the one made pair by pair, in the same order. */
static void test_from_pairs(void) {
    enum { MOST = 70 };
    bool same = true;
    for (int64_t keys = 1; keys <= MOST; keys += keys < 40 ? 1 : 10) { /* fewer keys repeat */
        for (size_t count = 0; count <= MOST; count++) {
            istle_scope scope = istle_scope_open(context);
            istle_value pairs[2 * MOST + 1];
            struct table *expected = core_table_new(context);
            for (size_t i = 0; i < count; i++) {
                int64_t key = (int64_t)(i * i) % keys;
                pairs[2 * i] = istle_integer(context, key);
                pairs[2 * i + 1] = istle_integer(context, (int64_t)i);
                expected = put(expected, key, (int64_t)i);
            }
            struct table *table = core_table_from(context, count, pairs);
            same =
                same && table->length == expected->length &&
                core_equal(context, core_table(table), core_table(expected)) &&
                core_hash(context, core_table(table)) == core_hash(context, core_table(expected));
            struct table_cursor left = core_table_cursor(table);
            struct table_cursor right = core_table_cursor(expected);
            struct pair a;
            struct pair b;
            while (core_table_next(&left, &a)) {
                same = same && core_table_next(&right, &b) &&
                       a.key->as.integer == b.key->as.integer &&
                       a.value->as.integer == b.value->as.integer;
            }
            same = same && !core_table_next(&right, &b);
            /* It goes on as any other. */
            table = put(table, 1000, 1);
            table = core_table_remove(context, table, core_integer(1000));
            same = same && core_equal(context, core_table(table), core_table(expected));
            core_release_object(context, table);
            core_release_object(context, expected);
            istle_scope_close(context, scope);
        }
    }
    CHECK(same);
}

/* A string keeps the hash of its bytes, which is that of any other with the same ones. */
static void test_kept_hash(void) {
    struct value text = string("some key");
    uint32_t first = core_hash(context, text);
    CHECK(text.as.object->hashed && core_hash(context, text) == first);
    struct value other = string("some key");
    CHECK(core_hash(context, other) == first);
    struct value buffer = string("some key");
    buffer.type = ISTLE_BUFFER;
    CHECK(core_hash(context, buffer) != first); /* equal values have the same type */

    struct value longer = string("some key and more");
    CHECK(core_hash(context, longer) != first);
    longer = core_string(core_string_shorten(context, longer.as.string, strlen("some key")));
    CHECK(core_hash(context, longer) == first);

    /* What a buffer becomes has a hash of its own. */
    struct value extended = core_buffer(core_buffer_extend(context, buffer.as.string, 1));
    extended.as.string->bytes[extended.as.string->length - 1] = '!';
    struct value expected = string("some key!");
    expected.type = ISTLE_BUFFER;
    CHECK(core_hash(context, extended) == core_hash(context, expected));
    struct value values[] = {text, other, buffer, longer, extended, expected};
    for (size_t i = 0; i < sizeof values / sizeof values[0]; i++) {
        core_release(context, values[i]);
    }
}

static void test_changed_hash(void) {
    struct table *table = put(core_table_new(context), 1, 1);
    uint32_t before = core_hash(context, core_table(table));
    table = put(table, 1, 2);
    CHECK(core_hash(context, core_table(table)) != before);
    table = put(table, 1, 1);
    CHECK(core_hash(context, core_table(table)) == before);
    core_release_object(context, table);
}

/* Nested as keys and as values, in turns. */
static struct value deep_table(void) {
    struct value value = core_integer(1);
    for (int i = 0; i < 100000; i++) {
        struct table *table = core_table_new(context);
        table = i % 2 == 0 ? core_table_put(context, table, value, core_nil())
                           : core_table_put(context, table, core_nil(), value);
        value = core_table(table);
    }
    return value;
}

static void test_deep_tables(void) {
    struct value a = deep_table();
    struct value b = deep_table();
    CHECK(core_equal(context, a, b));
    CHECK(core_hash(context, a) == core_hash(context, b));
    core_release(context, core_to_text(context, a));
    core_release(context, a);
    core_release(context, b);
}

int main(void) {
    static const unsigned char other_seed[ISTLE_SEED_SIZE] = {1};
    context = istle_context_create(NULL);
    other_context = istle_context_create(other_seed);
    RUN(test_random_updates);
    RUN(test_collisions);
    RUN(test_reuse);
    RUN(test_references);
    RUN(test_kinds_of_keys);
    RUN(test_reference_hashes);
    RUN(test_seeds);
    RUN(test_from_pairs);
    RUN(test_kept_hash);
    RUN(test_changed_hash);
    RUN(test_deep_tables);
    istle_context_destroy(other_context);
    istle_context_destroy(context);
    return test_report("table");
}
