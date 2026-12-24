#include "badgeData.h"
#include "json.h"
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

static void parseBadgeJson(const char* json, BadgeData* out) {
    const char* end = json + strlen(json);

    jsonReadString(json, end, "topLeft", out->topLeft, sizeof(out->topLeft));
    jsonReadString(json, end, "topRight", out->topRight, sizeof(out->topRight));
    jsonReadString(json, end, "image", out->imagePath, sizeof(out->imagePath));
    jsonReadString(json, end, "firstName", out->firstName, sizeof(out->firstName));
    jsonReadString(json, end, "lastName", out->lastName, sizeof(out->lastName));
    jsonReadString(json, end, "middleTop", out->middleTop, sizeof(out->middleTop));
    jsonReadString(json, end, "middleBottom", out->middleBottom, sizeof(out->middleBottom));
    jsonReadString(json, end, "bottom", out->bottom, sizeof(out->bottom));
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

    char entry[JSON_ESCAPED_LEN(BADGE_IMAGE_PATH_MAX_LEN) + 32];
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

    char escaped[JSON_ESCAPED_LEN(BADGE_IMAGE_PATH_MAX_LEN)];

    if (strlen(value) >= target->maxLen || !jsonEscape(value, escaped, sizeof(escaped))) {
        return BADGE_SET_INVALID_VALUE;
    }

    static char jsonBuf[BADGE_JSON_MAX_LEN];

    if (!storageReadEntireTextFile(BADGE_DATA_PATH, jsonBuf, sizeof(jsonBuf))) {
        return BADGE_SET_FILE_ERROR;
    }

    size_t oldLen;
    const char* oldValue = jsonFindString(jsonBuf, jsonBuf + strlen(jsonBuf), target->name, &oldLen);
    bool edited;

    if (oldValue != NULL) {
        edited = textReplaceRange(jsonBuf, sizeof(jsonBuf), oldValue - jsonBuf, oldLen, escaped);
    }
    else {
        edited = addJsonStringField(jsonBuf, sizeof(jsonBuf), target->name, escaped);
    }

    if (!edited || !storageWriteTextFile(BADGE_DATA_PATH, jsonBuf)) {
        return BADGE_SET_FILE_ERROR;
    }

    return BADGE_SET_OK;
}
