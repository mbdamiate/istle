#include "internal.h"

#include <string.h>

/*
 * The documentation of names (ADR-050): a text that define gives to a global name, that
 * istle_documentation_set gives to those of libraries, and that this file gives to the special
 * forms and to the functions of the core.
 */

/* --- Texts --- */

static size_t line_length(const char *bytes, size_t length) {
    const char *end = memchr(bytes, '\n', length);
    return end == NULL ? length : (size_t)(end - bytes) + 1;
}

static size_t leading_spaces(const char *line, size_t length) {
    size_t count = 0;
    while (count < length && line[count] == ' ') {
        count++;
    }
    return count;
}

static bool is_blank(const char *line, size_t length) {
    size_t spaces = leading_spaces(line, length);
    return spaces == length || line[spaces] == '\n';
}

/* The spaces that start every line after the first one, blank lines apart. */
static size_t indentation(const char *bytes, size_t length) {
    size_t least = SIZE_MAX;
    for (size_t start = line_length(bytes, length); start < length;) {
        size_t size = line_length(bytes + start, length - start);
        size_t spaces = leading_spaces(bytes + start, size);
        if (!is_blank(bytes + start, size) && spaces < least) {
            least = spaces;
        }
        start += size;
    }
    return least == SIZE_MAX ? 0 : least;
}

/* A new string with the text, without its indentation. A blank line may have less of it. */
static struct value without_indentation(istle_context *context, const char *bytes, size_t length) {
    size_t indented = indentation(bytes, length);
    struct string *text = core_string_new(context, length);
    size_t used = 0;
    for (size_t start = 0; start < length;) {
        size_t size = line_length(bytes + start, length - start);
        size_t left_out = start == 0 ? 0 : leading_spaces(bytes + start, size);
        left_out = left_out < indented ? left_out : indented;
        memcpy(text->bytes + used, bytes + start + left_out, size - left_out);
        used += size - left_out;
        start += size;
    }
    return core_string(core_string_shorten(context, text, used));
}

void core_document(istle_context *context, struct symbol *symbol, struct value documentation) {
    struct string *previous = symbol->documentation;
    symbol->documentation = documentation.type == ISTLE_STRING ? documentation.as.string : NULL;
    core_release_object(context, previous);
}

/* --- Forms --- */

