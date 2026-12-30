#include "contactExchange.h"
#include "badgeData.h"
#include "ble.h"
#include "json.h"
#include "sdStructure.h"
#include "storage.h"
#include "pico/stdlib.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define CONTACT_JSON_MAX_LEN 2048
#define CONTACT_KEY_MAX_LEN 32
#define CONTACT_VALUE_MAX_LEN 256
#define CONTACT_FILE_NAME_MAX_LEN 40
#define PEER_SEEN_RECENTLY_MS 5000
#define PEER_HELLO_TIMEOUT_MS 10000
#define PEER_REFUSED_MS 30000
#define RECONNECT_INTERVAL_MS 500
#define HANDLED_PEERS_MAX 8

// Every message starts with one of these characters
#define MESSAGE_ACCEPT 'R'  // the owner has accepted; followed by the name
#define MESSAGE_REFUSE 'N'
#define MESSAGE_CONTACT 'C' // followed by the JSON of the contact
#define MESSAGE_SAVED 'A'

// Badges already dealt with: the exchange is not proposed again until they go away
typedef struct {
    uint8_t address[BLE_ADDRESS_LEN];
    uint32_t handledMs;
    uint32_t lastSeenMs;
    bool isUsed;
    bool wasRefused;
} HandledPeer;

static ExchangeState state = EXCHANGE_IDLE;
static uint32_t stateStartMs = 0;

static uint8_t peerAddress[BLE_ADDRESS_LEN];
static uint8_t peerAddressType = 0;
static char peerName[EXCHANGE_NAME_MAX_LEN];
static char peerBadgeId[BLE_BADGE_ID_LEN] = "";

static bool peerHasAccepted = false;
static bool acceptIsSent = false;
static bool contactIsSent = false;
static bool contactIsSaved = false;
static bool savedIsSent = false;
static bool peerHasSaved = false;

static HandledPeer handledPeers[HANDLED_PEERS_MAX];
static bool wasEnabled = false;
static uint32_t lastConnectMs = 0;
static uint32_t linkOpenMs = 0;

static char fileJson[CONTACT_JSON_MAX_LEN];
static char contactJson[CONTACT_JSON_MAX_LEN];
static char message[BLE_LINK_MESSAGE_MAX_LEN];

static uint32_t nowMs() {
    return to_ms_since_boot(get_absolute_time());
}

static void setState(ExchangeState newState) {
    state = newState;
    stateStartMs = nowMs();

    bleSetExchangeWanted(newState == EXCHANGE_WAITING);
}

static bool isFailure() {
    return state >= EXCHANGE_NO_ANSWER;
}

static HandledPeer* findHandled(const uint8_t* address) {
    for (int i = 0; i < HANDLED_PEERS_MAX; i++) {
        if (handledPeers[i].isUsed && memcmp(handledPeers[i].address, address, BLE_ADDRESS_LEN) == 0) {
            return &handledPeers[i];
        }
    }

    return NULL;
}

static void markHandled(bool wasRefused) {
    HandledPeer* peer = findHandled(peerAddress);

    if (peer == NULL) {
        peer = &handledPeers[0];

        for (int i = 0; i < HANDLED_PEERS_MAX; i++) {
            if (!handledPeers[i].isUsed) {
                peer = &handledPeers[i];

                break;
            }

            if (handledPeers[i].lastSeenMs < peer->lastSeenMs) {
                peer = &handledPeers[i];
            }
        }
    }

    memcpy(peer->address, peerAddress, BLE_ADDRESS_LEN);
    peer->handledMs = nowMs();
    peer->lastSeenMs = nowMs();
    peer->isUsed = true;
    peer->wasRefused = wasRefused;
}

static void forgetFarPeers(const NearbyBadge* badges, int count) {
    for (int i = 0; i < count; i++) {
        HandledPeer* peer = findHandled(badges[i].address);

        if (peer != NULL && badges[i].lastSeenMs > peer->lastSeenMs) {
            peer->lastSeenMs = badges[i].lastSeenMs;
        }
    }

    for (int i = 0; i < HANDLED_PEERS_MAX; i++) {
        if (handledPeers[i].isUsed && nowMs() - handledPeers[i].lastSeenMs > BLE_NEARBY_TIMEOUT_MS) {
            handledPeers[i].isUsed = false;
        }
    }
}

