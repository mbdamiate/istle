#include "internal.h"
#include "test.h"

#include <stdlib.h>
#include <string.h>

static struct value string(const char *bytes) {
    struct string *string = core_string_new(strlen(bytes));
    memcpy(string->bytes, bytes, strlen(bytes));
    return (struct value){.type = ISTLE_STRING, .as.string = string};
}

static struct table *put(struct table *table, int64_t key, int64_t value) {
    return core_table_put(table, core_integer(key), core_integer(value));
}

/* The value of the key, or -1 if it is not there. */
static int64_t get(const struct table *table, int64_t key) {
    const struct value *value = core_table_get(table, core_integer(key));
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
    current.table = core_table_new();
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
            current.table = core_table_remove(current.table, core_integer(key));
            current.model[key] = -1;
        }
    }
    CHECK(matches(&current));
    for (size_t i = 0; i < SNAPSHOTS; i++) { /* later updates did not change them */
        CHECK(matches(&snapshots[i]));
        core_release_object(snapshots[i].table);
    }
    for (int64_t key = 0; key < KEYS; key++) {
        current.table = core_table_remove(current.table, core_integer(key));
        current.model[key] = -1;
    }
    CHECK(matches(&current));
    core_release_object(current.table);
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

/* Finds two integers with the same hash, which are likely to exist among this many. */
static bool find_collision(int64_t *first, int64_t *second) {
    enum { COUNT = 400000 };
    struct hashed_key *keys = istle_allocate(COUNT * sizeof *keys);
    for (int64_t i = 0; i < COUNT; i++) {
        /* Integers of up to 32 bits never collide, so these are larger. */
        int64_t key = i * ((INT64_C(1) << 32) + 1);
        keys[i] = (struct hashed_key){.hash = core_hash(core_integer(key)), .key = key};
    }
    qsort(keys, COUNT, sizeof *keys, order_by_hash);
    bool found = false;
    for (size_t i = 1; i < COUNT && !found; i++) {
        if (keys[i - 1].hash == keys[i].hash) {
            *first = keys[i - 1].key;
            *second = keys[i].key;
            found = true;
        }
    }
    istle_free(keys);
    return found;
}

static void test_collisions(void) {
    int64_t a = 0;
    int64_t b = 0;
    CHECK(find_collision(&a, &b));
    struct table *one = put(put(put(core_table_new(), a, 1), b, 2), -7, 3);
    struct table *other = put(put(put(core_table_new(), -7, 3), b, 2), a, 1);
    CHECK(one->length == 3 && get(one, a) == 1 && get(one, b) == 2 && get(one, -7) == 3);
    CHECK(core_equal(core_table(one), core_table(other)));
    CHECK(core_hash(core_table(one)) == core_hash(core_table(other)));

    one = put(one, b, 4);
    CHECK(one->length == 3 && get(one, a) == 1 && get(one, b) == 4);
    CHECK(!core_equal(core_table(one), core_table(other)));
    one = core_table_remove(one, core_integer(a));
    CHECK(one->length == 2 && get(one, a) == -1 && get(one, b) == 4);
    one = core_table_remove(one, core_integer(a));
    one = core_table_remove(one, core_integer(b));
    CHECK(one->length == 1 && get(one, b) == -1 && get(one, -7) == 3);
    CHECK(get(other, a) == 1 && get(other, b) == 2);
    core_release_object(one);
    core_release_object(other);
}

/* --- Reuse and references --- */

static void test_reuse(void) {
    struct table *table = put(put(core_table_new(), 1, 1), 2, 2);
    const struct table_node *root = table->root;
    struct table *updated = put(table, 1, 10);
    CHECK(updated == table && updated->root == root && get(table, 1) == 10);
    updated = core_table_remove(table, core_integer(1));
    CHECK(updated == table && get(table, 1) == -1);

    core_retain_object(table);
    updated = put(table, 2, 20);
    CHECK(updated != table && updated->root != table->root);
    CHECK(get(table, 2) == 2 && get(updated, 2) == 20);
    core_release_object(updated);

    core_retain_object(table); /* nothing to remove, nothing to copy */
    updated = core_table_remove(table, core_integer(9));
    CHECK(updated == table);
    core_release_object(updated);
    CHECK(table->object.references == 1);
    core_release_object(table);
}

static void test_references(void) {
    struct value key = string("key");
    struct value value = string("value");
    struct table *table = core_table_new();
    for (int i = 0; i < 3; i++) { /* replacing lets go of the previous key and value */
        table = core_table_put(table, core_retain(key), core_retain(value));
    }
    CHECK(key.as.object->references == 2 && value.as.object->references == 2);
    core_retain_object(table);
    struct table *other = put(table, 1, 1);
    CHECK(key.as.object->references == 3);
    other = core_table_remove(other, key);
    CHECK(key.as.object->references == 2 && value.as.object->references == 2);
    core_release_object(other);
    core_release_object(table);
    CHECK(key.as.object->references == 1 && value.as.object->references == 1);
    core_release(key);
    core_release(value);
}

/* --- Equality and hashes --- */

static void test_kinds_of_keys(void) {
    struct table *table = core_table_new();
    table = core_table_put(table, core_float(0.0), core_integer(1));
    table = core_table_put(table, core_float(-0.0), core_integer(2));
    table = core_table_put(table, core_integer(0), core_integer(3));
    table = core_table_put(table, core_nil(), core_integer(4));
    table = core_table_put(table, core_boolean(false), core_integer(5));
    table = core_table_put(table, core_list(NULL), core_integer(6));
    table = core_table_put(table, core_vector(core_vector_new()), core_integer(7));
    table = core_table_put(table, core_table(core_table_new()), core_integer(8));
    table = core_table_put(table, string(""), core_integer(9));
    CHECK(table->length == 8); /* 0.0 and -0.0 are equal, and nothing else is */
    CHECK(core_table_get(table, core_float(0.0))->as.integer == 2);
    core_release_object(table);
}

static void test_changed_hash(void) {
    struct table *table = put(core_table_new(), 1, 1);
    uint32_t before = core_hash(core_table(table));
    table = put(table, 1, 2);
    CHECK(core_hash(core_table(table)) != before);
    table = put(table, 1, 1);
    CHECK(core_hash(core_table(table)) == before);
    core_release_object(table);
}

/* Nested as keys and as values, in turns. */
static struct value deep_table(void) {
    struct value value = core_integer(1);
    for (int i = 0; i < 100000; i++) {
        struct table *table = core_table_new();
        table = i % 2 == 0 ? core_table_put(table, value, core_nil())
                           : core_table_put(table, core_nil(), value);
        value = core_table(table);
    }
    return value;
}

static void test_deep_tables(void) {
    struct value a = deep_table();
    struct value b = deep_table();
    CHECK(core_equal(a, b));
    CHECK(core_hash(a) == core_hash(b));
    core_release(core_to_text(a));
    core_release(a);
    core_release(b);
}

int main(void) {
    RUN(test_random_updates);
    RUN(test_collisions);
    RUN(test_reuse);
    RUN(test_references);
    RUN(test_kinds_of_keys);
    RUN(test_changed_hash);
    RUN(test_deep_tables);
    return test_report("table");
}
