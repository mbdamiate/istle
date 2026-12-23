#include "keys.h"

#include <stdint.h>
#include <string.h>

/*
 * The bytes that keys send, in the forms of xterm, of the console of Linux, of rxvt and of what
 * imitates them: one byte or character, one after Escape for Alt, or a sequence that starts with
 * Escape and [ or O.
 */

#define ESCAPE '\x1b'

static bool is_between(char byte, char first, char last) { return byte >= first && byte <= last; }

/* The size of a character in valid UTF-8, 0 if bytes are missing, or -1 if it is not valid. */
static int utf8_size(const char *bytes, size_t length) {
    unsigned char first = (unsigned char)bytes[0];
    int size = first < 0x80 ? 1 : first < 0xc2 ? -1 : first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
    if (first > 0xf4) {
        return -1;
    }
    for (int i = 1; i < size; i++) {
        if ((size_t)i == length) {
            return 0;
        }
        unsigned char byte = (unsigned char)bytes[i];
        unsigned char lowest = 0x80;
        unsigned char highest = 0xbf;
        if (i == 1) { /* neither a longer form than needed, nor half of a pair, nor too large */
            lowest = first == 0xe0 ? 0xa0 : first == 0xf0 ? 0x90 : lowest;
            highest = first == 0xed ? 0x9f : first == 0xf4 ? 0x8f : highest;
        }
        if (byte < lowest || byte > highest) {
            return -1;
        }
    }
    return size;
}

/* One character, or the byte of a key that has one. */
static size_t read_character(const char *bytes, size_t length, bool final, struct key *key,
                             bool *known) {
    char byte = bytes[0];
    *known = true;
    if (byte == '\r') {
        key->name = "enter";
    } else if (byte == '\t') {
        key->name = "tab";
    } else if (byte == '\x7f' || byte == '\b') {
        key->name = "backspace";
    } else if (byte == ESCAPE) {
        key->name = "escape";
    } else if (byte == '\0') {
        key->text[0] = ' ';
        key->control = true;
    } else if (is_between(byte, '\x01', '\x1a')) {
        key->text[0] = (char)(byte - 1 + 'a');
        key->control = true;
    } else if (is_between(byte, '\x1c', '\x1f')) {
        key->text[0] = (char)(byte + '@');
        key->control = true;
    } else {
        int size = utf8_size(bytes, length);
        if (size == 0 && !final) {
            *known = false;
            return 0;
        }
        /* The control characters above ASCII are two bytes, and no key sends them. */
        if (size <= 0 || (byte == '\xc2' && (unsigned char)bytes[1] < 0xa0)) {
            *known = false;
            return size == 2 ? 2 : 1;
        }
        memcpy(key->text, bytes, (size_t)size);
        return (size_t)size;
    }
    return 1;
}

/* The names of the keys whose sequence ends in a letter, from A on. */
static const char *name_of_letter(char letter) {
    switch (letter) {
    case 'A':
        return "up";
    case 'B':
        return "down";
    case 'C':
        return "right";
    case 'D':
        return "left";
    case 'F':
        return "end";
    case 'H':
        return "home";
    case 'M':
        return "enter"; /* of the numeric keypad */
    case 'P':
        return "f1";
    case 'Q':
        return "f2";
    case 'R':
        return "f3";
    case 'S':
        return "f4";
    default:
        return NULL;
    }
}

/* The names of the keys whose sequence has a number. */
static const char *name_of_number(unsigned number) {
    static const char *const names[] = {
        [1] = "home",      [2] = "insert", [3] = "delete", [4] = "end",  [5] = "page-up",
        [6] = "page-down", [7] = "home",   [8] = "end",    [11] = "f1",  [12] = "f2",
        [13] = "f3",       [14] = "f4",    [15] = "f5",    [17] = "f6",  [18] = "f7",
        [19] = "f8",       [20] = "f9",    [21] = "f10",   [23] = "f11", [24] = "f12"};
    return number < sizeof names / sizeof names[0] ? names[number] : NULL;
}

/* The modifiers that xterm adds to a sequence: one more than a sum of 1, 2 and 4. */
static void add_modifiers(struct key *key, unsigned number) {
    unsigned modifiers = number > 0 ? number - 1 : 0;
    key->shift = key->shift || (modifiers & 1) != 0;
    key->alt = key->alt || (modifiers & 2) != 0;
    key->control = key->control || (modifiers & 4) != 0;
}