// The name comes from another device: the control characters are not shown
static void setPeerName(const char* name) {
    size_t length = 0;

    for (const char* p = name; *p != '\0' && length < sizeof(peerName) - 1; p++) {
        if ((unsigned char)*p >= 0x20) {
            peerName[length++] = *p;
        }
    }

    peerName[length] = '\0';

    if (length == 0) {
        strcpy(peerName, "UHBadge");
    }
}

static void resetProgress() {
    peerHasAccepted = false;
    acceptIsSent = false;
    contactIsSent = false;
    contactIsSaved = false;
    savedIsSent = false;
    peerHasSaved = false;
}

static void startPrompt(const uint8_t* address, uint8_t addressType, const char* name) {
    memcpy(peerAddress, address, BLE_ADDRESS_LEN);
    peerAddressType = addressType;
    bleGetBadgeId(peerAddress, peerBadgeId);

    resetProgress();
    setPeerName(name);
    setState(EXCHANGE_PROMPT);
}

static void fail(ExchangeState reason) {
    bleLinkClose();
    setState(reason);
}

static bool appendMember(char* out, size_t outSize, size_t* length, const char* key, const char* value) {
    static char escapedKey[JSON_ESCAPED_LEN(CONTACT_KEY_MAX_LEN)];
    static char escapedValue[JSON_ESCAPED_LEN(CONTACT_VALUE_MAX_LEN)];

    jsonEscape(key, escapedKey, sizeof(escapedKey));
    jsonEscape(value, escapedValue, sizeof(escapedValue));

    *length += snprintf(&out[*length], outSize - *length, "%s\n    \"%s\": \"%s\"", *length > 1 ? "," : "", escapedKey, escapedValue);

    return *length < outSize;
}

// Rewrites a contact keeping only the text fields that are not empty. If there is no name, defaultName is used.
// It is used also for the received contact, so that only valid JSON is saved. Returns false if it does not fit.
static bool buildContact(const char* json, const char* defaultName, char* out, size_t outSize, char* nameOut, size_t nameSize) {
    static char value[CONTACT_VALUE_MAX_LEN];
    char key[CONTACT_KEY_MAX_LEN];

    const char* end = json + strlen(json);
    const char* p = strchr(json, '{');

    if (p == NULL || jsonFindClosing(p, end) == NULL) {
        return false;
    }

    size_t length = snprintf(out, outSize, "{");

    if (!jsonReadString(p, end, "name", nameOut, nameSize) || nameOut[0] == '\0') {
        snprintf(nameOut, nameSize, "%s", defaultName);

        if (!appendMember(out, outSize, &length, "name", nameOut)) {
            return false;
        }
    }

    p++;

    while (jsonNextStringMember(&p, end, key, sizeof(key), value, sizeof(value))) {
        if (value[0] != '\0' && !appendMember(out, outSize, &length, key, value)) {
            return false;
        }
    }

    length += snprintf(&out[length], outSize - length, "\n}\n");

    return length < outSize;
}

static bool buildOwnContact(char* nameOut, size_t nameSize) {
    BadgeData badge;
    char badgeName[BADGE_FIELD_MAX_LEN * 2];

    badgeDataLoad(&badge);
    snprintf(badgeName, sizeof(badgeName), "%s%s%s", badge.firstName, badge.firstName[0] != '\0' && badge.lastName[0] != '\0' ? " " : "", badge.lastName);

    return buildContact(fileJson, badgeName, contactJson, BLE_LINK_MESSAGE_MAX_LEN - 1, nameOut, nameSize);
}

static bool loadOwnContact(char* nameOut, size_t nameSize) {
    return storageReadEntireTextFile(SD_PATH_CONTACTS_EXCHANGE_JSON, fileJson, sizeof(fileJson)) && buildOwnContact(nameOut, nameSize);
}

