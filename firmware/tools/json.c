#include "json.h"
#include "textEdit.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char* findClosingQuote(const char* quote, const char* end) {
    for (const char* p = quote + 1; p < end; p++) {
        if (*p == '\\') {
            p++;
        }
        else if (*p == '"') {
            return p;
        }
    }

    return NULL;
}

static const char* skipSpaces(const char* p, const char* end) {
    while (p < end && isspace((unsigned char)*p)) {
        p++;
    }

    return p;
}

const char* jsonFindValue(const char* start, const char* end, const char* key) {
    size_t keyLen = strlen(key);
    const char* p = start;

    while ((p = memchr(p, '"', end - p)) != NULL) {
        const char* closing = findClosingQuote(p, end);

        if (closing == NULL) {
            return NULL;
        }

        // Only a string followed by ':' is a key: the same text can also be a value
        const char* next = skipSpaces(closing + 1, end);
        bool isKey = next < end && *next == ':';

        if (isKey && (size_t)(closing - p - 1) == keyLen && memcmp(p + 1, key, keyLen) == 0) {
            next = skipSpaces(next + 1, end);

            return next < end ? next : NULL;
        }

        p = closing + 1;
    }

    return NULL;
}

const char* jsonFindString(const char* start, const char* end, const char* key, size_t* length) {
    const char* value = jsonFindValue(start, end, key);

    if (value == NULL || *value != '"') {
        return NULL;
    }

    const char* closing = findClosingQuote(value, end);

    if (closing == NULL) {
        return NULL;
    }

    *length = closing - value - 1;

    return value + 1;
}

static bool readHex4(const char* p, const char* end, uint32_t* out) {
    if (end - p < 4) {
        return false;
    }

    uint32_t value = 0;

    for (int i = 0; i < 4; i++) {
        if (!isxdigit((unsigned char)p[i])) {
            return false;
        }

        int digit = isdigit((unsigned char)p[i]) ? p[i] - '0' : tolower((unsigned char)p[i]) - 'a' + 10;
        value = value << 4 | digit;
    }

    *out = value;

    return true;
}

static size_t encodeUtf8(uint32_t codepoint, char* out) {
    if (codepoint < 0x80) {
        out[0] = codepoint;

        return 1;
    }

    if (codepoint < 0x800) {
        out[0] = 0xC0 | (codepoint >> 6);
        out[1] = 0x80 | (codepoint & 0x3F);

        return 2;
    }

    if (codepoint < 0x10000) {
        out[0] = 0xE0 | (codepoint >> 12);
        out[1] = 0x80 | ((codepoint >> 6) & 0x3F);
        out[2] = 0x80 | (codepoint & 0x3F);

        return 3;
    }

    out[0] = 0xF0 | (codepoint >> 18);
    out[1] = 0x80 | ((codepoint >> 12) & 0x3F);
    out[2] = 0x80 | ((codepoint >> 6) & 0x3F);
    out[3] = 0x80 | (codepoint & 0x3F);

    return 4;
}

// Reads the escape sequence at p (the backslash) and moves p after it. Returns 0 if there is nothing to write.
static uint32_t readEscape(const char** p, const char* end) {
    const char* sequence = *p + 1;

    if (sequence >= end) {
        *p = end;

        return 0;
    }

    *p = sequence + 1;

    switch (*sequence) {
        case 'n':
            return '\n';

        case 't':
            return ' ';

        case 'r':
        case 'b':
        case 'f':
            return 0;

        case 'u': {
            uint32_t codepoint;
            uint32_t low;

            if (!readHex4(sequence + 1, end, &codepoint)) {
                return 0;
            }

            *p = sequence + 5;

            // The characters above U+FFFF are written as two consecutive \u sequences
            if (codepoint >= 0xD800 && codepoint <= 0xDFFF) {
                bool hasLow = codepoint < 0xDC00 && end - *p >= 6 && (*p)[0] == '\\' && (*p)[1] == 'u' && readHex4(*p + 2, end, &low);

                if (!hasLow || low < 0xDC00 || low > 0xDFFF) {
                    return 0;
                }

                *p += 6;

                return 0x10000 + ((codepoint - 0xD800) << 10) + (low - 0xDC00);
            }

            return codepoint;
        }

        default:
            return (unsigned char)*sequence;
    }
}

