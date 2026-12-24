#include "istle.h"

#include <stdio.h>
#include <string.h>

#include "pattern.h"

/*
 * The text-patterns library: finding and replacing the parts of a text that a pattern describes
 * (ADR-059). A pattern is data that the program built, so a malformed one is a fault, and a text
 * without what it describes gives nil. pattern.c prepares patterns and search.c looks for them.
 */

/* What a function receives, and what it needs to write its results. */
struct request {
    istle_context *context;
    const char *caller;
    istle_type type; /* of the text, ISTLE_STRING or ISTLE_BUFFER */
    const char *text;
    size_t length;
    struct pattern pattern;
    struct search *search;
    istle_value keys[4]; /* :start, :end, :text and :parts */
};

/* Where a match is, valid until the next search. */
struct match {
    size_t start;
    size_t end;
    const size_t *slots;
};

/* Bytes that grow. */
struct output {
    char *bytes;
    size_t length;
    size_t capacity;
};

static istle_status fault(istle_context *context, const char *caller, const char *problem) {
    char message[200];
    snprintf(message, sizeof message, "%s: %s", caller, problem);
    istle_fault(context, message);
    return ISTLE_FAULT; /* as istle_fault does, but visible to static analysis */
}

/* The bytes of a value, if it is of the type. */
static bool get_bytes(istle_context *context, istle_value value, istle_type type,
                      const char **bytes, size_t *length) {
    if (istle_type_of(value) != type) {
        return false;
    }
    return type == ISTLE_STRING ? istle_get_string(context, value, bytes, length) == ISTLE_OK
                                : type == ISTLE_BUFFER &&
                                      istle_get_buffer(context, value, bytes, length) == ISTLE_OK;
}

static istle_status make_text(const struct request *request, const char *bytes, size_t length,
                              istle_value *result) {
    if (request->type == ISTLE_STRING) {
        return istle_string(request->context, bytes, length, result);
    }
    *result = istle_buffer(request->context, bytes, length);
    return ISTLE_OK;
}

/*
 * Reads a text and a pattern, the first two arguments, and prepares the search. Even when it
 * faults, close_request frees what it leaves.
 */
