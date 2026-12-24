#include "contactsData.h"
#include "json.h"
#include "storage.h"

#include <string.h>

#define CONTACTS_JSON_MAX_LEN 16384

static void parseLinksArray(const char* arrayStart, const char* arrayEnd, ContactsData* out) {
    const char* p = arrayStart;

    while (out->linkCount < CONTACTS_MAX_LINKS) {
        const char* objStart = memchr(p, '{', arrayEnd - p);

        if (objStart == NULL) {
            break;
        }

        const char* objEnd = jsonFindClosing(objStart, arrayEnd);

        if (objEnd == NULL) {
            break;
        }

        ContactLink* link = &out->links[out->linkCount];
        bool hasLabel = jsonReadString(objStart, objEnd, "label", link->label, sizeof(link->label));
        bool hasValue = jsonReadString(objStart, objEnd, "value", link->value, sizeof(link->value));

        link->type[0] = '\0'; // optional field: it stays empty if the JSON does not have it
        jsonReadString(objStart, objEnd, "type", link->type, sizeof(link->type));

        if (hasLabel && hasValue) {
            out->linkCount++;
        }

        p = objEnd + 1;
    }
}

void contactsDataLoad(ContactsData* out) {
    memset(out, 0, sizeof(ContactsData));
    out->found = false;

    static char jsonBuf[CONTACTS_JSON_MAX_LEN];
    
    if (!storageReadTextFile(CONTACTS_JSON_PATH, jsonBuf, sizeof(jsonBuf))) {
        return;
    }

    out->found = true;

    const char* jsonEnd = jsonBuf + strlen(jsonBuf);
    out->hasQrcode = jsonReadString(jsonBuf, jsonEnd, "qrcode", out->qrcodeData, sizeof(out->qrcodeData)) && out->qrcodeData[0] != '\0';

    const char* arrayStart = jsonFindValue(jsonBuf, jsonEnd, "links");

    if (arrayStart != NULL && *arrayStart == '[') {
        const char* arrayEnd = jsonFindClosing(arrayStart, jsonEnd);

        if (arrayEnd != NULL) {
            parseLinksArray(arrayStart, arrayEnd, out);
        }
    }
}