// Characters not allowed by FAT are replaced. The identifier of the badge distinguishes people with the same name.
static void buildContactPath(const char* name, char* out, size_t outSize) {
    char fileName[CONTACT_FILE_NAME_MAX_LEN];
    size_t length = 0;

    for (const char* p = name; *p != '\0' && length < sizeof(fileName) - 1; p++) {
        bool isAllowed = (unsigned char)*p >= 0x20 && *p != 0x7F && strchr("\"*/:<>?\\|", *p) == NULL;

        fileName[length++] = isAllowed ? *p : '_';
    }

    // A UTF-8 character cut in half would make the name not valid
    if (length == sizeof(fileName) - 1) {
        while (length > 0 && ((unsigned char)fileName[length - 1] & 0xC0) == 0x80) {
            length--;
        }

        if (length > 0 && (unsigned char)fileName[length - 1] >= 0xC0) {
            length--;
        }
    }

    fileName[length] = '\0';

    snprintf(out, outSize, "%s/%s-%s.json", SD_DIR_CONTACTS, fileName, peerBadgeId);
}

static bool saveReceivedContact(const char* json) {
    char name[EXCHANGE_NAME_MAX_LEN];
    char path[CONTACT_FILE_NAME_MAX_LEN + 48];

    if (!buildContact(json, peerName, contactJson, sizeof(contactJson), name, sizeof(name))) {
        return false;
    }

    setPeerName(name);
    buildContactPath(peerName, path, sizeof(path));

    return storageMakeDir(SD_DIR_CONTACTS) && storageWriteTextFile(path, contactJson);
}

static void handleMessage() {
    switch (message[0]) {
        case MESSAGE_ACCEPT:
            peerHasAccepted = true;

            if (state == EXCHANGE_IDLE) {
                startPrompt(bleLinkGetPeerAddress(), 0, &message[1]);
                peerHasAccepted = true;
            }
            break;

        case MESSAGE_REFUSE:
            if (state == EXCHANGE_PROMPT) {
                markHandled(false);
                bleLinkClose();
                setState(EXCHANGE_IDLE);
            }
            else if (state == EXCHANGE_WAITING || state == EXCHANGE_SENDING) {
                fail(EXCHANGE_REFUSED);
            }
            break;

        case MESSAGE_CONTACT:
            // Accepted only after the consent of the user: otherwise anyone could write on the SD
            if (!acceptIsSent || contactIsSaved || (state != EXCHANGE_WAITING && state != EXCHANGE_SENDING)) {
                break;
            }

            if (!saveReceivedContact(&message[1])) {
                fail(EXCHANGE_FILE_ERROR);

                break;
            }

            contactIsSaved = true;
            break;

        case MESSAGE_SAVED:
            peerHasSaved = contactIsSent;
            break;

        default:
            break;
    }
}

static void pollMessages() {
    while (bleLinkReceive(message, sizeof(message))) {
        handleMessage();
    }
}

// The badge with the lowest address starts the connection, otherwise the two attempts would collide
static bool isConnectionStarter() {
    uint8_t ownAddress[BLE_ADDRESS_LEN];
    bleGetAddress(ownAddress);

    return memcmp(ownAddress, peerAddress, BLE_ADDRESS_LEN) < 0;
}

static void refuseLink() {
    message[0] = MESSAGE_REFUSE;
    message[1] = '\0';

    bleLinkSend(message);
    bleLinkClose();
}

static bool isLinkedToPeer() {
    return bleLinkGetState() == BLE_LINK_OPEN && memcmp(bleLinkGetPeerAddress(), peerAddress, BLE_ADDRESS_LEN) == 0;
}

static void pollIdle(const NearbyBadge* badges, int count) {
    if (bleLinkGetState() == BLE_LINK_OPEN) {
        HandledPeer* peer = findHandled(bleLinkGetPeerAddress());

        if (peer != NULL && peer->wasRefused && nowMs() - peer->handledMs < PEER_REFUSED_MS) {
            refuseLink();
        }
        else if (nowMs() - linkOpenMs > PEER_HELLO_TIMEOUT_MS) {
            bleLinkClose();
        }

        return;
    }

    const NearbyBadge* nearest = NULL;

    for (int i = 0; i < count; i++) {
        const HandledPeer* peer = findHandled(badges[i].address);
        bool isWanted = badges[i].wantsExchange;

        // Whoever insists is proposed again, unless the user has refused
        if (peer != NULL && (!isWanted || peer->wasRefused || badges[i].lastSeenMs <= peer->handledMs)) {
            continue;
        }

        bool isNear = badges[i].rssi >= (isWanted ? EXCHANGE_NEAR_RSSI_WANTED : EXCHANGE_NEAR_RSSI);

        if (isNear && nowMs() - badges[i].lastSeenMs < PEER_SEEN_RECENTLY_MS && (nearest == NULL || badges[i].rssi > nearest->rssi)) {
            nearest = &badges[i];
        }
    }

    if (nearest != NULL && bleLinkGetState() == BLE_LINK_IDLE) {
        startPrompt(nearest->address, nearest->addressType, nearest->name);
    }
}

