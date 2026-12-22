#include "internal.h"
#include "test.h"

#include <string.h>

/* Its memory must be all given back in the end, which destroying it checks. */
static istle_context *context;

static struct value string(const char *bytes) {
    struct string *string = core_string_new(context, strlen(bytes));
    memcpy(string->bytes, bytes, strlen(bytes));
    return (struct value){.type = ISTLE_STRING, .as.string = string};
}

static void test_layout(void) { CHECK(sizeof(struct value) == 16); }

static void test_references(void) {
    struct value text = string("shared");
    CHECK(text.as.object->references == 1);
    struct node *tail = core_node_new(context, core_retain(text), NULL);
    CHECK(text.as.object->references == 2);

    core_retain_object(tail);
    struct node *list = core_node_new(context, core_integer(1), tail);
    CHECK(tail->object.references == 2);
    core_release_object(context, list);
    CHECK(tail->object.references == 1);
    core_release_object(context, tail);
    CHECK(text.as.object->references == 1);
    core_release(context, text);
}

static void test_objectless_values(void) {
    core_release(context, core_retain(core_nil()));
    core_release(context, core_retain(core_integer(1)));
    core_release(context, core_retain(core_list(NULL)));
    core_retain_object(NULL);
    core_release_object(context, NULL);
}

static struct value nested(size_t depth, int64_t innermost) {
    struct value value = core_integer(innermost);
    for (size_t i = 0; i < depth; i++) {
        value = core_list(core_node_new(context, value, NULL));
    }
    return value;
}

static void test_deep_values(void) {
    struct value a = nested(200000, 1);
    struct value b = nested(200000, 1);
    struct value c = nested(200000, 2);
    CHECK(core_equal(context, a, b));
    CHECK(!core_equal(context, a, c));
    struct value text = core_to_text(context, a);
    CHECK(text.as.string->length == 400001);
    core_release(context, text);
    core_release(context, a);
    core_release(context, b);
    core_release(context, c);

    struct frame *frame = NULL;
    for (size_t i = 0; i < 200000; i++) {
        frame = core_frame_new(context, frame, 1);
    }
    core_release_object(context, frame);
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
    istle_context *context = istle_context_create(NULL);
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

/* A buffer extended with the bytes, as the function buffer does. */
static struct string *extend(const struct string *first, const char *more) {
    struct string *buffer = core_buffer_extend(context, first, strlen(more));
    memcpy(buffer->bytes + first->length, more, strlen(more));
    return buffer;
}

static bool has_bytes(const struct string *buffer, const char *expected) {
    return buffer->length == strlen(expected) &&
           memcmp(buffer->bytes, expected, buffer->length) == 0;
}

static void test_shared_buffers(void) {
    struct string *start = core_string_new(context, 2);
    memcpy(start->bytes, "ab", 2);
    struct string *base = extend(start, "c");
    CHECK(base->storage != NULL);
    /* The first to extend the base claims the room after it; the second gets a storage of its own.
     */
    struct string *first = extend(base, "x");
    struct string *second = extend(base, "y");
    CHECK(first->storage == base->storage);
    CHECK(second->storage != base->storage);
    CHECK(has_bytes(base, "abc"));
    CHECK(has_bytes(first, "abcx"));
    CHECK(has_bytes(second, "abcy"));
    /* Growing past the room moves to a new storage, and the old buffers keep theirs. */
    struct string *grown = first;
    core_retain_object(grown);
    for (int i = 0; i < 1000; i++) {
        struct string *next = extend(grown, "z");
        core_release_object(context, grown);
        grown = next;
    }
    CHECK(grown->length == 1004 && grown->bytes[1003] == 'z');
    CHECK(has_bytes(first, "abcx"));
    core_release_object(context, base); /* the others still refer to its storage */
    CHECK(has_bytes(first, "abcx"));
    core_release_object(context, grown);
    core_release_object(context, second);
    core_release_object(context, first);
    core_release_object(context, start);
}

static void test_scopes(void) {
    istle_context *scoped = istle_context_create(NULL);
    struct value text = string("kept"); /* of another context, which lives on */
    istle_value outer = core_handle(scoped, core_retain(text));
    istle_scope scope = istle_scope_open(scoped);
    for (int i = 0; i < 3 * CORE_SLOTS_PER_CHUNK; i++) {
        core_handle(scoped, core_retain(text));
    }
    CHECK(text.as.object->references == 2 + 3 * CORE_SLOTS_PER_CHUNK);
    istle_scope_close(scoped, scope);
    CHECK(text.as.object->references == 2);
    CHECK(istle_type_of(outer) == ISTLE_STRING);
    istle_context_destroy(scoped);
    CHECK(text.as.object->references == 1);
    core_release(context, text);
}

int main(void) {
    context = istle_context_create(NULL);
    RUN(test_layout);
    RUN(test_references);
    RUN(test_objectless_values);
    RUN(test_deep_values);
    RUN(test_utf8_prefix);
    RUN(test_symbols);
    RUN(test_shared_buffers);
    RUN(test_scopes);
    istle_context_destroy(context);
    return test_report("value");
}
