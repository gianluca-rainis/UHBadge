#include <stdbool.h>
#include <stddef.h>

#ifndef UHBADGE_TEXT_EDIT
    #define UHBADGE_TEXT_EDIT

    // Replaces length characters of buf, from the offset start, with the given text.
    // Returns false (and leaves buf untouched) if the result does not fit in bufSize.
    bool textReplaceRange(char* buf, size_t bufSize, size_t start, size_t length, const char* text);
#endif
