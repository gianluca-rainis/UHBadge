#include "textEdit.h"

#include <string.h>

bool textReplaceRange(char* buf, size_t bufSize, size_t start, size_t length, const char* text) {
    size_t bufLen = strlen(buf);
    size_t textLen = strlen(text);

    if (start + length > bufLen || bufLen - length + textLen >= bufSize) {
        return false;
    }

    memmove(&buf[start + textLen], &buf[start + length], bufLen - start - length + 1);
    memcpy(&buf[start], text, textLen);

    return true;
}