istle_status core_check_define(istle_context *context, const struct node *operands) {
    if (core_check_name(context, operands->first) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct value second = operands->rest->first;
    if (operands->rest->rest != NULL && second.type != ISTLE_STRING) {
        return core_fault(context, "define: the documentation must be a string, not %s",
                          core_type_name(second.type));
    }
    return ISTLE_OK;
}

const struct node *core_defined_value(const struct node *operands) {
    size_t count = core_list_length(operands);
    if (count == 3 && operands->rest->first.type == ISTLE_STRING) {
        return operands->rest->rest;
    }
    return count == 2 ? operands->rest : NULL;
}

struct value core_defined_documentation(istle_context *context, const struct node *operands) {
    if (operands->rest->rest == NULL) {
        return core_nil();
    }
    const struct string *text = operands->rest->first.as.string;
    return without_indentation(context, text->bytes, text->length);
}

istle_status core_check_documentation(istle_context *context, const struct node *operands) {
    if (core_list_length(operands) != 1 || operands->first.type != ISTLE_SYMBOL) {
        return core_fault(context, "documentation: expected a name");
    }
    if (operands->first.depth != 0) {
        const struct symbol *name = operands->first.as.symbol;
        return core_fault(context, "documentation: %.*s is a local name, which has none",
                          core_shown_length(name), name->name);
    }
    return ISTLE_OK;
}

istle_status core_documentation(istle_context *context, const struct symbol *symbol,
                                struct value *result) {
    if (!symbol->defined && symbol->special == NOT_SPECIAL) { /* faults, with the message */
        return core_look_up(context, core_symbol_value((struct symbol *)symbol), NULL, result);
    }
    *result = core_nil();
    if (symbol->documentation != NULL) {
        core_retain_object(symbol->documentation);
        *result = core_string(symbol->documentation);
    }
    return ISTLE_OK;
}

/* --- API --- */

istle_status istle_documentation_set(istle_context *context, const char *name, const char *text) {
    struct symbol *symbol = core_own_name(context, name);
    if (symbol == NULL) {
        return core_fault(context, "cannot document a value with the name: %s", name);
    }
    if (core_define_pending(context, symbol) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (!symbol->defined) {
        return core_fault(context, "cannot document %s, which has no value", name);
    }
    size_t length = strlen(text);
    if (core_utf8_prefix(text, length) != length) {
        return core_fault(context, "the documentation of %s is not valid UTF-8", name);
    }
    core_document(context, symbol, without_indentation(context, text, length));
    return ISTLE_OK;
}

/* --- Built-in names --- */

void core_document_built_ins(istle_context *context) {
    static const struct {
        const char *name;
        const char *text;
    } texts[] = {
        /* Special forms */
        {"define", "`(define name documentation value)`: names a value globally and gives it. The "
                   "documentation, a string, is optional."},
        {"function", "`(function (parameter ...) body...)`: creates a function. A last parameter "
                     "`(rest name)` takes the arguments left."},
        {"let", "`(let (name value ...) body...)`: names values in its body. Each value sees the "
                "names before it."},
        {"loop", "`(loop (name value ...) body...)`: names values as `let` does, and evaluates a "
                 "body that `again` can start again."},
        {"again", "`(again value ...)`: gives the names of the innermost loop new values, and "
                  "starts its body again."},
        {"match", "`(match value pattern result ...)`: gives the result of the first pattern that "
                  "the value fits. It is a fault when none does."},
        {"if", "`(if condition then else)`: chooses between two expressions. Only `false` and "
               "`nil` count as false. The last one is optional."},
        {"do",
         "`(do expression ...)`: evaluates the expressions in order, and gives the last value."},
        {"quote", "`(quote form)`: gives code as data."},
        {"try", "`(try expression)`: gives the value of the expression. If it is an error, returns "
                "it from the current function."},
        {"macro", "`(define name (macro (parameter ...) body...))`: creates a macro, which "
                  "receives code and gives the code to run in its place."},
        {"template", "`(template form)`: gives a copy of the form with its gaps filled. The names "
                     "that it binds become unique."},
        {"unquote",
         "`(unquote expression)`: a gap of a template, for the value of the expression."},
        {"unquote-splicing", "`(unquote-splicing expression)`: a gap of a template, for each "
                             "element of a list or a vector."},
        {"use", "`(use \"path\" name ...)`: loads a module and brings in the names listed. "
                "`(use (package name \"path\") name ...)` does it with a module of a package. Only "
                "allowed at the top level."},
        {"export", "`(export name ...)`: offers names of a module to those that use it. Only "
                   "allowed at the top level of a module."},
        {"documentation", "`(documentation name)`: gives the documentation of a global name or a "
                          "special form, or `nil` if it has none."},
        {"source-path", "`(source-path \"path\")`: the path of a file, given from the directory of "
                        "the source that writes it."},
        /* Functions */
        {"first",
         "`(first sequence)`: the first element of a list or a vector, or `nil` if it is empty."},
        {"rest", "`(rest sequence)`: the sequence without its first element."},
        {"prepend",
         "`(prepend element sequence)`: a new sequence with the element added at the front."},
        {"list", "`(list value ...)`: a list of its arguments."},
        {"vector", "`(vector value ...)`: a vector of its arguments."},
        {"length", "`(length collection)`: how many elements a sequence has, keys a table has, or "
                   "bytes a buffer or a string has."},
        {"append",
         "`(append sequence element)`: a new sequence with the element added at the end."},
        {"get", "`(get collection key)`: the value of a key in a table, or the element at an "
                "index, counted from zero. Gives `nil` if there is none."},
        {"table", "`(table key value ...)`: a table from keys and their values."},
        {"put", "`(put collection key value)`: a new table with the key set to the value, or a new "
                "vector with the element at an index replaced."},
        {"remove", "`(remove table key)`: a new table without the key."},
        {"has?", "`(has? table key)`: whether a table has a key."},
        {"keys",
         "`(keys table)`: a vector with the keys of a table, in the same order as `values`."},
        {"values",
         "`(values table)`: a vector with the values of a table, in the same order as `keys`."},
        {"empty?", "`(empty? collection)`: whether a sequence, a table, a buffer or a string has "
                   "nothing in it."},
        {"+", "`(+ number ...)`: the sum of the numbers."},
        {"*", "`(* number ...)`: the product of the numbers."},
        {"-",
         "`(- number ...)`: subtracts the others from the first number, or negates a single one."},
        {"/", "`(/ number ...)`: divides the first number by the others, always giving a float. "
              "With a single one, divides 1 by it."},
        {"quotient", "`(quotient a b)`: the quotient of two integers, rounded toward zero."},
        {"remainder", "`(remainder a b)`: what is left of the division of two integers, with the "
                      "sign of the first."},
        {"round", "`(round number)`: the integer nearest to a number, with halves away from zero."},
        {"floor", "`(floor number)`: the number rounded down to an integer."},
        {"ceiling", "`(ceiling number)`: the number rounded up to an integer."},
        {"truncate", "`(truncate number)`: the number rounded toward zero to an integer."},
        {"float", "`(float number)`: the float of an integer, or the float itself."},
        {"=", "`(= a b)`: whether two values are equal. Values of different types never are."},
        {"<", "`(< a b)`: whether the first of two numbers is smaller, or the first of two strings "
              "comes before the other."},
        {"type-of", "`(type-of value)`: the type of a value, as a keyword such as `:integer`."},
        {"error", "`(error kind message context)`: an error with a keyword, a string and, "
                  "optionally, a table."},
        {"error?", "`(error? value)`: whether a value is an error."},
        {"error-data", "`(error-data error)`: a table with the `:kind`, the `:message` and, if it "
                       "has one, the `:context` of an error."},
        {"fault", "`(fault message place)`: ends the program with this message. The place is "
                  "optional, and can only be `:here`."},
        {"buffer", "`(buffer part ...)`: joins strings, buffers and bytes, given as integers, into "
                   "a buffer."},
        {"string", "`(string part ...)`: joins strings and buffers into a string. Gives an error "
                   "if the bytes are not UTF-8."},
        {"read", "`(read stream)`: a buffer with the bytes available, or `nil` at the end."},
        {"write", "`(write stream buffer)`: writes what it can, and gives a buffer with the bytes "
                  "left to write."},
        {"close", "`(close stream)`: closes a stream, and gives `nil`."},
        {"unique-symbol",
         "`(unique-symbol (quote name))`: a new symbol, different from any other."},
        {"expand", "`(expand form)`: the form with all its macros expanded."},
        {"start", "`(start function argument ...)`: starts a fiber that calls the function with "
                  "the arguments, and gives the fiber."},
        {"start-supervised",
         "`(start-supervised function argument ...)`: starts a fiber as `start` does. If it "
         "faults, the program goes on, and `wait` gives an error of the kind `:faulted`."},
        {"wait", "`(wait fiber limit)`: pauses until the fiber ends, and gives its value. The "
                 "limit, in milliseconds, is optional."},
        {"cancel",
         "`(cancel fiber)`: ends the fiber, which leaves whatever it waits for, and gives `nil`."},
        {"pause", "`(pause)`: lets the other fibers run, and gives `nil`."},
        {"print-to",
         "`(print-to stream value ...)`: writes its other arguments to the stream, with "
         "spaces between them and a line break, and gives `nil`."},
        {"cell", "`(cell value)`: a new cell, which holds the value until `set-cell` changes it."},
        {"cell-value", "`(cell-value cell)`: the value that the cell holds."},
        {"set-cell", "`(set-cell cell value)`: makes the cell hold the value, and gives it."},
        {"channel", "`(channel capacity)`: a new channel, with room for that many values, or "
                    "without room when the capacity is left out."},
        {"send",
         "`(send channel value limit)`: sends the value, pausing until a fiber receives it or the "
         "channel has room, and gives `nil`. The limit, in milliseconds, is optional."},
        {"receive", "`(receive channel limit)`: pauses until the channel has a value, and gives "
                    "it. The limit, in milliseconds, is optional."},
        {"receive-any", "`(receive-any channels limit)`: receives from the first of the channels "
                        "that has a value, and gives a vector with the channel and the value. The "
                        "limit, in milliseconds, is optional."},
    };
    for (size_t i = 0; i < sizeof texts / sizeof texts[0]; i++) {
        size_t length = strlen(texts[i].text);
        core_document(context, core_intern(context, texts[i].name, strlen(texts[i].name)),
                      without_indentation(context, texts[i].text, length));
    }
}