/* What comes after Escape and [, without the byte that ends it. */
static void read_parameters(const char *bytes, size_t length, unsigned numbers[2]) {
    size_t index = 0;
    for (size_t i = 0; i < length; i++) {
        if (bytes[i] == ';') {
            index++;
        } else if (index < 2 && is_between(bytes[i], '0', '9') && numbers[index] < 1000) {
            numbers[index] = numbers[index] * 10 + (unsigned)(bytes[i] - '0');
        }
    }
}

/* A sequence of Escape and [, from its first byte. */
static size_t read_sequence(const char *bytes, size_t length, bool final, struct key *key,
                            bool *known) {
    if (length > 2 && bytes[2] == '[') { /* F1 to F5 in the console of Linux */
        static const char *const names[] = {"f1", "f2", "f3", "f4", "f5"};
        if (length == 3 && !final) {
            return 0;
        }
        if (length > 3 && is_between(bytes[3], 'A', 'E')) {
            key->name = names[bytes[3] - 'A'];
            *known = true;
            return 4;
        }
        return 3;
    }
    size_t end = 2;
    while (end < length && end < LONGEST_KEY && is_between(bytes[end], ' ', '?') &&
           bytes[end] != '$') {
        end++;
    }
    if (end == length && !final) {
        return 0;
    }
    if (end == length || end == LONGEST_KEY) {
        if (length == 2) { /* nothing came after them, so they are a key too */
            key->text[0] = '[';
            key->alt = true;
            *known = true;
        }
        return end;
    }
    char last = bytes[end];
    if (last != '$' && !is_between(last, '@', '~')) {
        return end; /* cut by a byte that starts something else */
    }
    unsigned numbers[2] = {0, 0};
    read_parameters(bytes + 2, end - 2, numbers);
    if (last == '~' || last == '$' || last == '^' || last == '@') { /* the last three, in rxvt */
        key->name = name_of_number(numbers[0]);
        key->shift = last == '$' || last == '@';
        key->control = last == '^' || last == '@';
    } else if (last == 'Z') {
        key->name = "tab";
        key->shift = true;
    } else if (is_between(last, 'a', 'd') && end == 2) { /* also in rxvt */
        key->name = name_of_letter((char)(last - 'a' + 'A'));
        key->shift = true;
    } else {
        key->name = last == 'M' ? NULL : name_of_letter(last); /* that one is of the mouse */
    }
    add_modifiers(key, numbers[1]);
    *known = key->name != NULL;
    return end + 1;
}

/* A sequence of Escape and O, from its first byte. */
static size_t read_short_sequence(const char *bytes, size_t length, bool final, struct key *key,
                                  bool *known) {
    if (length == 2) {
        key->text[0] = 'O';
        key->alt = true;
        *known = final;
        return final ? 2 : 0;
    }
    if (is_between(bytes[2], 'a', 'd')) { /* in rxvt */
        key->name = name_of_letter((char)(bytes[2] - 'a' + 'A'));
        key->control = true;
    } else {
        key->name = name_of_letter(bytes[2]);
    }
    *known = key->name != NULL;
    return is_between(bytes[2], '@', '~') ? 3 : 2;
}

size_t key_read(const char *bytes, size_t length, bool final, struct key *key, bool *known) {
    *key = (struct key){0};
    *known = false;
    if (bytes[0] != ESCAPE) {
        return read_character(bytes, length, final, key, known);
    }
    if (length == 1) {
        return final ? read_character(bytes, length, final, key, known) : 0;
    }
    if (bytes[1] == '[') {
        return read_sequence(bytes, length, final, key, known);
    }
    if (bytes[1] == 'O') {
        return read_short_sequence(bytes, length, final, key, known);
    }
    if (bytes[1] == ESCAPE) { /* Alt with a sequence, in some terminals, or Escape twice */
        if (length == 2 && !final) {
            return 0;
        }
        if (length == 2 || (bytes[2] != '[' && bytes[2] != 'O')) {
            return read_character(bytes, 1, final, key, known);
        }
    }
    size_t taken = bytes[1] == ESCAPE ? key_read(bytes + 1, length - 1, final, key, known)
                                      : read_character(bytes + 1, length - 1, final, key, known);
    key->alt = true;
    return taken == 0 ? 0 : taken + 1;
}