static istle_status open_request(struct request *request, istle_context *context,
                                 const char *caller, const istle_value *arguments,
                                 bool refuses_empty) {
    static const char *const names[] = {"start", "end", "text", "parts"};
    *request =
        (struct request){.context = context, .caller = caller, .type = istle_type_of(arguments[0])};
    if (!get_bytes(context, arguments[0], request->type, &request->text, &request->length)) {
        return fault(context, caller, "expected a string or a buffer");
    }
    if (pattern_prepare(context, caller, arguments[1], request->type == ISTLE_BUFFER,
                        &request->pattern) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (refuses_empty && request->pattern.may_be_empty) {
        return fault(context, caller, "the pattern can accept an empty text");
    }
    for (size_t i = 0; i < 4; i++) {
        if (istle_keyword(context, names[i], &request->keys[i]) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    if (istle_limit_spend(context, request->pattern.size / 64 + 1,
                          search_memory(&request->pattern)) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    request->search = search_create(&request->pattern, request->text, request->length);
    return ISTLE_OK;
}

static void close_request(struct request *request) {
    if (request->search != NULL) {
        search_free(request->search);
    }
    pattern_free(&request->pattern);
}

static istle_status find(struct request *request, size_t from, bool whole, bool *found,
                         struct match *match) {
    return search_run(request->search, from, whole, found, &match->start, &match->end,
                      &match->slots);
}

/* Makes the table of a match. The names that took no part in it are not in :parts. */
static istle_status make_match(const struct request *request, const struct match *match,
                               istle_value *result) {
    istle_value parts[2 * PATTERN_MAXIMUM_NAMES];
    size_t part_count = 0;
    for (size_t i = 0; i < request->pattern.name_count; i++) {
        size_t start = match->slots[2 * i];
        size_t end = match->slots[2 * i + 1];
        if (end == PATTERN_NO_POSITION) {
            continue;
        }
        parts[2 * part_count] = request->pattern.names[i].key;
        if (make_text(request, request->text + start, end - start, &parts[2 * part_count + 1]) !=
            ISTLE_OK) {
            return ISTLE_FAULT;
        }
        part_count++;
    }
    istle_value text;
    if (make_text(request, request->text + match->start, match->end - match->start, &text) !=
        ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_value pairs[] = {
        request->keys[0], istle_integer(request->context, (int64_t)match->start),
        request->keys[1], istle_integer(request->context, (int64_t)match->end),
        request->keys[2], text,
        request->keys[3], istle_table(request->context, part_count, parts),
    };
    *result = istle_table(request->context, 4, pairs);
    return ISTLE_OK;
}

/* --- text-patterns/match and text-patterns/find --- */

/* Gives the match from a position on, or nil. */
static istle_status find_one(struct request *request, size_t from, bool whole,
                             istle_value *result) {
    bool found;
    struct match match;
    if (find(request, from, whole, &found, &match) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return found ? make_match(request, &match, result) : ISTLE_OK;
}

static istle_status match_text(istle_context *context, size_t count, const istle_value *arguments,
                               istle_value *result) {
    struct request request;
    if (count != 2) {
        return fault(context, "text-patterns/match", "expected a text and a pattern");
    }
    istle_status status = open_request(&request, context, "text-patterns/match", arguments, false);
    if (status == ISTLE_OK) {
        status = find_one(&request, 0, true, result);
    }
    close_request(&request);
    return status;
}

/* Reads a position in the text, which never splits a character. */
static istle_status get_position(const struct request *request, istle_value value, size_t *result) {
    int64_t position;
    char problem[120];
    if (istle_type_of(value) != ISTLE_INTEGER) {
        return fault(request->context, request->caller, "expected an integer as the position");
    }
    if (istle_get_integer(request->context, value, &position) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (position < 0 || (uint64_t)position > request->length) {
        snprintf(problem, sizeof problem, "no position %lld in a text of length %zu",
                 (long long)position, request->length);
        return fault(request->context, request->caller, problem);
    }
    if (request->type == ISTLE_STRING && (size_t)position < request->length &&
        ((unsigned char)request->text[position] & 0xC0) == 0x80) {
        snprintf(problem, sizeof problem, "position %lld is in the middle of a character",
                 (long long)position);
        return fault(request->context, request->caller, problem);
    }
    *result = (size_t)position;
    return ISTLE_OK;
}

static istle_status find_text(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    struct request request;
    size_t from = 0;
    if (count != 2 && count != 3) {
        return fault(context, "text-patterns/find",
                     "expected a text, a pattern and optionally a position");
    }
    istle_status status = open_request(&request, context, "text-patterns/find", arguments, false);
    if (status == ISTLE_OK && count == 3) {
        status = get_position(&request, arguments[2], &from);
    }
    if (status == ISTLE_OK) {
        status = find_one(&request, from, false, result);
    }
    close_request(&request);
    return status;
}

/* --- text-patterns/find-all and text-patterns/replace --- */

/* Gives a vector with every match. None is empty, so each search starts further on. */
static istle_status find_all(struct request *request, istle_value *result) {
    istle_value *matches = NULL;
    size_t count = 0;
    size_t capacity = 0;
    size_t from = 0;
    bool found = true;
    istle_status status = ISTLE_OK;
    while (status == ISTLE_OK && found) {
        struct match match;
        status = find(request, from, false, &found, &match);
        if (status != ISTLE_OK || !found) {
            break;
        }
        if (count == capacity) {
            capacity = capacity == 0 ? 16 : capacity * 2;
            matches = istle_reallocate(matches, capacity * sizeof *matches);
        }
        status = make_match(request, &match, &matches[count++]);
        from = match.end;
    }
    if (status == ISTLE_OK) {
        *result = istle_vector(request->context, count, matches);
    }
    istle_free(matches);
    return status;
}

static istle_status find_all_text(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    struct request request;
    if (count != 2) {
        return fault(context, "text-patterns/find-all", "expected a text and a pattern");
    }
    istle_status status =
        open_request(&request, context, "text-patterns/find-all", arguments, true);
    if (status == ISTLE_OK) {
        status = find_all(&request, result);
    }
    close_request(&request);
    return status;
}

static istle_status write_bytes(istle_context *context, struct output *output, const char *bytes,
                                size_t length) {
    if (output->bytes == NULL || length > output->capacity - output->length) {
        size_t capacity = 2 * output->length + length + 64;
        if (istle_limit_spend(context, 0, capacity) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        output->bytes = istle_reallocate(output->bytes, capacity);
        output->capacity = capacity;
    }
    if (length > 0) {
        memcpy(output->bytes + output->length, bytes, length);
        output->length += length;
    }
    return ISTLE_OK;
}

/* Gives the text with every match replaced by the same bytes. */
static istle_status replace_all(struct request *request, const char *bytes, size_t length,
                                istle_value *result) {
    struct output output = {0};
    size_t from = 0;
    bool found = true;
    istle_status status = ISTLE_OK;
    while (status == ISTLE_OK && found) {
        struct match match;
        status = find(request, from, false, &found, &match);
        if (status == ISTLE_OK && found) {
            status =
                write_bytes(request->context, &output, request->text + from, match.start - from);
            if (status == ISTLE_OK) {
                status = write_bytes(request->context, &output, bytes, length);
            }
            from = match.end;
        }
    }
    if (status == ISTLE_OK) {
        status =
            write_bytes(request->context, &output, request->text + from, request->length - from);
    }
    if (status == ISTLE_OK) {
        status = make_text(request, output.bytes, output.length, result);
    }
    istle_free(output.bytes);
    return status;
}

static istle_status replacement_fault(istle_context *context, istle_type type, bool given) {
    char problem[120];
    snprintf(problem, sizeof problem, "%s a %s, as the text is one",
             given ? "expected the function to give" : "expected as replacement a function or",
             type == ISTLE_STRING ? "string" : "buffer");
    return fault(context, "text-patterns/replace", problem);
}

/* The search of text-patterns.ist: the text replaced or, for a function, the matches. */
static istle_status replace_search(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    struct request request;
    const char *bytes;
    size_t length;
    if (count != 3) {
        return fault(context, "text-patterns/replace",
                     "expected a text, a pattern and a replacement");
    }
    istle_status status = open_request(&request, context, "text-patterns/replace", arguments, true);
    if (status == ISTLE_OK) {
        if (istle_type_of(arguments[2]) == ISTLE_FUNCTION) {
            status = find_all(&request, result);
        } else if (get_bytes(context, arguments[2], request.type, &bytes, &length)) {
            status = replace_all(&request, bytes, length, result);
        } else {
            status = replacement_fault(context, request.type, false);
        }
    }
    close_request(&request);
    return status;
}

static istle_status get_place(istle_context *context, istle_value match, const char *name,
                              size_t *position) {
    istle_value key;
    istle_value value;
    int64_t number;
    if (istle_keyword(context, name, &key) != ISTLE_OK ||
        istle_table_get(context, match, key, &value) != ISTLE_OK ||
        istle_get_integer(context, value, &number) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *position = (size_t)number;
    return ISTLE_OK;
}

/* Writes the text up to the end of a match, with the piece in place of the match. */
static istle_status build_piece(const struct request *request, istle_value match, istle_value piece,
                                size_t *from, struct output *output) {
    size_t start;
    size_t end;
    const char *bytes;
    size_t length;
    istle_scope scope = istle_scope_open(request->context);
    if (!get_bytes(request->context, piece, request->type, &bytes, &length)) {
        return replacement_fault(request->context, request->type, true);
    }
    if (get_place(request->context, match, "start", &start) != ISTLE_OK ||
        get_place(request->context, match, "end", &end) != ISTLE_OK ||
        write_bytes(request->context, output, request->text + *from, start - *from) != ISTLE_OK ||
        write_bytes(request->context, output, bytes, length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    *from = end;
    istle_scope_close(request->context, scope);
    return ISTLE_OK;
}

/* The build of text-patterns.ist, which alone calls it: a text, its matches and their pieces. */
static istle_status replace_build(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    struct request request = {.context = context, .type = istle_type_of(arguments[0])};
    struct output output = {0};
    istle_value *matches = NULL;
    istle_value *pieces = NULL;
    size_t match_count = 0;
    size_t from = 0;
    (void)count;
    istle_status status = istle_get_elements(context, arguments[1], &match_count, &matches);
    if (status == ISTLE_OK) {
        status = istle_get_elements(context, arguments[2], &match_count, &pieces);
    }
    if (status == ISTLE_OK &&
        !get_bytes(context, arguments[0], request.type, &request.text, &request.length)) {
        status = ISTLE_FAULT;
    }
    for (size_t i = 0; i < match_count && status == ISTLE_OK; i++) {
        status = build_piece(&request, matches[i], pieces[i], &from, &output);
    }
    if (status == ISTLE_OK) {
        status = write_bytes(context, &output, request.text + from, request.length - from);
    }
    if (status == ISTLE_OK) {
        status = make_text(&request, output.bytes, output.length, result);
    }
    istle_free(matches);
    istle_free(pieces);
    istle_free(output.bytes);
    return status;
}

/* --- The library --- */

static const unsigned char source[] = {
#include "text_patterns_source.inc"
};

/* The value of a function without leaving it a name of its own. */
static istle_status function_value(istle_context *context, istle_function *function,
                                   istle_value *result) {
    if (istle_function_register(context, "replace", function) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_global_get(context, "text-patterns/replace", result);
}

/* The source gives text-patterns/replace. It has no name, so that faults point to the program. */
static istle_status define_replace_text(istle_context *context) {
    istle_value functions[2];
    istle_value replace_text;
    if (function_value(context, replace_search, &functions[0]) != ISTLE_OK ||
        function_value(context, replace_build, &functions[1]) != ISTLE_OK ||
        istle_global_define(context, "replace", istle_vector(context, 2, functions)) != ISTLE_OK ||
        istle_evaluate(context, NULL, (const char *)source, sizeof source, &replace_text) !=
            ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return istle_global_define(context, "replace", replace_text);
}

istle_init istle_text_patterns_init;

istle_status istle_text_patterns_init(istle_context *context) {
    static const struct {
        const char *name;
        istle_function *function; /* NULL for the one in Istle */
        const char *documentation;
    } functions[] = {
        {"match", match_text,
         "`(text-patterns/match text pattern)`: the match of a pattern with a whole string or "
         "buffer, a "
         "table with its `:start`, `:end`, `:text` and `:parts`; `nil` if it does not fit."},
        {"find", find_text,
         "`(text-patterns/find text pattern start)`: the first match of a pattern in a string or a "
         "buffer, "
         "from the start on; `nil` if there is none. The start is optional and defaults to 0."},
        {"find-all", find_all_text,
         "`(text-patterns/find-all text pattern)`: a vector with every match of a pattern in a "
         "string or a "
         "buffer, in order and without overlaps."},
        {"replace", NULL,
         "`(text-patterns/replace text pattern replacement)`: a string or a buffer with every "
         "match of a "
         "pattern replaced by a text, or by what a function gives for the match."},
    };
    if (istle_library_declare(context, "text-patterns", ISTLE_ABI_VERSION) != ISTLE_OK ||
        define_replace_text(context) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; i++) {
        if ((functions[i].function != NULL &&
             istle_function_register(context, functions[i].name, functions[i].function) !=
                 ISTLE_OK) ||
            istle_documentation_set(context, functions[i].name, functions[i].documentation) !=
                ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}
