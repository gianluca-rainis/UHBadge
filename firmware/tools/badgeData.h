#include "sdStructure.h"

#include <stdbool.h>
#include <stddef.h>

#ifndef UHBADGE_BADGE_DATA
    #define UHBADGE_BADGE_DATA

    #define BADGE_FIELD_MAX_LEN 40
    #define BADGE_IMAGE_PATH_MAX_LEN 128
    #define BADGE_DATA_PATH SD_PATH_BADGE_JSON

    typedef struct {
        char topLeft[BADGE_FIELD_MAX_LEN];
        char topRight[BADGE_FIELD_MAX_LEN];
        char imagePath[BADGE_IMAGE_PATH_MAX_LEN];
        char firstName[BADGE_FIELD_MAX_LEN];
        char lastName[BADGE_FIELD_MAX_LEN];
        char middleTop[BADGE_FIELD_MAX_LEN];
        char middleBottom[BADGE_FIELD_MAX_LEN];
        char bottom[BADGE_FIELD_MAX_LEN];
        bool found;
    } BadgeData;

    typedef enum {
        BADGE_SET_OK,
        BADGE_SET_UNKNOWN_FIELD,
        BADGE_SET_INVALID_VALUE, // too long, or with characters that the JSON parser does not support
        BADGE_SET_FILE_ERROR     // badge.json could not be read or written
    } BadgeSetResult;

    void badgeDataLoad(BadgeData* out);

    // Changes one field of badge.json and leaves the rest of the file as it is.
    // The field is the name used in the JSON ("firstName", "bottom"...), case insensitive.
    BadgeSetResult badgeDataSetField(const char* field, const char* value);
#endif
