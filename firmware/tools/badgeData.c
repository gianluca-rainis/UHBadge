#include "badgeData.h"
#include "storage.h"
#include "textEdit.h"

#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>

#define BADGE_JSON_MAX_LEN 2048

typedef struct {
    const char* name;
    size_t maxLen;
} BadgeField;

static const BadgeField fields[] = {
    { "topLeft", BADGE_FIELD_MAX_LEN },
    { "topRight", BADGE_FIELD_MAX_LEN },
    { "image", BADGE_IMAGE_PATH_MAX_LEN },
    { "firstName", BADGE_FIELD_MAX_LEN },
    { "lastName", BADGE_FIELD_MAX_LEN },
    { "middleTop", BADGE_FIELD_MAX_LEN },
    { "middleBottom", BADGE_FIELD_MAX_LEN },
    { "bottom", BADGE_FIELD_MAX_LEN }
};

// Finds the text between the quotes of the value. A value equal to the name of a key is not taken for the key.
static const char* findJsonStringValue(const char* json, const char* key, size_t* length) {
    char needle[64];

    snprintf(needle, sizeof(needle), "\"%s\"", key);

    const char* keyPos = json;

    while ((keyPos = strstr(keyPos, needle)) != NULL) {
        const char* p = keyPos + strlen(needle);

        while (isspace((unsigned char)*p)) {
            p++;
        }

        if (*p == ':') {
            const char* valueStart = strchr(p, '"');
            const char* valueEnd = valueStart != NULL ? strchr(valueStart + 1, '"') : NULL;

            if (valueEnd == NULL) {
                return NULL;
            }

            *length = valueEnd - valueStart - 1;

            return valueStart + 1;
        }

        keyPos = p;
    }

    return NULL;
}

static bool findJsonStringField(const char* json, const char* key, char* out, size_t outSize) {
    size_t len;
    const char* valueStart = findJsonStringValue(json, key, &len);

    if (valueStart == NULL) {
        return false;
    }

    if (len >= outSize) {
        len = outSize - 1;
    }

    memcpy(out, valueStart, len);
    out[len] = '\0';

    return true;
}

static void parseBadgeJson(const char* json, BadgeData* out) {
    findJsonStringField(json, "topLeft", out->topLeft, sizeof(out->topLeft));
    findJsonStringField(json, "topRight", out->topRight, sizeof(out->topRight));
    findJsonStringField(json, "image", out->imagePath, sizeof(out->imagePath));
    findJsonStringField(json, "firstName", out->firstName, sizeof(out->firstName));
    findJsonStringField(json, "lastName", out->lastName, sizeof(out->lastName));
    findJsonStringField(json, "middleTop", out->middleTop, sizeof(out->middleTop));
    findJsonStringField(json, "middleBottom", out->middleBottom, sizeof(out->middleBottom));
    findJsonStringField(json, "bottom", out->bottom, sizeof(out->bottom));
}

void badgeDataLoad(BadgeData* out) {
    memset(out, 0, sizeof(BadgeData));
    out->found = false;

    static char jsonBuf[BADGE_JSON_MAX_LEN];
    
    if (storageReadTextFile(BADGE_DATA_PATH, jsonBuf, sizeof(jsonBuf))) {
        parseBadgeJson(jsonBuf, out);
        out->found = true;
    }
    
    return;
}

static bool addJsonStringField(char* json, size_t jsonSize, const char* key, const char* value) {
    const char* objStart = strchr(json, '{');

    if (objStart == NULL) {
        return false;
    }

    const char* next = objStart + 1;

    while (isspace((unsigned char)*next)) {
        next++;
    }

    char entry[BADGE_IMAGE_PATH_MAX_LEN + 32];
    snprintf(entry, sizeof(entry), "\n    \"%s\": \"%s\"%s", key, value, *next == '}' ? "\n" : ",");

    return textReplaceRange(json, jsonSize, objStart + 1 - json, 0, entry);
}

BadgeSetResult badgeDataSetField(const char* field, const char* value) {
    const BadgeField* target = NULL;

    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        if (strcasecmp(fields[i].name, field) == 0) {
            target = &fields[i];
        }
    }

    if (target == NULL) {
        return BADGE_SET_UNKNOWN_FIELD;
    }

    if (strlen(value) >= target->maxLen || strpbrk(value, "\"\\") != NULL) {
        return BADGE_SET_INVALID_VALUE;
    }

    static char jsonBuf[BADGE_JSON_MAX_LEN];

    if (!storageReadEntireTextFile(BADGE_DATA_PATH, jsonBuf, sizeof(jsonBuf))) {
        return BADGE_SET_FILE_ERROR;
    }

    size_t oldLen;
    const char* oldValue = findJsonStringValue(jsonBuf, target->name, &oldLen);
    bool edited;

    if (oldValue != NULL) {
        edited = textReplaceRange(jsonBuf, sizeof(jsonBuf), oldValue - jsonBuf, oldLen, value);
    }
    else {
        edited = addJsonStringField(jsonBuf, sizeof(jsonBuf), target->name, value);
    }

    if (!edited || !storageWriteTextFile(BADGE_DATA_PATH, jsonBuf)) {
        return BADGE_SET_FILE_ERROR;
    }

    return BADGE_SET_OK;
}