static void pollPrompt() {
    if (nowMs() - stateStartMs > EXCHANGE_ANSWER_TIMEOUT_MS) {
        markHandled(false);
        bleLinkClose();
        setState(EXCHANGE_IDLE);
    }
}

static void sendContact() {
    static char ownMessage[BLE_LINK_MESSAGE_MAX_LEN];
    char ownName[EXCHANGE_NAME_MAX_LEN];

    if (!loadOwnContact(ownName, sizeof(ownName))) {
        fail(EXCHANGE_FILE_ERROR);

        return;
    }

    snprintf(ownMessage, sizeof(ownMessage), "%c%s", MESSAGE_CONTACT, contactJson);
    contactIsSent = bleLinkSend(ownMessage);
}

static void pollWaiting() {
    if (nowMs() - stateStartMs > EXCHANGE_ANSWER_TIMEOUT_MS) {
        fail(EXCHANGE_NO_ANSWER);

        return;
    }

    if (bleLinkGetState() == BLE_LINK_IDLE) {
        peerHasAccepted = false;
        acceptIsSent = false;

        if (isConnectionStarter() && nowMs() - lastConnectMs > RECONNECT_INTERVAL_MS) {
            lastConnectMs = nowMs();
            bleLinkConnect(peerAddress, peerAddressType);
        }
    }

    if (!isLinkedToPeer()) {
        return;
    }

    if (!acceptIsSent) {
        char ownName[EXCHANGE_NAME_MAX_LEN];

        if (!loadOwnContact(ownName, sizeof(ownName))) {
            fail(EXCHANGE_FILE_ERROR);

            return;
        }

        snprintf(message, sizeof(message), "%c%s", MESSAGE_ACCEPT, ownName);
        acceptIsSent = bleLinkSend(message);
    }

    if (acceptIsSent && peerHasAccepted) {
        setState(EXCHANGE_SENDING);
    }
}

static void pollSending() {
    if (!contactIsSent) {
        sendContact();
    }
    else if (contactIsSaved && !savedIsSent) {
        message[0] = MESSAGE_SAVED;
        message[1] = '\0';

        savedIsSent = bleLinkSend(message);
    }

    if (state != EXCHANGE_SENDING) {
        return;
    }

    bool isInterrupted = !isLinkedToPeer() || nowMs() - stateStartMs > EXCHANGE_TRANSFER_TIMEOUT_MS;

    if ((savedIsSent && peerHasSaved) || (isInterrupted && contactIsSaved)) {
        bleLinkClose();
        setState(EXCHANGE_DONE);
    }
    else if (isInterrupted) {
        fail(EXCHANGE_LINK_LOST);
    }
}

static void pollLink() {
    static bool wasOpen = false;
    bool isOpen = bleLinkGetState() == BLE_LINK_OPEN;

    if (isOpen && !wasOpen) {
        linkOpenMs = nowMs();
    }

    wasOpen = isOpen;

    // While the user deals with a badge, the others have to wait
    if (isOpen && state != EXCHANGE_IDLE && !isLinkedToPeer()) {
        bleLinkClose();
    }
}

void contactExchangePoll() {
    if (!bleIsEnabled() || !sdStructureIsReady()) {
        if (state != EXCHANGE_IDLE) {
            bleLinkClose();
            setState(EXCHANGE_IDLE);
        }

        wasEnabled = false;

        return;
    }

    if (!wasEnabled) {
        wasEnabled = true;
        memset(handledPeers, 0, sizeof(handledPeers));
        contactExchangeRefreshName();
    }

    static NearbyBadge badges[BLE_MAX_NEARBY_BADGES];
    int count = bleGetNearbyBadges(badges);

    forgetFarPeers(badges, count);
    pollLink();
    pollMessages();

    switch (state) {
        case EXCHANGE_IDLE:
            pollIdle(badges, count);
            break;

        case EXCHANGE_PROMPT:
            pollPrompt();
            break;

        case EXCHANGE_WAITING:
            pollWaiting();
            break;

        case EXCHANGE_SENDING:
            pollSending();
            break;

        default:
            if (nowMs() - stateStartMs > EXCHANGE_RESULT_TIMEOUT_MS) {
                contactExchangeClose();
            }
            break;
    }
}

