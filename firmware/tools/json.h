#include <stdbool.h>
#include <stddef.h>

#ifndef UHBADGE_JSON
    #define UHBADGE_JSON

    // A character can take up to 6 bytes once escaped (\u001F)
    #define JSON_ESCAPED_LEN(length) ((length) * 6 + 1)

    // All the functions work on the text between start and end (excluded), without modifying it.

    // Returns the first character of the value of the key, or NULL.
    const char* jsonFindValue(const char* start, const char* end, const char* key);

    // Like jsonFindValue(), for strings: returns the text between the quotes, still escaped, and its length.
    const char* jsonFindString(const char* start, const char* end, const char* key, size_t* length);

    // Copies the string value of the key, already unescaped. What does not fit in out is cut.
    bool jsonReadString(const char* start, const char* end, const char* key, char* out, size_t outSize);

    // Returns false if the key is missing or its value is not true or false.
    bool jsonReadBool(const char* start, const char* end, const char* key, bool* out);

    // Given the position of a '{' or '[', returns the position of the matching bracket, or NULL.
    const char* jsonFindClosing(const char* open, const char* end);

    // Escapes a text to be written between quotes. Returns false if it does not fit in out.
    bool jsonEscape(const char* text, char* out, size_t outSize);
#endif
