#include "internal.h"
#include "test.h"

/* Its memory must be all given back in the end, which destroying it checks. */
static istle_context *context;

static struct vector *filled(size_t length) {
    struct vector *vector = core_vector_new(context);
    for (size_t i = 0; i < length; i++) {
        vector = core_vector_append(context, vector, core_integer((int64_t)i));
    }
    return vector;
}

/* Whether the vector has consecutive integers, both by index and by walking. */
static bool counts_from(const struct vector *vector, int64_t first, size_t length) {
    struct vector_cursor cursor = core_vector_cursor(vector);
    for (size_t i = 0; i < length; i++) {
        const struct value *next = core_vector_next(&cursor);
        if (next == NULL || next->as.integer != first + (int64_t)i ||
            core_vector_get(vector, i).as.integer != first + (int64_t)i) {
            return false;
        }
    }
    return vector->length == length && core_vector_next(&cursor) == NULL;
}

static void test_sizes(void) {
    /* Around each size at which the tree grows a level. */
    static const size_t sizes[] = {0, 1, 4, 5, 31, 32, 33, 1023, 1024, 1025, 32768, 32769, 40000};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        struct vector *vector = filled(sizes[i]);
        CHECK(counts_from(vector, 0, sizes[i]));
        core_release_object(context, vector);
    }
}

static void test_updates_keep_the_original(void) {
    struct vector *original = filled(1100);
    for (size_t i = 0; i < 1100; i += 7) {
        core_retain_object(original);
        struct vector *updated = core_vector_put(context, original, i, core_integer(-1));
        CHECK(updated != original);
        CHECK(core_vector_get(updated, i).as.integer == -1);
        CHECK(core_vector_get(updated, (i + 1) % 1100).as.integer == (int64_t)(i + 1) % 1100);
        core_release_object(context, updated);
    }
    core_retain_object(original);
    struct vector *longer = core_vector_append(context, original, core_integer(1100));
    CHECK(counts_from(longer, 0, 1101));
    CHECK(counts_from(original, 0, 1100));
    core_release_object(context, longer);
    CHECK(original->object.references == 1);
    core_release_object(context, original);
}

static void test_reuse(void) {
    struct vector *vector = filled(1100);
    const struct vector_node *root = vector->root;
    const struct vector_node *leaf = root->slots[1].child->slots[2].child;
    struct vector *updated = core_vector_put(context, vector, 1024 + 64, core_integer(-1));
    CHECK(updated == vector && updated->root == root);
    CHECK(updated->root->slots[1].child->slots[2].child == leaf);
    CHECK(leaf->slots[0].item.as.integer == -1);

    /* With another reference, only the path to the item is copied. */
    core_retain_object(vector);
    updated = core_vector_put(context, vector, 1024 + 64, core_integer(-2));
    CHECK(updated != vector && updated->root != root);
    CHECK(updated->root->slots[0].child == root->slots[0].child);
    CHECK(updated->root->slots[1].child->slots[1].child == root->slots[1].child->slots[1].child);
    CHECK(updated->root->slots[1].child->slots[2].child != leaf);
    CHECK(leaf->slots[0].item.as.integer == -1);
    core_release_object(context, updated);
    core_release_object(context, vector);
}

static void test_rest(void) {
    struct vector *vector = filled(100);
    struct vector *rest = vector;
    core_retain_object(rest);
    for (size_t i = 1; i <= 100; i++) {
        struct vector *next = core_vector_rest(context, rest);
        CHECK(counts_from(next, (int64_t)i, 100 - i));
        core_release_object(context, rest);
        rest = next;
    }
    CHECK(rest->root == NULL);
    core_release_object(context, rest);
    CHECK(counts_from(vector, 0, 100));

    rest = core_vector_rest(context, vector);
    rest = core_vector_put(context, rest, 0, core_integer(-1));
    rest = core_vector_append(context, rest, core_integer(100));
    CHECK(rest->length == 100 && core_vector_get(rest, 0).as.integer == -1);
    CHECK(core_vector_get(rest, 99).as.integer == 100);
    CHECK(counts_from(vector, 0, 100));
    core_release_object(context, rest);
    core_release_object(context, vector);
}

/* A queue does not keep what already left it. */
static void test_queue(void) {
    struct vector *queue = filled(10);
    size_t largest = 0;
    for (int64_t i = 10; i < 10000; i++) {
        queue = core_vector_append(context, queue, core_integer(i));
        struct vector *rest = core_vector_rest(context, queue);
        core_release_object(context, queue);
        queue = rest;
        largest = queue->offset > largest ? queue->offset : largest;
    }
    CHECK(counts_from(queue, 9990, 10));
    CHECK(largest <= 33);
    core_release_object(context, queue);
}

/* A vector made at once is the one made item by item, and goes on as it does. */
static void test_from_elements(void) {
    enum { MOST = 100 };
    istle_scope scope = istle_scope_open(context);
    istle_value elements[MOST];
    for (int64_t i = 0; i < MOST; i++) {
        elements[i] = istle_integer(context, i);
    }
    for (size_t count = 0; count <= MOST; count++) {
        struct vector *vector = core_vector_from(context, count, elements);
        struct vector *expected = core_vector_new(context);
        for (size_t i = 0; i < count; i++) {
            expected = core_vector_append(context, expected, core_integer((int64_t)i));
        }
        CHECK(vector->length == count &&
              core_equal(context, core_vector(vector), core_vector(expected)));
        for (int64_t i = 0; i < 40; i++) {
            vector = core_vector_append(context, vector, core_integer(i));
            expected = core_vector_append(context, expected, core_integer(i));
        }
        CHECK(core_equal(context, core_vector(vector), core_vector(expected)));
        core_release_object(context, vector);
        core_release_object(context, expected);
    }
    istle_scope_close(context, scope);
}

static void test_deep_vectors(void) {
    struct value deep[2] = {core_integer(1), core_integer(1)};
    for (int i = 0; i < 200000; i++) {
        for (int j = 0; j < 2; j++) {
            deep[j] = core_vector(core_vector_append(context, core_vector_new(context), deep[j]));
        }
    }
    CHECK(core_equal(context, deep[0], deep[1]));
    CHECK(core_hash(context, deep[0]) == core_hash(context, deep[1]));
    core_release(context, deep[0]);
    core_release(context, deep[1]);
}

int main(void) {
    context = istle_context_create(NULL);
    RUN(test_sizes);
    RUN(test_updates_keep_the_original);
    RUN(test_reuse);
    RUN(test_rest);
    RUN(test_queue);
    RUN(test_from_elements);
    RUN(test_deep_vectors);
    istle_context_destroy(context);
    return test_report("vector");
}
