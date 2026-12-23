#include "sdStructure.h"

#include <stdbool.h>

#ifndef UHBADGE_CONTACTS_DATA
    #define UHBADGE_CONTACTS_DATA

    #include "../ui/framebuffer.h"

    #define CONTACTS_JSON_PATH SD_PATH_CONTACTS_JSON
    #define CONTACTS_MAX_LINKS 20
    #define CONTACTS_LABEL_MAX_LEN 24
    #define CONTACTS_TYPE_MAX_LEN 12
    #define CONTACTS_VALUE_MAX_LEN 80
    #define CONTACTS_QR_MAX_LEN 128

    #define CONTACTS_MAX_LINE_CHARS ((EINK_WIDTH-8) / (FB_FONT_WIDTH+1))
    #define CONTACTS_LINE_HEIGHT 12

    typedef struct {
        char label[CONTACTS_LABEL_MAX_LEN];
        char value[CONTACTS_VALUE_MAX_LEN];
        char type[CONTACTS_TYPE_MAX_LEN]; // optional: "url", "email", "phone" or "text" (what is sent via NFC). Empty = guessed from the value
    } ContactLink;

    typedef struct {
        char qrcodeData[CONTACTS_QR_MAX_LEN];
        bool hasQrcode;
        ContactLink links[CONTACTS_MAX_LINKS];
        int linkCount;
        bool found;
    } ContactsData;

    void contactsDataLoad(ContactsData* out);
#endif
