#include "encoding.h"

#include <stdbool.h>
#include <stdint.h>

static const char hexadecimal_digits[] = "0123456789abcdef";

/* The first 62 characters are the same in both alphabets of base64. */
static const char base64_digits[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";

size_t encoding_text_length(encoding encoding, size_t length) {
    switch (encoding) {
    case ENCODING_HEXADECIMAL:
        return length * 2;
    case ENCODING_BASE64:
        return (length + 2) / 3 * 4;
    default:
        return length / 3 * 4 + (length % 3 == 0 ? 0 : length % 3 + 1);
    }
}

static char base64_digit(encoding encoding, uint32_t value) {
    if (value < 62) {
        return base64_digits[value];
    }
    if (encoding == ENCODING_BASE64_URL) {
        return value == 62 ? '-' : '_';
    }
    return value == 62 ? '+' : '/';
}

void encoding_write(encoding encoding, const unsigned char *bytes, size_t length, char *text) {
    if (encoding == ENCODING_HEXADECIMAL) {
        for (size_t i = 0; i < length; i++) {
            text[2 * i] = hexadecimal_digits[bytes[i] >> 4];
            text[2 * i + 1] = hexadecimal_digits[bytes[i] & 15];
        }
        return;
    }
    size_t written = 0;
    for (size_t i = 0; i < length; i += 3) {
        size_t left = length - i < 3 ? length - i : 3;
        uint32_t group = (uint32_t)bytes[i] << 16;
        group |= left > 1 ? (uint32_t)bytes[i + 1] << 8 : 0;
        group |= left > 2 ? bytes[i + 2] : 0;
        for (size_t j = 0; j < 4; j++) {
            if (j <= left) {
                text[written++] = base64_digit(encoding, (group >> (18 - 6 * j)) & 63);
            } else if (encoding == ENCODING_BASE64) {
                text[written++] = '=';
            }
        }
    }
}

/* The value of a digit, or -1. */
static int digit_value(encoding encoding, char digit) {
    if (digit >= '0' && digit <= '9') {
        return encoding == ENCODING_HEXADECIMAL ? digit - '0' : digit - '0' + 52;
    }
    if (encoding == ENCODING_HEXADECIMAL) {
        if (digit >= 'a' && digit <= 'f') {
            return digit - 'a' + 10;
        }
        return digit >= 'A' && digit <= 'F' ? digit - 'A' + 10 : -1;
    }
    if (digit >= 'A' && digit <= 'Z') {
        return digit - 'A';
    }
    if (digit >= 'a' && digit <= 'z') {
        return digit - 'a' + 26;
    }
    if (digit == base64_digit(encoding, 62)) {
        return 62;
    }
    return digit == base64_digit(encoding, 63) ? 63 : -1;
}

const char *encoding_read(encoding encoding, const char *text, size_t length, unsigned char *bytes,
                          size_t *count, size_t *position) {
    bool hexadecimal = encoding == ENCODING_HEXADECIMAL;
    unsigned width = hexadecimal ? 4 : 6; /* of a digit, in bits */
    size_t group = hexadecimal ? 2 : 4;   /* the digits that stand for whole bytes */
    size_t digits = length;
    if (encoding == ENCODING_BASE64) {
        /* At most two, and only where they complete a group; any other is not a digit. */
        while (digits > 0 && length - digits < 2 && length % 4 == 0 && text[digits - 1] == '=') {
            digits--;
        }
    }
    uint32_t bits = 0;
    unsigned held = 0; /* how many of the bits are not in a byte yet */
    *count = 0;
    for (size_t i = 0; i < digits; i++) {
        int value = digit_value(encoding, text[i]);
        if (value < 0) {
            *position = i;
            return hexadecimal ? "expected a hexadecimal digit" : "expected a digit of base64";
        }
        bits = (bits << width | (uint32_t)value) & 0xFFFF;
        held += width;
        if (held >= 8) {
            held -= 8;
            bytes[(*count)++] = (unsigned char)(bits >> held);
        }
    }
    *position = length;
    if (hexadecimal ? digits % group != 0 : digits % group == 1) {
        return "the text ends in the middle of a byte";
    }
    if (encoding == ENCODING_BASE64 && length % 4 != 0) {
        return "the text does not end with the = that complete it";
    }
    if ((bits & ((1U << held) - 1)) != 0) {
        *position = digits - 1;
        return "the last digit has bits that belong to no byte";
    }
    return NULL;
}
