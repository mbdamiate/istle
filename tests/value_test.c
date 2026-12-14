#include "internal.h"
#include "test.h"

#include <string.h>

static struct value string(const char *bytes) {
    struct string *string = core_string_new(strlen(bytes));
    memcpy(string->bytes, bytes, strlen(bytes));
    return (struct value){.type = ISTLE_STRING, .as.string = string};
}

static void test_layout(void) { CHECK(sizeof(struct value) == 16); }

static void test_references(void) {
    struct value text = string("shared");
    CHECK(text.as.object->references == 1);
    struct node *tail = core_node_new(core_retain(text), NULL);
    CHECK(text.as.object->references == 2);

    core_retain_object(tail);
    struct node *list = core_node_new(core_integer(1), tail);
    CHECK(tail->object.references == 2);
    core_release_object(list);
    CHECK(tail->object.references == 1);
    core_release_object(tail);
    CHECK(text.as.object->references == 1);
    core_release(text);
}

static void test_objectless_values(void) {
    core_release(core_retain(core_nil()));
    core_release(core_retain(core_integer(1)));
    core_release(core_retain(core_list(NULL)));
    core_retain_object(NULL);
    core_release_object(NULL);
}

static struct value nested(size_t depth, int64_t innermost) {
    struct value value = core_integer(innermost);
    for (size_t i = 0; i < depth; i++) {
        value = core_list(core_node_new(value, NULL));
    }
    return value;
}

static void test_deep_values(void) {
    struct value a = nested(200000, 1);
    struct value b = nested(200000, 1);
    struct value c = nested(200000, 2);
    CHECK(core_equal(a, b));
    CHECK(!core_equal(a, c));
    struct value text = core_to_text(a);
    CHECK(text.as.string->length == 400001);
    core_release(text);
    core_release(a);
    core_release(b);
    core_release(c);

    struct frame *frame = NULL;
    for (size_t i = 0; i < 200000; i++) {
        frame = core_frame_new(frame, NULL, core_nil());
    }
    core_release_object(frame);
}

static void test_vectors(void) {
    struct value text = string("shared");
    struct vector *vector = core_vector_new(3);
    core_vector_append(vector, core_integer(1));
    core_vector_append(vector, core_retain(text));
    core_vector_append(vector, core_integer(3));
    struct vector *rest = core_vector_rest(vector);
    struct vector *last = core_vector_rest(rest);
    struct vector *none = core_vector_rest(last);
    CHECK(vector->object.references == 3); /* both share the storage of the first */
    CHECK(rest->length == 2 && last->length == 1 && none->length == 0 && none->owner == NULL);
    CHECK(last->items[0].as.integer == 3);
    core_release_object(rest);
    core_release_object(vector);
    CHECK(text.as.object->references == 2);
    core_release_object(last);
    CHECK(text.as.object->references == 1);
    core_release_object(none);
    core_release(text);
}

static void test_deep_vectors(void) {
    struct value a = core_integer(1);
    struct value b = core_integer(1);
    for (int i = 0; i < 200000; i++) {
        struct vector *vector = core_vector_new(1);
        core_vector_append(vector, a);
        a = core_vector(vector);
        vector = core_vector_new(1);
        core_vector_append(vector, b);
        b = core_vector(vector);
    }
    CHECK(core_equal(a, b));
    core_release(a);
    core_release(b);
}

static void test_utf8_prefix(void) {
    CHECK(core_utf8_prefix("", 0) == 0);
    CHECK(core_utf8_prefix("a\0b", 3) == 3);
    CHECK(core_utf8_prefix("\xC3\xA1\xE4\xB8\x96\xF0\x9F\x98\x80", 9) == 9);
    CHECK(core_utf8_prefix("a\x80", 2) == 1);
    CHECK(core_utf8_prefix("\xE0\x80\x80", 3) == 0);
    CHECK(core_utf8_prefix("\xF4\x90\x80\x80", 4) == 0);
    CHECK(core_utf8_prefix("\xF0\x9F\x98", 3) == 0);
}

static void test_symbols(void) {
    istle_context *context = istle_context_create();
    struct symbol *symbol = core_intern(context, "name", 4);
    CHECK(core_intern(context, "named", 4) == symbol);
    CHECK(core_intern(context, "named", 5) != symbol);
    for (int i = 0; i < 1000; i++) { /* enough to grow the table */
        char name[16];
        int length = snprintf(name, sizeof name, "s%d", i);
        core_intern(context, name, (size_t)length);
    }
    CHECK(core_intern(context, "name", 4) == symbol);
    istle_context_destroy(context);
}

static void test_scopes(void) {
    istle_context *context = istle_context_create();
    struct value text = string("kept");
    istle_value outer = core_handle(context, core_retain(text));
    istle_scope scope = istle_scope_open(context);
    for (int i = 0; i < 3 * CORE_SLOTS_PER_CHUNK; i++) {
        core_handle(context, core_retain(text));
    }
    CHECK(text.as.object->references == 2 + 3 * CORE_SLOTS_PER_CHUNK);
    istle_scope_close(context, scope);
    CHECK(text.as.object->references == 2);
    CHECK(istle_type_of(outer) == ISTLE_STRING);
    istle_context_destroy(context);
    CHECK(text.as.object->references == 1);
    core_release(text);
}

int main(void) {
    RUN(test_layout);
    RUN(test_references);
    RUN(test_objectless_values);
    RUN(test_deep_values);
    RUN(test_vectors);
    RUN(test_deep_vectors);
    RUN(test_utf8_prefix);
    RUN(test_symbols);
    RUN(test_scopes);
    return test_report("value");
}