static void copyUnescaped(const char* p, size_t length, char* out, size_t outSize) {
    const char* valueEnd = p + length;
    size_t outLen = 0;

    while (p < valueEnd) {
        char bytes[4];
        size_t count = 0;

        if (*p == '\\') {
            uint32_t codepoint = readEscape(&p, valueEnd);

            if (codepoint != 0) {
                count = encodeUtf8(codepoint, bytes);
            }
        }
        else {
            // The bytes of a UTF-8 character are copied together, so that it is never cut in half
            do {
                bytes[count++] = *p++;
            } while (count < sizeof(bytes) && p < valueEnd && ((unsigned char)*p & 0xC0) == 0x80);
        }

        if (outLen + count >= outSize) {
            break;
        }

        memcpy(&out[outLen], bytes, count);
        outLen += count;
    }

    out[outLen] = '\0';
}

bool jsonReadString(const char* start, const char* end, const char* key, char* out, size_t outSize) {
    size_t length;
    const char* p = jsonFindString(start, end, key, &length);

    if (p == NULL) {
        return false;
    }

    copyUnescaped(p, length, out, outSize);

    return true;
}

bool jsonNextStringMember(const char** p, const char* end, char* key, size_t keySize, char* value, size_t valueSize) {
    const char* quote;

    while ((quote = memchr(*p, '"', end - *p)) != NULL) {
        const char* closing = findClosingQuote(quote, end);

        if (closing == NULL) {
            return false;
        }

        const char* next = skipSpaces(closing + 1, end);
        *p = closing + 1;

        if (next >= end || *next != ':') {
            continue;
        }

        next = skipSpaces(next + 1, end);

        if (next >= end || *next != '"') {
            continue;
        }

        const char* valueClosing = findClosingQuote(next, end);

        if (valueClosing == NULL) {
            return false;
        }

        copyUnescaped(quote + 1, closing - quote - 1, key, keySize);
        copyUnescaped(next + 1, valueClosing - next - 1, value, valueSize);
        *p = valueClosing + 1;

        return true;
    }

    return false;
}

bool jsonReadBool(const char* start, const char* end, const char* key, bool* out) {
    const char* value = jsonFindValue(start, end, key);

    if (value == NULL) {
        return false;
    }

    if (end - value >= 4 && memcmp(value, "true", 4) == 0) {
        *out = true;

        return true;
    }

    if (end - value >= 5 && memcmp(value, "false", 5) == 0) {
        *out = false;

        return true;
    }

    return false;
}

const char* jsonFindClosing(const char* open, const char* end) {
    int depth = 0;

    for (const char* p = open; p < end; p++) {
        if (*p == '"') {
            p = findClosingQuote(p, end);

            if (p == NULL) {
                return NULL;
            }
        }
        else if (*p == '{' || *p == '[') {
            depth++;
        }
        else if (*p == '}' || *p == ']') {
            depth--;

            if (depth == 0) {
                return p;
            }
        }
    }

    return NULL;
}

bool jsonEscape(const char* text, char* out, size_t outSize) {
    size_t outLen = 0;

    for (const char* p = text; *p != '\0'; p++) {
        char sequence[7];
        size_t length;

        if (*p == '"' || *p == '\\') {
            length = snprintf(sequence, sizeof(sequence), "\\%c", *p);
        }
        else if ((unsigned char)*p < 0x20) {
            length = snprintf(sequence, sizeof(sequence), "\\u%04x", (unsigned char)*p);
        }
        else {
            sequence[0] = *p;
            length = 1;
        }

        if (outLen + length >= outSize) {
            return false;
        }

        memcpy(&out[outLen], sequence, length);
        outLen += length;
    }

    out[outLen] = '\0';

    return true;
}

bool jsonSetString(char* json, size_t jsonSize, const char* key, const char* value) {
    const char* end = json + strlen(json);
    size_t oldLen;
    const char* oldValue = jsonFindString(json, end, key, &oldLen);

    if (oldValue != NULL) {
        return textReplaceRange(json, jsonSize, oldValue - json, oldLen, value);
    }

    const char* objStart = strchr(json, '{');

    if (objStart == NULL) {
        return false;
    }

    const char* next = skipSpaces(objStart + 1, end);
    const char* parts[] = { "\n    \"", key, "\": \"", value, *next == '}' ? "\"\n" : "\"," };

    // Inserted from the last to the first, always in the same place
    for (int i = sizeof(parts) / sizeof(parts[0]) - 1; i >= 0; i--) {
        if (!textReplaceRange(json, jsonSize, objStart + 1 - json, 0, parts[i])) {
            return false;
        }
    }

    return true;
}