ExchangeState contactExchangeGetState() {
    return state;
}

const char* contactExchangeGetPeerName() {
    return peerName;
}

const char* contactExchangeGetPeerBadgeId() {
    return peerBadgeId;
}

void contactExchangeAccept() {
    if (isFailure()) {
        resetProgress();
    }
    else if (state != EXCHANGE_PROMPT) {
        return;
    }

    char ownName[EXCHANGE_NAME_MAX_LEN];

    // Checked now, so that the user does not wait for the other badge in vain
    setState(loadOwnContact(ownName, sizeof(ownName)) ? EXCHANGE_WAITING : EXCHANGE_FILE_ERROR);
}

void contactExchangeClose() {
    bool isRefusal = state == EXCHANGE_PROMPT || state == EXCHANGE_WAITING;

    if (state == EXCHANGE_IDLE) {
        return;
    }

    if (isRefusal && isLinkedToPeer()) {
        refuseLink();
    }
    else {
        bleLinkClose();
    }

    markHandled(state == EXCHANGE_PROMPT);
    setState(EXCHANGE_IDLE);
}

void contactExchangeRefreshName() {
    if (!bleIsEnabled()) {
        return;
    }

    BadgeData badge;
    badgeDataLoad(&badge);

    bleStartAdvertising(badge.firstName[0] != '\0' ? badge.firstName : "UHBadge");
}

// "Email" has to change "email", not to add a second field
static void useExistingSpelling(char* field, size_t fieldSize) {
    static char value[CONTACT_VALUE_MAX_LEN];
    char key[CONTACT_KEY_MAX_LEN];

    const char* p = fileJson;
    const char* end = fileJson + strlen(fileJson);

    while (jsonNextStringMember(&p, end, key, sizeof(key), value, sizeof(value))) {
        if (strcasecmp(key, field) == 0) {
            snprintf(field, fieldSize, "%s", key);

            return;
        }
    }
}

ExchangeFieldResult contactExchangeSetField(const char* field, const char* value) {
    static char escapedValue[JSON_ESCAPED_LEN(CONTACT_VALUE_MAX_LEN)];
    char escapedKey[JSON_ESCAPED_LEN(CONTACT_KEY_MAX_LEN)];
    char key[CONTACT_KEY_MAX_LEN];
    char ownName[EXCHANGE_NAME_MAX_LEN];

    if (field[0] == '\0' || strlen(field) >= sizeof(key) || strlen(value) >= CONTACT_VALUE_MAX_LEN) {
        return EXCHANGE_FIELD_INVALID;
    }

    if (!storageReadEntireTextFile(SD_PATH_CONTACTS_EXCHANGE_JSON, fileJson, sizeof(fileJson))) {
        return EXCHANGE_FIELD_FILE_ERROR;
    }

    const char* objStart = strchr(fileJson, '{');

    if (objStart == NULL || jsonFindClosing(objStart, fileJson + strlen(fileJson)) == NULL) {
        return EXCHANGE_FIELD_FILE_ERROR;
    }

    strcpy(key, field);
    useExistingSpelling(key, sizeof(key));

    jsonEscape(key, escapedKey, sizeof(escapedKey));
    jsonEscape(value, escapedValue, sizeof(escapedValue));

    if (!jsonSetString(fileJson, sizeof(fileJson), escapedKey, escapedValue) || !buildOwnContact(ownName, sizeof(ownName))) {
        return EXCHANGE_FIELD_TOO_LARGE;
    }

    return storageWriteTextFile(SD_PATH_CONTACTS_EXCHANGE_JSON, fileJson) ? EXCHANGE_FIELD_OK : EXCHANGE_FIELD_FILE_ERROR;
}
